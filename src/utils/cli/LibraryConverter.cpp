#include "LibraryConverter.h"

#include "CliContext.h"
#include "core/ir/FootprintIR.h"
#include "core/ir/SymbolIR.h"
#include "core/parser/ParseDiagnostics.h"
#include "models/ComponentData.h"
#include "services/ImportEntryIdentity.h"
#include "services/LibraryImportService.h"
#include "services/export/FootprintExportStage.h"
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
 * @param timeoutMs 超时毫秒数。
 * @param successCount 输出成功数量。
 * @param exportFailedCount 输出失败数量。
 * @param printFailure 失败条目打印回调。
 * @return 是否在超时前完成。
 */
bool waitForStage(ExportTypeStage& stage,
                  const QStringList& componentIds,
                  const QMap<QString, QSharedPointer<ComponentData>>& cachedData,
                  int timeoutMs,
                  int& successCount,
                  int& exportFailedCount,
                  const std::function<void(const QString&, const ExportItemStatus&)>& printFailure) {
    QEventLoop waitLoop;  ///< 导出完成等待循环。
    bool finished = false;  ///< 是否已收到完成信号。
    QTimer timeoutTimer;  ///< 超时定时器。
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
    stage.start(componentIds, cachedData);
    if (!finished) {
        timeoutTimer.start(timeoutMs);
        waitLoop.exec();
    }
    return finished;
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

    const LibraryImportService importService;  ///< 库文件导入服务。
    const LibraryImportResult importResult = importService.importFiles(inputFiles);  ///< 导入汇总结果。

    int failedFiles = 0;  ///< 导入失败的文件数量。
    QStringList diagnosticMessages;  ///< 面向 CLI 输出的诊断文本。
    for (const Parser::ParseDiagnostic& item : importResult.diagnostics.items()) {  // 当前诊断条目。
        const QString line = item.line > 0 ? QStringLiteral(":%1").arg(item.line) : QString();  ///< 行号后缀。
        diagnosticMessages.append(QStringLiteral("%1%2: %3").arg(item.filePath, line, item.message));
        printMessage(diagnosticMessages.last());
    }
    for (const LibraryImportFileResult& fileResult : importResult.files) {  // 当前文件结果。
        if (!fileResult.ok)
            ++failedFiles;
    }

    if (!importResult.hasSuccessfulImport()) {
        setError(QCoreApplication::translate("CliConverter", "没有成功导入任何符号"));
        setJsonResult(QJsonObject{{QStringLiteral("status"), QStringLiteral("failed")},
                                  {QStringLiteral("success"), false},
                                  {QStringLiteral("reason_code"), QStringLiteral("import_failed")},
                                  {QStringLiteral("error"), errorMessage()},
                                  {QStringLiteral("input_files"), QJsonArray::fromStringList(inputFiles)},
                                  {QStringLiteral("diagnostics"), QJsonArray::fromStringList(diagnosticMessages)}});
        return false;
    }

    printMessage(QCoreApplication::translate("CliConverter", "导入 %1 个符号（失败文件 %2）")
                     .arg(importResult.symbols.size())
                     .arg(failedFiles));
    if (!importResult.footprints.isEmpty()) {
        printMessage(QCoreApplication::translate("CliConverter", "导入 %1 个封装").arg(importResult.footprints.size()));
    }

    QMap<QString, QSharedPointer<ComponentData>> cachedData;  ///< 供导出阶段读取的条目映射。
    QMap<QString, IR::SymbolComponentIR> prebuiltIrs;  ///< 预构建符号 IR 映射。
    QMap<QString, IR::FootprintComponentIR> prebuiltFootprintIrs;  ///< 预构建封装 IR 映射。
    QStringList symbolTaskIds;  ///< 符号导出条目编号。
    QStringList footprintTaskIds;  ///< 封装导出条目编号。
    QJsonArray renameRecords;  ///< 目标名重命名记录（JSON 报告用）。
    ImportEntryIdentityAllocator identityAllocator;  ///< 导入批次条目身份分配器。
    int importedArtifactCount = 0;  ///< 已登记的可导出产物数量。
    bool has3DModels = false;  ///< 是否存在三维模型关联。

    // 符号条目：目标名唯一化后进入符号导出映射。
    for (const IR::SymbolComponentIR& symbol : importResult.symbols) {  // 当前导入符号。
        const ImportEntryIdentity identity = identityAllocator.allocateNext(symbol.name);  ///< 当前符号身份。
        auto data = QSharedPointer<ComponentData>::create();  ///< 仅承载元数据的导出条目。
        data->setLcscId(identity.taskId);
        data->setName(identity.originalName);
        cachedData.insert(identity.taskId, data);
        IR::SymbolComponentIR exportIr = symbol;  ///< 进入导出器的符号 IR 副本。
        exportIr.name = identity.targetName;
        prebuiltIrs.insert(identity.taskId, exportIr);
        symbolTaskIds.append(identity.taskId);
        ++importedArtifactCount;
        if (identity.renamed) {
            // 目标名重命名写入诊断与转换报告，保留原始名到目标名的可追溯记录。
            const QString renameMessage = QStringLiteral("符号名 \"%1\" 在导入批次内重命名为 \"%2\"（内部编号 %3）")
                                              .arg(identity.originalName, identity.targetName, identity.taskId);
            diagnosticMessages.append(renameMessage);
            printMessage(renameMessage);
            renameRecords.append(QJsonObject{{QStringLiteral("task_id"), identity.taskId},
                                             {QStringLiteral("original_name"), identity.originalName},
                                             {QStringLiteral("target_name"), identity.targetName}});
        }
    }

    // 封装条目：与符号分轨，纯封装不写入符号映射。
    for (const IR::FootprintComponentIR& footprint : importResult.footprints) {  // 当前导入封装。
        const ImportEntryIdentity identity = identityAllocator.allocateNext(footprint.name);  ///< 当前封装身份。
        auto data = QSharedPointer<ComponentData>::create();  ///< 仅承载元数据的导出条目。
        data->setLcscId(identity.taskId);
        data->setName(identity.originalName);
        cachedData.insert(identity.taskId, data);
        IR::FootprintComponentIR exportIr = footprint;  ///< 进入导出器的封装 IR 副本。
        exportIr.name = identity.targetName;
        prebuiltFootprintIrs.insert(identity.taskId, exportIr);
        footprintTaskIds.append(identity.taskId);
        ++importedArtifactCount;
        if (std::any_of(footprint.models3d.cbegin(), footprint.models3d.cend(), [](const auto& model) {
                return model.isValid();
            }))
            has3DModels = true;
    }

    const bool hasSymbols = !prebuiltIrs.isEmpty();  ///< 是否导出符号。
    const bool hasFootprints = !prebuiltFootprintIrs.isEmpty();  ///< 是否导出封装。
    ExportOptions options = context()->createExportOptions();  ///< 导出选项。
    // 与 GUI 对齐：按真实产物类型开启阶段；3D 随封装 IR 交给导出器嵌入/落盘。
    options.exportSymbol = hasSymbols;
    options.exportFootprint = hasFootprints;
    options.exportModel3D = has3DModels;
    options.exportPreviewImages = false;
    options.exportDatasheet = false;
    options.outputPath = context()->parser().outputDir();
    options.libName = context()->parser().libName();

    const auto printFailure = [this](const QString& componentId, const ExportItemStatus& status) {
        printMessage(QStringLiteral("%1: %2").arg(componentId, status.errorMessage));
    };  ///< 失败条目打印。

    // 导出最长等待毫秒数。
    const int timeoutMs =
        context()->parser().exportTimeoutSeconds() > 0 ? context()->parser().exportTimeoutSeconds() * 1000 : 60000;

    int successCount = 0;  ///< 导出成功数量累计。
    int exportFailedCount = 0;  ///< 导出失败数量累计。
    bool anyStageTimedOut = false;  ///< 是否有阶段超时。

    // 组合库目标由封装阶段统一写出符号+封装；其余目标分阶段执行。
    const TargetEdaFormat target = static_cast<TargetEdaFormat>(options.targetFormat);  ///< 目标格式。
    const bool combinedTarget = target == TargetEdaFormat::Eagle || target == TargetEdaFormat::Cadstar ||
                                target == TargetEdaFormat::Allegro || target == TargetEdaFormat::LibrePcb ||
                                target == TargetEdaFormat::Horizon;  ///< 是否组合库目标。

    if (hasFootprints || (combinedTarget && hasSymbols)) {
        FootprintExportStage stage(nullptr);  ///< 封装/组合库导出阶段。
        stage.setOptions(options);
        stage.setPrebuiltSymbolIrs(prebuiltIrs);
        stage.setPrebuiltFootprintIrs(prebuiltFootprintIrs);
        QStringList ids = footprintTaskIds + symbolTaskIds;  ///< 本阶段条目编号。
        ids.removeDuplicates();
        int stageSuccess = 0;  ///< 本阶段成功数。
        int stageFailed = 0;  ///< 本阶段失败数。
        if (!waitForStage(stage, ids, cachedData, timeoutMs, stageSuccess, stageFailed, printFailure)) {
            stage.cancel();
            anyStageTimedOut = true;
        }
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

    if (hasSymbols && !combinedTarget) {
        SymbolExportStage stage;  ///< 符号库导出阶段（IR 直通）。
        stage.setOptions(options);
        stage.setPrebuiltSymbolIrs(prebuiltIrs);
        stage.setPrebuiltFootprintIrs(prebuiltFootprintIrs);
        int stageSuccess = 0;  ///< 本阶段成功数。
        int stageFailed = 0;  ///< 本阶段失败数。
        if (!waitForStage(stage, symbolTaskIds, cachedData, timeoutMs, stageSuccess, stageFailed, printFailure)) {
            stage.cancel();
            anyStageTimedOut = true;
        }
        for (const QString& diagnostic : stage.getProgress().diagnostics) {  // 当前阶段诊断。
            if (!diagnosticMessages.contains(diagnostic)) {
                diagnosticMessages.append(diagnostic);
                printMessage(diagnostic);
            }
        }
        successCount += stageSuccess;
        exportFailedCount += stageFailed;
    }

    if (anyStageTimedOut) {
        setError(QCoreApplication::translate("CliConverter", "符号库导出超时"));
        setJsonResult(QJsonObject{{QStringLiteral("status"), QStringLiteral("timeout")},
                                  {QStringLiteral("reason_code"), QStringLiteral("timeout")},
                                  {QStringLiteral("error"), errorMessage()},
                                  {QStringLiteral("input_files"), QJsonArray::fromStringList(inputFiles)}});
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
            setError(QCoreApplication::translate("CliConverter", "符号库导出存在失败条目"));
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
                              {QStringLiteral("symbol_count"), static_cast<int>(importResult.symbols.size())},
                              {QStringLiteral("footprint_count"), static_cast<int>(importResult.footprints.size())},
                              {QStringLiteral("input_file_count"), inputFiles.size()},
                              {QStringLiteral("failed_input_file_count"), failedFiles},
                              {QStringLiteral("renames"), renameRecords},
                              {QStringLiteral("error"), errorMessage()},
                              {QStringLiteral("input_files"), QJsonArray::fromStringList(inputFiles)},
                              {QStringLiteral("diagnostics"), QJsonArray::fromStringList(diagnosticMessages)}});
    return allOk;
}

}  // namespace EasyKiConverter
