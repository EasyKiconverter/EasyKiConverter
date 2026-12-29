#include "LibraryImportViewModel.h"

#include "ExportOptionsBuilder.h"
#include "ExportProgressViewModel.h"
#include "ExportSettingsViewModel.h"
#include "models/ComponentData.h"
#include "services/LibraryImportService.h"
#include "services/export/ParallelExportService.h"

#include <QCoreApplication>
#include <QFileInfo>

#include <algorithm>

namespace EasyKiConverter {

namespace {

/**
 * @brief 将诊断严重级别映射为界面使用的稳定字符串。
 * @param severity 诊断严重级别。
 * @return 小写英文级别名。
 */
QString severityToString(Parser::ParseSeverity severity) {
    // 按严重级别返回稳定的界面标识字符串。
    switch (severity) {
        case Parser::ParseSeverity::Error:
            return QStringLiteral("error");
        case Parser::ParseSeverity::Warning:
            return QStringLiteral("warning");
        case Parser::ParseSeverity::Skipped:
            return QStringLiteral("skipped");
        case Parser::ParseSeverity::Info:
        default:
            return QStringLiteral("info");
    }
}

}  // namespace

/**
 * @brief 使用内置导入服务创建视图模型。
 * @param parent Qt 对象父级。
 */
LibraryImportViewModel::LibraryImportViewModel(QObject* parent) : LibraryImportViewModel(nullptr, parent) {}

/**
 * @brief 使用调用方提供的导入服务创建视图模型。
 * @param service 导入服务指针；为空时创建内置服务。
 * @param parent Qt 对象父级。
 */
LibraryImportViewModel::LibraryImportViewModel(LibraryImportService* service, QObject* parent) : QObject(parent) {
    if (service) {
        m_service = service;
        m_ownsService = false;
    } else {
        m_service = new LibraryImportService();
        m_ownsService = true;
    }
}

/**
 * @brief 析构函数，释放自建的导入服务。
 */
LibraryImportViewModel::~LibraryImportViewModel() {
    if (m_ownsService) {
        delete m_service;
        m_service = nullptr;
    }
}

/**
 * @brief 设置承接导出的并行导出服务。
 * @param exportService 并行导出服务指针。
 */
void LibraryImportViewModel::setExportService(ParallelExportService* exportService) {
    m_exportService = exportService;
}

/**
 * @brief 设置承接进度展示的导出进度视图模型。
 * @param progressViewModel 导出进度视图模型指针。
 */
void LibraryImportViewModel::setExportProgressViewModel(ExportProgressViewModel* progressViewModel) {
    m_progressViewModel = progressViewModel;
}

/**
 * @brief 返回最近一次导入的符号结果列表。
 * @return 每项含 index、name、sourceFile、selected、diagnostics 字段的列表；
 *          diagnostics 为该符号归属的诊断条目，selected 对含 Error 诊断的符号默认为 false。
 */
QVariantList LibraryImportViewModel::importResults() const {
    return m_importResultsCache;
}

/**
 * @brief 返回最近一次导入的逐文件结果列表。
 * @return 每项含 filePath、fileName、ok、importerId、symbolCount、errorCount、warningCount 字段的列表。
 */
QVariantList LibraryImportViewModel::fileResults() const {
    return m_fileResultsCache;
}

/**
 * @brief 返回最近一次导入的全部诊断。
 * @return 每项含 severity、filePath、line、entity、message 字段的列表。
 */
QVariantList LibraryImportViewModel::diagnostics() const {
    return m_diagnosticsCache;
}

/**
 * @brief 返回最近一次导入的目标名重命名记录。
 * @return 每项含 taskId、originalName、targetName 字段的列表；clearResults 后为空。
 */
QVariantList LibraryImportViewModel::renameRecords() const {
    QVariantList items;  ///< 界面重命名记录条目列表。
    for (const ImportEntryRename& rename : m_renameRecords) {  // 当前目标名重命名记录。
        QVariantMap item;  ///< 当前重命名记录的界面条目。
        item[QStringLiteral("taskId")] = rename.taskId;
        item[QStringLiteral("originalName")] = rename.originalName;
        item[QStringLiteral("targetName")] = rename.targetName;
        items.append(item);
    }
    return items;
}

/**
 * @brief 返回导入成功的符号数量。
 */
int LibraryImportViewModel::importedSymbolCount() const {
    return static_cast<int>(m_symbolRows.size());
}

/**
 * @brief 返回导入失败的文件数量。
 */
int LibraryImportViewModel::failedFileCount() const {
    return m_failedFileCount;
}

/**
 * @brief 返回面向界面的状态提示文本。
 */
QString LibraryImportViewModel::statusMessage() const {
    return m_statusMessage;
}

/**
 * @brief 返回当前选中待导出的符号数量。
 */
int LibraryImportViewModel::selectedCount() const {
    int count = 0;  ///< 已选中的符号数量。
    for (const SymbolRow& row : m_symbolRows) {  // 当前符号行。
        if (row.selected) {
            ++count;
        }
    }
    return count;
}

/**
 * @brief 返回是否正在导入。
 */
bool LibraryImportViewModel::isImporting() const {
    return m_isImporting;
}

/**
 * @brief 将解析诊断转换为界面条目。
 * @param source 诊断列表。
 * @return 界面诊断条目列表。
 */
QVariantList LibraryImportViewModel::toDiagnosticList(const QList<Parser::ParseDiagnostic>& source) {
    QVariantList items;  ///< 界面诊断条目列表。
    for (const Parser::ParseDiagnostic& diagnostic : source) {  // 当前诊断。
        QVariantMap item;  ///< 当前诊断的界面条目。
        item[QStringLiteral("severity")] = severityToString(diagnostic.severity);
        item[QStringLiteral("filePath")] = diagnostic.filePath;
        item[QStringLiteral("line")] = diagnostic.line;
        item[QStringLiteral("entity")] = diagnostic.entity;
        item[QStringLiteral("message")] = diagnostic.message;
        items.append(item);
    }
    return items;
}

/**
 * @brief 批量导入库文件。
 * @param filePaths 输入文件路径列表（测试可直接注入，不经过文件对话框）。
 */
void LibraryImportViewModel::importFiles(const QStringList& filePaths) {
    importWithModels(filePaths, {});
}

/**
 * @brief 将符号、封装与本地模型快照转换为可选的导出条目。
 * @param filePaths 用户指定的文件及封装目录。
 * @param modelDirectory 用户指定的三维模型目录。
 */
void LibraryImportViewModel::importWithModels(const QStringList& filePaths, const QString& modelDirectory) {
    QStringList normalizedPaths;  ///< 规范化后的输入文件路径。
    for (const QString& path : filePaths) {  // 当前输入路径。
        if (!path.trimmed().isEmpty()) {
            normalizedPaths.append(path.trimmed());
        }
    }
    if (normalizedPaths.isEmpty()) {
        m_statusMessage = QCoreApplication::translate("LibraryImportViewModel", "未指定输入库文件");
        emit importCompleted();
        return;
    }

    m_isImporting = true;
    emit importStateChanged();

    const LibraryImportResult result = m_service->importFiles(normalizedPaths, modelDirectory);  ///< 导入汇总结果。

    m_symbolRows.clear();
    m_prebuiltFootprints.clear();
    m_components.clear();
    m_importResultsCache.clear();
    m_fileResultsCache.clear();
    m_diagnosticsCache.clear();
    m_renameRecords.clear();
    m_failedFileCount = 0;

    ImportEntryIdentityAllocator identityAllocator;  ///< 导入批次条目身份分配器（内部任务 ID 与目标名分轨）。
    int symbolIndex = 0;  ///< 当前符号序号（跨文件累计）。
    // 按文件顺序登记符号行，保持来源文件可追溯且与导入服务输出顺序一致。
    for (const LibraryImportFileResult& fileResult : result.files) {  // 当前文件结果。
        for (const auto& entry : identityAllocator.allocateFile(fileResult)) {  // 一次分配，完整器件不拆为两行。
            const auto& data = entry.content;  ///< 保留实例名称与子对象的关联。
            const auto& identity = entry.identity;  ///< 展示名与内部键分离。
            const auto diagnostic = fileResult.symbolDiagnostics.value(entry.sourceSymbol);  ///< 归属于源符号的诊断。
            SymbolRow row;  ///< 一个可勾选条目。
            row.symbolName = identity.originalName;
            row.ir = data.symbol;
            row.hasSymbolIr = data.hasSymbol();
            row.selected = !diagnostic.hasErrors();
            row.sourceFile = fileResult.filePath;
            row.taskId = identity.taskId;
            m_symbolRows.append(row);
            if (data.hasFootprint())
                m_prebuiltFootprints.insert(row.taskId, data.footprint);
            if (data.hasSymbol() && data.hasFootprint())
                m_components.insert(row.taskId, data);
            QVariantMap item;  ///< 展示类型来自真实子对象，不使用文件扩展名猜测。
            item["index"] = symbolIndex++;
            item["kind"] = data.hasSymbol() ? (data.hasFootprint() ? "component" : "symbol") : "footprint";
            item["modelCount"] = static_cast<int>(std::count_if(data.footprint.models3d.cbegin(),
                                                                data.footprint.models3d.cend(),
                                                                [](const auto& model) { return model.isValid(); }));
            item["name"] = row.symbolName;
            item["componentId"] = row.taskId;
            item["sourceFile"] = row.sourceFile;
            item["selected"] = row.selected;
            item["diagnostics"] = toDiagnosticList(diagnostic.items());
            m_importResultsCache.append(item);
        }

        int errorCount = 0;  ///< 当前文件错误诊断数量。
        int warningCount = 0;  ///< 当前文件警告诊断数量。
        for (const Parser::ParseDiagnostic& diagnostic : fileResult.diagnostics.items()) {  // 当前诊断。
            if (diagnostic.severity == Parser::ParseSeverity::Error) {
                ++errorCount;
            } else if (diagnostic.severity == Parser::ParseSeverity::Warning) {
                ++warningCount;
            }
        }
        if (!fileResult.ok) {
            ++m_failedFileCount;
        }

        QVariantMap fileItem;  ///< 当前文件的界面条目。
        fileItem[QStringLiteral("filePath")] = fileResult.filePath;
        fileItem[QStringLiteral("fileName")] = QFileInfo(fileResult.filePath).fileName();
        fileItem[QStringLiteral("ok")] = fileResult.ok;
        fileItem[QStringLiteral("importerId")] = fileResult.importerId;
        fileItem[QStringLiteral("footprintCount")] = static_cast<int>(fileResult.footprints.size());
        fileItem[QStringLiteral("symbolCount")] = static_cast<int>(fileResult.symbols.size());
        fileItem[QStringLiteral("errorCount")] = errorCount;
        fileItem[QStringLiteral("warningCount")] = warningCount;
        m_fileResultsCache.append(fileItem);
    }

    m_renameRecords = identityAllocator.renames();
    m_diagnosticsCache = toDiagnosticList(result.diagnostics.items());
    for (const auto& rename : m_renameRecords) {  // 每个被调整的名称均可追溯。
        QVariantMap item;  ///< 与原始导入诊断结构一致。
        item["severity"] = "warning";
        item["line"] = 0;
        item["entity"] = rename.originalName;
        item["message"] = QStringLiteral("%1 → %2 (%3)").arg(rename.originalName, rename.targetName, rename.taskId);
        for (const auto& row : m_symbolRows) {  // 根据稳定内部编号恢复来源。
            if (row.taskId == rename.taskId) {
                item["filePath"] = row.sourceFile;
                break;
            }
        }
        m_diagnosticsCache.append(item);
    }

    if (!result.hasSuccessfulImport()) {
        m_statusMessage = QCoreApplication::translate("LibraryImportViewModel", "未导入任何库条目");
    } else if (m_failedFileCount > 0) {
        m_statusMessage = QCoreApplication::translate("LibraryImportViewModel", "导入 %1 个条目（失败文件 %2）")
                              .arg(m_symbolRows.size())
                              .arg(m_failedFileCount);
    } else {
        m_statusMessage =
            QCoreApplication::translate("LibraryImportViewModel", "导入 %1 个条目").arg(m_symbolRows.size());
    }

    m_isImporting = false;
    emit importStateChanged();
    emit importCompleted();
    emit selectionChanged();
}

/**
 * @brief 设置某个导入结果的选中状态。
 * @param index 结果下标。
 * @param selected 是否选中。
 */
void LibraryImportViewModel::setResultSelected(int index, bool selected) {
    if (index < 0 || index >= m_symbolRows.size()) {
        return;
    }
    if (m_symbolRows[index].selected == selected) {
        return;
    }
    m_symbolRows[index].selected = selected;
    QVariantMap updated = m_importResultsCache.at(index).toMap();  ///< 更新后的界面条目。
    updated[QStringLiteral("selected")] = selected;
    m_importResultsCache[index] = updated;
    emit importCompleted();
    emit selectionChanged();
}

/**
 * @brief 全选或全不选导入结果。
 * @param selected 是否选中。
 */
void LibraryImportViewModel::selectAllResults(bool selected) {
    bool changed = false;  ///< 是否发生选中集合变化。
    for (int index = 0; index < m_symbolRows.size(); ++index) {  // 当前符号行下标。
        if (m_symbolRows[index].selected == selected) {
            continue;
        }
        m_symbolRows[index].selected = selected;
        QVariantMap updated = m_importResultsCache.at(index).toMap();  ///< 更新后的界面条目。
        updated[QStringLiteral("selected")] = selected;
        m_importResultsCache[index] = updated;
        changed = true;
    }
    if (changed) {
        emit importCompleted();
        emit selectionChanged();
    }
}

/**
 * @brief 清空导入结果、诊断与目标名重命名记录。
 */
void LibraryImportViewModel::clearResults() {
    m_prebuiltFootprints.clear();
    m_components.clear();
    m_symbolRows.clear();
    m_importResultsCache.clear();
    m_fileResultsCache.clear();
    m_diagnosticsCache.clear();
    m_renameRecords.clear();
    m_failedFileCount = 0;
    m_statusMessage.clear();
    emit importCompleted();
    emit selectionChanged();
}

/**
 * @brief 按当前选中集合构造导出计划。
 * @return 条目编号、预构建 IR 与元数据条目映射；与 LibraryConverter 的组件条目构造规则一致。
 */
LibraryImportExportPlan LibraryImportViewModel::buildExportPlan() const {
    LibraryImportExportPlan plan;  ///< 待返回的导出计划。
    for (const SymbolRow& row : m_symbolRows) {  // 当前符号行。
        if (!row.selected) {
            continue;
        }
        // 条目编号使用导入时分配的内部任务 ID，大小写稳定且批次内唯一。
        const QString taskId = row.taskId;  ///< 当前条目的内部任务 ID。
        if (taskId.isEmpty()) {
            continue;
        }
        auto entry = QSharedPointer<ComponentData>::create();  ///< 仅承载元数据的导出条目。
        entry->setLcscId(taskId);
        // 展示元数据保留原始符号名；目标符号名由预构建 IR 的 name 承载。
        entry->setName(row.symbolName);
        plan.cachedData.insert(taskId, entry);
        // 仅真实符号 IR 进入符号导出；纯封装占位符不得启用符号导出。
        if (row.hasSymbolIr) {
            plan.prebuiltIrs.insert(taskId, row.ir);
        }
        if (m_prebuiltFootprints.contains(taskId)) {
            plan.prebuiltFootprintIrs.insert(taskId, m_prebuiltFootprints.value(taskId));
        }
        if (m_components.contains(taskId))
            plan.components.insert(taskId, m_components.value(taskId));
        plan.componentIds.append(taskId);
    }
    for (const ImportEntryRename& rename : m_renameRecords) {  // 当前目标名重命名记录。
        if (plan.componentIds.contains(rename.taskId)) {
            plan.renames.append(rename);
        }
    }
    return plan;
}

/**
 * @brief 将选中符号按 IR 直通构造导出计划并启动导出。
 * @param exportSettingsViewModel ExportSettingsViewModel 实例，用于复用导出目标与输出设置。
 */
void LibraryImportViewModel::startExportSelected(QObject* exportSettingsViewModel) {
    const LibraryImportExportPlan plan = buildExportPlan();  ///< 本次导出计划。
    if (plan.isEmpty()) {
        m_statusMessage = QCoreApplication::translate("LibraryImportViewModel", "请先选择要导出的条目");
        emit importCompleted();
        return;
    }
    if (!m_exportService || !m_progressViewModel) {
        m_statusMessage = QCoreApplication::translate("LibraryImportViewModel", "导出服务不可用");
        emit importCompleted();
        return;
    }

    const auto* settings = qobject_cast<ExportSettingsViewModel*>(exportSettingsViewModel);  ///< 经类型检查的设置模型。
    ExportOptions options;  ///< 本次导出选项。
    if (settings) {
        options = ExportOptionsBuilder::build(*settings);
    }
    // 有预构建符号时导出符号；有预构建封装时导出封装。
    options.exportSymbol = !plan.prebuiltIrs.isEmpty();
    options.exportFootprint = !plan.prebuiltFootprintIrs.isEmpty();
    // 预构建模型随封装写入，不向在线下载阶段提交本地任务编号。
    const bool embedded = options.targetFormat == TargetEdaFormat::Altium ||
                          options.targetFormat == TargetEdaFormat::Allegro ||
                          options.targetFormat == TargetEdaFormat::LibrePcb ||
                          options.targetFormat == TargetEdaFormat::Horizon;  ///< 仅嵌入型目标需要独立统计。
    options.exportModel3D =
        embedded &&
        std::any_of(plan.prebuiltFootprintIrs.cbegin(), plan.prebuiltFootprintIrs.cend(), [](const auto& fp) {
            return std::any_of(
                fp.models3d.cbegin(), fp.models3d.cend(), [](const auto& model) { return model.hasStepData(); });
        });
    options.exportPreviewImages = false;
    options.exportDatasheet = false;

    // 预构建上下文随任务请求一次性传入；被拒绝的启动不会修改导出服务共享状态。
    m_progressViewModel->startWithOptions(plan.componentIds, options, plan.prebuiltTaskContext());
}

}  // namespace EasyKiConverter
