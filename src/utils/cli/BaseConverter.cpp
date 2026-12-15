#include "BaseConverter.h"

#include "CliContext.h"
#include "CliExportWaiter.h"
#include "CliMachine.h"
#include "CliPrinter.h"
#include "core/network/INetworkClient.h"
#include "services/export/ParallelExportService.h"
#include "utils/logging/Logger.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QTextStream>
#include <QTimer>

#include <csignal>

namespace EasyKiConverter {

namespace {
volatile std::sig_atomic_t cliInterruptRequested = 0;  ///< 信号处理器设置的中断标记。

/**
 * @brief 在信号上下文中记录中断，交由事件循环安全处理。
 * @param signalNumber 收到的信号编号。
 */
void handleCliInterrupt(int signalNumber) {
    Q_UNUSED(signalNumber);
    cliInterruptRequested = 1;
}
}  // namespace

/**
 * @brief 创建基类并初始化 CLI 上下文与输出打印器。
 * @param context CLI 共享上下文。
 * @param parent 父对象。
 */
BaseConverter::BaseConverter(CliContext* context, QObject* parent)
    // 初始化上下文和打印器，后续共享流程依赖这两个对象。
    : QObject(parent)
    , m_context(context)
    , m_printer(new CliPrinter(context->parser().isQuietMode() || context->parser().jsonOutput())) {}

/**
 * @brief 输出普通 CLI 消息并遵循静默模式配置。
 * @param message 待输出的消息。
 */
void BaseConverter::printMessage(const QString& message) const {
    if (context()->parser().jsonOutput()) {
        if (!context()->parser().isQuietMode())
            Logger::instance()->writeProgress(message);
        return;
    }
    if (m_printer) {
        m_printer->println(message);
    }
}

/**
 * @brief 输出 CLI 进度条并遵循静默模式配置。
 * @param progress 当前进度百分比。
 */
void BaseConverter::printProgressBar(int progress) const {
    if (context()->parser().jsonOutput()) {
        if (!context()->parser().isQuietMode())
            Logger::instance()->writeProgress(QStringLiteral("Progress: %1%").arg(progress));
        return;
    }
    if (m_printer) {
        m_printer->printProgressBar(progress);
    }
}

/**
 * @brief 使用预检计划执行导出，避免重复读取输入。
 * @return 所有请求的导出任务成功时返回 true。
 */
bool BaseConverter::runPlannedExport() {
    QStringList ids;  ///< 预检已接受的元器件编号。
    for (const QJsonValue& id : context()->parser().inputPlan().value(QStringLiteral("component_ids")).toArray())
        ids.append(id.toString());
    return runExport(ids);
}

/**
 * @brief 执行所有 CLI 转换器共享的预加载、导出和结果汇总流程。
 * @param componentIds 待导出的元器件编号列表。
 * @return 所有请求的导出任务成功时返回 true，否则返回 false。
 */
bool BaseConverter::runExport(const QStringList& componentIds) {
    printMessage(QCoreApplication::translate("CliConverter", "找到 %1 个元器件").arg(componentIds.size()));

    // 创建当前 CLI 请求的导出选项。
    ExportOptions options = context()->createExportOptions();
    // 获取负责预加载和导出的共享服务。
    ParallelExportService* exportService = context()->exportService();
    QString terminationReason;  ///< 超时或中断的稳定原因码。
    cliInterruptRequested = 0;
    const auto previousHandler = std::signal(SIGINT, handleCliInterrupt);  ///< 执行转换前的信号处理器。
    QTimer interruptTimer;  ///< 在 Qt 线程中转发用户中断。
    interruptTimer.setInterval(100);
    connect(&interruptTimer, &QTimer::timeout, this, [exportService, &terminationReason]() {
        if (cliInterruptRequested) {
            cliInterruptRequested = 0;
            terminationReason = QStringLiteral("cancelled");
            exportService->cancelExport();
        }
    });
    interruptTimer.start();
    exportService->setOptions(options);
    exportService->setOutputPath(context()->parser().outputDir());

    connect(exportService, &ParallelExportService::preloadCompleted, this, &BaseConverter::onPreloadCompleted);
    connect(exportService, &ParallelExportService::progressChanged, this, &BaseConverter::onProgressChanged);
    connect(exportService, &ParallelExportService::completed, this, &BaseConverter::onExportCompleted);
    connect(exportService, &ParallelExportService::failed, this, &BaseConverter::onExportFailed);
    connect(exportService, &ParallelExportService::cancelled, this, [this]() {
        if (errorMessage().isEmpty())
            setError(QCoreApplication::translate("CliConverter", "导出已取消"));
    });

    QTimer deadlineTimer;  ///< 可选的整次导出超时定时器。
    deadlineTimer.setSingleShot(true);
    connect(&deadlineTimer, &QTimer::timeout, this, [this, exportService, &terminationReason]() {
        terminationReason = QStringLiteral("timeout");
        setError(QCoreApplication::translate("CliConverter", "导出超过指定时间限制"));
        exportService->cancelExport();
    });
    if (context()->parser().exportTimeoutSeconds() > 0)
        deadlineTimer.start(context()->parser().exportTimeoutSeconds() * 1000);

    CliExportWaiter::waitForPreload(exportService, componentIds);
    if (errorMessage().isEmpty()) {
        printMessage(QCoreApplication::translate("CliConverter", "预加载完成，开始导出..."));
        CliExportWaiter::waitForExport(exportService);
    }

    printMessage(QCoreApplication::translate("CliConverter", "\n转换完成: 成功 %1, 失败 %2")
                     .arg(m_successCount)
                     .arg(m_failedCount));
    if (context()->parser().jsonOutput() || !context()->parser().jsonReportPath().isEmpty() ||
        !context()->parser().requiredOutputs().isEmpty()) {
        const ExportOverallProgress progress = exportService->getProgress();  ///< 最终导出进度快照。
        QJsonObject components;  ///< 按元器件编号组织的产物状态。
        QJsonObject stageDiagnostics;  ///< 按导出类型组织的非致命诊断。
        for (auto type = progress.exportTypeProgress.cbegin(); type != progress.exportTypeProgress.cend(); ++type)
            stageDiagnostics.insert(type.key(), QJsonArray::fromStringList(type->diagnostics));
        int successfulComponents = 0;  ///< 所有已选及必需产物均满足条件的元器件数。
        int failedComponents = 0;  ///< 含失败或缺失必需产物的元器件数。
        bool hasSuccessfulOutput = false;  ///< 是否存在成功生成或复用的产物。
        for (const QString& componentId : componentIds) {
            const QString normalizedId = componentId.trimmed().toUpper();  ///< 与服务状态索引一致的编号。
            if (components.contains(normalizedId))
                continue;
            QJsonObject outputs;  ///< 当前元器件的各类产物。
            bool componentFailed = false;  ///< 当前元器件是否有失败产物。
            for (auto type = progress.exportTypeProgress.cbegin(); type != progress.exportTypeProgress.cend(); ++type) {
                const auto item = type->itemStatus.constFind(normalizedId);  ///< 当前产物状态。
                if (item == type->itemStatus.cend())
                    continue;
                QString status;  ///< 对外公开的稳定状态名称。
                // 将内部状态枚举转换为报告中的稳定英文值。
                switch (item->status) {
                    case ExportItemStatus::Status::Pending:
                        status = QStringLiteral("pending");
                        break;
                    case ExportItemStatus::Status::InProgress:
                        status = QStringLiteral("in_progress");
                        break;
                    case ExportItemStatus::Status::Success:
                        status = QStringLiteral("success");
                        break;
                    case ExportItemStatus::Status::Failed:
                        status = QStringLiteral("failed");
                        break;
                    case ExportItemStatus::Status::Skipped:
                        status = QStringLiteral("skipped");
                        break;
                }
                QString reason;  ///< 仅在证据充分时提供稳定原因码。
                bool retryable = false;  ///< 是否明确属于可重试的临时错误。
                if (item->reusedOutput) {
                    status = QStringLiteral("reused");
                    reason = QStringLiteral("output_reused");
                } else if (item->noModelAvailable) {
                    reason = QStringLiteral("no_model_uuid");
                } else if (type.key() == QStringLiteral("PreviewImages") &&
                           item->status == ExportItemStatus::Status::Skipped) {
                    reason = QStringLiteral("no_preview_image");
                } else if (item->status == ExportItemStatus::Status::Failed) {
                    if (item->hasNetworkDiagnostic) {
                        NetworkDiagnostic diagnostic;  ///< 还原的结构化网络诊断。
                        diagnostic.errorType = static_cast<NetworkErrorType>(item->networkErrorType);
                        diagnostic.statusCode = item->networkStatusCode;
                        diagnostic.wasCanceled = item->networkWasCancelled;
                        reason = CliMachine::networkReason(diagnostic, &retryable);
                    } else
                        reason = QStringLiteral("export_failed");
                } else if (!terminationReason.isEmpty() && !item->isComplete()) {
                    status = QStringLiteral("cancelled");
                    reason = terminationReason;
                }
                QJsonObject details{
                    {QStringLiteral("status"), status},
                    {QStringLiteral("path"),
                     item->filePath.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(item->filePath)},
                    {QStringLiteral("error"), item->errorMessage},
                    {QStringLiteral("diagnostics"), QJsonArray::fromStringList(item->diagnostics)},
                    {QStringLiteral("reason_code"), reason},
                    {QStringLiteral("retryable"), retryable},
                    {QStringLiteral("generated_paths"), QJsonArray::fromStringList(item->generatedPaths)},
                    {QStringLiteral("reused_paths"), QJsonArray::fromStringList(item->reusedPaths)},
                    {QStringLiteral("used_cached_source"), item->usedCachedSource},
                    {QStringLiteral("reused_output"), item->reusedOutput},
                    {QStringLiteral("no_model_available"), item->noModelAvailable}};  ///< 产物详情。
                if (status == QStringLiteral("failed") || status == QStringLiteral("cancelled"))
                    componentFailed = true;
                if (status == QStringLiteral("success") || status == QStringLiteral("reused"))
                    hasSuccessfulOutput = true;
                outputs.insert(type.key(), details);
            }
            const auto preloadFailure =
                progress.preloadProgress.failedComponents.constFind(normalizedId);  ///< 预加载错误。
            if (preloadFailure != progress.preloadProgress.failedComponents.cend()) {
                componentFailed = true;
                const QString failure = preloadFailure.value();  ///< 上游数据获取失败的诊断。
                bool temporary = false;  ///< 是否明确为可重试的临时错误。
                const auto structured =
                    progress.preloadProgress.networkDiagnostics.constFind(normalizedId);  ///< 网络诊断。
                QString networkReason = QStringLiteral("export_failed");  ///< 具体网络原因。
                if (structured != progress.preloadProgress.networkDiagnostics.cend()) {
                    NetworkDiagnostic diagnostic;  ///< 还原的网络诊断。
                    diagnostic.errorType = static_cast<NetworkErrorType>(structured->networkErrorType);
                    diagnostic.statusCode = structured->networkStatusCode;
                    diagnostic.wasCanceled = structured->networkWasCancelled;
                    networkReason = CliMachine::networkReason(diagnostic, &temporary);
                }
                outputs.insert(
                    QStringLiteral("component_data"),
                    QJsonObject{{QStringLiteral("status"), QStringLiteral("failed")},
                                {QStringLiteral("reason_code"), QStringLiteral("component_data_unavailable")},
                                {QStringLiteral("network_reason_code"), networkReason},
                                {QStringLiteral("retryable"), temporary},
                                {QStringLiteral("error"), failure}});
            }
            if (!terminationReason.isEmpty() && outputs.isEmpty()) {
                componentFailed = true;
                outputs.insert(
                    QStringLiteral("component_data"),
                    QJsonObject{{QStringLiteral("status"), QStringLiteral("cancelled")},
                                {QStringLiteral("reason_code"), terminationReason},
                                {QStringLiteral("retryable"), terminationReason == QStringLiteral("timeout")}});
            }
            for (const QString& required : context()->parser().requiredOutputs()) {
                // 将必需产物名称映射到导出阶段。
                const QString key = required == QStringLiteral("symbol") ? QStringLiteral("Symbol")
                                    : required == QStringLiteral("footprint")
                                        ? QStringLiteral("Footprint")
                                        : QStringLiteral("Model3D");  ///< 必需产物的阶段名称。
                const QString status =
                    outputs.value(key).toObject().value(QStringLiteral("status")).toString();  ///< 产物状态。
                if (status != QStringLiteral("success") && status != QStringLiteral("reused")) {
                    componentFailed = true;
                    m_exportSuccess = false;
                    if (errorMessage().isEmpty())
                        setError(QCoreApplication::translate("CliConverter", "缺少必需产物: %1 (%2)")
                                     .arg(key, normalizedId));
                }
            }
            if (componentFailed)
                ++failedComponents;
            else
                ++successfulComponents;
            components.insert(normalizedId, outputs);
        }
        if (failedComponents > 0)
            m_exportSuccess = false;
        m_jsonResult = QJsonObject{
            {QStringLiteral("schema_version"), 1},
            {QStringLiteral("program_version"), QCoreApplication::applicationVersion()},
            {QStringLiteral("target"), context()->parser().targetFormat()},
            {QStringLiteral("output_dir"), context()->parser().outputDir()},
            {QStringLiteral("write_mode"),
             context()->parser().updateMode()               ? QStringLiteral("update")
             : context()->parser().overwriteExistingFiles() ? QStringLiteral("overwrite")
                                                            : QStringLiteral("append")},
            {QStringLiteral("status"),
             !terminationReason.isEmpty() ? terminationReason
                                          : (m_exportSuccess ? QStringLiteral("success")
                                                             : (hasSuccessfulOutput ? QStringLiteral("partial_failure")
                                                                                    : QStringLiteral("failed")))},
            {QStringLiteral("success"), m_exportSuccess},
            {QStringLiteral("success_count"), successfulComponents},
            {QStringLiteral("failed_count"), failedComponents},
            {QStringLiteral("error"), errorMessage()},
            {QStringLiteral("stage_diagnostics"), stageDiagnostics},
            {QStringLiteral("components"), components}};
        if (!context()->parser().inputPlan().isEmpty()) {
            m_jsonResult.insert(QStringLiteral("input_diagnostics"),
                                context()->parser().inputPlan().value(QStringLiteral("input_diagnostics")));
            m_jsonResult.insert(QStringLiteral("input_components"),
                                context()->parser().inputPlan().value(QStringLiteral("component_ids")));
            m_jsonResult.insert(QStringLiteral("selected_outputs"),
                                context()->parser().inputPlan().value(QStringLiteral("outputs")));
        }
        if (!context()->parser().jsonReportPath().isEmpty()) {
            m_jsonResult.insert(QStringLiteral("report"),
                                QJsonObject{{QStringLiteral("status"), QStringLiteral("success")},
                                            {QStringLiteral("path"), context()->parser().jsonReportPath()}});
            const QByteArray data = QJsonDocument(m_jsonResult).toJson();  ///< 序列化后的报告内容。
            QString reportError = CliMachine::reportPathError(context()->parser());  ///< 写入前重新检查报告路径。
            if (reportError.isEmpty() && context()->parser().overwriteExistingFiles()) {
                QSaveFile file(context()->parser().jsonReportPath());  ///< 原子替换的报告文件。
                if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit())
                    reportError = file.errorString();
            } else if (reportError.isEmpty()) {
                QFile file(context()->parser().jsonReportPath());  ///< 仅在文件不存在时创建报告。
                if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
                    reportError = file.errorString();
                } else if (file.write(data) != data.size() || !file.flush()) {
                    reportError = file.errorString();
                    file.close();
                    file.remove();
                }
            }
            if (!reportError.isEmpty()) {
                setError(QCoreApplication::translate("CliConverter", "无法写入 JSON 报告: %1").arg(reportError));
                m_exportSuccess = false;
                m_jsonResult.insert(QStringLiteral("export_status"), m_jsonResult.value(QStringLiteral("status")));
                m_jsonResult.insert(QStringLiteral("export_success"), m_jsonResult.value(QStringLiteral("success")));
                m_jsonResult.insert(QStringLiteral("export_error"), m_jsonResult.value(QStringLiteral("error")));
                m_jsonResult.insert(QStringLiteral("status"), QStringLiteral("report_failed"));
                m_jsonResult.insert(QStringLiteral("success"), false);
                m_jsonResult.insert(QStringLiteral("reason_code"), QStringLiteral("report_write_failed"));
                m_jsonResult.insert(QStringLiteral("error"), errorMessage());
                m_jsonResult.insert(QStringLiteral("report"),
                                    QJsonObject{{QStringLiteral("status"), QStringLiteral("failed")},
                                                {QStringLiteral("path"), context()->parser().jsonReportPath()},
                                                {QStringLiteral("error"), reportError}});
                if (previousHandler != SIG_ERR)
                    std::signal(SIGINT, previousHandler);
                return false;
            }
        }
    }
    if (previousHandler != SIG_ERR)
        std::signal(SIGINT, previousHandler);
    return m_exportSuccess;
}

