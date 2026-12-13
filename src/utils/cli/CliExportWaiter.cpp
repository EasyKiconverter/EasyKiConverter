#include "CliExportWaiter.h"

#include "services/export/ParallelExportService.h"

#include <QEventLoop>

namespace EasyKiConverter {

/**
 * @brief 等待预加载完成，统一 CLI 转换器的事件循环边界。
 * @param service 导出服务。
 * @param componentIds 待预加载的元器件编号列表。
 */
void CliExportWaiter::waitForPreload(ParallelExportService* service, const QStringList& componentIds) {
    if (service == nullptr)
        return;

    // 处理预加载期间的 Qt 事件。
    QEventLoop preloadLoop;
    bool finished = false;  ///< 标记事件循环启动前同步完成的情况。
    const auto finish = [&]() {
        finished = true;
        preloadLoop.quit();
    };  ///< 收敛所有终止信号。
    QObject::connect(service, &ParallelExportService::preloadCompleted, &preloadLoop, finish);
    QObject::connect(service, &ParallelExportService::failed, &preloadLoop, finish);
    QObject::connect(service, &ParallelExportService::cancelled, &preloadLoop, finish);
    service->startPreload(componentIds);
    if (!finished)
        preloadLoop.exec();
}

/**
 * @brief 等待导出完成，统一 CLI 转换器的事件循环边界。
 * @param service 导出服务。
 */
void CliExportWaiter::waitForExport(ParallelExportService* service) {
    if (service == nullptr)
        return;

    // 处理导出期间的 Qt 事件。
    QEventLoop exportLoop;
    bool finished = false;  ///< 标记事件循环启动前同步完成的情况。
    const auto finish = [&]() {
        finished = true;
        exportLoop.quit();
    };  ///< 收敛所有终止信号。
    QObject::connect(service, &ParallelExportService::completed, &exportLoop, finish);
    QObject::connect(service, &ParallelExportService::failed, &exportLoop, finish);
    QObject::connect(service, &ParallelExportService::cancelled, &exportLoop, finish);
    service->startExport();
    if (!finished)
        exportLoop.exec();
}

}  // namespace EasyKiConverter
