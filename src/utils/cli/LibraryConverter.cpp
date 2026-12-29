#include "LibraryConverter.h"

#include "CliContext.h"
#include "LibraryInterrupt.h"
#include "LibraryResult.h"
#include "core/ir/FootprintIR.h"
#include "core/ir/SymbolIR.h"
#include "core/parser/ParseDiagnostics.h"
#include "models/ComponentData.h"
#include "services/ImportEntryIdentity.h"
#include "services/LibraryConversionPlan.h"
#include "services/LibraryImportService.h"
#include "services/export/FootprintExportStage.h"
#include "services/export/LocalModelSelection.h"
#include "services/export/PrebuiltSymbolTaskContext.h"
#include "services/export/SymbolExportStage.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonObject>
#include <QTimer>

#include <algorithm>
#include <functional>

namespace EasyKiConverter {

namespace {

/**
 * @brief 等待导出阶段完成并收集结果。
 * @param stage 导出阶段。
 * @param componentIds 参与导出的条目编号。
 * @param cachedData 元数据缓存。
 * @param deadline 预检与所有导出阶段共享的截止时间。
 * @param successCount 输出成功数量。
 * @param exportFailedCount 输出失败数量。
 * @param printFailure 失败条目打印回调。
 * @return 是否在超时前完成。
 */
bool waitForStage(ExportTypeStage& stage,
                  const QStringList& componentIds,
                  const QMap<QString, QSharedPointer<ComponentData>>& cachedData,
                  const QDeadlineTimer& deadline,
                  int& successCount,
                  int& exportFailedCount,
                  const std::function<void(const QString&, const ExportItemStatus&)>& printFailure) {
    if (deadline.hasExpired() || LibraryInterrupt::requested.load())
        return false;
    stage.setLibraryDeadline(deadline, &LibraryInterrupt::requested);
    QEventLoop waitLoop;  ///< 导出完成等待循环。
    bool finished = false;  ///< 是否已收到完成信号。
    QTimer timeoutTimer;  ///< 超时定时器。
    timeoutTimer.setTimerType(Qt::PreciseTimer);
    timeoutTimer.setSingleShot(true);
    QObject::connect(&timeoutTimer, &QTimer::timeout, &waitLoop, &QEventLoop::quit);
    QObject::connect(
        &stage,
        &ExportTypeStage::completed,
        &waitLoop,
        [&](int success, int failed, int skipped) {
            Q_UNUSED(skipped);
            successCount = success;
            exportFailedCount = failed;
            finished = true;
            waitLoop.quit();
        },
        Qt::QueuedConnection);
    QObject::connect(
        &stage,
        &ExportTypeStage::itemStatusChanged,
        &waitLoop,
        [&](const QString& componentId, const ExportItemStatus& status) {
            if (status.status == ExportItemStatus::Status::Failed && printFailure)
                printFailure(componentId, status);
        },
        Qt::QueuedConnection);
    QTimer interruptTimer;  ///< 主线程接管中断清理，工作线程也在提交前检查同一标志。
    QObject::connect(&interruptTimer, &QTimer::timeout, &waitLoop, [&]() {
        if (LibraryInterrupt::requested.load())
            waitLoop.quit();
    });
    interruptTimer.start(25);
    if (!deadline.isForever())
        timeoutTimer.start(static_cast<int>(deadline.remainingTime()));
    stage.start(componentIds, cachedData);
    if (!finished)
        waitLoop.exec();
    if (!finished)
        stage.cancel();
    // 即使超时也必须等待进行中的事务结束，处理已提交但仍排队的完成通知。
    stage.waitForFinished(-1);
    QCoreApplication::sendPostedEvents(&waitLoop, QEvent::MetaCall);
    return finished && !deadline.hasExpired() && !LibraryInterrupt::requested.load();
}

}  // namespace

/**
 * @brief 创建库转换器并绑定 CLI 上下文。
 * @param context CLI 共享上下文。
 * @param parent 父对象。
 */
LibraryConverter::LibraryConverter(CliContext* context, QObject* parent) : BaseConverter(context, parent) {}

/**
 * @brief 执行库导入与导出。
 * @return 输入与导出全部成功时返回 true；部分失败或全部失败均返回 false。
 */
bool LibraryConverter::execute() {
    LibraryInterrupt interrupt;  ///< 直接调用转换器时同样处理 Ctrl+C。
    printMessage(QCoreApplication::translate("CliConverter", "开始转换库..."));

    QStringList inputFiles;  ///< 规范化后的输入库文件列表。
    for (const QString& path : context()->parser().inputFiles()) {  // 当前输入路径。
        if (!path.trimmed().isEmpty())
            inputFiles.append(path.trimmed());
    }
    if (inputFiles.isEmpty()) {
        setError(QCoreApplication::translate("CliConverter", "未指定输入库文件"));
        return false;
    }

    auto plan = context()->parser().libraryPlan();  ///< 正式进程复用已验证快照，直接调用时使用同一决策。
    if (!plan)
        plan = QSharedPointer<LibraryConversionPlan>::create(
            inputFiles, context()->createExportOptions(), context()->parser().exportTimeoutSeconds());
    if (!plan->error.isEmpty()) {
        setError(plan->error);
        setJsonResult(
            {{"status", "failed"}, {"success", false}, {"reason_code", "preflight_failed"}, {"error", plan->error}});
        return false;
    }
    const auto& importResult = plan->inputs;  ///< 同一次读取的输入结果。
    const int failedFiles = plan->failedInputs + context()
                                                     ->parser()
                                                     .inputPlan()
                                                     .value("input_diagnostics")
                                                     .toObject()
                                                     .value("invalid_count")
                                                     .toInt();  ///< 无效路径和解析错误。
    QStringList diagnosticMessages;  ///< 面向 CLI 输出的诊断文本。
    for (const Parser::ParseDiagnostic& item : importResult.diagnostics.items()) {  // 当前诊断条目。
        const QString line = item.line > 0 ? QStringLiteral(":%1").arg(item.line) : QString();  ///< 行号后缀。
        diagnosticMessages.append(QStringLiteral("%1%2: %3").arg(item.filePath, line, item.message));
        printMessage(diagnosticMessages.last());
    }
    if (!importResult.hasSuccessfulImport()) {
        setError(QCoreApplication::translate("CliConverter", "未成功导入任何库条目"));
        setJsonResult(QJsonObject{{QStringLiteral("status"), QStringLiteral("failed")},
                                  {QStringLiteral("success"), false},
                                  {QStringLiteral("reason_code"), QStringLiteral("import_failed")},
                                  {QStringLiteral("error"), errorMessage()},
                                  {QStringLiteral("input_files"), QJsonArray::fromStringList(inputFiles)},
                                  {QStringLiteral("diagnostics"), QJsonArray::fromStringList(diagnosticMessages)}});
        saveRequestedReport();
        return false;
    }

    printMessage(QCoreApplication::translate("CliConverter", "导入 %1 个符号（失败文件 %2）")
                     .arg(importResult.symbols.size())
                     .arg(failedFiles));
    if (!importResult.footprints.isEmpty()) {
        printMessage(QCoreApplication::translate("CliConverter", "导入 %1 个封装").arg(importResult.footprints.size()));
    }

    const auto& tasks = plan->tasks;  ///< 本批次条目身份。
    const auto& symbolTaskIds = plan->symbolIds;  ///< 实际符号请求。
    const auto& footprintTaskIds = plan->footprintIds;  ///< 实际封装请求。
    QJsonArray renameRecords;  ///< 目标名映射。
    for (const auto& rename : plan->renames) {  // 包含符号、封装和器件的原名与目标名。
        const QString message =
            QStringLiteral("%1 → %2 (%3)")
                .arg(rename.originalName, rename.targetName, rename.taskId);  ///< 可追溯的名称变化。
        diagnosticMessages.append(message);
        printMessage(message);
        renameRecords.append(QJsonObject{
            {"task_id", rename.taskId}, {"original_name", rename.originalName}, {"target_name", rename.targetName}});
    }
    const auto& cachedData = tasks.metadataEntries;  ///< 所有阶段共享的本地输入。
    const auto& prebuiltIrs = tasks.symbolIrs;  ///< 独立和器件符号。
    const auto& prebuiltFootprintIrs = tasks.footprintIrs;  ///< 独立和器件封装。
    const int importedArtifactCount = cachedData.size();  ///< 按独立任务统计，关联子对象不重复计入。
    const bool hasSymbols = !prebuiltIrs.isEmpty();  ///< 是否导出符号。
    const bool hasFootprints = !prebuiltFootprintIrs.isEmpty();  ///< 是否导出封装。
    const auto& options = plan->options;  ///< 保留预检完成的库名和输出格式。
    const auto printFailure = [this](const QString& componentId, const ExportItemStatus& status) {
        printMessage(QStringLiteral("%1: %2").arg(componentId, status.errorMessage));
    };  ///< 失败条目打印。

    LibraryResult results;  ///< 保留已完成的事务结果，供中断与正常路径共用。
    int successCount = 0;  ///< 导出成功数量累计。
    int exportFailedCount = 0;  ///< 导出失败数量累计。
    bool interrupted = false;  ///< 是否收到取消或超时请求。

    // 组合库目标由封装阶段统一写出符号+封装；其余目标分阶段执行。
    const TargetEdaFormat target = static_cast<TargetEdaFormat>(options.targetFormat);  ///< 目标格式。
    const bool combinedTarget = targetRouting(target).combined();  ///< 是否组合库目标。

    if (hasFootprints || (combinedTarget && hasSymbols)) {
        FootprintExportStage stage(nullptr);  ///< 封装/组合库导出阶段。
        stage.setOptions(options);
        stage.setPrebuiltSymbolIrs(prebuiltIrs);
        stage.setPrebuiltFootprintIrs(prebuiltFootprintIrs);
        stage.setPrebuiltComponents(tasks.componentIrs);
        QStringList ids = combinedTarget ? footprintTaskIds + symbolTaskIds : footprintTaskIds;  ///< 本阶段条目编号。
        ids.removeDuplicates();
        int stageSuccess = 0;  ///< 本阶段成功数。
        int stageFailed = 0;  ///< 本阶段失败数。
        if (!waitForStage(stage, ids, cachedData, plan->deadline, stageSuccess, stageFailed, printFailure)) {
            interrupted = true;
        }
        results.footprints = stage.getProgress();
        // 有损转换与写入诊断汇总到 CLI 报告，避免静默丢弃。
        for (const QString& diagnostic : stage.getProgress().diagnostics) {  // 当前阶段诊断。
            if (!diagnosticMessages.contains(diagnostic)) {
                diagnosticMessages.append(diagnostic);
                printMessage(diagnostic);
            }
        }
        successCount += stageSuccess;
        exportFailedCount += stageFailed;
    }

    if (!interrupted && hasSymbols && !combinedTarget) {
        SymbolExportStage stage;  ///< 符号库导出阶段（IR 直通）。
        stage.setPrebuiltComponents(tasks.componentIrs);
        stage.setOptions(options);
        stage.setPrebuiltSymbolIrs(prebuiltIrs);
        stage.setPrebuiltFootprintIrs(prebuiltFootprintIrs);
        int stageSuccess = 0;  ///< 本阶段成功数。
        int stageFailed = 0;  ///< 本阶段失败数。
        if (!waitForStage(stage, symbolTaskIds, cachedData, plan->deadline, stageSuccess, stageFailed, printFailure)) {
            interrupted = true;
        }
        results.symbols = stage.getProgress();
        for (const QString& diagnostic : stage.getProgress().diagnostics) {  // 当前阶段诊断。
            if (!diagnosticMessages.contains(diagnostic)) {
                diagnosticMessages.append(diagnostic);
                printMessage(diagnostic);
            }
        }
        successCount += stageSuccess;
        exportFailedCount += stageFailed;
    }

    if (interrupted) {
        const bool cancelled = LibraryInterrupt::requested.load();  ///< 中断与超时使用不同的机器状态和退出码。
        const QString reason = cancelled ? "cancelled" : "timeout";  ///< 稳定终止原因。
        setError(cancelled ? QCoreApplication::translate("CliConverter", "本地库转换已取消")
                           : QCoreApplication::translate("CliConverter", "本地库转换超时"));
        setJsonResult(QJsonObject{{QStringLiteral("status"), reason},
                                  {QStringLiteral("reason_code"), reason},
                                  {"success", false},
                                  {"success_count", successCount},
                                  {"failed_count", exportFailedCount},
                                  {"imported_count", importedArtifactCount},
                                  {"diagnostics", QJsonArray::fromStringList(diagnosticMessages)},
                                  {QStringLiteral("error"), errorMessage()},
                                  {QStringLiteral("input_files"), QJsonArray::fromStringList(inputFiles)}});
        auto report = jsonResult();  ///< 保留已完成的事务及未执行的阶段。
        results.append(*plan, reason, report);
        setJsonResult(report);
        saveRequestedReport();
        return false;
    }

    printMessage(QCoreApplication::translate("CliConverter", "\n转换完成: 成功 %1, 失败 %2")
                     .arg(successCount)
                     .arg(exportFailedCount));

    const bool exportsAllOk = exportFailedCount == 0 && successCount > 0;  ///< 导出条目是否全部成功。
    const bool allOk = failedFiles == 0 && exportsAllOk;  ///< 输入与导出是否全部成功。
    const bool hasAnySuccess = successCount > 0;  ///< 是否存在成功导出的条目。
    // 与既有子命令契约一致：全部成功 success=true，部分失败 partial_failure 且 success=false。
    const QString status = allOk           ? QStringLiteral("success")
                           : hasAnySuccess ? QStringLiteral("partial_failure")
                                           : QStringLiteral("failed");  ///< 机器可读的整体状态。
    setExportSuccess(allOk);
    if (!allOk && errorMessage().isEmpty()) {
        if (exportFailedCount > 0) {
            setError(QCoreApplication::translate("CliConverter", "本地库导出存在失败条目"));
        } else {
            setError(QCoreApplication::translate("CliConverter", "部分输入文件导入失败"));
        }
    }

    setJsonResult(QJsonObject{{QStringLiteral("schema_version"), 1},
                              {QStringLiteral("program_version"), QCoreApplication::applicationVersion()},
                              {QStringLiteral("target"), context()->parser().targetFormat()},
                              {QStringLiteral("output_dir"), context()->parser().outputDir()},
                              {QStringLiteral("status"), status},
                              {QStringLiteral("success"), allOk},
                              {QStringLiteral("success_count"), successCount},
                              {QStringLiteral("failed_count"), exportFailedCount},
                              {QStringLiteral("imported_count"), importedArtifactCount},
                              {"expanded_file_count", importResult.files.size()},
                              {"model_count", plan->modelCount},
                              {QStringLiteral("component_count"), static_cast<int>(tasks.componentIrs.size())},
                              {QStringLiteral("symbol_count"), static_cast<int>(importResult.symbols.size())},
                              {QStringLiteral("footprint_count"), static_cast<int>(importResult.footprints.size())},
                              {QStringLiteral("input_file_count"), inputFiles.size()},
                              {QStringLiteral("failed_input_file_count"), failedFiles},
                              {QStringLiteral("renames"), renameRecords},
                              {QStringLiteral("error"), errorMessage()},
                              {QStringLiteral("input_files"), QJsonArray::fromStringList(inputFiles)},
                              {QStringLiteral("diagnostics"), QJsonArray::fromStringList(diagnosticMessages)}});
    auto report = jsonResult();  ///< 追加按条目合并及去重的结果。
    results.append(*plan, {}, report);
    setJsonResult(report);
    return saveRequestedReport() && allOk;
}

}  // namespace EasyKiConverter
