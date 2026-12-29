#include "FootprintExportStage.h"

#include "AltiumFootprintNames.h"
#include "FootprintModel3DPreparation.h"
#include "KiCadLibraryTableManager.h"
#include "LocalFootprintValidation.h"
#include "LocalModelSelection.h"
#include "core/ExporterFactory.h"
#include "core/horizon/HorizonPoolIntegration.h"
#include "core/interfaces/ISymbolExporter.h"
#include "core/ir/ComponentDataConverter.h"
#include "core/ir/FootprintDataConverter.h"
#include "models/ComponentData.h"
#include "services/ComponentCacheService.h"
#include "utils/PathSecurity.h"

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QMutexLocker>
#include <QSet>
#include <QThread>

namespace EasyKiConverter {

namespace {

/**
 * @brief 查找输出路径所属的 LibrePCB 项目根目录。
 * @param outputPath 输出路径。
 * @return LibrePCB 项目根目录，未找到时返回空字符串。
 */
QString librePcbProjectRoot(const QString& outputPath) {
    QFileInfo outputInfo(outputPath);  ///< 输出路径信息。
    QString candidate =
        outputInfo.isFile() ? outputInfo.absolutePath() : outputInfo.absoluteFilePath();  ///< 当前搜索路径。
    candidate = QDir::cleanPath(candidate);
    for (int level = 0; level < 2; ++level) {  // 当前向上搜索层级。
        const QFileInfo marker(
            QDir(candidate).filePath(QStringLiteral(".librepcb-project")));  ///< LibrePCB 项目标记文件。
        if (marker.isFile())
            return marker.absolutePath();
        if (QFileInfo(candidate).fileName() != QStringLiteral("library"))
            break;
        candidate = QDir(candidate).filePath(QStringLiteral(".."));
        candidate = QDir::cleanPath(candidate);
    }
    return QString();
}

/**
 * @brief 从 LibrePCB 项目根目录向上查找工作区根目录。
 * @param projectRoot LibrePCB 项目根目录。
 * @return 工作区根目录，未找到时返回空字符串。
 */
QString librePcbWorkspaceRoot(const QString& projectRoot) {
    QString candidate = QDir::cleanPath(projectRoot);  ///< 当前搜索路径。
    for (int level = 0; level < 6; ++level) {  // 当前向上搜索层级。
        const QDir workspace(candidate);  ///< 当前候选工作区目录。
        const QString librariesPath = workspace.filePath(QStringLiteral("data/libraries"));  ///< 工作区库目录路径。
        const QString projectsPath = workspace.filePath(QStringLiteral("projects"));  ///< 工作区项目目录路径。
        if (QFileInfo(librariesPath).isDir() && QFileInfo(projectsPath).isDir())
            return candidate;

        const QString parent = QDir(candidate).filePath(QStringLiteral(".."));  ///< 候选路径的父目录。
        const QString normalizedParent = QDir::cleanPath(parent);  ///< 规范化后的父目录路径。
        if (normalizedParent == candidate)
            break;
        candidate = normalizedParent;
    }
    return QString();
}

/**
 * @brief 根据库名称生成工作区本地库目录路径。
 * @param workspaceRoot LibrePCB 工作区根目录。
 * @param libraryName 库名称。
 * @return 工作区本地库目录路径。
 */
QString librePcbWorkspaceLibraryPath(const QString& workspaceRoot, const QString& libraryName) {
    QString safeName = QFileInfo(libraryName.trimmed()).fileName();  ///< 去除路径部分后的安全库名。
    if (safeName.isEmpty() || safeName == QStringLiteral(".") || safeName == QStringLiteral(".."))
        safeName = QStringLiteral("EasyKiConverter");
    if (!safeName.endsWith(QStringLiteral(".lplib"), Qt::CaseInsensitive))
        safeName += QStringLiteral(".lplib");
    return QDir(workspaceRoot).filePath(QStringLiteral("data/libraries/local/%1").arg(safeName));
}

/**
 * @brief 递归复制目录树并拒绝复制符号链接。
 * @param sourcePath 源目录路径。
 * @param targetPath 目标目录路径。
 * @return 复制成功时返回 true。
 */
bool copyDirectoryTree(const QString& sourcePath, const QString& targetPath) {
    const QDir source(sourcePath);  ///< 源目录对象。
    const QFileInfo root(sourcePath);  ///< 不能把不可枚举的目录当作空库。
    if (!source.exists() || root.isSymLink() || root.isJunction() || !source.isReadable())
        return false;
#ifdef Q_OS_UNIX
    if (!root.isExecutable())
        return false;
#endif
    if (QFileInfo(targetPath).isSymLink() || QFileInfo(targetPath).isJunction())
        return false;
    if (!QDir().mkpath(targetPath))
        return false;

    const QFileInfoList entries =  // 源目录中的所有可见及隐藏目录项。
        source.entryInfoList(QDir::NoDotAndDotDot | QDir::AllEntries | QDir::Hidden | QDir::System);
    for (const QFileInfo& entry : entries) {  // 当前目录项。
        if (entry.isSymLink() || entry.isJunction() || (!entry.isDir() && !entry.isFile()))
            return false;

        const QString target = QDir(targetPath).filePath(entry.fileName());  ///< 当前目录项的目标路径。
        if (entry.isDir()) {
            if (!copyDirectoryTree(entry.absoluteFilePath(), target))
                return false;
        } else {
            if (QFile::exists(target) && !QFile::remove(target))
                return false;
            if (!QFile::copy(entry.absoluteFilePath(), target))
                return false;
        }
    }
    return true;
}

/**
 * @brief 将新生成的 LibrePCB 库内容合并到项目库临时目录。
 * @param generatedPath 新生成的库目录。
 * @param projectLibraryPath 项目已有库目录。
 * @param mergedPath 合并后的临时目录。
 * @return 合并成功时返回 true。
 */
bool mergeLibrePcbLibrary(const QString& generatedPath, const QString& projectLibraryPath, const QString& mergedPath) {
    if (QFileInfo::exists(projectLibraryPath) && !copyDirectoryTree(projectLibraryPath, mergedPath))
        return false;

    for (const QString& kind :  // 当前 LibrePCB 库元素目录类型。
         {QStringLiteral("cmp"), QStringLiteral("dev"), QStringLiteral("pkg"), QStringLiteral("sym")}) {
        const QString source = QDir(generatedPath).filePath(kind);  ///< 新生成元素目录。
        const QString target = QDir(mergedPath).filePath(kind);  ///< 合并目标元素目录。
        if (QFileInfo::exists(source) && !copyDirectoryTree(source, target))
            return false;
    }
    return true;
}

}  // namespace

/**
 * @brief 初始化封装导出阶段，限制并发以保证库级写入顺序稳定。
 * @param parent QObject 父对象。
 * @param networkClient 可选的模型下载客户端。
 */
FootprintExportStage::FootprintExportStage(QObject* parent, INetworkClient* networkClient)
    // 使用单并发写入，避免同一库文件的并发修改。
    : ExportTypeStage("Footprint", 1, parent), m_networkClient(networkClient) {  // maxConcurrent=1 因为是库级别导出
}

FootprintExportStage::~FootprintExportStage() {
    waitForWorkerThread(m_workerThread, 30000);
}

/**
 * @brief 初始化封装导出进度并启动库级导出线程。
 * @param componentIds 待导出的元器件编号列表。
 * @param cachedData 已预加载的元器件数据。
 */
void FootprintExportStage::start(const QStringList& componentIds,
                                 const QMap<QString, QSharedPointer<ComponentData>>& cachedData) {
    if (m_isExporting.load()) {
        qWarning() << "FootprintExportStage: Export already in progress";
        return;
    }

    if (componentIds.isEmpty()) {
        qWarning() << "FootprintExportStage: No components to export";
        emit completed(0, 0, 0);
        return;
    }

    m_componentIds = componentIds;
    m_cachedData = cachedData;
    m_cancelled.store(false);
    m_isRunning.store(true);

    {
        QMutexLocker locker(&m_progressMutex);
        m_progress = ExportTypeProgress();
        m_progress.typeName = QStringLiteral("Footprint");
        m_progress.totalCount = componentIds.size();
        m_progress.completedCount = 0;
        m_progress.successCount = 0;
        m_progress.failedCount = 0;
        m_progress.skippedCount = 0;
        m_progress.inProgressCount = componentIds.size();
        for (const QString& componentId : componentIds) {  // 当前元器件编号。
            ExportItemStatus itemStatus;  ///< 当前元器件的初始进度状态。
            itemStatus.status = ExportItemStatus::Status::InProgress;
            itemStatus.startTime = QDateTime::currentDateTime();
            m_progress.itemStatus[componentId] = itemStatus;
        }
    }

    m_tempManager.setOutputPath(m_options.outputPath);

    m_isExporting.store(true);
    m_workerThread = QThread::create([this, componentIds, cachedData]() { doLibraryExport(componentIds, cachedData); });
    m_workerThread->setParent(this);
    connect(m_workerThread, &QThread::finished, m_workerThread, &QObject::deleteLater);
    connect(m_workerThread, &QThread::finished, this, [this, worker = m_workerThread]() {
        if (m_workerThread == worker)
            m_workerThread = nullptr;
    });
    m_workerThread->start();
}

/**
 * @brief 请求取消封装导出并回滚尚未提交的临时文件。
 */
void FootprintExportStage::cancel() {
    if (!m_isExporting.load()) {
        return;
    }

    qDebug() << "FootprintExportStage: Cancelling...";

    // 由写入线程在提交边界回滚，避免在仍写文件时从调用线程删除暂存目录。
    m_cancelled.store(true);

    qDebug() << "FootprintExportStage: Cancelled";
}

/**
 * @brief 等待封装导出线程结束，并同步阶段运行状态。
 * @param timeoutMs 最长等待时间（毫秒）。
 * @return 导出线程已结束时返回 true。
 */
bool FootprintExportStage::waitForFinished(int timeoutMs) {
    const bool finished = waitForWorkerThread(m_workerThread, timeoutMs);  ///< 工作线程是否已在超时前结束。
    if (finished) {
        m_isRunning.store(false);
        m_isExporting.store(false);
    }
    return finished;
}

/**
 * @brief 在工作线程中收集数据、调用库导出器并提交输出。
 * @param componentIds 待导出的元器件编号列表。
 * @param cachedData 已预加载的元器件数据。
 */
void FootprintExportStage::doLibraryExport(const QStringList& componentIds,
                                           const QMap<QString, QSharedPointer<ComponentData>>& cachedData) {
    qDebug() << "FootprintExportStage: Starting library export in worker thread for" << componentIds.size()
             << "components";
    const uint64_t gen = ComponentCacheService::instance()->currentGeneration();  ///< 当前缓存代次。

    QList<FootprintData> footprintList;  ///< 已收集的封装数据列表。
    QHash<QString, QString> sourceTasks;  ///< 首次登记共享封装的任务键。
    QList<IR::FootprintComponentIR> prebuiltFootprintList;  ///< 已收集的预构建封装 IR 列表。
    QList<IR::ComponentIR> componentIrList;  ///< 已收集的组合器件 IR 列表。
    QList<IR::SymbolComponentIR> symbolList;  ///< 已收集的符号 IR 列表。
    QStringList collectedIds;  ///< 已成功收集数据的元器件编号。
    QMap<QString, ExportItemStatus> embeddedResults;  ///< 等待库事务提交的嵌入式模型状态。
    const bool altium = m_options.targetFormat == TargetEdaFormat::Altium;  ///< 是否输出 PcbLib。
    const bool embedStep = m_options.needsEmbeddedModel3DStep();  ///< 是否嵌入 STEP 模型。
    QMap<QString, QString> footprintNames = m_altiumFootprintNames;  ///< 与 SchLib 共用的封装名称映射。
    if (altium && footprintNames.isEmpty()) {
        // 单独运行封装阶段时由本阶段分配名称。
        footprintNames = altiumFootprintNames(componentIds, cachedData, embedStep);
    }
    QMap<QString, qsizetype> footprintIndices;  ///< 已收集的 Altium 变体在输出列表中的位置。
    QString modelConflict;  ///< 同一模型来源返回不一致内容时的诊断。
    QStringList failedIds;  ///< 收集或导出失败的元器件编号。
    int successCount = 0;  ///< 已成功完成导出的元器件数量。
    int skippedCount = 0;  ///< 被跳过的元器件数量。

    // 统一更新阶段进度，确保库级导出与普通 Worker 阶段提供一致的快照。
    const auto publishItemStatus = [this](const QString& componentId, const ExportItemStatus& status) {
        ExportTypeProgress progressSnapshot;  ///< 状态发布时的阶段进度快照。
        {
            QMutexLocker locker(&m_progressMutex);
            auto item = m_progress.itemStatus.find(componentId);  ///< 当前元器件状态记录迭代器。
            if (item == m_progress.itemStatus.end())
                return;
            item.value() = status;
            m_progress.completedCount = 0;
            m_progress.successCount = 0;
            m_progress.failedCount = 0;
            m_progress.skippedCount = 0;
            m_progress.inProgressCount = 0;
            for (const ExportItemStatus& itemStatus : std::as_const(m_progress.itemStatus)) {  // 当前状态记录。
                if (itemStatus.status == ExportItemStatus::Status::Success) {
                    ++m_progress.successCount;
                } else if (itemStatus.status == ExportItemStatus::Status::Failed) {
                    ++m_progress.failedCount;
                } else if (itemStatus.status == ExportItemStatus::Status::Skipped) {
                    ++m_progress.skippedCount;
                } else if (itemStatus.status == ExportItemStatus::Status::InProgress) {
                    ++m_progress.inProgressCount;
                }
            }
            m_progress.completedCount = m_progress.successCount + m_progress.failedCount + m_progress.skippedCount;
            progressSnapshot = m_progress;
        }
        emit itemStatusChanged(componentId, status);
        emit progressChanged(progressSnapshot);
    };

    // Altium、Allegro、LibrePCB 和 Horizon 将 3D 模型写入封装输出，阶段提前失败时也必须结束对应状态。
    const auto publishEmbeddedModelFailure = [this](const QString& componentId, const QString& errorMessage) {
        if ((!m_prebuiltFootprintIrs.contains(componentId) && m_options.targetFormat != TargetEdaFormat::Altium &&
             m_options.targetFormat != TargetEdaFormat::Allegro &&
             m_options.targetFormat != TargetEdaFormat::LibrePcb &&
             m_options.targetFormat != TargetEdaFormat::Horizon) ||
            !m_options.exportModel3D) {
            return;
        }
        ExportItemStatus modelStatus;  ///< 嵌入式三维模型的失败状态。
        modelStatus.status = ExportItemStatus::Status::Failed;
        modelStatus.propagatedFromFootprint = true;
        modelStatus.errorMessage = errorMessage;
        modelStatus.endTime = QDateTime::currentDateTime();
        emit embeddedModel3DStatusChanged(componentId, modelStatus);
    };

    for (const QString& componentId : componentIds) {  // 当前元器件编号。
        if (m_cancelled.load() || m_libraryDeadline.hasExpired()) {
            qDebug() << "FootprintExportStage: Export cancelled during data collection";
            break;
        }

        auto it = cachedData.find(componentId);  ///< 当前元器件缓存数据迭代器。
        if (it == cachedData.end() || !it.value()) {
            qWarning() << "FootprintExportStage: No data for component:" << componentId;
            failedIds.append(componentId);
            ExportItemStatus status;  ///< 当前元器件的数据缺失状态。
            status.status = ExportItemStatus::Status::Failed;
            status.errorMessage = "No component data";
            publishItemStatus(componentId, status);
            publishEmbeddedModelFailure(componentId, QStringLiteral("No component data"));
            continue;
        }

        QSharedPointer<ComponentData> data = it.value();  ///< 当前元器件缓存数据。
        const bool hasPrebuiltSymbolIr = m_prebuiltSymbolIrs.contains(componentId);  ///< 是否已有预构建符号 IR。
        const bool hasPrebuiltFootprintIr = m_prebuiltFootprintIrs.contains(componentId);  ///< 是否已有预构建封装 IR。
        if (hasPrebuiltFootprintIr && m_options.exportFootprint) {
            const auto conflict =
                localFootprintConflict(*m_prebuiltFootprintIrs.constFind(componentId),
                                       m_options.targetFormat);  ///< 在加入合并列表之前拒绝不安全的条目。
            if (!conflict.isEmpty()) {
                failedIds.append(componentId);
                ExportItemStatus rejected;  ///< 失败信息随条目传递给界面和机器报告。
                rejected.status = ExportItemStatus::Status::Failed;
                rejected.errorMessage = conflict;
                rejected.diagnostics.append(conflict);
                rejected.endTime = QDateTime::currentDateTime();
                publishItemStatus(componentId, rejected);
                publishEmbeddedModelFailure(componentId, conflict);
                continue;
            }
        }
        const bool hasPrebuiltIr = hasPrebuiltSymbolIr || hasPrebuiltFootprintIr;  ///< 是否已有预构建 IR。

        const bool combinedTarget =  // 是否为需要组合符号和封装输出的目标格式。
            m_options.targetFormat == TargetEdaFormat::Eagle || m_options.targetFormat == TargetEdaFormat::Cadstar ||
            m_options.targetFormat == TargetEdaFormat::Allegro || m_options.targetFormat == TargetEdaFormat::LibrePcb ||
            m_options.targetFormat == TargetEdaFormat::Horizon;
        const bool needsSymbol = combinedTarget && m_options.exportSymbol;  ///< 当前任务是否需要符号数据。
        const bool needsFootprint =
            m_options.exportFootprint || m_options.exportModel3D;  ///< 当前任务是否需要封装数据。
        if (needsSymbol && !data->symbolData() && !hasPrebuiltSymbolIr) {
            if (hasPrebuiltFootprintIr || data->footprintData()) {
                // 纯封装条目在组合库中只贡献封装，不因缺符号失败。
                qWarning() << "FootprintExportStage: Component has footprint but no symbol:" << componentId;
            } else {
                qWarning() << "FootprintExportStage: No symbol data for component:" << componentId;
                failedIds.append(componentId);
                ExportItemStatus status;  ///< 当前元器件的封装数据缺失状态。
                status.status = ExportItemStatus::Status::Failed;
                status.errorMessage = "No symbol data";
                publishItemStatus(componentId, status);
                publishEmbeddedModelFailure(componentId, QStringLiteral("No symbol data"));
                continue;
            }
        }
        const bool hasSymbolIr = hasPrebuiltSymbolIr || (data && data->symbolData());  ///< 是否有符号产物。
        const bool hasFootprintIr = hasPrebuiltFootprintIr || (data && data->footprintData());  ///< 是否有封装产物。
        if (needsFootprint && !hasFootprintIr) {
            if (hasSymbolIr && !combinedTarget) {
                // 独立封装库路径：纯符号条目跳过，由符号阶段负责其产物。
                // 必须发布 Skipped 状态并收敛进度，否则条目停在「导出中」。
                qWarning() << "FootprintExportStage: Skip component without footprint:" << componentId;
                ++skippedCount;
                ExportItemStatus skipStatus;  ///< 当前元器件的跳过状态。
                skipStatus.status = ExportItemStatus::Status::Skipped;
                skipStatus.errorMessage = QStringLiteral("No footprint data; skipped in footprint stage");
                skipStatus.endTime = QDateTime::currentDateTime();
                publishItemStatus(componentId, skipStatus);
                continue;
            }
            if (!hasSymbolIr) {
                qWarning() << "FootprintExportStage: No footprint data for component:" << componentId;
                failedIds.append(componentId);
                ExportItemStatus status;  ///< 当前元器件的封装数据缺失状态。
                status.status = ExportItemStatus::Status::Failed;
                status.errorMessage = "No footprint data";
                publishItemStatus(componentId, status);
                publishEmbeddedModelFailure(componentId, QStringLiteral("No footprint data"));
                continue;
            }
            // 组合库路径：纯符号条目仍进入 componentIrList，避免符号产物丢失。
            qWarning() << "FootprintExportStage: Component has symbol but no footprint (combined target):"
                       << componentId;
        }

        FootprintData footprint;  ///< 当前元器件将要导出的封装副本。
        if (data->footprintData()) {
            footprint = *data->footprintData();
        }
        ExportItemStatus modelStatus;  ///< 仅关联当前器件的嵌入式模型诊断和最终结果。
        bool modelUsedCache = false;  ///< 模型准备是否使用了有效缓存。
        if (needsFootprint && data->footprintData() && m_options.needsEmbeddedModel3DStep()) {
            FootprintModel3DPreparation::prepare(
                footprint, data, componentId, gen, &modelUsedCache, &modelStatus, m_networkClient);
        }

        if (data->footprintData()) {
            const QString name = footprintNames.value(componentId);  ///< 当前封装的最终库名称。
            if (altium && !embedStep) {
                footprint.setModel3D(Model3DData());
            }
            if (!name.isEmpty()) {
                FootprintInfo info = footprint.info();  ///< 含最终库名称的封装元数据。
                info.name = name;
                footprint.setInfo(info);
            }
            if (name.isEmpty() || !footprintIndices.contains(name)) {
                if (!name.isEmpty()) {
                    footprintIndices.insert(name, footprintList.size());
                }
                footprintList.append(footprint);
            } else {
                FootprintData& existing = footprintList[footprintIndices.value(name)];  ///< 已收集的等价封装。
                const QByteArray previous = existing.model3D().step();  ///< 已收集的 STEP 数据。
                const QByteArray current = footprint.model3D().step();  ///< 当前获得的 STEP 数据。
                if (previous.isEmpty() && !current.isEmpty()) {
                    existing = footprint;
                } else if (!previous.isEmpty() && !current.isEmpty() && previous != current) {
                    modelConflict = QStringLiteral("同一 Altium 封装 %1 的 STEP 来源返回了不同内容").arg(name);
                }
            }
        }
        if (combinedTarget && hasSymbolIr) {
            const auto prebuiltIt = m_prebuiltSymbolIrs.constFind(componentId);  ///< 预构建符号 IR 查找结果。
            const auto prebuiltFpIt = m_prebuiltFootprintIrs.constFind(componentId);  ///< 预构建封装 IR 查找结果。
            if (prebuiltIt != m_prebuiltSymbolIrs.constEnd()) {
                // 导入链路已提供 IR，跳过 toSymbolIR，保持源 IR 原样进入导出器。
                symbolList.append(prebuiltIt.value());
                // 组合库双路导出只读 componentIrList，预构建符号也必须构造组合 IR，否则会被导出器丢弃。
                IR::ComponentIR componentIr =
                    m_prebuiltComponents.value(componentId);  ///< 首选显式器件的名称、属性和来源元数据。
                if (componentIr.name.isEmpty())
                    componentIr.name = prebuiltIt.value().name;
                componentIr.symbol = prebuiltIt.value();
                if (prebuiltFpIt != m_prebuiltFootprintIrs.constEnd()) {
                    componentIr.footprint = prebuiltFpIt.value();
                } else if (data->footprintData()) {
                    componentIr.footprint = IR::toFootprintIR(footprint);
                }
                componentIrList.append(componentIr);
            } else {
                // 组合库必须使用完成 STEP 准备后的封装副本，否则模型准备结果会在重新转换组件时丢失。
                IR::ComponentIR componentIr = IR::toComponentIR(*data);  ///< 当前元器件的组合 IR。
                if (data->footprintData())
                    componentIr.footprint = IR::toFootprintIR(footprint);
                componentIrList.append(componentIr);
                symbolList.append(IR::toSymbolIR(*data->symbolData()));
            }
        }
        if (hasPrebuiltFootprintIr) {
            const auto prebuiltFp = m_prebuiltFootprintIrs.constFind(componentId);  ///< 预构建封装 IR。
            if (prebuiltFp != m_prebuiltFootprintIrs.constEnd()) {
                const auto owner = m_prebuiltComponents.constFind(componentId);  ///< 当前器件的来源。
                const auto prior =
                    m_prebuiltComponents.constFind(sourceTasks.value(prebuiltFp->name));  ///< 首个引用该封装的器件。
                if (owner == m_prebuiltComponents.cend() || prior == m_prebuiltComponents.cend() ||
                    !owner->sharesFootprintWith(*prior)) {
                    prebuiltFootprintList.append(prebuiltFp.value());
                    sourceTasks.insert(prebuiltFp->name, componentId);
                }
                // 组合库只读 componentIrList，纯封装条目也必须构造组合 IR。
                if (combinedTarget && !hasSymbolIr) {
                    IR::ComponentIR componentIr;  ///< 纯封装组合 IR。
                    componentIr.name = prebuiltFp.value().name;
                    componentIr.footprint = prebuiltFp.value();
                    componentIrList.append(componentIr);
                }
            }
        }
        collectedIds.append(componentId);
        successCount++;

        ExportItemStatus status;  ///< 当前元器件收集完成状态。
        status.status = ExportItemStatus::Status::InProgress;
        if (data->symbolData())
            status.diagnostics.append(data->symbolData()->validationErrors());
        if (data->footprintData())
            status.diagnostics.append(footprint.validationErrors());
        if (!status.diagnostics.isEmpty())
            qWarning() << "FootprintExportStage: Input diagnostics for" << componentId << status.diagnostics;
        publishItemStatus(componentId, status);

        const bool embedTarget = m_options.targetFormat == TargetEdaFormat::Altium ||
                                 m_options.targetFormat == TargetEdaFormat::Allegro ||
                                 m_options.targetFormat == TargetEdaFormat::LibrePcb ||
                                 m_options.targetFormat == TargetEdaFormat::Horizon;  ///< 是否将模型嵌入库文件。
        if (m_options.exportModel3D && hasPrebuiltFootprintIr) {
            if (hasSelectedLocalModel(*m_prebuiltFootprintIrs.constFind(componentId), m_options)) {
                // 仅记录待发布；Success 在库事务提交后按实际嵌入结果确认。
                modelStatus.status = ExportItemStatus::Status::InProgress;
                modelStatus.usedCachedSource = modelUsedCache;
                embeddedResults.insert(componentId, modelStatus);
            } else {
                modelStatus.status = ExportItemStatus::Status::Skipped;
                modelStatus.errorMessage = QStringLiteral("本地封装没有可用的所选格式模型");
                emit embeddedModel3DStatusChanged(componentId, modelStatus);
            }
        } else if (embedTarget && m_options.exportModel3D && data->footprintData()) {
            if (!footprint.model3D().step().isEmpty()) {
                // 待发布；Success 在库事务提交后确认。
                modelStatus.status = ExportItemStatus::Status::InProgress;
                modelStatus.usedCachedSource = modelUsedCache;
                embeddedResults.insert(componentId, modelStatus);
            } else if (footprint.model3D().uuid().isEmpty() &&
                       (!data->model3DData() || data->model3DData()->uuid().isEmpty())) {
                modelStatus.status = ExportItemStatus::Status::Skipped;
                modelStatus.noModelAvailable = true;
                modelStatus.errorMessage = QStringLiteral("No 3D model");
                emit embeddedModel3DStatusChanged(componentId, modelStatus);
            } else {
                modelStatus.status = ExportItemStatus::Status::Failed;
                modelStatus.errorMessage = m_options.targetFormat == TargetEdaFormat::Allegro
                                               ? QStringLiteral("Allegro Import Package 缺少 STEP 3D 模型")
                                           : m_options.targetFormat == TargetEdaFormat::LibrePcb
                                               ? QStringLiteral("LibrePCB 库缺少 STEP 3D 模型")
                                           : m_options.targetFormat == TargetEdaFormat::Horizon
                                               ? QStringLiteral("Horizon Pool 缺少 STEP 3D 模型")
                                               : QStringLiteral("STEP 3D model was not embedded in PcbLib");
                emit embeddedModel3DStatusChanged(componentId, modelStatus);
            }
        }

        qDebug() << "FootprintExportStage: Collected footprint for" << componentId;
    }

    if (m_cancelled.load() || m_libraryDeadline.hasExpired()) {
        m_isExporting.store(false);
        m_isRunning.store(false);
        emit completed(0, componentIds.size(), 0);
        return;
    }

    if (footprintList.isEmpty() && prebuiltFootprintList.isEmpty() && componentIrList.isEmpty() &&
        symbolList.isEmpty()) {
        qWarning() << "FootprintExportStage: No valid library data to export";
        m_isExporting.store(false);
        m_isRunning.store(false);
        emit completed(0, componentIds.size(), 0);
        return;
    }

    // 标记所有已收集的封装为失败（参照 SymbolExportStage 的 failCollectedSymbols 模式）
    auto failure = ExportItemStatus::Failure::Export;  ///< 在具体失败分支指定分类，不分析原始错误。
    const auto failCollectedFootprints = [this, &failure, &collectedIds, &failedIds, &successCount, &publishItemStatus](
                                             const QString& errorMessage) {
        for (const QString& componentId : collectedIds) {  // 当前已收集元器件编号。
            failedIds.append(componentId);
            ExportItemStatus status;  ///< 当前元器件的最终失败状态。
            status.status = ExportItemStatus::Status::Failed;
            status.errorMessage = errorMessage;
            status.failure = failure;
            status.endTime = QDateTime::currentDateTime();
            publishItemStatus(componentId, status);

            // Altium 的 3D 状态可能已经在收集阶段报告成功，但最终 PcbLib
            // 写入或提交失败时，模型实际上没有进入最终库，必须同步回写失败。
            if ((m_prebuiltFootprintIrs.contains(componentId) || m_options.targetFormat == TargetEdaFormat::Altium ||
                 m_options.targetFormat == TargetEdaFormat::Allegro ||
                 (m_options.targetFormat == TargetEdaFormat::LibrePcb ||
                  m_options.targetFormat == TargetEdaFormat::Horizon)) &&
                m_options.exportModel3D) {
                ExportItemStatus modelStatus;  ///< 当前元器件嵌入式模型的最终失败状态。
                modelStatus.status = ExportItemStatus::Status::Failed;
                modelStatus.errorMessage = m_options.targetFormat == TargetEdaFormat::Allegro
                                               ? QStringLiteral("Allegro Import Package 导出失败，3D 模型未写入最终包")
                                           : m_options.targetFormat == TargetEdaFormat::LibrePcb
                                               ? QStringLiteral("LibrePCB 导出失败，3D 模型未写入最终库")
                                           : m_options.targetFormat == TargetEdaFormat::Horizon
                                               ? QStringLiteral("Horizon Pool 导出失败，3D 模型未写入最终库")
                                               : QStringLiteral("Altium PcbLib 导出失败，3D 模型未写入最终库");
                modelStatus.propagatedFromFootprint = true;
                modelStatus.endTime = status.endTime;
                emit embeddedModel3DStatusChanged(componentId, modelStatus);
            }
        }
        successCount = 0;
    };

    // 统一的中止导出 lambda
    const auto abortExport = [&](const QString& errorMessage) {
        // 有器件时由导出服务记录逐项失败；无器件时保留阶段级错误。
        if (collectedIds.isEmpty())
            emit startFailed({}, errorMessage);
        else
            qWarning() << "FootprintExportStage:" << errorMessage;
        failCollectedFootprints(errorMessage);
        {
            QMutexLocker locker(&m_progressMutex);
            if (!m_progress.diagnostics.contains(errorMessage))
                m_progress.diagnostics.append(errorMessage);
            const ExportTypeProgress progressSnapshot = m_progress;  ///< 记录诊断后的阶段进度快照。
            locker.unlock();
            emit progressChanged(progressSnapshot);
        }
        m_tempManager.rollbackAll();
        m_isExporting.store(false);
        m_isRunning.store(false);
        emit completed(0, failedIds.size(), skippedCount);
    };

    QString libName =
        m_options.libName.isEmpty() ? QStringLiteral("EasyKiConverter") : m_options.libName;  ///< 输出库名称。
    if (m_options.targetFormat == TargetEdaFormat::KiCad && !PathSecurity::isValidPathComponent(libName)) {
        abortExport(QStringLiteral("KiCad: invalid library name [%1]").arg(libName));
        return;
    }
    QString outputDir = m_options.outputPath;  ///< 用户指定的输出目录。
    if (outputDir.isEmpty()) {
        outputDir = QDir::currentPath() + QStringLiteral("/export");
    }

    const QString librePcbRoot =  // 检测到的 LibrePCB 项目根目录。
        m_options.targetFormat == TargetEdaFormat::LibrePcb ? librePcbProjectRoot(outputDir) : QString();
    const bool exportIntoLibrePcbProject = !librePcbRoot.isEmpty();  ///< 是否直接安装到 LibrePCB 项目。
    const QString librePcbWorkspace =
        exportIntoLibrePcbProject ? librePcbWorkspaceRoot(librePcbRoot) : QString();  ///< LibrePCB 工作区根目录。
    const QString librePcbWorkspaceLibrary =  // 工作区本地库目标路径。
        !librePcbWorkspace.isEmpty() ? librePcbWorkspaceLibraryPath(librePcbWorkspace, libName) : QString();
    const QString librePcbProjectLibrary =  // 项目本地库目标路径。
        exportIntoLibrePcbProject ? QDir(librePcbRoot).filePath(QStringLiteral("library")) : QString();
    const QString effectiveOutputDir =
        exportIntoLibrePcbProject ? librePcbProjectLibrary : outputDir;  ///< 实际生成库的目录。
    if (exportIntoLibrePcbProject)
        m_tempManager.setOutputPath(librePcbRoot);

    QDir dir;  ///< 用于创建输出目录的目录对象。
    if (!dir.mkpath(effectiveOutputDir)) {
        failure = ExportItemStatus::Failure::Directory;
        abortExport(QStringLiteral("Failed to create output directory: %1").arg(outputDir));
        return;
    }

    // 创建导出器（提前创建以获取格式自描述信息）
    if (!modelConflict.isEmpty()) {
        abortExport(modelConflict);
        return;
    }

    auto exporter = ExporterFactory::createFootprintExporter(m_options.targetFormat);  ///< 当前目标格式的封装导出器。
    if (!exporter) {
        abortExport(QStringLiteral("Failed to create footprint exporter for target format"));
        return;
    }

    const QString fileExt = exporter->libraryFileExtension();  ///< 导出库文件扩展名。
    const bool isDirOutput = exporter->isDirectoryOutput();  ///< 输出是否为目录库。

    // 根据输出结构类型选择路径
    QString finalPath;  ///< 最终库路径。
    QString tempPath;  ///< 临时库路径。
    if (isDirOutput) {
        finalPath =
            exportIntoLibrePcbProject ? librePcbProjectLibrary : outputDir + QDir::separator() + libName + fileExt;
        tempPath = m_tempManager.createTempDirectoryPath(libName + fileExt);
    } else {
        finalPath = outputDir + QDir::separator() + libName + fileExt;
        tempPath = m_tempManager.createSymbolTempPath(libName, fileExt);
    }
    const bool finalOutputExists = QFileInfo::exists(finalPath);  ///< 最终库是否已存在。

    if (m_options.targetFormat == TargetEdaFormat::KiCad &&
        (QFileInfo(finalPath).isSymLink() || QFileInfo(finalPath).isJunction())) {
        abortExport(QStringLiteral("KiCad: linked library directory %1").arg(finalPath));
        return;
    }
    if (m_options.targetFormat == TargetEdaFormat::Xpedition && (m_options.updateMode || m_options.retryMode)) {
        abortExport(QStringLiteral("Xpedition 封装 ZIP 暂不支持更新或重试模式，请选择覆盖导出"));
        return;
    }
    if (m_options.targetFormat == TargetEdaFormat::Xpedition && QFile::exists(finalPath) &&
        !m_options.overwriteExistingFiles) {
        abortExport(QStringLiteral("Xpedition 封装 ZIP 已存在且当前禁止覆盖: %1").arg(finalPath));
        return;
    }

    if (m_options.targetFormat == TargetEdaFormat::Allegro && (m_options.updateMode || m_options.retryMode)) {
        abortExport(QStringLiteral("Allegro Import Package 不支持更新或重试模式，请选择完整覆盖导出"));
        return;
    }
    if (m_options.targetFormat == TargetEdaFormat::Allegro && QFile::exists(finalPath) &&
        !m_options.overwriteExistingFiles) {
        abortExport(QStringLiteral("Allegro Import Package 已存在且当前禁止覆盖: %1").arg(finalPath));
        return;
    }

    if (m_options.targetFormat == TargetEdaFormat::Pads && (m_options.updateMode || m_options.retryMode)) {
        abortExport(QStringLiteral("PADS ASCII 封装库不支持更新或重试模式，请选择完整覆盖导出"));
        return;
    }
    if (m_options.targetFormat == TargetEdaFormat::Pads && QDir(finalPath).exists() &&
        !m_options.overwriteExistingFiles) {
        abortExport(QStringLiteral("PADS ASCII 封装库已存在且当前禁止覆盖: %1").arg(finalPath));
        return;
    }
    if (m_options.targetFormat == TargetEdaFormat::Eagle && (m_options.updateMode || m_options.retryMode)) {
        abortExport(QStringLiteral("Eagle XML 封装库不支持更新或重试模式，请选择完整覆盖导出"));
        return;
    }
    if (m_options.targetFormat == TargetEdaFormat::Eagle && QFile::exists(finalPath) &&
        !m_options.overwriteExistingFiles) {
        abortExport(QStringLiteral("Eagle XML 封装库已存在且当前禁止覆盖: %1").arg(finalPath));
        return;
    }
    if (m_options.targetFormat == TargetEdaFormat::Pcad && (m_options.updateMode || m_options.retryMode)) {
        abortExport(QStringLiteral("P-CAD ASCII 封装库不支持更新或重试模式，请选择完整覆盖导出"));
        return;
    }
    if (m_options.targetFormat == TargetEdaFormat::Pcad && QFile::exists(finalPath) &&
        !m_options.overwriteExistingFiles) {
        abortExport(QStringLiteral("P-CAD ASCII 封装库已存在且当前禁止覆盖: %1").arg(finalPath));
        return;
    }
    if (m_options.targetFormat == TargetEdaFormat::Cadstar && (m_options.updateMode || m_options.retryMode)) {
        abortExport(QStringLiteral("CADSTAR ASCII 库不支持更新或重试模式，请选择完整覆盖导出"));
        return;
    }
    if (m_options.targetFormat == TargetEdaFormat::Cadstar && QFile::exists(finalPath) &&
        !m_options.overwriteExistingFiles) {
        abortExport(QStringLiteral("CADSTAR ASCII 库已存在且当前禁止覆盖: %1").arg(finalPath));
        return;
    }
    if (m_options.targetFormat == TargetEdaFormat::LibrePcb && (m_options.updateMode || m_options.retryMode)) {
        abortExport(QStringLiteral("LibrePCB 原生库暂不支持更新或重试模式，请选择完整覆盖导出"));
        return;
    }
    if (m_options.targetFormat == TargetEdaFormat::LibrePcb && QDir(finalPath).exists() &&
        !m_options.overwriteExistingFiles) {
        abortExport(QStringLiteral("LibrePCB 原生库已存在且当前禁止覆盖: %1").arg(finalPath));
        return;
    }
    if (exportIntoLibrePcbProject && !librePcbWorkspaceLibrary.isEmpty() && QDir(librePcbWorkspaceLibrary).exists() &&
        !m_options.overwriteExistingFiles) {
        abortExport(QStringLiteral("LibrePCB 工作区库已存在且当前禁止覆盖: %1").arg(librePcbWorkspaceLibrary));
        return;
    }
    if (m_options.targetFormat == TargetEdaFormat::Horizon && QDir(finalPath).exists() &&
        !m_options.overwriteExistingFiles) {
        qInfo() << "FootprintExportStage: Horizon append/update will preserve existing Pool entries:" << finalPath;
    }

    if (tempPath.isEmpty()) {
        abortExport(QStringLiteral("Failed to create temp path"));
        return;
    }

    // 单文件输出且目标库已存在时，先把最终文件复制到临时文件，再在临时文件上执行合并。
    if (!isDirOutput && finalOutputExists &&
        (!m_options.overwriteExistingFiles || m_options.updateMode || m_options.retryMode)) {
        const QString tempDirPath = QFileInfo(tempPath).absolutePath();  ///< 临时库文件所在目录。
        if (!QDir().mkpath(tempDirPath)) {
            abortExport(QStringLiteral("Failed to create temp footprint library directory: %1").arg(tempDirPath));
            return;
        }

        QFile tempFile(tempPath);  ///< 临时封装库文件对象。
        if (tempFile.exists() && !tempFile.remove()) {
            abortExport(QStringLiteral("Failed to remove stale temp footprint library: %1").arg(tempPath));
            return;
        }

        QFile sourceFile(finalPath);  ///< 现有封装库文件对象。
        if (!sourceFile.open(QIODevice::ReadOnly)) {
            if (!QFileInfo::exists(finalPath)) {
                qWarning()
                    << "FootprintExportStage: Existing footprint library disappeared before copy, creating new library:"
                    << finalPath;
            } else {
                abortExport(QStringLiteral("Failed to open existing footprint library for copy: %1").arg(finalPath));
                return;
            }
        } else if (!tempFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            abortExport(QStringLiteral("Failed to create temp footprint library for copy: %1").arg(tempPath));
            return;
        } else {
            constexpr qint64 kChunkSize = 65536;  ///< 分块复制的缓冲区大小。
            char buf[kChunkSize];  ///< 封装库分块复制缓冲区。
            bool copyError = false;  ///< 复制过程中是否发生错误。
            while (!sourceFile.atEnd()) {
                qint64 bytesRead = sourceFile.read(buf, kChunkSize);  ///< 本轮读取的字节数。
                if (bytesRead < 0) {
                    abortExport(QStringLiteral("Failed to read existing footprint library: %1").arg(finalPath));
                    copyError = true;
                    break;
                }
                if (tempFile.write(buf, bytesRead) != bytesRead) {
                    abortExport(QStringLiteral("Failed to write temp footprint library copy: %1").arg(tempPath));
                    copyError = true;
                    break;
                }
            }
            if (copyError) {
                return;
            }
            tempFile.close();
        }
    }

    // KiCad 用户文件可能与封装并存，只替换本次明确请求的条目。
    const bool kicad = m_options.targetFormat == TargetEdaFormat::KiCad;  ///< 是否写入独立封装目录。
    const bool mergePool =
        m_options.targetFormat == TargetEdaFormat::Horizon &&
        (!m_options.overwriteExistingFiles || m_options.updateMode || m_options.retryMode);  ///< 是否保留池内容。
    if (isDirOutput && (kicad || mergePool) && finalOutputExists && !copyDirectoryTree(finalPath, tempPath)) {
        abortExport(QStringLiteral("Failed to preserve existing library directory: %1").arg(finalPath));
        return;
    }

    qDebug() << "FootprintExportStage: Exporting" << footprintList.size() << "footprints to temp:" << tempPath;
    qDebug() << "FootprintExportStage: fileExt:" << fileExt << "isDirOutput:" << isDirOutput;

    QSet<QString> reusedFootprintNames;  ///< 本次保留的 KiCad 封装名称。
    bool exportSuccess = false;  ///< 目标导出器是否成功生成库内容。
    QStringList exporterDiagnostics;  ///< 导出器产生的诊断信息。
    QString libraryDescription = m_options.footprintLibraryDescription;  ///< 封装库描述。
    {
        // 当前目标格式是否优先使用 WRL 模型。
        const bool preferWrl = (m_prebuiltFootprintIrs.isEmpty() || m_options.exportModel3D) &&
                               m_options.needsModel3DWrl() &&
                               m_options.targetFormat != TargetEdaFormat::Altium;  ///< 是否优先导出 WRL 模型。
        const bool exportStep = m_options.needsEmbeddedModel3DStep();  ///< 是否嵌入 STEP 模型。
        QString libraryKeywords = m_options.footprintLibraryKeywords;  ///< 封装库关键词。
        // 转换旧类型列表到 IR 类型
        QList<IR::FootprintComponentIR> irFootprintList;  ///< 转换后的封装 IR 列表。
        irFootprintList.reserve(footprintList.size() + prebuiltFootprintList.size());
        // 两种来源共用暂存快照判断，重试继承原请求的同名文件策略。
        const auto collect = [&](const IR::FootprintComponentIR& footprint) {  // 本次候选封装。
            if (kicad && !m_options.overwriteExistingFiles && !m_options.updateMode &&
                PathSecurity::isValidPathComponent(footprint.name) &&
                QFileInfo(QDir(tempPath).filePath(footprint.name + ".kicad_mod")).isFile()) {
                reusedFootprintNames.insert(footprint.name);
                return;
            }
            irFootprintList.append(footprint);
        };
        for (const auto& prebuilt : prebuiltFootprintList)  // 本地库提供的封装。
            collect(prebuilt);
        for (const FootprintData& fd : footprintList)  // 在线数据转换的封装。
            collect(IR::toFootprintIR(fd));
        const bool combinedTarget =
            m_options.targetFormat == TargetEdaFormat::Eagle || m_options.targetFormat == TargetEdaFormat::Cadstar ||
            m_options.targetFormat == TargetEdaFormat::Allegro || m_options.targetFormat == TargetEdaFormat::LibrePcb ||
            m_options.targetFormat == TargetEdaFormat::Horizon;
        if (combinedTarget && m_options.exportSymbol && m_options.exportFootprint) {
            exportSuccess = exporter->exportComponentLibrary(
                componentIrList, libName, tempPath, m_options.exportModel3D, outputDir);
        } else if (combinedTarget && m_options.exportSymbol) {
            auto* symbolExporter = dynamic_cast<ISymbolExporter*>(exporter.get());  ///< 目标导出器的符号库接口。
            if (!symbolExporter) {
                exporterDiagnostics.append(QStringLiteral("目标格式未提供组合库符号导出器"));
            } else {
                exportSuccess = symbolExporter->exportSymbolLibrary(
                    symbolList, libName, tempPath, false, m_options.updateMode, libraryDescription);
            }
        } else {
            // 已有 Altium 库的部分重试必须保留同批已成功的组件。
            const bool appendMode =
                finalOutputExists && m_options.appendToExistingLibrary();  ///< 是否在已有库上追加内容。
            exportSuccess = exporter->exportFootprintLibrary(
                irFootprintList,
                libName,
                tempPath,
                preferWrl,
                exportStep,
                appendMode,
                m_options.updateMode,
                libraryDescription,
                libraryKeywords,
                m_options.exportModel3DPathMode == ExportOptions::MODEL_3D_PATH_ABSOLUTE,
                outputDir);
        }
        const QStringList exporterReportedDiagnostics = exporter->diagnostics();  ///< 导出器返回的诊断列表。
        for (const QString& diagnostic : exporterReportedDiagnostics) {  // 当前导出诊断。
            if (!exporterDiagnostics.contains(diagnostic))
                exporterDiagnostics.append(diagnostic);
        }
        if (!exporterDiagnostics.isEmpty()) {
            QMutexLocker locker(&m_progressMutex);
            for (const QString& diagnostic : exporterDiagnostics) {  // 当前待发布诊断。
                if (!m_progress.diagnostics.contains(diagnostic))
                    m_progress.diagnostics.append(diagnostic);
            }
            const ExportTypeProgress progressSnapshot = m_progress;  ///< 发布诊断后的进度快照。
            locker.unlock();
            emit progressChanged(progressSnapshot);
        }
        qDebug() << "FootprintExportStage: exportFootprintLibrary result:" << exportSuccess;
    }

    if (m_cancelled.load() || m_libraryDeadline.hasExpired()) {
        abortExport(QStringLiteral("Export cancelled"));
        return;
    }

    if (!exportSuccess) {
        QString errorMessage = QStringLiteral("Failed to export footprint library");  ///< 面向用户的导出失败摘要。
        if (!exporterDiagnostics.isEmpty())
            errorMessage += QStringLiteral(": ") + exporterDiagnostics.join(QStringLiteral("; "));
        failure = ExportItemStatus::Failure::Write;
        abortExport(errorMessage);
        return;
    }

    if (m_options.targetFormat == TargetEdaFormat::Horizon) {
        QStringList horizonDiagnostics;  ///< Horizon Pool 更新诊断。
        if (!HorizonPoolIntegration::updatePool(tempPath, horizonDiagnostics)) {
            abortExport(QStringLiteral("Horizon Pool 官方更新失败，原有库未修改：%1")
                            .arg(horizonDiagnostics.join(QStringLiteral("; "))));
            return;
        }
    }

    QString workspaceTempPath;  ///< LibrePCB 工作区库的临时目录。
    if (exportIntoLibrePcbProject && !librePcbWorkspaceLibrary.isEmpty()) {
        workspaceTempPath = m_tempManager.createTempDirectoryPath(libName + QStringLiteral("-workspace-library"));
        if (workspaceTempPath.isEmpty() || !copyDirectoryTree(tempPath, workspaceTempPath)) {
            abortExport(
                QStringLiteral("LibrePCB 工作区库准备失败，未修改项目或工作区库: %1").arg(librePcbWorkspaceLibrary));
            return;
        }
    } else if (exportIntoLibrePcbProject) {
        qWarning() << "FootprintExportStage: LibrePCB workspace root not found for project:" << librePcbRoot;
    }

    if (exportIntoLibrePcbProject) {
        const QString mergedTempPath =  // LibrePCB 项目库合并后的临时目录。
            m_tempManager.createTempDirectoryPath(libName + QStringLiteral("-project-library"));
        if (mergedTempPath.isEmpty() || !mergeLibrePcbLibrary(tempPath, finalPath, mergedTempPath)) {
            abortExport(QStringLiteral("LibrePCB 项目库合并失败，已保留原项目库: %1").arg(finalPath));
            return;
        }
        tempPath = mergedTempPath;
    }

    // 附件和项目库准备也消耗预算，事务开始后必须由原提交逻辑完整收敛。
    if (m_cancelled.load() || m_libraryDeadline.hasExpired()) {
        abortExport(m_libraryDeadline.hasExpired() ? QStringLiteral("Library deadline exceeded")
                                                   : QStringLiteral("Export cancelled"));
        return;
    }
    // 提交临时文件/目录到最终路径
    bool commitSuccess = false;  ///< 临时输出是否已成功提交到最终路径。
    if (exportIntoLibrePcbProject) {
        QVector<TempFileManager::CommitItem> commitItems;  ///< 待提交的项目库和工作区库事务项。
        commitItems.append({tempPath, finalPath, true});
        if (!workspaceTempPath.isEmpty())
            commitItems.append({workspaceTempPath, librePcbWorkspaceLibrary, true});
        commitSuccess = m_tempManager.commitBatch(commitItems);
    } else if (!isDirOutput) {
        commitSuccess = m_tempManager.commitWithBackup(tempPath, finalPath);
    } else {
        commitSuccess = m_tempManager.commitDirectoryWithBackup(tempPath, finalPath);
    }

    if (commitSuccess) {
        qDebug() << "FootprintExportStage: Successfully exported to:" << finalPath;
        if (!librePcbWorkspaceLibrary.isEmpty())
            qDebug() << "FootprintExportStage: Installed LibrePCB workspace library to:" << librePcbWorkspaceLibrary;
    } else {
        failure = ExportItemStatus::Failure::Commit;
        abortExport(QStringLiteral("Failed to commit temp path"));
        return;
    }

    if (m_options.targetFormat == TargetEdaFormat::Horizon) {
        QStringList horizonDiagnostics;  ///< Horizon Pool 注册诊断。
        if (!HorizonPoolIntegration::registerPool(finalPath, horizonDiagnostics)) {
            abortExport(QStringLiteral("Horizon Pool 已生成，但官方注册失败：%1")
                            .arg(horizonDiagnostics.join(QStringLiteral("; "))));
            return;
        }
        if (!horizonDiagnostics.isEmpty()) {
            QMutexLocker locker(&m_progressMutex);
            for (const QString& diagnostic : std::as_const(horizonDiagnostics)) {
                if (!m_progress.diagnostics.contains(diagnostic))
                    m_progress.diagnostics.append(diagnostic);
            }
            const ExportTypeProgress progressSnapshot = m_progress;  ///< 注册诊断后的进度快照。
            locker.unlock();
            emit progressChanged(progressSnapshot);
            for (const QString& diagnostic : std::as_const(horizonDiagnostics))
                qWarning() << "FootprintExportStage:" << diagnostic;
        }
    }

    // 目录输出模式下注册库（如 KiCad 库表）
    if (isDirOutput && m_options.targetFormat == TargetEdaFormat::KiCad && !libraryDescription.isEmpty()) {
        KiCadLibraryTableManager::registerFootprintLibrary(outputDir, libName, finalPath, libraryDescription);
    }

    // 注意：不在这里清理临时目录，由 ParallelExportService 统一管理

    qDebug() << "FootprintExportStage: Completed. Success:" << successCount << "Failed:" << failedIds.size();

    // 模型已经随封装提交后再发布嵌入结果；Success 仅在库事务成功后确认。
    for (auto it = embeddedResults.cbegin(); it != embeddedResults.cend(); ++it) {
        ExportItemStatus modelStatus = it.value();  ///< 已随库提交的嵌入式模型状态。
        if (m_prebuiltFootprintIrs.contains(it.key()) &&
            reusedFootprintNames.contains(m_prebuiltFootprintIrs.constFind(it.key())->name)) {
            modelStatus.status = ExportItemStatus::Status::Skipped;
            modelStatus.errorMessage = QStringLiteral("已保留原封装，未重新生成模型");
            emit embeddedModel3DStatusChanged(it.key(), modelStatus);
            continue;
        }
        if (exportSuccess) {
            modelStatus.status = ExportItemStatus::Status::Success;
            modelStatus.errorMessage.clear();
        } else {
            modelStatus.status = ExportItemStatus::Status::Failed;
            if (modelStatus.errorMessage.isEmpty())
                modelStatus.errorMessage = QStringLiteral("库导出失败，嵌入式模型未提交");
        }
        modelStatus.filePath = finalPath;
        modelStatus.generatedPaths = {finalPath};
        emit embeddedModel3DStatusChanged(it.key(), modelStatus);
    }

    // 只有事务提交成功后才发布封装成功状态。
    for (const QString& componentId : collectedIds) {
        ExportItemStatus status = getProgress().itemStatus.value(componentId);  ///< 当前元器件的最终状态。
        status.status = ExportItemStatus::Status::Success;
        status.filePath = finalPath;
        QString artifactPath = finalPath;  ///< 保留库路径契约，明细列出实际条目。
        if (kicad && (m_prebuiltFootprintIrs.contains(componentId) || cachedData.value(componentId)->footprintData())) {
            const auto local = m_prebuiltFootprintIrs.constFind(componentId);  ///< 本地条目的最终名称来自 IR。
            const QString name =
                local != m_prebuiltFootprintIrs.constEnd()
                    ? local->name
                    : cachedData.value(componentId)->footprintData()->info().name;  ///< 实际写入的封装名。
            status.reusedOutput = reusedFootprintNames.contains(name);
            artifactPath = QDir(finalPath).filePath(name + ".kicad_mod");
        }
        if (status.reusedOutput)
            status.reusedPaths = {artifactPath};
        else
            status.generatedPaths = {artifactPath};
        status.endTime = QDateTime::currentDateTime();
        publishItemStatus(componentId, status);
    }

    m_isExporting.store(false);
    m_isRunning.store(false);
    emit completed(successCount, failedIds.size(), skippedCount);
}

}  // namespace EasyKiConverter
