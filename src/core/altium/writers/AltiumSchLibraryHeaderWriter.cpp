#include "AltiumSchLibraryHeaderWriter.h"

#include "AltiumSchLibWriter.h"
#include "utils/AltiumBinaryWriter.h"

#include <QByteArray>
#include <QMap>
#include <QRandomGenerator>

#include <algorithm>

namespace EasyKiConverter {

/**
 * @brief 创建 SchLib 文件头写入器。
 * @param owner 所属的 SchLib 主写入器。
 */
AltiumSchLibraryHeaderWriter::AltiumSchLibraryHeaderWriter(AltiumSchLibWriter& owner) : m_owner(owner) {}

/**
 * @brief 写入字体表参数字段。
 * @param params FileHeader 参数字段。
 */
void AltiumSchLibraryHeaderWriter::writeFontTableParams(QMap<QString, QString>& params) const {
    const QList<AltiumModels::FontEntry>& fonts = m_owner.m_fontRegistry.entries();  // 已注册字体表。
    params["FontIdCount"] = QString::number(fonts.size());
    for (int i = 0; i < fonts.size(); ++i) {
        const int index = i + 1;  // Altium 字体表使用的 1-based 索引。
        params[QString("FontName%1").arg(index)] = fonts[i].name;
        params[QString("Size%1").arg(index)] = QString::number(fonts[i].size);
        if (fonts[i].bold)
            params[QString("Bold%1").arg(index)] = "T";
        if (fonts[i].italic)
            params[QString("Italic%1").arg(index)] = "T";
        if (fonts[i].underline)
            params[QString("Underline%1").arg(index)] = "T";
    }
}

/**
 * @brief 写入组件列表参数字段。
 * @param params FileHeader 参数字段。
 * @param entries 合并后的组件头部条目。
 */
void AltiumSchLibraryHeaderWriter::writeComponentListParams(QMap<QString, QString>& params,
                                                            const QList<HeaderEntry>& entries) {
    params["COMPCOUNT"] = QString::number(entries.size());
    for (int i = 0; i < entries.size(); ++i) {
        const HeaderEntry& entry = entries.at(i);  // 当前文件头组件条目。
        params[QString("LIBREF%1").arg(i)] = entry.name;
        params[QString("COMPDESCR%1").arg(i)] = entry.description;
        params[QString("PARTCOUNT%1").arg(i)] = QString::number(entry.partCountValue);
    }
}

/**
 * @brief 追加 FileHeader 尾部的组件数量与名称块。
 * @param writer FileHeader 二进制写入器。
 * @param entries 合并后的组件头部条目。
 */
void AltiumSchLibraryHeaderWriter::writeComponentNameTail(AltiumBinaryWriter& writer,
                                                          const QList<HeaderEntry>& entries) {
    writer.writeInt32(static_cast<int32_t>(entries.size()));
    for (const HeaderEntry& entry : entries)
        writer.writeStringBlock(entry.name);
}

/**
 * @brief 写入 FileHeader 流。
 * @details 头部记录中的组件数量、字体表和记录权重必须与后续 Data 流保持一致。
 * @param ole SchLib 根 OLE 写入器。
 * @param components 待写入文件头的组件列表。
 */
void AltiumSchLibraryHeaderWriter::writeFileHeader(OLECompoundWriter& ole,
                                                   const QList<AltiumSchComponent>& components) {
    QMap<QString, QString> params;  // FileHeader 参数字段。
    params["HEADER"] = "Protel for Windows - Schematic Library Editor Binary File Version 5.0";
    QList<HeaderEntry> entries;  // 由组件模型构造的文件头条目。
    entries.reserve(components.size());
    int totalWeight = 0;  // 所有组件 Data 流的记录权重总和。
    for (const AltiumSchComponent& component : components) {
        const int recordCount = m_owner.componentRecordCount(component);
        totalWeight += recordCount;
        entries.append({component.name, component.description, qMax(1, component.partCount) + 1, recordCount});
    }
    params["WEIGHT"] = QString::number(totalWeight);
    params["MINORVERSION"] = "2";

    QString uid;  // 本次库文件的随机唯一标识。
    for (int i = 0; i < 8; ++i) {
        uid += QChar('A' + QRandomGenerator::global()->bounded(26));
    }
    params["UniqueID"] = uid;

    writeFontTableParams(params);

    params["UseMBCS"] = "T";
    params["IsBOC"] = "T";
    params["SheetStyle"] = "9";
    params["BorderOn"] = "T";
    params["Display_Unit"] = "0";
    params["SYSTEMFONT"] = "1";
    params["SHEETNUMBERSPACESIZE"] = "12";
    params["AREACOLOR"] = "16317695";
    params["SNAPGRIDON"] = "T";
    params["SNAPGRIDSIZE"] = "10";
    params["VISIBLEGRIDON"] = "T";
    params["VISIBLEGRIDSIZE"] = "10";
    writeComponentListParams(params, entries);

    QByteArray headerData;  // FileHeader 流缓冲区。
    AltiumBinaryWriter writer(headerData);  // FileHeader 二进制写入器。
    writer.writeCStringParameterBlockUtf8(params);
    writeComponentNameTail(writer, entries);
    ole.writeStream("FileHeader", headerData);
}

/**
 * @brief 写入追加合并后的 FileHeader 流。
 * @param ole SchLib 根 OLE 写入器。
 * @param preservedParameters 既有库 FileHeader 的参数表。
 * @param entries 合并后的组件头部条目。
 */
void AltiumSchLibraryHeaderWriter::writeMergedFileHeader(OLECompoundWriter& ole,
                                                         const QMap<QString, QString>& preservedParameters,
                                                         const QList<HeaderEntry>& entries) {
    QMap<QString, QString> params = preservedParameters;  // 既有参数原样保留。
    // 移除旧的组件列表字段，按合并结果重写。
    const QStringList stalePrefixes = {
        QStringLiteral("LIBREF"), QStringLiteral("COMPDESCR"), QStringLiteral("PARTCOUNT")};
    for (auto it = params.begin(); it != params.end();) {
        const bool stale = std::any_of(stalePrefixes.cbegin(), stalePrefixes.cend(), [&it](const QString& prefix) {
            return it.key().startsWith(prefix);
        });
        if (stale)
            it = params.erase(it);
        else
            ++it;
    }

    int totalWeight = 0;  // 所有组件 Data 流的记录权重总和。
    for (const HeaderEntry& entry : entries)
        totalWeight += entry.recordCount;
    params["WEIGHT"] = QString::number(totalWeight);

    QString uid;  // 本次库文件的随机唯一标识。
    for (int i = 0; i < 8; ++i) {
        uid += QChar('A' + QRandomGenerator::global()->bounded(26));
    }
    params["UniqueID"] = uid;

    writeFontTableParams(params);
    writeComponentListParams(params, entries);

    QByteArray headerData;  // FileHeader 流缓冲区。
    AltiumBinaryWriter writer(headerData);  // FileHeader 二进制写入器。
    writer.writeCStringParameterBlockUtf8(params);
    writeComponentNameTail(writer, entries);
    ole.writeStream("FileHeader", headerData);
}

/**
 * @brief 写入 SectionKeys 流，仅记录需要名称到存储键映射的组件。
 * @param ole SchLib 根 OLE 写入器。
 * @param components 待写入的组件列表。
 * @param sectionKeys 组件对应的 OLE 存储键列表。
 */
void AltiumSchLibraryHeaderWriter::writeSectionKeys(OLECompoundWriter& ole,
                                                    const QList<AltiumSchComponent>& components,
                                                    const QStringList& sectionKeys) {
    QVector<QPair<QString, QString>> nameKeyPairs;  // 组件名称到存储键的映射。
    nameKeyPairs.reserve(components.size());
    for (int i = 0; i < components.size(); ++i)
        nameKeyPairs.append({components[i].name, sectionKeys[i]});
    writeSectionKeys(ole, nameKeyPairs);
}

/**
 * @brief 按名称到存储键的映射写入 SectionKeys 流。
 * @param ole SchLib 根 OLE 写入器。
 * @param nameKeyPairs 组件名称与 OLE 存储键的映射列表。
 */
void AltiumSchLibraryHeaderWriter::writeSectionKeys(OLECompoundWriter& ole,
                                                    const QVector<QPair<QString, QString>>& nameKeyPairs) {
    QMap<QString, QString> params;  // SectionKeys 参数字段。
    int keyCount = 0;  // 需要记录的名称与存储键映射数量。
    for (const auto& nameKeyPair : nameKeyPairs) {
        if (nameKeyPair.second != nameKeyPair.first) {
            params[QString("LibRef%1").arg(keyCount)] = nameKeyPair.first;
            params[QString("SectionKey%1").arg(keyCount)] = nameKeyPair.second;
            ++keyCount;
        }
    }

    if (keyCount <= 0) {
        return;
    }
    params["KeyCount"] = QString::number(keyCount);
    QByteArray data;  // SectionKeys 流缓冲区。
    AltiumBinaryWriter writer(data);  // SectionKeys 二进制写入器。
    writer.writeCStringParameterBlockUtf8(params);
    ole.writeStream("SectionKeys", data);
}

}  // namespace EasyKiConverter
