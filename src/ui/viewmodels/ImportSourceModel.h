#pragma once

#include <QObject>
#include <QVariantList>

namespace EasyKiConverter {

/**
 * @brief 输入目标模型
 * @details 管理可选输入目标列表、当前选择、文件扩展名过滤与持久化，
 *          供 QML 下拉框使用；风格与 ExportTargetModel 对齐。
 *          在线元件源（如 EasyEDA）不在 ImporterRegistry 中；
 *          文件库源的格式 ID 必须与 ImporterRegistry 注册的导入器 ID 保持一致。
 */
class ImportSourceModel : public QObject {
    Q_OBJECT
    Q_PROPERTY(int currentIndex READ currentIndex WRITE setCurrentIndex NOTIFY currentSourceChanged)
    Q_PROPERTY(QString currentSourceId READ currentSourceId NOTIFY currentSourceChanged)
    Q_PROPERTY(QString currentDisplayName READ currentDisplayName NOTIFY currentSourceChanged)
    Q_PROPERTY(QString currentDescription READ currentDescription NOTIFY currentSourceChanged)
    Q_PROPERTY(QString currentContentKind READ currentContentKind NOTIFY currentSourceChanged)
    Q_PROPERTY(bool showComponentInput READ showComponentInput NOTIFY currentSourceChanged)
    Q_PROPERTY(bool showLibraryImport READ showLibraryImport NOTIFY currentSourceChanged)
    Q_PROPERTY(QStringList nameFilters READ nameFilters NOTIFY currentSourceChanged)
    Q_PROPERTY(QVariantList availableSources READ availableSources NOTIFY availableSourcesChanged)

public:
    /**
     * @brief 创建输入目标模型并载入默认输入格式列表。
     * @param parent Qt 对象父级。
     */
    explicit ImportSourceModel(QObject* parent = nullptr);

    /**
     * @brief 获取当前选中的输入格式索引。
     * @return 当前输入格式在可见列表中的索引。
     */
    int currentIndex() const;

    /**
     * @brief 设置当前选中的输入格式索引。
     * @param index 输入格式列表索引。
     */
    void setCurrentIndex(int index);

    /**
     * @brief 获取当前输入格式 ID。
     * @return 当前输入格式的稳定标识符，无有效选择时返回空字符串。
     */
    QString currentSourceId() const;

    /**
     * @brief 获取当前输入格式显示名称。
     * @return 当前输入格式的显示名称，无有效选择时返回空字符串。
     */
    QString currentDisplayName() const;

    /**
     * @brief 获取当前输入格式的说明文本。
     * @return 面向用户的扩展名等说明，无有效选择时返回空字符串。
     */
    QString currentDescription() const;

    /**
     * @brief 获取当前输入目标的内容类型。
     * @return "component" 表示在线元件源，"library" 表示文件库源，无有效选择时返回空字符串。
     */
    QString currentContentKind() const;

    /**
     * @brief 判断当前输入目标是否展示 EasyEDA 元件输入卡片。
     * @return 仅当内容类型为 component 时返回 true。
     */
    bool showComponentInput() const;

    /**
     * @brief 判断当前输入目标是否展示符号库导入卡片。
     * @return 仅当内容类型为 library 时返回 true。
     */
    bool showLibraryImport() const;

    /**
     * @brief 获取当前输入格式对应的文件对话框过滤器。
     * @return 形如 "*.kicad_sym" 的过滤器列表，供 QML FileDialog 使用。
     */
    QStringList nameFilters() const;

    /**
     * @brief 获取 GUI 可用输入格式列表。
     * @return 供 QML ComboBox 使用的输入格式元数据列表。
     */
    QVariantList availableSources() const;

    /**
     * @brief 载入默认输入格式列表，并按持久化 ID 恢复上次选择。
     */
    void loadSources();

    /**
     * @brief 以显式列表替换可用输入格式（测试或动态注入用）。
     * @param sources 每项含 id、displayName、extensions 字符串列表。
     */
    void setSources(const QVariantList& sources);

signals:
    /**
     * @brief 当前输入格式变更。
     */
    void currentSourceChanged();

    /**
     * @brief 可用输入格式列表变更。
     */
    void availableSourcesChanged();

private:
    /**
     * @brief 输入格式信息结构。
     */
    struct SourceInfo {
        QString id;  ///< 输入目标稳定标识符；文件库源与 ImporterRegistry 一致。
        QString displayName;  ///< 面向用户显示的格式名称。
        QString description;  ///< 扩展名等简短说明。
        QString contentKind;  ///< 内容类型：component（在线元件）或 library（文件库）。
        QStringList extensions;  ///< 可优先用于文件对话框过滤的扩展名列表。
    };

    /**
     * @brief 重建 QML 可用输入格式缓存。
     */
    void rebuildCache();

    /**
     * @brief 按当前语言刷新内置目标的显示名称与说明。
     * @details 不重建列表、不改动注入目标与当前选中 ID。
     */
    void relocalizeSources();

    /**
     * @brief 恢复持久化选择，找不到时回退到第一个可用格式。
     */
    void restorePersistedSelection();

    QList<SourceInfo> m_sources;  ///< 可用输入格式列表。
    QVariantList m_availableSourcesCache;  ///< 可用输入格式缓存（避免每次调用重建）。
    int m_currentIndex = 0;  ///< 当前选中索引。
};

}  // namespace EasyKiConverter
