#include "BaseConverter.h"

#include "CliContext.h"
#include "CliExportWaiter.h"
#include "CliPrinter.h"
#include "services/export/ParallelExportService.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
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
    : QObject(parent), m_context(context), m_printer(new CliPrinter(context->parser().isQuietMode())) {}

/**
 * @brief 输出普通 CLI 消息并遵循静默模式配置。
 * @param message 待输出的消息。
 */
void BaseConverter::printMessage(const QString& message) const {
    if (m_printer) {
        m_printer->println(message);
    }
}

/**
 * @brief 输出 CLI 进度条并遵循静默模式配置。
 * @param progress 当前进度百分比。
 */
void BaseConverter::printProgressBar(int progress) const {
    if (m_printer) {
        m_printer->printProgressBar(progress);
    }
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
    cliInterruptRequested = 0;
    const auto previousHandler = std::signal(SIGINT, handleCliInterrupt);  ///< 执行转换前的信号处理器。
    QTimer interruptTimer;  ///< 在 Qt 线程中转发用户中断。
    interruptTimer.setInterval(100);
    connect(&interruptTimer, &QTimer::timeout, this, [exportService]() {
        if (cliInterruptRequested) {
            cliInterruptRequested = 0;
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
    connect(&deadlineTimer, &QTimer::timeout, this, [this, exportService]() {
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
    if (!context()->parser().jsonReportPath().isEmpty()) {
        const ExportOverallProgress progress = exportService->getProgress();  ///< 最终导出进度快照。
        QJsonObject components;  ///< 按元器件编号组织的产物状态。
        for (const QString& componentId : componentIds) {
            QJsonObject outputs;  ///< 当前元器件的各类产物。
            for (auto type = progress.exportTypeProgress.cbegin(); type != progress.exportTypeProgress.cend(); ++type) {
                const auto item = type->itemStatus.constFind(componentId);  ///< 当前产物状态。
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
                QJsonObject details{
                    {QStringLiteral("status"), status},
                    {QStringLiteral("path"),
                     item->filePath.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(item->filePath)},
                    {QStringLiteral("error"), item->errorMessage},
                    {QStringLiteral("reason"), item->noModelAvailable ? QStringLiteral("no_model_uuid") : QString()},
                    {QStringLiteral("used_cached_source"), item->usedCachedSource},
                    {QStringLiteral("reused_output"), item->reusedOutput},
                    {QStringLiteral("no_model_available"), item->noModelAvailable}};  ///< 产物详情。
                outputs.insert(type.key(), details);
            }
            components.insert(componentId, outputs);
        }
        const QJsonObject report{{QStringLiteral("success"), m_exportSuccess},
                                 {QStringLiteral("success_count"), m_successCount},
                                 {QStringLiteral("failed_count"), m_failedCount},
                                 {QStringLiteral("error"), errorMessage()},
                                 {QStringLiteral("components"), components}};  ///< 完整导出报告。
        const QByteArray data = QJsonDocument(report).toJson();  ///< 序列化后的报告内容。
        QSaveFile file(context()->parser().jsonReportPath());  ///< 原子写入的报告文件。
        if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
            setError(QCoreApplication::translate("CliConverter", "无法写入 JSON 报告: %1").arg(file.errorString()));
            if (previousHandler != SIG_ERR)
                std::signal(SIGINT, previousHandler);
            return false;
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
