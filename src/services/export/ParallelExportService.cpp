#include "ParallelExportService.h"

#include "ComponentService.h"
#include "DatasheetExportStage.h"
#include "ExportProgressAggregator.h"
#include "ExportRunPlan.h"
#include "ExportStageLaunchCoordinator.h"
#include "FootprintExportStage.h"
#include "Model3DExportStage.h"
#include "ParallelExportPreloadCoordinator.h"
#include "PreviewImagesExportStage.h"
#include "SymbolExportStage.h"
#include "core/network/NetworkClient.h"
#include "services/ComponentCacheService.h"
#include "services/export/ExportReportGenerator.h"
#include "utils/logging/ErrorDiagnostic.h"
#include "utils/logging/Log.h"

#include <QDebug>
#include <QMutexLocker>
#include <QPointer>
#include <QSet>
#include <QTimer>
#include <QUuid>

namespace EasyKiConverter {

/**
 * @brief 初始化导出服务并保留可选的嵌入模型下载客户端。
 * @param parent 父对象。
 * @param embeddedClient 由调用者管理生命周期的客户端。
 */
ParallelExportService::ParallelExportService(QObject* parent, INetworkClient* embeddedClient)
    : QObject(parent), m_embeddedClient(embeddedClient), m_progress() {
    m_progress.currentStage = ExportOverallProgress::Stage::Idle;
}

ParallelExportService::~ParallelExportService() {
    m_cancelRequested = true;
    ++m_activeRunGeneration;
    NetworkClient::instance().cancelAllRequests();

    QList<ExportTypeStage*> stagesToStop;  ///< 析构时需要停止的唯一阶段列表。
    const auto appendUniqueStage = [&stagesToStop](ExportTypeStage* stage) {
        if (stage && !stagesToStop.contains(stage)) {
            stagesToStop.append(stage);
        }
    };

    for (auto* stage : std::as_const(m_exportStages)) {
        appendUniqueStage(stage);
    }
    for (const QPointer<ExportTypeStage>& stage : std::as_const(m_retiredExportStages)) {
        appendUniqueStage(stage.data());
    }

    m_exportStages.clear();
    m_retiredExportStages.clear();

    for (ExportTypeStage* stage : std::as_const(stagesToStop)) {
        stage->cancel();
    }
    for (ExportTypeStage* stage : std::as_const(stagesToStop)) {
        stage->waitForFinished(30000);
        delete stage;
    }
}

/**
 * @brief 清理已经完成或需要退出的导出阶段。
 */
void ParallelExportService::cleanupExportStages() {
    for (auto* stage : m_exportStages) {
        if (stage) {
            if (stage->isRunning() || stage->hasActiveWorkers()) {
                retireExportStage(stage);
            } else {
                stage->deleteLater();
            }
        }
    }
    m_exportStages.clear();
    cleanupRetiredExportStages();
}

/**
 * @brief 从阶段表中移除指定阶段并安排安全销毁。
 * @param typeName 类型名称。
 * @param stage 导出阶段。
 */
void ParallelExportService::discardExportStage(const QString& typeName, ExportTypeStage* stage) {
    if (m_exportStages.value(typeName) == stage) {
        m_exportStages.remove(typeName);
    }
    if (stage) {
        if (stage->isRunning() || stage->hasActiveWorkers()) {
            retireExportStage(stage);
        } else {
            for (int i = m_retiredExportStages.size() - 1; i >= 0; --i) {
                if (m_retiredExportStages.at(i).data() == stage || m_retiredExportStages.at(i).isNull()) {
                    m_retiredExportStages.removeAt(i);
                }
            }
            stage->deleteLater();
        }
    }
    cleanupRetiredExportStages();
}

/**
 * @brief 将仍有活动任务的阶段转入延迟回收列表。
 * @param stage 导出阶段。
 */
void ParallelExportService::retireExportStage(ExportTypeStage* stage) {
    if (!stage) {
        return;
    }

    stage->setParent(this);
    for (const QPointer<ExportTypeStage>& retiredStage : std::as_const(m_retiredExportStages)) {
        if (retiredStage.data() == stage) {
            return;
        }
    }
    m_retiredExportStages.append(QPointer<ExportTypeStage>(stage));

    QPointer<ExportTypeStage> stagePtr(stage);
    connect(stage, &ExportTypeStage::completed, this, [this, stagePtr](int, int, int) {
        if (!stagePtr) {
            cleanupRetiredExportStages();
            return;
        }
        discardExportStage(stagePtr->typeName(), stagePtr.data());
    });
}

/**
 * @brief 回收已经停止且没有活动任务的阶段。
 */
void ParallelExportService::cleanupRetiredExportStages() {
    for (int i = m_retiredExportStages.size() - 1; i >= 0; --i) {  // 从后向前清理阶段。
        ExportTypeStage* stage = m_retiredExportStages.at(i).data();  ///< 当前待回收的阶段对象。
        if (!stage) {
            m_retiredExportStages.removeAt(i);
            continue;
        }
        if (stage->isRunning() || stage->hasActiveWorkers()) {
            continue;
        }
        m_retiredExportStages.removeAt(i);
        stage->deleteLater();
    }
}

/**
 * @brief 设置后续预加载和导出流程使用的选项。
 * @param options 处理选项。
 */
void ParallelExportService::setOptions(const ExportOptions& options) {
    m_options = options;
}

/**
 * @brief 更新导出输出目录。
 * @param path 目标路径。
 */
void ParallelExportService::setOutputPath(const QString& path) {
    m_options.outputPath = path;
}

/**
 * @brief 注入负责网络和组件数据获取的服务。
 * @param componentService 元器件服务。
 */
void ParallelExportService::setComponentService(ComponentService* componentService) {
    m_componentService = componentService;
}

/**
 * @brief 启动组件预加载，并原子接收本次任务的预构建上下文。
 * @param componentIds 元器件编号列表（本地导入条目使用内部任务 ID）。
 * @param prebuiltContext 本地导入预构建上下文；缺省为空映射。
 */
void ParallelExportService::startPreload(const QStringList& componentIds,
                                         const PrebuiltSymbolTaskContext& prebuiltContext) {
    if (m_progress.currentStage == ExportOverallProgress::Stage::Preloading) {
        qWarning() << "ParallelExportService: Preload already in progress";
        return;
    }

    if (m_componentService) {
        disconnect(m_componentService, &ComponentService::allComponentsDataCollected, this, nullptr);
        disconnect(m_componentService, &ComponentService::allComponentsDataCollectedWithErrors, this, nullptr);
    }

    QStringList normalizedComponentIds;  ///< 规范化并去重后的元器件编号列表。
    QSet<QString> seenComponentIds;  ///< 已见过的条目身份集合。
    for (const QString& componentId : componentIds) {  // 当前输入元器件编号。
        // 预构建条目（符号或封装）以内部任务 ID 精确匹配，大小写原样保留且不参与 LCSC 规范化合并。
        if (prebuiltContext.symbolIrs.contains(componentId) || prebuiltContext.footprintIrs.contains(componentId)) {
            if (!seenComponentIds.contains(componentId)) {
                seenComponentIds.insert(componentId);
                normalizedComponentIds.append(componentId);
            }
            continue;
        }
        // 仅 LCSC 输入适用 toUpper 规范化与大小写去重。
        const QString normalizedId = componentId.trimmed().toUpper();  ///< 规范化后的元器件编号。
        if (!normalizedId.isEmpty() && !seenComponentIds.contains(normalizedId)) {
            seenComponentIds.insert(normalizedId);
            normalizedComponentIds.append(normalizedId);
        }
    }

    cleanupExportStages();
    m_runningExportStages = 0;
    ++m_activeRunGeneration;
    m_cancelRequested = false;
    if (m_options.retryMode && !m_errorTaskId.isNull()) {
        ++m_errorRetryRun;
    } else {
        m_errorRetryRun = 0;
        m_errorTaskId = QUuid::createUuid();
    }
    /**
     * @brief 新一轮验证/导出开始，解除全局 tombstone
     * @brief 旧回调靠 generation token 被拒绝，新请求携带新 token 可正常写入
     */
    // 本地库转换（全部预构建）不触碰 EasyEDA 组件缓存，仅在线元件需要缓存/网络。
    bool allPrebuilt = !normalizedComponentIds.isEmpty();  ///< 是否全部为预构建条目。
    for (const QString& id : normalizedComponentIds) {  // 当前条目编号。
        if (!prebuiltContext.symbolIrs.contains(id) && !prebuiltContext.footprintIrs.contains(id)) {
            allPrebuilt = false;
            break;
        }
    }
    if (!allPrebuilt)
        ComponentCacheService::instance()->clearGlobalTombstone();
    qDebug() << "ParallelExportService: Starting preload for" << normalizedComponentIds.size() << "components"
             << (allPrebuilt ? "(local prebuilt, no network/cache)" : "(online)");

    m_componentIds = normalizedComponentIds;
    // 任务被接受后整体接管传入的预构建上下文；普通导出传空映射，不可能继承上一任务残留。
    m_prebuiltTaskContext = prebuiltContext;
    m_progress.currentStage = ExportOverallProgress::Stage::Preloading;
    m_progress.totalComponents = m_componentIds.size();
    m_progress.startTime = QDateTime::currentDateTime();
    m_progress.preloadProgress = PreloadProgress();
    m_progress.preloadProgress.totalCount = m_componentIds.size();
    m_cachedData.clear();
    m_preloadCompleted = false;
    m_nextPreloadIndex = 0;
    m_prebuiltPreloadCount = 0;

    // 预构建符号 IR 条目跳过网络获取，直接以元数据条目进入缓存供导出阶段直通。
    QStringList networkComponentIds;  ///< 仍需按 EasyEDA 常规流程获取的元器件编号。
    for (const QString& componentId : m_componentIds) {  // 当前任务条目编号。
        const auto prebuiltIt = m_prebuiltTaskContext.symbolIrs.constFind(componentId);  ///< 预构建符号 IR 查找结果。
        const auto prebuiltFpIt =
            m_prebuiltTaskContext.footprintIrs.constFind(componentId);  ///< 预构建封装 IR 查找结果。
        const bool hasPrebuiltSymbol =
            prebuiltIt != m_prebuiltTaskContext.symbolIrs.constEnd();  ///< 是否已有预构建符号 IR。
        const bool hasPrebuiltFootprint =
            prebuiltFpIt != m_prebuiltTaskContext.footprintIrs.constEnd();  ///< 是否已有预构建封装 IR。
        if (!hasPrebuiltSymbol && !hasPrebuiltFootprint) {
            networkComponentIds.append(componentId);
            continue;
        }
        auto entry = QSharedPointer<ComponentData>::create();  ///< 仅承载元数据的预构建导出条目。
        entry->setLcscId(componentId);
        // 展示名优先使用任务上下文携带的原始符号名，缺失时回退到 IR 名称。
        const auto displayIt = m_prebuiltTaskContext.metadataEntries.constFind(componentId);  ///< 展示元数据条目。
        if (displayIt != m_prebuiltTaskContext.metadataEntries.constEnd() && displayIt.value()) {
            entry->setName(displayIt.value()->name());
        } else if (hasPrebuiltSymbol) {
            entry->setName(prebuiltIt.value().name);
        } else {
            entry->setName(prebuiltFpIt.value().name);
        }
        m_cachedData.insert(componentId, entry);
        ++m_prebuiltPreloadCount;
        {
            QMutexLocker locker(&m_progressMutex);
            m_progress.preloadProgress.successCount++;
            m_progress.preloadProgress.completedCount++;
        }
        qDebug() << "ParallelExportService: Seeded prebuilt symbol IR for" << componentId;
    }

    {
        QMutexLocker locker(&m_progressMutex);
        m_progress.preloadProgress.currentComponentId.clear();
        m_progress.preloadProgress.inProgressCount = 0;
    }

    if (m_componentIds.isEmpty()) {
        m_progress.currentStage = ExportOverallProgress::Stage::Idle;
        m_progress.endTime = QDateTime::currentDateTime();
        m_preloadCompleted = true;
        emit preloadProgressChanged(m_progress.preloadProgress);
        updateOverallProgress();
        emit preloadCompleted(0, 0);
        return;
    }

    emit preloadProgressChanged(m_progress.preloadProgress);
    updateOverallProgress();
    logNetworkRuntimeStats(QStringLiteral("preload-start"));

    // 全部条目均由预构建 IR 提供时无需网络获取，直接收敛预加载结果。
    if (networkComponentIds.isEmpty()) {
        m_progress.currentStage = ExportOverallProgress::Stage::Idle;
        m_progress.endTime = QDateTime::currentDateTime();
        m_preloadCompleted = true;
        logPreloadFailures();
        emit preloadProgressChanged(m_progress.preloadProgress);
        updateOverallProgress();
        emit preloadCompleted(m_progress.preloadProgress.successCount, m_progress.preloadProgress.failedCount);
        return;
    }

    // 使用 ComponentService 的并行获取能力来加载数据
    // 这样可以利用配置的并发数（默认10个并行请求）
    if (m_componentService) {
        // 连接到 ComponentService 的信号以接收数据
        connect(m_componentService,
                &ComponentService::allComponentsDataCollectedWithErrors,
                this,
                &ParallelExportService::onAllComponentDataCollectedWithErrors,
                Qt::UniqueConnection);

        // 启动并行获取（仅请求仍需网络数据的条目）
        m_componentService->fetchMultipleComponentsData(networkComponentIds, m_options.exportModel3D);

        qDebug() << "ParallelExportService: Started parallel fetch for" << networkComponentIds.size() << "components";
    } else {
        // 如果没有 ComponentService，直接从本地缓存读取
        qWarning() << "ParallelExportService: ComponentService not set, using sync cache fallback";
        processNextPreloadBatch();
    }
}

/**
 * @brief 取消当前预加载并收敛其进度状态。
 */
void ParallelExportService::cancelPreload() {
    qDebug() << "ParallelExportService: Cancelling preload";
    ++m_activeRunGeneration;
    m_cancelRequested = true;
    m_nextPreloadIndex = m_componentIds.size();
    if (m_componentService) {
        disconnect(m_componentService, &ComponentService::allComponentsDataCollected, this, nullptr);
        disconnect(m_componentService, &ComponentService::allComponentsDataCollectedWithErrors, this, nullptr);
        m_componentService->abortBatchFetch();
    }
    {
        QMutexLocker locker(&m_progressMutex);
        m_progress.preloadProgress.inProgressCount = 0;
        m_progress.preloadProgress.currentComponentId.clear();
        m_progress.currentStage = ExportOverallProgress::Stage::Cancelled;
        m_progress.endTime = QDateTime::currentDateTime();
    }
    updateOverallProgress();
    // 任务终态清除预构建上下文，重试由任务发起方按需重新传入所需子集。
    m_prebuiltTaskContext = PrebuiltSymbolTaskContext();
    emit cancelled();
    logNetworkRuntimeStats(QStringLiteral("preload-cancelled"));
    writeExportDetailedReport(QStringLiteral("preload-cancelled"));
}

/**
 * @brief 注册导出阶段的信号并启动阶段。
 * @param stage 待启动的导出阶段。
 * @param typeName 导出类型名称。
 * @param componentIds 待导出的元器件编号列表。
 * @param runGeneration 当前运行代次。
 */
void ParallelExportService::registerStageAndStart(ExportTypeStage* stage,
                                                  const QString& typeName,
                                                  const QStringList& componentIds,
                                                  quint64 runGeneration) {
    QPointer<ExportTypeStage> stagePtr(stage);  ///< 防止异步回调访问已销毁的阶段对象。
    m_exportStages[typeName] = stage;

    connect(stage,
            &ExportTypeStage::startFailed,
            this,
            [this, typeName, runGeneration](const QStringList& ids, const QString& reason) {
                if (runGeneration != m_activeRunGeneration)
                    return;
                if (ids.isEmpty()) {
                    logTaskFailure(typeName, reason);
                    return;
                }
                ExportItemStatus start;  ///< 预览图和数据手册仅在输出目录创建失败时发出启动失败信号。
                start.failure = ExportItemStatus::Failure::Directory;
                // id：启动失败影响的器件编号。
                for (const QString& id : ids)
                    logComponentFailure(typeName, id, reason, start);
            });

    connect(stage,
            &ExportTypeStage::itemStatusChanged,
            this,
            [this, typeName, runGeneration](const QString& componentId, const ExportItemStatus& status) {
                if (runGeneration != m_activeRunGeneration) {
                    return;
                }
                onExportItemStatusChanged(componentId, typeName, status);
            });
    connect(stage,
            &ExportTypeStage::progressChanged,
            this,
            [this, typeName, runGeneration](const ExportTypeProgress& progress) {
                if (runGeneration != m_activeRunGeneration) {
                    return;
                }
                onExportTypeProgressChanged(typeName, progress);
            });
    connect(stage,
            &ExportTypeStage::completed,
            this,
            [this, stagePtr, typeName, runGeneration](int success, int failed, int skipped) {
                if (runGeneration != m_activeRunGeneration) {
                    if (stagePtr) {
                        discardExportStage(typeName, stagePtr.data());
                    }
                    return;
                }
                onExportTypeCompleted(typeName, success, failed, skipped);
            });

    // 组合库只勾选符号和模型时，封装阶段以 Symbol 注册，实际模型信号仍由封装对象发出。
    if (m_options.exportModel3D &&
        (!m_prebuiltTaskContext.footprintIrs.isEmpty() || m_options.targetFormat == TargetEdaFormat::Altium ||
         m_options.targetFormat == TargetEdaFormat::Allegro || m_options.targetFormat == TargetEdaFormat::LibrePcb ||
         m_options.targetFormat == TargetEdaFormat::Horizon)) {
        if (auto* footprintStage = qobject_cast<FootprintExportStage*>(stage)) {
            connect(footprintStage,
                    &FootprintExportStage::embeddedModel3DStatusChanged,
                    this,
                    [this, runGeneration](const QString& componentId, const ExportItemStatus& status) {
                        if (runGeneration == m_activeRunGeneration) {
                            onExportItemStatusChanged(componentId, QStringLiteral("Model3D"), status);
                        }
                    });
        }
    }
    stage->start(componentIds, m_cachedData);
}

/**
 * @brief 根据预加载结果启动各导出阶段。
 */
void ParallelExportService::startExport() {
    if (m_errorTaskId.isNull())
        m_errorTaskId = QUuid::createUuid();
    ExportStageLaunchCoordinator::start(*this);
}

/**
 * @brief 取消预加载或导出，并回收仍在运行的阶段。
 */
void ParallelExportService::cancelExport() {
    // 空闲或已结束时没有可取消的任务，避免退出流程产生误导性的取消信号和报告。
    const ExportOverallProgress progressSnapshot = getProgress();  ///< 取消前的整体进度快照。
    const bool hasTrackedProgress = !progressSnapshot.exportTypeProgress.isEmpty();  ///< 是否已经创建过导出阶段。
    if (!isRunning() && !hasTrackedProgress) {
        return;
    }

    qDebug() << "ParallelExportService: Cancelling export";
    ++m_activeRunGeneration;
    m_cancelRequested = true;

    if (m_progress.currentStage == ExportOverallProgress::Stage::Preloading) {
        cancelPreload();
        return;
    }

    // 重置 ComponentService 批处理上下文
    if (m_componentService) {
        m_componentService->abortBatchFetch();
    }

    m_progress.currentStage = ExportOverallProgress::Stage::Cancelled;
    m_progress.endTime = QDateTime::currentDateTime();
    // 任务终态清除预构建上下文，重试由任务发起方按需重新传入所需子集。
    m_prebuiltTaskContext = PrebuiltSymbolTaskContext();
    emit cancelled();

    QList<QPointer<ExportTypeStage>> stagesToCancel;  ///< 待取消的阶段列表。
    for (auto* stage : m_exportStages) {  // 当前活动阶段。
        if (stage) {
            disconnect(stage, nullptr, this, nullptr);
            retireExportStage(stage);
            stagesToCancel.append(QPointer<ExportTypeStage>(stage));
        }
    }
    m_exportStages.clear();
    m_runningExportStages = 0;

    for (const QPointer<ExportTypeStage>& stage : std::as_const(stagesToCancel)) {
        if (stage) {
            stage->cancel();
        }
    }
    NetworkClient::instance().cancelAllRequests();
    cleanupRetiredExportStages();

    QTimer::singleShot(0, this, [this]() {
        logNetworkRuntimeStats(QStringLiteral("export-cancelled"));
        writeExportDetailedReport(QStringLiteral("export-cancelled"));
    });
}

/**
 * @brief 获取线程安全的整体进度快照。
 */
ExportOverallProgress ParallelExportService::getProgress() const {
    QMutexLocker locker(&m_progressMutex);
    return m_progress;
}

/**
 * @brief 获取指定导出类型的线程安全进度快照。
 * @param typeName 类型名称。
 */
ExportTypeProgress ParallelExportService::getTypeProgress(const QString& typeName) const {
    QMutexLocker locker(&m_progressMutex);
    return m_progress.exportTypeProgress.value(typeName);
}

/**
 * @brief 判断预加载或导出流程是否仍在运行。
 */
bool ParallelExportService::isRunning() const {
    return m_progress.currentStage == ExportOverallProgress::Stage::Preloading ||
           m_progress.currentStage == ExportOverallProgress::Stage::Exporting;
}

/**
 * @brief 接收单个预加载项的完成结果并更新统计。
 * @param componentId 元器件编号。
 * @param success 是否成功。
 * @param error 错误信息。
 */
void ParallelExportService::onPreloadItemCompleted(const QString& componentId, bool success, const QString& error) {
    QMutexLocker locker(&m_progressMutex);

    m_progress.preloadProgress.inProgressCount--;

    if (success) {
        m_progress.preloadProgress.successCount++;
    } else {
        m_progress.preloadProgress.failedCount++;
        m_progress.preloadProgress.failedComponents[componentId] = error;
    }

    m_progress.preloadProgress.completedCount++;

    locker.unlock();
    emit preloadProgressChanged(m_progress.preloadProgress);

    if (m_progress.preloadProgress.completedCount >= m_progress.preloadProgress.totalCount) {
        m_preloadCompleted = true;
        m_progress.currentStage = ExportOverallProgress::Stage::Idle;
        emit preloadCompleted(m_progress.preloadProgress.successCount, m_progress.preloadProgress.failedCount);
    }
}

/**
 * @brief 仅在预加载收敛时记录每个失败器件，避免重复记录回调。
 */
void ParallelExportService::logPreloadFailures() const {
    PreloadProgress snapshot;  ///< 同一批次中的失败和网络诊断快照。
    {
        QMutexLocker locker(&m_progressMutex);  ///< 保护进度快照。
        snapshot = m_progress.preloadProgress;
    }
    // it：当前失败器件及其预加载原因。
    for (auto it = snapshot.failedComponents.cbegin(); it != snapshot.failedComponents.cend(); ++it) {
        auto status = snapshot.networkDiagnostics.value(it.key().toUpper());  ///< 仅关联当前器件的请求。
        status.failure = ExportItemStatus::Failure::Preload;
        logComponentFailure(QStringLiteral("preload"), it.key(), it.value(), status);
    }
}

/**
 * @brief 记录任务级别的失败，避免虚构不存在的器件编号。
 * @param stage 失败阶段。
 * @param reason 失败原因。
 */
void ParallelExportService::logTaskFailure(const QString& stage, const QString& reason) const {
    ExportItemStatus start;  ///< 任务启动失败，没有器件或重试信息。
    start.failure =
        stage == QStringLiteral("export-start") ? ExportItemStatus::Failure::Start : ExportItemStatus::Failure::Export;
    logComponentFailure(stage, {}, reason, start);
}

/**
 * @brief 原始原因仅供常规日志使用，错误文件独立读取受控快照。
 * @param stage 失败阶段。
 * @param componentId 受影响的器件编号。
 * @param reason 原始原因。
 * @param status 失败分类及可选网络诊断。
 */
void ParallelExportService::logComponentFailure(const QString& stage,
                                                const QString& componentId,
                                                const QString& reason,
                                                const ExportItemStatus& status) const {
    const auto diagnostic = QSharedPointer<ErrorDiagnostic>::create(
        m_errorTaskId, m_options.targetFormat, stage, componentId, status, m_errorRetryRun);
    ///< 与原始原因分离的不可变快照。
    Logger::instance()->log(LogLevel::Error, LogModule::Export, reason, __FILE__, __FUNCTION__, __LINE__, diagnostic);
}

/**
 * @brief 接收单个导出阶段的进度快照。
 * @param typeName 类型名称。
 * @param progress 导出进度。
 */
void ParallelExportService::onExportTypeProgressChanged(const QString& typeName, const ExportTypeProgress& progress) {
    if (m_cancelRequested || m_progress.currentStage == ExportOverallProgress::Stage::Cancelled) {
        return;
    }

    ExportTypeProgress normalizedProgress = progress;  ///< 补齐类型名称后的进度快照。
    normalizedProgress.typeName = typeName;
    {
        QMutexLocker locker(&m_progressMutex);
        const auto existing = m_progress.exportTypeProgress.constFind(typeName);  ///< 已合并的元器件状态。
        if (existing != m_progress.exportTypeProgress.cend()) {
            for (auto item = normalizedProgress.itemStatus.begin(); item != normalizedProgress.itemStatus.end();
                 ++item) {
                const auto previous = existing->itemStatus.constFind(item.key());  ///< 当前元器件的先前状态。
                if (previous == existing->itemStatus.cend() || previous->status != item->status)
                    continue;
                item->usedCachedSource = item->usedCachedSource || previous->usedCachedSource;
                item->reusedOutput = item->reusedOutput || previous->reusedOutput;
                if (item->filePath.isEmpty())
                    item->filePath = previous->filePath;
                if (item->generatedPaths.isEmpty())
                    item->generatedPaths = previous->generatedPaths;
                if (item->reusedPaths.isEmpty())
                    item->reusedPaths = previous->reusedPaths;
                if (previous->reusedOutput && !previous->reusedPaths.isEmpty())
                    item->generatedPaths.clear();
            }
        }
        m_progress.exportTypeProgress[typeName] = normalizedProgress;
    }

    updateOverallProgress();
}

/**
 * @brief 接收单个导出阶段的完成统计并触发总流程检查。
 * @param typeName 类型名称。
 * @param successCount 成功数量。
 * @param failedCount 失败数量。
 * @param skippedCount 跳过数量。
 */
void ParallelExportService::onExportTypeCompleted(const QString& typeName,
                                                  int successCount,
                                                  int failedCount,
                                                  int skippedCount) {
    Q_UNUSED(successCount);
    Q_UNUSED(failedCount);
    Q_UNUSED(skippedCount);
    {
        QMutexLocker locker(&m_progressMutex);

        ExportTypeProgress typeProgress = m_progress.exportTypeProgress.value(typeName);  ///< 当前类型的可写进度副本。
        /**
         * @brief 完成信号的阶段计数只覆盖实际启动的任务，必须保留预加载失败项的逐项状态。
         * @brief 以 itemStatus 重新计算，确保统计与界面逐项结果保持一致。
         */
        ExportProgressAggregator::finalizeTypeProgress(typeProgress, typeName, m_componentIds.size());

        m_progress.exportTypeProgress[typeName] = typeProgress;

        if (m_runningExportStages > 0) {
            m_runningExportStages--;
        }
    }

    emit typeCompleted(typeName, successCount, failedCount, skippedCount);

    if (auto* finishedStage = m_exportStages.value(typeName)) {
        discardExportStage(typeName, finishedStage);
    }

    checkAllExportCompleted();
}

/**
 * @brief 合并单个元器件的导出状态并同步整体进度。
 * @param componentId 元器件编号。
 * @param typeName 类型名称。
 * @param status 状态值。
 */
void ParallelExportService::onExportItemStatusChanged(const QString& componentId,
                                                      const QString& typeName,
                                                      const ExportItemStatus& status) {
    if (m_cancelRequested || m_progress.currentStage == ExportOverallProgress::Stage::Cancelled) {
        return;
    }

    ExportItemStatus enrichedStatus = status;  ///< 含来源信息的导出状态。
    const auto data = m_cachedData.value(componentId);  ///< 当前预加载元器件数据。
    if (status.status == ExportItemStatus::Status::Success && data && data->cadFromCache() &&
        (typeName == QStringLiteral("Symbol") || typeName == QStringLiteral("Footprint")))
        enrichedStatus.usedCachedSource = true;
    bool shouldMirrorAltiumModel3DStatus = false;  ///< 是否需要将封装结果镜像为 Model3D 状态。
    QMutexLocker locker(&m_progressMutex);

    if (!m_progress.exportTypeProgress.contains(typeName)) {
        m_progress.exportTypeProgress[typeName] = ExportTypeProgress();
        m_progress.exportTypeProgress[typeName].typeName = typeName;
        m_progress.exportTypeProgress[typeName].totalCount = m_componentIds.size();
    }

    ExportTypeProgress& typeProgress = m_progress.exportTypeProgress[typeName];  ///< 当前类型的进度记录。
    // 进度快照也会更新 itemStatus，单独跟踪实际回调，避免快照吞掉首条错误。
    auto& failures = m_reportedFailures[typeName];  ///< 本阶段已记录的器件失败。
    const bool reportFailure = enrichedStatus.status == ExportItemStatus::Status::Failed &&
                               !enrichedStatus.propagatedFromFootprint &&
                               !m_progress.preloadProgress.failedComponents.contains(componentId) &&
                               failures.value(componentId, -1) != enrichedStatus.retryCount;
    ///< 每次独立尝试仅在首个失败回调记录根因。
    if (reportFailure)
        failures.insert(componentId, enrichedStatus.retryCount);
    else if (enrichedStatus.status != ExportItemStatus::Status::Failed)
        failures.remove(componentId);
    ExportProgressAggregator::mergeItemStatus(typeProgress, componentId, enrichedStatus);

    // FootprintExportStage 会先发出真实的嵌入结果，再发出封装结果。
    // 只有在 3D 尚未收到独立结果时才使用封装状态兜底，避免封装成功覆盖
    // STEP 缺失等真实的 Model3D 失败状态。
    if (typeName == QStringLiteral("Footprint") && m_options.exportModel3D &&
        (m_options.targetFormat == TargetEdaFormat::Altium || m_options.targetFormat == TargetEdaFormat::Allegro ||
         m_options.targetFormat == TargetEdaFormat::LibrePcb || m_options.targetFormat == TargetEdaFormat::Horizon)) {
        const auto modelProgress =
            m_progress.exportTypeProgress.constFind(QStringLiteral("Model3D"));  ///< 独立 Model3D 阶段进度迭代器。
        shouldMirrorAltiumModel3DStatus =
            modelProgress == m_progress.exportTypeProgress.cend() || !modelProgress->itemStatus.contains(componentId);
    }

    locker.unlock();
    if (reportFailure) {
        const QString reason =
            enrichedStatus.errorMessage.isEmpty() ? QStringLiteral("未知错误") : enrichedStatus.errorMessage;
        ///< 当前器件导出失败的原因。
        logComponentFailure(typeName, componentId, reason, enrichedStatus);
    }
    emit itemStatusChanged(componentId, typeName, enrichedStatus);

    // Altium、Allegro、Horizon 和 LibrePCB 的 STEP 都在封装阶段写入目标库，没有独立的 Model3D stage。
    // 将封装结果镜像到 Model3D，确保 UI 状态、成功率和总体完成判定一致。
    if (shouldMirrorAltiumModel3DStatus) {
        ExportItemStatus mirrored = status;  ///< 由封装阶段兜底传播的模型结果。
        mirrored.propagatedFromFootprint = status.status == ExportItemStatus::Status::Failed;
        onExportItemStatusChanged(componentId, QStringLiteral("Model3D"), mirrored);
    }

    // 更新整体进度
    updateOverallProgress();
}

/**
 * @brief 处理一批预加载任务，网络服务缺失时直接读取磁盘缓存。
 */
void ParallelExportService::processNextPreloadBatch() {
    ParallelExportPreloadCoordinator::processNextBatch(*this);
}

/**
 * @brief 接收网络批量获取结果并完成预加载统计。
 * @param componentDataList 元器件数据列表。
 */
void ParallelExportService::onAllComponentDataCollected(const QList<ComponentData>& componentDataList) {
    onAllComponentDataCollectedWithErrors(componentDataList, {});
}

/**
 * @brief 接收网络失败原因并完成预加载统计。
 * @param componentDataList 元器件数据列表。
 * @param failedComponents 失败元器件列表。
 */
void ParallelExportService::onAllComponentDataCollectedWithErrors(const QList<ComponentData>& componentDataList,
                                                                  const QMap<QString, QString>& failedComponents) {
    ParallelExportPreloadCoordinator::handleCollectedData(*this, componentDataList, failedComponents);
}

/**
 * @brief 发布当前导出总进度快照。
 */
void ParallelExportService::updateOverallProgress() {
    ExportOverallProgress progressSnapshot;  ///< 对外发布的整体进度快照。
    {
        QMutexLocker locker(&m_progressMutex);
        progressSnapshot = m_progress;
    }

    emit progressChanged(progressSnapshot);
}

/**
 * @brief 检查所有导出阶段和元器件是否已经完成。
 */
void ParallelExportService::checkAllExportCompleted() {
    if (m_runningExportStages > 0) {
        return;
    }

    if (m_cancelRequested || m_progress.currentStage == ExportOverallProgress::Stage::Cancelled) {
        qDebug() << "ParallelExportService: Ignoring completion because export was cancelled";
        cleanupExportStages();
        return;
    }

    qDebug() << "ParallelExportService: All export stages completed";

    m_progress.currentStage = ExportOverallProgress::Stage::Completed;
    m_progress.endTime = QDateTime::currentDateTime();

    const ExportCompletionTotals totals =
        ExportProgressAggregator::countCompletedComponents(m_componentIds, m_progress.exportTypeProgress);

    logNetworkRuntimeStats(QStringLiteral("export-completed"));
    writeExportDetailedReport(QStringLiteral("export-completed"));
    // 任务终态清除预构建上下文，避免残留映射影响后续普通导出任务。
    m_prebuiltTaskContext = PrebuiltSymbolTaskContext();
    emit completed(totals.successCount, totals.failedCount);
    cleanupExportStages();
}

/**
 * @brief 记录指定阶段的网络运行诊断。
 * @param context Qt 日志上下文。
 */
void ParallelExportService::logNetworkRuntimeStats(const QString& context) const {
    ExportReportGenerator::logNetworkStats(context);
}

/**
 * @brief 生成包含状态、诊断和网络信息的详细导出报告。
 * @param reason 失败原因。
 */
void ParallelExportService::writeExportDetailedReport(const QString& reason) const {
    // 获取进度快照（线程安全）
    ExportOverallProgress progressSnapshot;
    {
        QMutexLocker locker(&m_progressMutex);
        progressSnapshot = m_progress;
    }
    ExportReportGenerator::writeDetailedReport(reason, m_options, progressSnapshot);
}

}  // namespace EasyKiConverter
