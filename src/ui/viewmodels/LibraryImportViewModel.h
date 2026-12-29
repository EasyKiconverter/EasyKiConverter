#pragma once

/**
 * @file LibraryImportViewModel.h
 * @brief 库文件导入视图模型：输入文件 → 导入结果与诊断 → 可导出的符号条目。
 * @details 串联 LibraryImportService 与导出管线的 IR 直通入口；
 *          单文件失败不阻断其他文件，界面保留部分成功语义。
 */

#include "core/ir/FootprintIR.h"
#include "core/ir/SymbolIR.h"
#include "core/parser/ParseDiagnostics.h"
#include "services/ImportEntryIdentity.h"
#include "services/export/PrebuiltSymbolTaskContext.h"

#include <QMap>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QSharedPointer>
#include <QStringList>
#include <QVariantList>

namespace EasyKiConverter {

class ComponentData;
class LibraryImportService;
class ParallelExportService;
class ExportProgressViewModel;

/**
 * @brief 导入符号构造出的导出计划。
 * @details 与 CLI 库转换保持同一构造规则：内部任务 ID 为条目编号，
 *          元数据条目携带原始符号名，目标符号名由预构建 IR 承载。
 */
struct LibraryImportExportPlan {
    QStringList componentIds;  ///< 导出阶段使用的内部任务 ID 列表。
    QMap<QString, IR::SymbolComponentIR> prebuiltIrs;  ///< 内部任务 ID 到预构建符号 IR（目标名）的映射。
    QMap<QString, IR::FootprintComponentIR> prebuiltFootprintIrs;  ///< 内部任务 ID 到预构建封装 IR 的映射。
    QMap<QString, QSharedPointer<ComponentData>> cachedData;  ///< 内部任务 ID 到展示元数据条目的映射。
    QMap<QString, IR::ComponentIR> components;  ///< 按任务保存完整器件。
    QList<ImportEntryRename> renames;  ///< 目标名重命名记录（同名冲突唯一化时产生）。

    /**
     * @brief 判断计划中是否存在可导出条目。
     * @return 存在条目时返回 true。
     */
    bool isEmpty() const {
        return componentIds.isEmpty();
    }

    /**
     * @brief 将计划转换为随任务请求传入的预构建上下文。
     * @return 含预构建符号 IR 与展示元数据的任务上下文。
     */
    PrebuiltSymbolTaskContext prebuiltTaskContext() const {
        PrebuiltSymbolTaskContext context;  ///< 待返回的任务上下文。
        context.symbolIrs = prebuiltIrs;
        context.footprintIrs = prebuiltFootprintIrs;
        context.metadataEntries = cachedData;
        context.componentIrs = components;
        return context;
    }
};

/**
 * @brief 库文件导入视图模型。
 * @details 负责导入流程编排、结果与诊断暴露，以及把选中符号构造为导出计划。
 */
class LibraryImportViewModel : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList importResults READ importResults NOTIFY importCompleted)
    Q_PROPERTY(QVariantList fileResults READ fileResults NOTIFY importCompleted)
    Q_PROPERTY(QVariantList diagnostics READ diagnostics NOTIFY importCompleted)
    Q_PROPERTY(QVariantList renameRecords READ renameRecords NOTIFY importCompleted)
    Q_PROPERTY(int importedSymbolCount READ importedSymbolCount NOTIFY importCompleted)
    Q_PROPERTY(int failedFileCount READ failedFileCount NOTIFY importCompleted)
    Q_PROPERTY(QString statusMessage READ statusMessage NOTIFY importCompleted)
    Q_PROPERTY(int selectedCount READ selectedCount NOTIFY selectionChanged)
    Q_PROPERTY(bool isImporting READ isImporting NOTIFY importStateChanged)

public:
    /**
     * @brief 使用内置导入服务创建视图模型。
     * @param parent Qt 对象父级。
     */
    explicit LibraryImportViewModel(QObject* parent = nullptr);

    /**
     * @brief 使用调用方提供的导入服务创建视图模型（不接管所有权）。
     * @param service 导入服务指针；为空时创建内置服务。
     * @param parent Qt 对象父级。
     */
    explicit LibraryImportViewModel(LibraryImportService* service, QObject* parent = nullptr);

    /**
     * @brief 析构函数，释放自建的导入服务。
     */
    ~LibraryImportViewModel() override;

    /**
     * @brief 设置承接导出的并行导出服务。
     * @param exportService 并行导出服务指针。
     */
    void setExportService(ParallelExportService* exportService);

    /**
     * @brief 设置承接进度展示的导出进度视图模型。
     * @param progressViewModel 导出进度视图模型指针。
     */
    void setExportProgressViewModel(ExportProgressViewModel* progressViewModel);

    /**
     * @brief 返回最近一次导入的符号结果列表。
     * @return 每项含 index、name、sourceFile、selected、diagnostics 字段的列表；
     *          diagnostics 为该符号归属的诊断条目，selected 对含 Error 诊断的符号默认为 false。
     */
    QVariantList importResults() const;

    /**
     * @brief 返回最近一次导入的逐文件结果列表。
     * @return 每项含 filePath、fileName、ok、importerId、symbolCount、errorCount、warningCount 字段的列表。
     */
    QVariantList fileResults() const;

    /**
     * @brief 返回最近一次导入的全部诊断。
     * @return 每项含 severity、filePath、line、entity、message 字段的列表。
     */
    QVariantList diagnostics() const;

    /**
     * @brief 返回最近一次导入的目标名重命名记录。
     * @return 每项含 taskId、originalName、targetName 字段的列表；clearResults 后为空。
     */
    QVariantList renameRecords() const;

    /**
     * @brief 返回导入成功的符号数量。
     */
    int importedSymbolCount() const;

    /**
     * @brief 返回导入失败的文件数量。
     */
    int failedFileCount() const;

    /**
     * @brief 返回面向界面的状态提示文本。
     */
    QString statusMessage() const;

    /**
     * @brief 返回当前选中待导出的符号数量。
     */
    int selectedCount() const;

    /**
     * @brief 返回是否正在导入。
     */
    bool isImporting() const;

    /**
     * @brief 按当前选中集合构造导出计划。
     * @return 条目编号、预构建 IR 与元数据条目映射；与 LibraryConverter 的组件条目构造规则一致。
     */
    LibraryImportExportPlan buildExportPlan() const;