/**
 * @brief 输出预加载阶段的成功和失败数量。
 * @param successCount 成功预加载的元器件数量。
 * @param failedCount 预加载失败的元器件数量。
 */
void BaseConverter::onPreloadCompleted(int successCount, int failedCount) {
    printMessage(
        QCoreApplication::translate("CliConverter", "预加载完成: 成功 %1, 失败 %2").arg(successCount).arg(failedCount));
}

/**
 * @brief 根据 CLI 选项输出导出进度。
 * @param progress 当前导出进度。
 */
void BaseConverter::onProgressChanged(const ExportOverallProgress& progress) {
    if (context()->parser().showProgress()) {
        printProgressBar(progress.overallPercentage());
    }
    for (const ExportTypeProgress& typeProgress : progress.exportTypeProgress) {
        for (const QString& diagnostic : typeProgress.diagnostics) {
            if (m_reportedDiagnostics.contains(diagnostic))
                continue;
            m_reportedDiagnostics.append(diagnostic);
            printMessage(QCoreApplication::translate("CliConverter", "导出诊断: %1").arg(diagnostic));
        }
    }
}

/**
 * @brief 保存导出完成统计并更新最终成功状态。
 * @param successCount 成功导出的元器件数量。
 * @param failedCount 导出失败的元器件数量。
 */
void BaseConverter::onExportCompleted(int successCount, int failedCount) {
    m_successCount = successCount;
    m_failedCount = failedCount;
    m_exportSuccess = failedCount == 0;
}

/**
 * @brief 保存导出失败信息并终止成功状态。
 * @param error 导出失败信息。
 */
void BaseConverter::onExportFailed(const QString& error) {
    setError(error);
    m_exportSuccess = false;
}

}  // namespace EasyKiConverter
