#include "ExportProgressViewModel.h"

#include "ExportOptionsBuilder.h"
#include "ExportProgressResultsCoordinator.h"
#include "ExportProgressRetryCoordinator.h"
#include "ExportProgressStageCoordinator.h"
#include "ExportSettingsViewModel.h"
#include "core/network/AsyncNetworkRequest.h"
#include "services/export/ExportProgress.h"
#include "services/export/ParallelExportService.h"
#include "utils/FileUtils.h"
#include "utils/TargetCapabilities.h"
#include "utils/logging/LogMacros.h"

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QStandardPaths>
#include <QTimer>
#include <QtGlobal>

namespace EasyKiConverter {

namespace {}  // namespace

/**
 * @brief 获取网络请求累计接收字节数，供界面计算下载速度。
 * @return 当前进程累计接收的响应字节数。
 */
double ExportProgressViewModel::networkReceivedBytes() const {
    return static_cast<double>(AsyncNetworkRequest::totalReceivedBytes());
}

/**
 * @brief 创建并连接导出进度视图模型。
 * @param exportService 并行导出服务实例。
 * @param componentService 元器件数据服务实例。
 * @param componentListViewModel 元件列表视图模型。
 * @param parent Qt 父对象。
 */
ExportProgressViewModel::ExportProgressViewModel(ParallelExportService* exportService,
                                                 ComponentService* componentService,
                                                 ComponentListViewModel* componentListViewModel,
                                                 QObject* parent)
    : QObject(parent)
    , m_exportService(exportService)
    , m_componentService(componentService)
    , m_componentListViewModel(componentListViewModel)
    , m_status("Ready")
    , m_progress(0)
    , m_isExporting(false)
    , m_totalCount(0)
    , m_successCount(0)
    , m_failureCount(0)
    , m_filterMode("all")
    , m_pendingUpdate(false)
    , m_fetchProgress(0)
    , m_processProgress(0)
    , m_writeProgress(0)
    , m_isStopping(false)
    , m_hasCompletedExport(false)
    , m_exportSymbolEnabled(true)
    , m_eagleCombinedLibrary(false)
    , m_exportFootprintEnabled(true)
    , m_exportModel3DEnabled(false)
    , m_exportPreviewEnabled(false)
    , m_exportDatasheetEnabled(false) {
    m_throttleTimer = new QTimer(this);
    m_throttleTimer->setInterval(150);
    m_throttleTimer->setSingleShot(true);
    connect(m_throttleTimer, &QTimer::timeout, this, &ExportProgressViewModel::flushPendingUpdates);

    if (m_exportService) {
        connect(m_exportService,
                &ParallelExportService::preloadProgressChanged,
                this,
                &ExportProgressViewModel::handlePreloadProgressChanged);
        connect(m_exportService,
                &ParallelExportService::preloadCompleted,
                this,
                &ExportProgressViewModel::handlePreloadCompleted);
        connect(m_exportService,
                &ParallelExportService::progressChanged,
                this,
                &ExportProgressViewModel::handleProgressChanged);
        connect(m_exportService,
                &ParallelExportService::itemStatusChanged,
                this,
                &ExportProgressViewModel::handleItemStatusChanged);
        connect(m_exportService,
                &ParallelExportService::typeCompleted,
                this,
                &ExportProgressViewModel::handleTypeCompleted);
        connect(m_exportService, &ParallelExportService::completed, this, &ExportProgressViewModel::handleCompleted);
        connect(m_exportService, &ParallelExportService::cancelled, this, &ExportProgressViewModel::handleCancelled);
        connect(m_exportService, &ParallelExportService::failed, this, &ExportProgressViewModel::handleFailed);
    }

    if (m_componentService) {
        connect(
            m_componentService,
            &ComponentService::cadDataReady,
            this,
            [this](const QString& componentId, const ComponentData& data) {
                if (!m_isExporting || m_isStopping || !m_idToIndexMap.contains(componentId))
                    return;
                const int index = m_idToIndexMap.value(componentId);  ///< 当前器件在结果列表中的索引。
                QVariantMap result = m_resultsList.at(index).toMap();  ///< 待更新的导出结果。
                if (m_exportSymbolEnabled && data.symbolData() && result.value("symbolStatus") == "pending")
                    result["symbolStatus"] = "prepared";
                if (m_exportFootprintEnabled && data.footprintData() && result.value("footprintStatus") == "pending")
                    result["footprintStatus"] = "prepared";
                updateOverallItemStatus(result);
                m_resultsList[index] = result;
                markResultsDirty();
            });
    }
}

/**
 * @brief 销毁导出进度视图模型。
 */
ExportProgressViewModel::~ExportProgressViewModel() {}

/**
 * @brief 初始化一轮导出的结果和阶段状态。
 * @param componentIds 待导出的元器件编号列表。
 * @param statusText 导出状态文本。
 */
void ExportProgressViewModel::beginExportRun(const QStringList& componentIds, const QString& statusText) {
    m_componentIds = componentIds;
    // 根据当前结果列表确定本轮导出的总元器件数。
    const int newTotalCount = m_resultsList.isEmpty() ? componentIds.size() : m_resultsList.size();
    if (m_totalCount != newTotalCount) {
        m_totalCount = newTotalCount;
        emit totalCountChanged();
    }
    m_isStopping = false;
    m_pendingUpdate = false;
    if (m_throttleTimer) {
        m_throttleTimer->stop();
    }

    setHasCompletedExport(false);
    setIsExporting(true);
    setStatus(statusText);
    m_fetchProgress = 0;
    m_processProgress = 0;
    m_writeProgress = 0;
    setProgress(0);

    emit stageProgressChanged();
    emit isStoppingChanged();
    emit resultsListChanged();
    emit filteredResultsListChanged();
}

/**
 * @brief 校验参数并启动组件预加载及导出流程。
 * @param componentIds 待导出的元器件编号列表。
 * @param outputPath 导出输出目录。
 * @param libName 输出库名称。
 * @param exportSymbol 是否导出符号库。
 * @param exportFootprint 是否导出封装库。
 * @param exportModel3D 是否导出三维模型。
 * @param exportModel3DFormat 三维模型格式。
 * @param exportModel3DPathMode 三维模型路径模式。
 * @param exportPreviewImages 是否导出预览图。
 * @param exportDatasheet 是否导出数据手册。
 * @param overwriteExistingFiles 是否覆盖已有文件。
 * @param updateMode 是否启用更新模式。
 * @param debugMode 是否启用调试模式。
 * @param symbolLibraryDescription 符号库描述。
 * @param footprintLibraryDescription 封装库描述。
 * @param footprintLibraryKeywords 封装库关键词。
 * @param targetFormat 目标格式枚举值。
 * @param preserveAltiumPinTypes 是否保留 Altium 源引脚电气类型。
 */
void ExportProgressViewModel::startExport(const QStringList& componentIds,
                                          const QString& outputPath,
                                          const QString& libName,
                                          bool exportSymbol,
                                          bool exportFootprint,
                                          bool exportModel3D,
                                          int exportModel3DFormat,
                                          int exportModel3DPathMode,
                                          bool exportPreviewImages,
                                          bool exportDatasheet,
                                          bool overwriteExistingFiles,
                                          bool updateMode,
                                          bool debugMode,
                                          const QString& symbolLibraryDescription,
                                          const QString& footprintLibraryDescription,
                                          const QString& footprintLibraryKeywords,
                                          int targetFormat,
                                          bool preserveAltiumPinTypes) {
    // Build export options
    ExportOptions options;
    options.outputPath = outputPath;
    options.libName = libName;
    options.exportSymbol = exportSymbol;
    options.exportFootprint = exportFootprint;
    options.exportModel3D = exportModel3D;
    options.exportModel3DFormat = exportModel3DFormat;
    options.exportModel3DPathMode = ExportOptions::normalizePathMode(exportModel3DPathMode);
    options.exportPreviewImages = exportPreviewImages;
    options.exportDatasheet = exportDatasheet;
    options.overwriteExistingFiles = overwriteExistingFiles;
    options.updateMode = updateMode;
    options.preserveAltiumPinTypes = preserveAltiumPinTypes;
    options.debugMode = debugMode;
    options.exportSymbolDescription = true;
    options.exportFootprintDescription = true;
    options.symbolLibraryDescription = symbolLibraryDescription;
    options.footprintLibraryDescription = footprintLibraryDescription;
    options.footprintLibraryKeywords = footprintLibraryKeywords;
    options.targetFormat = static_cast<TargetEdaFormat>(targetFormat);

    startWithOptions(componentIds, options);
}

/**
 * @brief 紧凑布局和侧边栏共用设置模型，避免在 QML 中手工拼接参数。
 * @param componentIds 需要导出的元器件列表。
 * @param settings 当前窗口的设置对象。
 */
void ExportProgressViewModel::startExportFromSettings(const QStringList& componentIds, QObject* settings) {
    const auto* model = qobject_cast<ExportSettingsViewModel*>(settings);  ///< 经类型检查的设置模型。
    if (!model) {
        qWarning() << "Invalid export settings";
        return;
    }
    startWithOptions(componentIds, ExportOptionsBuilder::build(*model));
}

/**
 * @brief 校验写入能力后启动导出。
 * @param componentIds 待导出的元器件列表。
 * @param options 从界面或兼容入口得到的配置快照。
 * @param prebuiltContext 本地导入预构建上下文；缺省为空映射。
 */
void ExportProgressViewModel::startWithOptions(const QStringList& componentIds,
                                               ExportOptions options,
                                               const PrebuiltSymbolTaskContext& prebuiltContext) {
    qDebug() << "ExportProgressViewModel: Starting export for" << componentIds.size() << "components"
             << "targetFormat:" << static_cast<int>(options.targetFormat);

    if (m_isExporting) {
        qWarning() << "Export already in progress";
        return;
    }

    if (!m_exportService) {
        qWarning() << "ParallelExportService is not available";
        setStatus("Export service not available");
        return;
    }

    if (componentIds.isEmpty()) {
        qWarning() << "No components to export";
        setStatus("No components to export");
        return;
    }

    // Store component IDs
    const TargetEdaFormat selectedFormat = options.targetFormat;
    // 保存切换目标格式前的重试能力，供变化通知判断使用。
    const bool oldRetrySupported = m_retrySupported;
    const bool canAppend = supportsWriteMode(selectedFormat, QStringLiteral("append"));  ///< 可保留已有组件。
    const bool canUpdate = supportsWriteMode(selectedFormat, QStringLiteral("update"));  ///< 可更新已有组件。
    options.overwriteExistingFiles |= !canAppend && !canUpdate;
    options.updateMode &= canUpdate;
    options.preserveAltiumPinTypes &= selectedFormat == TargetEdaFormat::Altium;
    m_retrySupported = canAppend || canUpdate;
    if (m_retrySupported != oldRetrySupported)
        emit retrySupportedChanged();
    m_eagleCombinedLibrary =
        (selectedFormat == TargetEdaFormat::Eagle || selectedFormat == TargetEdaFormat::Cadstar ||
         selectedFormat == TargetEdaFormat::Allegro || selectedFormat == TargetEdaFormat::LibrePcb ||
         selectedFormat == TargetEdaFormat::Horizon) &&
        // 仅在同时导出符号和封装时生成合并封装库。
        options.exportSymbol && options.exportFootprint;
    m_exportSymbolEnabled = options.exportSymbol;
    m_exportFootprintEnabled = options.exportFootprint;
    m_exportModel3DEnabled = options.exportModel3D;
    m_exportPreviewEnabled = options.exportPreviewImages;
    m_exportDatasheetEnabled = options.exportDatasheet;

    m_componentIds = componentIds;
    // 任务接受后记录本任务预构建上下文，供重试仅保留当前任务所需数据。
    m_prebuiltTaskContext = prebuiltContext;
    m_successCount = 0;
    m_failureCount = 0;
    m_pendingUpdate = false;
    if (m_throttleTimer) {
        m_throttleTimer->stop();
    }
    setHasCompletedExport(false);
    m_resultsList.clear();
    m_idToIndexMap.clear();

    for (int i = 0; i < componentIds.size(); ++i) {
        m_idToIndexMap[componentIds[i]] = i;
        // 创建一个元器件的初始导出结果项。
        QVariantMap item;
        item["componentId"] = componentIds[i];
        item["status"] = "pending";
        item["symbolSuccess"] = !m_exportSymbolEnabled;
        item["footprintSuccess"] = !m_exportFootprintEnabled;
        item["model3DSuccess"] = !m_exportModel3DEnabled;
        item["previewSuccess"] = !m_exportPreviewEnabled;
        item["datasheetSuccess"] = !m_exportDatasheetEnabled;
        item["symbolStatus"] = m_exportSymbolEnabled ? "pending" : "disabled";
        item["footprintStatus"] = m_exportFootprintEnabled ? "pending" : "disabled";
        item["model3DStatus"] = m_exportModel3DEnabled ? "pending" : "disabled";
        item["previewStatus"] = m_exportPreviewEnabled ? "pending" : "disabled";
        item["datasheetStatus"] = m_exportDatasheetEnabled ? "pending" : "disabled";
        m_resultsList.append(item);
    }

    m_exportService->setOptions(options);
    m_exportService->setOutputPath(options.outputPath);

    beginExportRun(componentIds, QStringLiteral("Preloading component data..."));
    emit successCountChanged();
    emit failureCountChanged();

    // Start preload - actual export will begin after preload completes
    // 预构建上下文随任务请求一次性传入，被拒绝的启动不会走到这里。
    m_exportService->startPreload(componentIds, m_prebuiltTaskContext);
}

/**
 * @brief 请求取消当前导出任务。
 */
void ExportProgressViewModel::cancelExport() {
    qDebug() << "ExportProgressViewModel: Cancelling export";

    if (!m_exportService) {
        return;
    }

    // 记录取消前服务是否仍在运行，以决定是否需要本地收敛状态。
    const bool serviceWasRunning = m_exportService->isRunning();
    if (!m_isStopping) {
        m_isStopping = true;
        emit isStoppingChanged();
    }
    m_exportService->cancelExport();

    // 预加载失败或已结束时，服务不会发出取消信号；界面仍需清理尚未完成的结果状态。
    if (!serviceWasRunning) {
        handleCancelled();
    }
}

/**
 * @brief 更新预览图和数据手册的导出状态。
 * @param componentId 元器件编号。
 * @param previewImageExported 已导出的预览图数量。
 * @param datasheetExported 已导出的数据手册数量。
 */
void ExportProgressViewModel::updateComponentExportStatus(const QString& componentId,
                                                          int previewImageExported,
                                                          int datasheetExported) {
    if (!m_idToIndexMap.contains(componentId)) {
        return;
    }

    // 根据元器件编号定位结果项的列表索引。
    const int index = m_idToIndexMap.value(componentId);
    // 复制待更新的元器件导出结果映射。
    QVariantMap result = m_resultsList[index].toMap();

    if (previewImageExported >= 0) {
        result["previewSuccess"] = (previewImageExported > 0);
        result["previewStatus"] = (previewImageExported > 0) ? "success" : "failed";
    }
    if (datasheetExported >= 0) {
        result["datasheetSuccess"] = (datasheetExported > 0);
        result["datasheetStatus"] = (datasheetExported > 0) ? "success" : "failed";
    }

    updateOverallItemStatus(result);
    m_resultsList[index] = result;
    markResultsDirty();
}

/**
 * @brief 响应窗口关闭请求并取消进行中的导出。
 */
void ExportProgressViewModel::handleCloseRequest() {
    if (m_isExporting) {
        cancelExport();
    }
}

/**
 * @brief 响应组件预加载进度变化。
 * @param progress 导出阶段进度。
 */
void ExportProgressViewModel::handlePreloadProgressChanged(const PreloadProgress& progress) {
    ExportProgressStageCoordinator::handlePreloadProgress(*this, progress);
}

/**
 * @brief 响应组件预加载完成并安排正式导出。
 * @param successCount 成功项目数量。
 * @param failedCount 失败项目数量。
 */
void ExportProgressViewModel::handlePreloadCompleted(int successCount, int failedCount) {
    qInfo() << "ExportProgressViewModel: Preload completed. Success:" << successCount << "Failed:" << failedCount;

    if (failedCount > 0) {
        setStatus(QString("Preload completed with %1 errors").arg(failedCount));
    } else {
        setStatus("Starting export...");
    }

    // Start the actual export after preload completes
    // Use QTimer::singleShot to defer to event loop, preventing UI freeze during retry
    // This allows pending signals/events to be processed before starting heavy export work
    if (m_exportService) {
        QTimer::singleShot(0, this, [this]() {
            if (m_exportService) {
                m_exportService->startExport();
            }
        });
    }
}

/**
 * @brief 响应导出阶段进度并更新三段式进度条。
 * @param progress 导出阶段进度。
 */
void ExportProgressViewModel::handleProgressChanged(const ExportOverallProgress& progress) {
    ExportProgressStageCoordinator::handleProgress(*this, progress);
}

/**
 * @brief 响应单个组件的类型导出状态变化。
 * @param componentId 元器件编号。
 * @param typeName 导出类型名称。
 * @param status 导出项状态。
 */
void ExportProgressViewModel::handleItemStatusChanged(const QString& componentId,
                                                      const QString& typeName,
                                                      const ExportItemStatus& status) {
    if (m_idToIndexMap.contains(componentId)) {
        // 查找状态变化对应的结果项索引。
        int index = m_idToIndexMap[componentId];
        // 复制待更新的结果项映射。
        QVariantMap result = m_resultsList[index].toMap();

        // Update individual type success flags
        if (typeName == "Symbol") {
            result["symbolSuccess"] = (status.status == ExportItemStatus::Status::Success);
        } else if (typeName == "Footprint") {
            result["footprintSuccess"] = (status.status == ExportItemStatus::Status::Success);
        } else if (typeName == "Model3D") {
            result["model3DSuccess"] = (status.status == ExportItemStatus::Status::Success);
        } else if (typeName == "PreviewImages") {
            result["previewSuccess"] = (status.status == ExportItemStatus::Status::Success);
        } else if (typeName == "Datasheet") {
            result["datasheetSuccess"] = (status.status == ExportItemStatus::Status::Success);
        }

        if (status.status == ExportItemStatus::Status::Failed) {
            result["error"] = status.errorMessage;
        }

        // 将内部状态转换为 QML 使用的字符串。
        QString statusText = "pending";
        // 将内部枚举状态转换为供 QML 使用的稳定字符串。
        switch (status.status) {
            case ExportItemStatus::Status::Pending:
                statusText = "pending";
                break;
            case ExportItemStatus::Status::InProgress:
                statusText = "in_progress";
                break;
            case ExportItemStatus::Status::Success:
                statusText = status.reusedOutput ? "reused" : (status.usedCachedSource ? "cached" : "success");
                break;
            case ExportItemStatus::Status::Failed:
                statusText = "failed";
                break;
            case ExportItemStatus::Status::Skipped:
                statusText = status.noModelAvailable ? "no_model" : (status.reusedOutput ? "reused" : "skipped");
                break;
        }
        result[typeStatusKey(typeName)] = statusText;
        if (m_eagleCombinedLibrary && typeName == QStringLiteral("Footprint")) {
            // 组合目标在封装阶段同时写入符号；让符号状态跟随同一原子导出结果。
            result["symbolSuccess"] = result["footprintSuccess"];
            result["symbolStatus"] = statusText;
        }

        updateOverallItemStatus(result);

        m_resultsList[index] = result;

        markResultsDirty();
    }
}

/**
 * @brief 记录单个导出类型完成事件。
 * @param typeName 导出类型名称。
 * @param successCount 成功项目数量。
 * @param failedCount 失败项目数量。
 * @param skippedCount 跳过项目数量。
 */
void ExportProgressViewModel::handleTypeCompleted(const QString& typeName,
                                                  int successCount,
                                                  int failedCount,
                                                  int skippedCount) {
    Q_UNUSED(typeName);
    Q_UNUSED(successCount);
    Q_UNUSED(failedCount);
    Q_UNUSED(skippedCount);
    qInfo() << "Type completed:" << typeName << "success=" << successCount << "failed=" << failedCount;
}

/**
 * @brief 响应整个导出流程完成。
 * @param successCount 成功项目数量。
 * @param failedCount 失败项目数量。
 */
void ExportProgressViewModel::handleCompleted(int successCount, int failedCount) {
    qInfo() << "Export completed: success=" << successCount << "failed=" << failedCount;
    Q_UNUSED(successCount);
    Q_UNUSED(failedCount);
    if (m_isStopping) {
        m_isStopping = false;
        emit isStoppingChanged();
    }
    setIsExporting(false);
    setHasCompletedExport(true);
    setProgress(100);
    updateResultsList();
    setStatus(m_failureCount > 0 ? QString("Completed with %1 errors").arg(m_failureCount)
                                 : "Export completed successfully");
    flushPendingUpdates();
}

/**
 * @brief 响应导出取消并标记未完成结果。
 */
void ExportProgressViewModel::handleCancelled() {
    qInfo() << "Export cancelled";

    // 将所有未完成的项标记为失败，并同步各类型状态，避免小球状态残留
    for (int i = 0; i < m_resultsList.size(); ++i) {
        // 复制当前结果项，写入取消诊断和失败状态。
        QVariantMap result = m_resultsList[i].toMap();
        // 读取结果项当前的总体状态。
        QString currentStatus = result["status"].toString();
        if (currentStatus == "pending" || currentStatus == "in_progress") {
            result["error"] = "Export cancelled";
            const QStringList statusKeys = {
                QStringLiteral("symbolStatus"),
                QStringLiteral("footprintStatus"),
                QStringLiteral("model3DStatus"),
                QStringLiteral("previewStatus"),
                QStringLiteral("datasheetStatus"),
            };
            for (const QString& key : statusKeys) {
                // 读取该导出类型当前的状态。
                const QString currentTypeStatus = result.value(key).toString();
                if (currentTypeStatus == "pending" || currentTypeStatus == "prepared" ||
                    currentTypeStatus == "in_progress") {
                    result[key] = "failed";
                }
            }
            updateOverallItemStatus(result);
            m_resultsList[i] = result;
        }
    }

    if (m_isStopping) {
        m_isStopping = false;
        emit isStoppingChanged();
    }
    setIsExporting(false);
    setHasCompletedExport(false);
    setProgress(0);
    setStatus("Export cancelled");
    m_fetchProgress = 0;
    m_processProgress = 0;
    m_writeProgress = 0;
    updateResultsList();  // 更新失败数量统计
    emit stageProgressChanged();
    flushPendingUpdates();
}

/**
 * @brief 响应导出失败并重置阶段进度。
 * @param error 错误信息。
 */
void ExportProgressViewModel::handleFailed(const QString& error) {
    qWarning() << "Export failed:" << error;
    if (m_isStopping) {
        m_isStopping = false;
        emit isStoppingChanged();
    }
    setIsExporting(false);
    setHasCompletedExport(false);
    setProgress(0);
    m_fetchProgress = 0;
    m_processProgress = 0;
    m_writeProgress = 0;
    updateResultsList();  // 更新失败数量统计
    emit stageProgressChanged();
    setStatus(QString("Export failed: %1").arg(error));
}

/**
 * @brief 刷新节流期间积累的结果列表更新。
 */
void ExportProgressViewModel::flushPendingUpdates() {
    if (m_pendingUpdate) {
        m_pendingUpdate = false;
        updateResultsList();
        emit resultsListChanged();
        emit filteredResultsListChanged();
    }
}

/**
 * @brief 更新结果统计数量。
 */
void ExportProgressViewModel::updateResultsList() {
    ExportProgressResultsCoordinator::updateResultsList(*this);
}

/**
 * @brief 通知过滤结果列表发生变化。
 */
void ExportProgressViewModel::updateFilteredResults() {
    ExportProgressResultsCoordinator::updateFilteredResults(*this);
}

/**
 * @brief 返回当前过滤模式下的结果列表。
 */
QVariantList ExportProgressViewModel::filteredResultsList() const {
    return ExportProgressResultsCoordinator::filteredResultsList(*this);
}

/**
 * @brief 返回当前过滤模式下的成功数量。
 */
int ExportProgressViewModel::filteredSuccessCount() const {
    return ExportProgressResultsCoordinator::filteredSuccessCount(*this);
}

/**
 * @brief 返回当前过滤模式下的失败数量。
 */
int ExportProgressViewModel::filteredFailedCount() const {
    return ExportProgressResultsCoordinator::filteredFailedCount(*this);
}

/**
 * @brief 返回当前过滤模式下的待处理数量。
 */
int ExportProgressViewModel::filteredPendingCount() const {
    return ExportProgressResultsCoordinator::filteredPendingCount(*this);
}

/**
 * @brief 返回符号导出成功数量。
 */
int ExportProgressViewModel::symbolSuccessCount() const {
    return ExportProgressResultsCoordinator::typeSuccessCount(*this, QStringLiteral("symbolStatus"));
}

/**
 * @brief 返回封装导出成功数量。
 */
int ExportProgressViewModel::footprintSuccessCount() const {
    return ExportProgressResultsCoordinator::typeSuccessCount(*this, QStringLiteral("footprintStatus"));
}

/**
 * @brief 返回三维模型导出成功数量。
 */
int ExportProgressViewModel::model3DSuccessCount() const {
    return ExportProgressResultsCoordinator::typeSuccessCount(*this, QStringLiteral("model3DStatus"));
}

/**
 * @brief 返回预览图导出成功数量。
 */
int ExportProgressViewModel::previewSuccessCount() const {
    return ExportProgressResultsCoordinator::typeSuccessCount(*this, QStringLiteral("previewStatus"));
}

/**
 * @brief 返回数据手册导出成功数量。
 */
int ExportProgressViewModel::datasheetSuccessCount() const {
    return ExportProgressResultsCoordinator::typeSuccessCount(*this, QStringLiteral("datasheetStatus"));
}

/**
 * @brief 设置结果过滤模式并通知 QML。
 * @param mode 结果筛选模式。
 */
void ExportProgressViewModel::setFilterMode(const QString& mode) {
    if (m_filterMode != mode) {
        m_filterMode = mode;
        emit filterModeChanged();
        updateFilteredResults();
    }
}

/**
 * @brief 返回最近一次导出的目录。
 */
QString ExportProgressViewModel::getLastExportedPath() const {
    if (m_exportService) {
        return m_exportService->outputPath();
    }
    return QString();
}

/**
 * @brief 打开最近一次导出的目录。
 */
bool ExportProgressViewModel::openLastExportedFolder() {
    // 获取最近一次导出的输出目录路径。
    QString path = getLastExportedPath();
    if (path.isEmpty()) {
        return false;
    }

    if (!QDir(path).exists()) {
        QDir().mkpath(path);
    }

    // 使用文件工具打开输出目录。
    FileUtils utils;
    return utils.openFolder(path);
}

/**
 * @brief 取消当前导出并清理组件缓存。
 */
void ExportProgressViewModel::clearCache() {
    // 中止进行中的导出
    if (m_isExporting) {
        cancelExport();
    }
    // 重置 ComponentService 批处理状态
    if (m_componentService) {
        m_componentService->abortBatchFetch();
        m_componentService->clearCache();
    }
    // 清空 L1 内存 + L2 磁盘缓存
    ComponentCacheService::instance()->clearAllCache();
}

/**
 * @brief 返回已经通过所有权校验、可以安全移入回收站的条目数量。
 */
int ExportProgressViewModel::cacheEntryCount() const {
    return ComponentCacheService::instance()->getOwnedCacheEntryCount();
}

/**
 * @brief 重置导出结果、进度和过滤状态。
 */
void ExportProgressViewModel::resetExport() {
    if (m_throttleTimer) {
        m_throttleTimer->stop();
    }
    m_pendingUpdate = false;
    setIsExporting(false);
    setProgress(0);
    setStatus("Ready");
    m_resultsList.clear();
    m_idToIndexMap.clear();
    m_filterMode = "all";
    m_totalCount = 0;
    m_successCount = 0;
    m_failureCount = 0;
    m_isStopping = false;
    setHasCompletedExport(false);
    m_fetchProgress = 0;
    m_processProgress = 0;
    m_writeProgress = 0;

    emit resultsListChanged();
    emit filterModeChanged();
    emit filteredResultsListChanged();
    emit isStoppingChanged();
    emit successCountChanged();
    emit failureCountChanged();
    emit totalCountChanged();
    emit stageProgressChanged();
}

/**
 * @brief 重试指定组件的失败导出。
 * @param componentId 元器件编号。
 */
void ExportProgressViewModel::retryComponent(const QString& componentId) {
    ExportProgressRetryCoordinator::retryComponent(*this, componentId);
}

/**
 * @brief 重试所有失败组件。
 */
void ExportProgressViewModel::retryFailedComponents() {
    ExportProgressRetryCoordinator::retryFailedComponents(*this);
}

/**
 * @brief 从结果列表移除指定组件。
 * @param componentId 元器件编号。
 */
void ExportProgressViewModel::removeResult(const QString& componentId) {
    if (m_idToIndexMap.contains(componentId)) {
        // 取得待移除结果项在列表中的索引。
        int index = m_idToIndexMap[componentId];
        m_resultsList.removeAt(index);
        m_idToIndexMap.remove(componentId);
        // Reindex remaining items
        for (int i = index; i < m_resultsList.size(); ++i) {
            // 读取结果项中的元器件编号并重建索引。
            QString id = m_resultsList[i].toMap().value("componentId").toString();
            m_idToIndexMap[id] = i;
        }
        // Update counts first, then notify UI of list change
        markResultsDirty();
    }
}

/**
 * @brief 返回指定组件的导出状态。
 * @param componentId 元器件编号。
 */
QVariantMap ExportProgressViewModel::getComponentExportStatus(const QString& componentId) const {
    if (m_idToIndexMap.contains(componentId)) {
        // 取得指定元器件对应的结果项索引。
        int index = m_idToIndexMap[componentId];
        if (index >= 0 && index < m_resultsList.size()) {
            return m_resultsList[index].toMap();
        }
    }
    return {};
}

/**
 * @brief 设置状态文本并发送变化信号。
 * @param status 导出项状态。
 */
void ExportProgressViewModel::setStatus(const QString& status) {
    if (m_status != status) {
        m_status = status;
        emit statusChanged();
    }
}

/**
 * @brief 设置导出运行状态并发送变化信号。
 * @param exporting 是否正在导出。
 */
void ExportProgressViewModel::setIsExporting(bool exporting) {
    if (m_isExporting != exporting) {
        m_isExporting = exporting;
        emit isExportingChanged();
    }
}

/**
 * @brief 设置总体进度并发送变化信号。
 * @param progress 导出阶段进度。
 */
void ExportProgressViewModel::setProgress(int progress) {
    if (m_progress != progress) {
        m_progress = progress;
        emit progressChanged();
    }
}

/**
 * @brief 设置导出完成标记并发送变化信号。
 * @param completed 是否已完成导出。
 */
void ExportProgressViewModel::setHasCompletedExport(bool completed) {
    if (m_hasCompletedExport != completed) {
        m_hasCompletedExport = completed;
        emit hasCompletedExportChanged();
    }
}

/**
 * @brief 返回导出类型对应的结果状态字段。
 * @param typeName 导出类型名称。
 */
QString ExportProgressViewModel::typeStatusKey(const QString& typeName) const {
    return ExportProgressResultsCoordinator::typeStatusKey(typeName);
}

/**
 * @brief 根据类型状态更新组件总体状态。
 * @param result 导出结果项。
 */
void ExportProgressViewModel::updateOverallItemStatus(QVariantMap& result) const {
    ExportProgressResultsCoordinator::updateOverallItemStatus(*this, result);
}

/**
 * @brief 将结果项重置为可重试的初始状态。
 * @param result 导出结果项。
 */
void ExportProgressViewModel::resetItemForRetry(QVariantMap& result) const {
    ExportProgressResultsCoordinator::resetItemForRetry(*this, result);
}

/**
 * @brief 标记结果列表待刷新并启动节流计时器。
 */
void ExportProgressViewModel::markResultsDirty() {
    m_pendingUpdate = true;
    m_throttleTimer->start();
}

}  // namespace EasyKiConverter