public slots:
    /**
     * @brief 批量导入库文件。
     * @param filePaths 输入文件路径列表（测试可直接注入，不经过文件对话框）。
     */
    Q_INVOKABLE void importFiles(const QStringList& filePaths);

    /**
     * @brief 使用用户选择的本地模型目录导入一批库文件。
     * @param filePaths 符号库、封装文件或封装库目录。
     * @param modelDirectory 模型目录，留空只匹配同级引用。
     */
    Q_INVOKABLE void importWithModels(const QStringList& filePaths, const QString& modelDirectory);

    /**
     * @brief 设置某个导入结果的选中状态。
     * @param index 结果下标。
     * @param selected 是否选中。
     */
    Q_INVOKABLE void setResultSelected(int index, bool selected);

    /**
     * @brief 全选或全不选导入结果。
     * @param selected 是否选中。
     */
    Q_INVOKABLE void selectAllResults(bool selected);

    /**
     * @brief 清空导入结果、诊断与目标名重命名记录。
     */
    Q_INVOKABLE void clearResults();

    /**
     * @brief 将选中符号按 IR 直通构造导出计划并启动导出。
     * @param exportSettingsViewModel ExportSettingsViewModel 实例，用于复用导出目标与输出设置。
     */
    Q_INVOKABLE void startExportSelected(QObject* exportSettingsViewModel);

signals:
    /**
     * @brief 导入完成（含部分成功）。
     */
    void importCompleted();

    /**
     * @brief 导入选中集合变化。
     */
    void selectionChanged();

    /**
     * @brief 导入进行状态变化。
     */
    void importStateChanged();

    /**
     * @brief 请求 QML 打开库文件选择对话框。
     */
    void openImportFileDialogRequested();

private:
    /**
     * @brief 将解析诊断转换为界面条目。
     * @param source 诊断列表。
     * @return 界面诊断条目列表。
     */
    static QVariantList toDiagnosticList(const QList<Parser::ParseDiagnostic>& source);

    LibraryImportService* m_service = nullptr;  ///< 实际使用的导入服务。
    bool m_ownsService = false;  ///< 是否持有导入服务所有权。
    QPointer<ParallelExportService> m_exportService;  ///< 导出服务指针。
    QPointer<ExportProgressViewModel> m_progressViewModel;  ///< 导出进度视图模型指针。

    struct SymbolRow {
        QString taskId;  ///< 导出条目使用的内部任务 ID（大小写稳定且批次内唯一）。
        QString symbolName;  ///< 源符号名（大小写原样，展示元数据使用）。
        QString sourceFile;  ///< 来源文件路径。
        bool selected = true;  ///< 是否选中待导出；含 Error 诊断的符号导入时默认不选中，可手动勾选。
        bool hasSymbolIr = true;  ///< 是否携带真实符号 IR；纯封装行为 false，占位 ir 不得写入符号导出。
        IR::SymbolComponentIR ir;  ///< 预构建符号 IR（name 为批次内唯一目标名）。
    };

    QList<SymbolRow> m_symbolRows;  ///< 最近一次导入的符号行。
    QMap<QString, IR::ComponentIR> m_components;  ///< 仅来源有完整关联的条目。
    QMap<QString, IR::FootprintComponentIR> m_prebuiltFootprints;  ///< 最近一次导入的预构建封装 IR。
    QList<ImportEntryRename> m_renameRecords;  ///< 最近一次导入的目标名重命名记录。
    QVariantList m_importResultsCache;  ///< 界面符号结果缓存。
    QVariantList m_fileResultsCache;  ///< 界面文件结果缓存。
    QVariantList m_diagnosticsCache;  ///< 界面诊断缓存。
    QString m_statusMessage;  ///< 面向界面的状态提示。
    int m_failedFileCount = 0;  ///< 导入失败的文件数量。
    bool m_isImporting = false;  ///< 是否正在导入。
};

}  // namespace EasyKiConverter
