#include "ImportSourceModel.h"

#include "core/LanguageManager.h"
#include "services/ConfigService.h"

#include <QCoreApplication>

namespace EasyKiConverter {

/**
 * @brief 创建输入目标模型。
 * @param parent Qt 对象父级。
 */
ImportSourceModel::ImportSourceModel(QObject* parent) : QObject(parent) {
    loadSources();
    // 语言切换仅刷新内置目标的显示文本，保留注入目标与当前选中。
    connect(LanguageManager::instance(), &LanguageManager::languageChanged, this, [this]() { relocalizeSources(); });
}

/**
 * @brief 获取当前选中的输入格式索引。
 * @return 当前输入格式在可见列表中的索引。
 */
int ImportSourceModel::currentIndex() const {
    return m_currentIndex;
}

/**
 * @brief 设置当前选中的输入格式索引。
 * @param index 输入格式列表索引。
 */
void ImportSourceModel::setCurrentIndex(int index) {
    if (index < 0 || index >= m_sources.size()) {
        return;
    }
    if (m_currentIndex == index) {
        return;
    }
    m_currentIndex = index;
    // 按稳定输入格式 ID 保存选择，避免列表顺序变化导致恢复错误。
    ConfigService::instance()->setImportSourceFormatId(m_sources.at(index).id);
    emit currentSourceChanged();
}

/**
 * @brief 获取当前输入格式 ID。
 * @return 当前输入格式的稳定标识符，无有效选择时返回空字符串。
 */
QString ImportSourceModel::currentSourceId() const {
    if (m_currentIndex >= 0 && m_currentIndex < m_sources.size()) {
        return m_sources[m_currentIndex].id;
    }
    return QString();
}

/**
 * @brief 获取当前输入格式显示名称。
 * @return 当前输入格式的显示名称，无有效选择时返回空字符串。
 */
QString ImportSourceModel::currentDisplayName() const {
    if (m_currentIndex >= 0 && m_currentIndex < m_sources.size()) {
        return m_sources[m_currentIndex].displayName;
    }
    return QString();
}

/**
 * @brief 获取当前输入格式的说明文本。
 * @return 面向用户的扩展名等说明，无有效选择时返回空字符串。
 */
QString ImportSourceModel::currentDescription() const {
    if (m_currentIndex >= 0 && m_currentIndex < m_sources.size()) {
        return m_sources[m_currentIndex].description;
    }
    return QString();
}

/**
 * @brief 获取当前输入目标的内容类型。
 * @return "component" 表示在线元件源，"library" 表示文件库源，无有效选择时返回空字符串。
 */
QString ImportSourceModel::currentContentKind() const {
    if (m_currentIndex >= 0 && m_currentIndex < m_sources.size()) {
        return m_sources[m_currentIndex].contentKind;
    }
    return QString();
}

/**
 * @brief 判断当前输入目标是否展示 EasyEDA 元件输入卡片。
 * @return 仅当内容类型为 component 时返回 true；library、空串或未知类型均返回 false。
 */
bool ImportSourceModel::showComponentInput() const {
    return currentContentKind() == QLatin1String("component");
}

/**
 * @brief 判断当前输入目标是否展示符号库导入卡片。
 * @return 仅当内容类型为 library 时返回 true；component、空串或未知类型均返回 false。
 */
bool ImportSourceModel::showLibraryImport() const {
    return currentContentKind() == QLatin1String("library");
}

/**
 * @brief 获取当前输入格式对应的文件对话框过滤器。
 * @return 形如 "*.kicad_sym" 的过滤器列表，供 QML FileDialog 使用。
 */
QStringList ImportSourceModel::nameFilters() const {
    if (m_currentIndex < 0 || m_currentIndex >= m_sources.size()) {
        return {};
    }
    QStringList patterns;  ///< 当前格式的扩展名通配模式。
    for (const QString& extension : m_sources.at(m_currentIndex).extensions) {  // 当前扩展名。
        patterns.append(QStringLiteral("*%1").arg(extension));
    }
    if (patterns.isEmpty()) {
        return {};
    }
    return {QStringLiteral("%1 (%2)").arg(m_sources.at(m_currentIndex).displayName, patterns.join(QLatin1Char(' ')))};
}

/**
 * @brief 获取 GUI 可用输入格式列表。
 * @return 供 QML ComboBox 使用的输入格式元数据列表。
 */
QVariantList ImportSourceModel::availableSources() const {
    return m_availableSourcesCache;
}

/**
 * @brief 载入默认输入目标列表，并按持久化 ID 恢复上次选择。
 * @details 覆盖 EasyEDA 在线元件与已挂接解析回调的文件库源；
 *          文件库源 ID 与 ImporterRegistry 注册 ID 一致。
 */
void ImportSourceModel::loadSources() {
    m_sources = {
        {QStringLiteral("easyeda"),
         QCoreApplication::translate("ImportSourceModel", "EasyEDA 元件"),
         QCoreApplication::translate("ImportSourceModel", "LCSC 编号 / BOM 表在线获取"),
         QStringLiteral("component"),
         {}},
        {QStringLiteral("kicad-symbol-lib"),
         QStringLiteral("KiCad Symbol Library"),
         QCoreApplication::translate("ImportSourceModel", ".kicad_sym 符号库文件"),
         QStringLiteral("library"),
         {QStringLiteral(".kicad_sym")}},
        {QStringLiteral("cadstar-ascii"),
         QStringLiteral("CADSTAR ASCII"),
         QCoreApplication::translate("ImportSourceModel", ".cpa 符号与封装库"),
         QStringLiteral("library"),
         {QStringLiteral(".cpa")}},
        {QStringLiteral("pcad-ascii-pcb"),
         QStringLiteral("P-CAD ASCII PCB"),
         QCoreApplication::translate("ImportSourceModel", ".pcb 封装库"),
         QStringLiteral("library"),
         {QStringLiteral(".pcb")}},
        {QStringLiteral("xpedition-symbol"),
         QStringLiteral("Xpedition Symbol"),
         QCoreApplication::translate("ImportSourceModel", ".sym.1 符号库"),
         QStringLiteral("library"),
         {QStringLiteral(".sym.1")}},
        {QStringLiteral("kicad-footprint"),
         QStringLiteral("KiCad Footprint"),
         QCoreApplication::translate("ImportSourceModel", ".kicad_mod 封装文件"),
         QStringLiteral("library"),
         {QStringLiteral(".kicad_mod")}},
        {QStringLiteral("xpedition-hkp"),
         QStringLiteral("Xpedition HKP"),
         QCoreApplication::translate("ImportSourceModel", ".hkp 封装/器件库"),
         QStringLiteral("library"),
         {QStringLiteral(".psk.hkp"), QStringLiteral(".cel.hkp"), QStringLiteral(".pdb.hkp")}},
        {QStringLiteral("altium-schlib"),
         QStringLiteral("Altium SchLib"),
         QCoreApplication::translate("ImportSourceModel", ".SchLib 符号库"),
         QStringLiteral("library"),
         {QStringLiteral(".SchLib")}},
    };
    rebuildCache();
    restorePersistedSelection();
}

/**
 * @brief 按当前语言刷新内置目标的显示名称与说明。
 * @details 不重建列表、不改动注入目标与当前选中 ID；仅更新已知内置 ID 的可翻译文本。
 */
void ImportSourceModel::relocalizeSources() {
    for (SourceInfo& info : m_sources) {  // 当前输入格式信息。
        if (info.id == QLatin1String("easyeda")) {
            info.displayName = QCoreApplication::translate("ImportSourceModel", "EasyEDA 元件");
            info.description = QCoreApplication::translate("ImportSourceModel", "LCSC 编号 / BOM 表在线获取");
        } else if (info.id == QLatin1String("kicad-symbol-lib")) {
            info.displayName = QStringLiteral("KiCad Symbol Library");
            info.description = QCoreApplication::translate("ImportSourceModel", ".kicad_sym 符号库文件");
        } else if (info.id == QLatin1String("cadstar-ascii")) {
            info.displayName = QStringLiteral("CADSTAR ASCII");
            info.description = QCoreApplication::translate("ImportSourceModel", ".cpa 符号与封装库");
        } else if (info.id == QLatin1String("pcad-ascii-pcb")) {
            info.displayName = QStringLiteral("P-CAD ASCII PCB");
            info.description = QCoreApplication::translate("ImportSourceModel", ".pcb 封装库");
        } else if (info.id == QLatin1String("xpedition-symbol")) {
            info.displayName = QStringLiteral("Xpedition Symbol");
            info.description = QCoreApplication::translate("ImportSourceModel", ".sym.1 符号库");
        } else if (info.id == QLatin1String("kicad-footprint")) {
            info.displayName = QStringLiteral("KiCad Footprint");
            info.description = QCoreApplication::translate("ImportSourceModel", ".kicad_mod 封装文件");
        } else if (info.id == QLatin1String("xpedition-hkp")) {
            info.displayName = QStringLiteral("Xpedition HKP");
            info.description = QCoreApplication::translate("ImportSourceModel", ".hkp 封装/器件库");
        } else if (info.id == QLatin1String("altium-schlib")) {
            info.displayName = QStringLiteral("Altium SchLib");
            info.description = QCoreApplication::translate("ImportSourceModel", ".SchLib 符号库");
        }
        // 其余注入目标保留调用方提供的显示文本。
    }
    rebuildCache();
    emit availableSourcesChanged();
    emit currentSourceChanged();
}

/**
 * @brief 以显式列表替换可用输入格式（测试或动态注入用）。
 * @param sources 每项含 id、displayName、extensions 字符串列表。
 * @details contentKind 仅接受 component / library；缺失时按 library 兼容处理，未知值拒绝该条目。
 */
void ImportSourceModel::setSources(const QVariantList& sources) {
    m_sources.clear();
    for (const QVariant& item : sources) {  // 当前输入格式元数据。
        const QVariantMap map = item.toMap();  // 当前输入格式字段映射。
        SourceInfo info;  // 待加入的输入格式信息。
        info.id = map.value(QStringLiteral("id")).toString();
        info.displayName = map.value(QStringLiteral("displayName")).toString();
        info.description = map.value(QStringLiteral("description")).toString();
        info.contentKind = map.value(QStringLiteral("contentKind"), QStringLiteral("library")).toString();
        // 校验内容类型：仅允许 component / library，未知类型拒绝注入。
        if (info.contentKind != QLatin1String("component") && info.contentKind != QLatin1String("library")) {
            continue;
        }
        const QVariantList extensionValues = map.value(QStringLiteral("extensions")).toList();  // 扩展名字段列表。
        for (const QVariant& extension : extensionValues) {  // 当前扩展名。
            info.extensions.append(extension.toString());
        }
        if (info.id.trimmed().isEmpty() || info.displayName.isEmpty()) {
            continue;
        }
        m_sources.append(info);
    }
    rebuildCache();
    restorePersistedSelection();
    emit availableSourcesChanged();
    emit currentSourceChanged();
}

/**
 * @brief 重建 QML 可用输入格式缓存。
 */
void ImportSourceModel::rebuildCache() {
    m_availableSourcesCache.clear();
    for (const SourceInfo& info : m_sources) {  // 当前输入格式信息。
        QVariantMap map;  // 提供给 QML 的当前输入格式元数据。
        map[QStringLiteral("id")] = info.id;
        map[QStringLiteral("displayName")] = info.displayName;
        map[QStringLiteral("description")] = info.description;
        map[QStringLiteral("contentKind")] = info.contentKind;
        QStringList filters;  // 当前格式的文件过滤器列表。
        for (const QString& extension : info.extensions) {  // 当前扩展名。
            filters.append(QStringLiteral("*%1").arg(extension));
        }
        map[QStringLiteral("nameFilters")] = filters;
        m_availableSourcesCache.append(map);
    }
}

/**
 * @brief 恢复持久化选择，找不到时回退到第一个可用格式。
 */
void ImportSourceModel::restorePersistedSelection() {
    const QString savedSourceId = ConfigService::instance()->getImportSourceFormatId();  // 配置中保存的输入格式 ID。
    int restoredIndex = 0;  // 配置中输入格式 ID 对应的可见格式索引。
    for (int i = 0; i < m_sources.size(); ++i) {  // i：当前遍历的输入格式列表索引。
        if (m_sources.at(i).id == savedSourceId) {
            restoredIndex = i;
            break;
        }
    }
    m_currentIndex = restoredIndex;
}

}  // namespace EasyKiConverter
