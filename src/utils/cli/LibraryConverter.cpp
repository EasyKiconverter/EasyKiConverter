#include "LibraryConverter.h"

#include "CliContext.h"
#include "core/parser/ParseDiagnostics.h"
#include "models/ComponentData.h"
#include "services/ImportEntryIdentity.h"
#include "services/LibraryImportService.h"
#include "services/export/SymbolExportStage.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonObject>
#include <QTimer>

namespace EasyKiConverter {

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
    printMessage(QCoreApplication::translate("CliConverter", "开始转换符号库..."));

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

    QMap<QString, QSharedPointer<ComponentData>> cachedData;  ///< 供导出阶段读取的条目映射。
    QMap<QString, IR::SymbolComponentIR> prebuiltIrs;  ///< 预构建符号 IR 映射。
    QStringList componentIds;  ///< 导出阶段使用的内部任务 ID 列表。
    QJsonArray renameRecords;  ///< 目标名重命名记录（JSON 报告用）。
    ImportEntryIdentityAllocator identityAllocator;  ///< 导入批次条目身份分配器（内部任务 ID 与目标名分轨）。
    for (const IR::SymbolComponentIR& symbol : importResult.symbols) {  // 当前导入符号。
        const ImportEntryIdentity identity = identityAllocator.allocateNext(symbol.name);  ///< 当前符号身份。
        auto data = QSharedPointer<ComponentData>::create();  ///< 仅承载元数据的导出条目。
        data->setLcscId(identity.taskId);
        // 展示元数据保留原始符号名；目标符号名由预构建 IR 的 name 承载。
        data->setName(identity.originalName);
        cachedData.insert(identity.taskId, data);
        IR::SymbolComponentIR exportIr = symbol;  ///< 进入导出器的符号 IR 副本。
        // 目标库符号名在导入批次内唯一化，内部任务 ID 与目标名分轨处理。
        exportIr.name = identity.targetName;
        prebuiltIrs.insert(identity.taskId, exportIr);
        componentIds.append(identity.taskId);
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

    ExportOptions options = context()->createExportOptions();  ///< 导出选项。
    options.exportSymbol = true;
    options.exportFootprint = false;
    options.exportModel3D = false;
    options.exportPreviewImages = false;
    options.exportDatasheet = false;
    options.outputPath = context()->parser().outputDir();
    options.libName = context()->parser().libName();

    SymbolExportStage stage;  ///< 符号库导出阶段（IR 直通）。
    stage.setOptions(options);
    stage.setPrebuiltSymbolIrs(prebuiltIrs);

    QEventLoop waitLoop;  ///< 等待导出完成的事件循环。
    int successCount = 0;  ///< 导出成功数量。
    int exportFailedCount = 0;  ///< 导出失败数量。
    bool finished = false;  ///< 是否已收到完成信号。
    // 导出最长等待毫秒数。
    const int timeoutMs =
        context()->parser().exportTimeoutSeconds() > 0 ? context()->parser().exportTimeoutSeconds() * 1000 : 60000;
    QTimer timeoutTimer;  ///< 导出超时定时器。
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
            if (status.status == ExportItemStatus::Status::Failed) {
                printMessage(QStringLiteral("%1: %2").arg(componentId, status.errorMessage));
            }
        },
        Qt::QueuedConnection);

    stage.start(componentIds, cachedData);
    if (!finished) {
        timeoutTimer.start(timeoutMs);
        waitLoop.exec();
    }
    if (!finished) {
        stage.cancel();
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
                              {QStringLiteral("imported_count"), importResult.symbols.size()},
                              {QStringLiteral("input_file_count"), inputFiles.size()},
                              {QStringLiteral("failed_input_file_count"), failedFiles},
                              {QStringLiteral("renames"), renameRecords},
                              {QStringLiteral("error"), errorMessage()},
                              {QStringLiteral("input_files"), QJsonArray::fromStringList(inputFiles)},
                              {QStringLiteral("diagnostics"), QJsonArray::fromStringList(diagnosticMessages)}});
    return allOk;
}

}  // namespace EasyKiConverter
