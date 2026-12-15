#ifndef ALTIUMSCHLIBRARYHEADERWRITER_H
#define ALTIUMSCHLIBRARYHEADERWRITER_H

#include "models/AltiumSchComponent.h"

#include <QList>
#include <QMap>
#include <QPair>
#include <QStringList>
#include <QVector>

namespace EasyKiConverter {

class AltiumSchLibWriter;
class OLECompoundWriter;
class AltiumBinaryWriter;

/**
 * @brief 写入 Altium SchLib 的文件级头部流。
 *
 * 该类负责 FileHeader 和可选 SectionKeys 流的参数编码，组件记录和图元
 * 数据仍由 AltiumSchLibWriter 负责，以保持文件级和组件级职责分离。
 * 追加合并复用同一编码：既有组件的头部条目由读取器数据构造，
 * 新增组件由模型构造，字体表与组件列表的写入逻辑保持单一实现。
 */
class AltiumSchLibraryHeaderWriter final {
public:
    /**
     * @brief FileHeader 中的单个组件头部条目
     */
    struct HeaderEntry {
        QString name;  ///< 组件名称。
        QString description;  ///< 组件描述（COMPDESCR）。
        QString partCount = QStringLiteral("2");  ///< 写入 FileHeader 的 PARTCOUNT 值（含公共 Part 0）。
        int recordCount = 0;  ///< 组件 Data 流的记录数，用于累计 WEIGHT。
    };

    /**
     * @brief FileHeader 组件列表字段的拼写
     * @details 追加合并沿用既有库文件的大小写约定（Altium 实际保存为 CompCount、
     *          LibRef0 等混合大小写）；完整重写使用全大写默认拼写。
     */
    struct ComponentListKeys {
        QString countKey = QStringLiteral("COMPCOUNT");  ///< 组件数量字段名。
        QString libRefPrefix = QStringLiteral("LIBREF");  ///< 组件名称列表字段前缀。
        QString compDescrPrefix = QStringLiteral("COMPDESCR");  ///< 组件描述列表字段前缀。
        QString partCountPrefix = QStringLiteral("PARTCOUNT");  ///< 部件数量列表字段前缀。
    };

    /**
     * @brief 创建绑定到 SchLib 主写入器的文件头写入器。
     * @param owner 所属的 SchLib 主写入器。
     */
    explicit AltiumSchLibraryHeaderWriter(AltiumSchLibWriter& owner);

    /**
     * @brief 写入包含字体表、组件列表和记录权重的 FileHeader 流。
     * @param ole SchLib 根 OLE 写入器。
     * @param components 待写入文件头的组件列表。
     */
    void writeFileHeader(OLECompoundWriter& ole, const QList<AltiumSchComponent>& components);

    /**
     * @brief 写入追加合并后的 FileHeader 流。
     * @param ole SchLib 根 OLE 写入器。
     * @param preservedParameters 既有库 FileHeader 的参数表；未覆盖的字段原样保留。
     * @param entries 合并后的组件头部条目（既有组件在前，新增组件在后）。
     * @param writeNameTail 是否写入尾部组件名称块；沿用既有库的结构
     *        （Altium 实际保存没有该块，本写入器生成的库有）。
     * @details 组件列表相关字段（WEIGHT、COMPCOUNT、LIBREF、COMPDESCR、PARTCOUNT、
     *          字体表）按合并结果以既有拼写重写；文件级 UniqueID 与其余字段
     *          原样保留，最大化维持原库形态。
     */
    void writeMergedFileHeader(OLECompoundWriter& ole,
                               const QMap<QString, QString>& preservedParameters,
                               const QList<HeaderEntry>& entries,
                               bool writeNameTail);

    /**
     * @brief 写入组件名称与存储键不一致时需要的 SectionKeys 流。
     * @param ole SchLib 根 OLE 写入器。
     * @param components 待写入的组件列表。
     * @param sectionKeys 组件对应的 OLE 存储键列表。
     */
    void writeSectionKeys(OLECompoundWriter& ole,
                          const QList<AltiumSchComponent>& components,
                          const QStringList& sectionKeys);

    /**
     * @brief 按名称到存储键的映射写入 SectionKeys 流。
     * @param ole SchLib 根 OLE 写入器。
     * @param nameKeyPairs 组件名称与 OLE 存储键的映射列表；键与名称相同的条目不记录。
     */
    void writeSectionKeys(OLECompoundWriter& ole, const QVector<QPair<QString, QString>>& nameKeyPairs);

private:
    /**
     * @brief 写入字体表参数字段。
     * @param params FileHeader 参数字段。
     */
    void writeFontTableParams(QMap<QString, QString>& params) const;

    /**
     * @brief 写入组件列表参数字段（COMPCOUNT、LIBREF、COMPDESCR、PARTCOUNT）。
     * @param params FileHeader 参数字段。
     * @param entries 合并后的组件头部条目。
     * @param keys 字段名拼写（追加合并沿用既有库约定）。
     */
    static void writeComponentListParams(QMap<QString, QString>& params,
                                         const QList<HeaderEntry>& entries,
                                         const ComponentListKeys& keys);

    /**
     * @brief 追加 FileHeader 尾部的组件数量与名称块。
     * @param writer FileHeader 二进制写入器。
     * @param entries 合并后的组件头部条目。
     */
    static void writeComponentNameTail(AltiumBinaryWriter& writer, const QList<HeaderEntry>& entries);

    /**
     * @brief 保存协作者所属的 SchLib 主写入器。
     */
    AltiumSchLibWriter& m_owner;
};

}  // namespace EasyKiConverter

#endif  // ALTIUMSCHLIBRARYHEADERWRITER_H
