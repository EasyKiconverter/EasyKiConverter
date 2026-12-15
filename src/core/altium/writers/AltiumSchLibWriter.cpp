#include "AltiumSchLibWriter.h"

#include "AltiumSchComponentRecordWriter.h"
#include "AltiumSchComponentStorageWriter.h"
#include "AltiumSchGeometryValidator.h"
#include "AltiumSchGraphicOrderValidator.h"
#include "AltiumSchImageRecordWriter.h"
#include "AltiumSchImageStorageEncoder.h"
#include "AltiumSchImageStorageWriter.h"
#include "AltiumSchInputValidator.h"
#include "AltiumSchLibraryHeaderWriter.h"
#include "AltiumSchOwnershipValidator.h"
#include "AltiumSchPinRecordWriter.h"
#include "AltiumSchPrimitiveRecordWriter.h"
#include "AltiumSchTextRecordWriter.h"
#include "readers/AltiumSchLibReader.h"
#include "utils/AltiumConstants.h"
#include "utils/AltiumCoord.h"
#include "utils/AltiumWriterUtils.h"

#include <QDebug>
#include <QFile>
#include <QIODevice>
#include <QPair>
#include <QSet>

#include <algorithm>
#include <cmath>

namespace EasyKiConverter {

/**
 * @brief 获取元件的 Section Key（存储键）
 * @details 委托给 AltiumWriterUtils::getSectionKey()
 * @param name 元件名称。
 * @return 可用作 OLE 存储键的名称。
 */
QString AltiumSchLibWriter::getSectionKey(const QString& name) const {
    return AltiumWriterUtils::getSectionKey(name);
}

/**
 * @brief 添加坐标参数（DXP 单位 + 小数部分）
 * @param params 参数映射（输出）。
 * @param key 参数键名。
 * @param raw IR 原始坐标值。
 */
void AltiumSchLibWriter::addCoordParam(QMap<QString, QString>& params, const QString& key, int raw) {
    int16_t dxp = AltiumCoord::toDxpInt(raw);  // DXP 整数坐标部分。
    int32_t frac = AltiumCoord::toDxpFrac(raw);  // DXP 小数坐标部分。
    params[key] = QString::number(dxp);
    if (frac != 0) {
        params[key + "_Frac"] = QString::number(frac);
    }
}

/**
 * @brief 添加颜色参数
 * @details 始终写入 Color，包括 0（黑色）。官方 Altium 库中凡带颜色的记录
 *          无一例外都带 Color 字段（实测 power/Timer_RTC/Transistor_FET 三库
 *          37/37）；缺省该字段时 Altium 按记录类型套默认色（通常是蓝色），
 *          于是源里的黑色图元被画成蓝色或不可见——矩形上曾以点补丁绕过，
 *          现统一在此修复。
 * @param params 参数映射（输出）。
 * @param key 参数键名。
 * @param color 颜色整数值。
 */
void AltiumSchLibWriter::addColorParam(QMap<QString, QString>& params, const QString& key, uint32_t color) {
    params[key] = QString::number(color);
}

/**
 * @brief 生成并添加 UniqueID
 * @param params 参数映射（输出）。
 */
void AltiumSchLibWriter::addUniqueID(QMap<QString, QString>& params) {
    m_uniqueIdCounter++;  // 递增当前库文件的记录唯一标识计数器。
    QString id = QString("%1").arg(m_uniqueIdCounter, 8, 10, QChar('0'));  // 格式化后的八位唯一标识。
    params["UniqueID"] = id;
}

/**
 * @brief 写入 SchLib 文件
 * @param components 元件列表。
 * @param filePath 输出文件路径。
 * @param libraryName 输出库名称。
 * @return 写入成功时返回 true。
 */
bool AltiumSchLibWriter::write(const QList<AltiumSchComponent>& components,
                               const QString& filePath,
                               const QString& libraryName) {
    m_diagnostics.clear();
    if (components.isEmpty()) {
        m_diagnostics.append(QStringLiteral("Altium SchLib 输入组件为空，已拒绝写入"));
        qWarning() << "AltiumSchLibWriter: Refusing to write an empty library";
        return false;
    }
    if (filePath.trimmed().isEmpty()) {
        m_diagnostics.append(QStringLiteral("Altium SchLib 输出路径为空，已拒绝写入"));
        qWarning() << "AltiumSchLibWriter: Refusing to write without an output path";
        return false;
    }
    if (!AltiumSchInputValidator::validate(*this, components)) {
        return false;
    }
    m_fontRegistry.clear();
    m_embeddedImageNames.clear();
    m_uniqueIdCounter = 0;
    m_nextIndexInSheet = 0;
    m_libraryName = libraryName;  // 当前输出库名称，用于生成实现记录中的 PcbLib 引用。

    prepareImageStorageNames(components);

    // 确保有默认字体
    m_fontRegistry.getOrAdd(QStringLiteral("Times New Roman"), 10);
    m_fontRegistry.registerTextFonts(components);

    OLECompoundWriter ole;  // 当前 SchLib 的 OLE 复合文档写入器。
    if (!ole.create()) {
        qWarning() << "AltiumSchLibWriter: Failed to create OLE compound document for" << filePath;
        return false;
    }

    QStringList names;  // 按输入顺序收集的组件名称。
    for (const AltiumSchComponent& component : components) {
        names.append(component.name);
    }
    const QStringList sectionKeys = AltiumWriterUtils::makeUniqueSectionKeys(names);  // 组件唯一 OLE 存储键。

    AltiumSchLibraryHeaderWriter headerWriter(*this);
    headerWriter.writeFileHeader(ole, components);

    headerWriter.writeSectionKeys(ole, components, sectionKeys);

    // 写入每个元件的存储
    for (int i = 0; i < components.size(); ++i) {
        writeComponentStorage(ole, components[i], sectionKeys[i]);
    }

    writeImageStorage(ole, components);

    if (ole.hasError()) {
        qWarning() << "AltiumSchLibWriter: Failed to construct OLE document:" << ole.errorString();
        return false;
    }

    return ole.saveToFile(filePath);
}

/**
 * @brief 兼容旧内部调用入口，并委托文件级头部写入器。
 * @param ole SchLib 根 OLE 写入器。
 * @param components 待写入的组件列表。
 */
void AltiumSchLibWriter::writeFileHeader(OLECompoundWriter& ole, const QList<AltiumSchComponent>& components) {
    AltiumSchLibraryHeaderWriter headerWriter(*this);
    headerWriter.writeFileHeader(ole, components);
}

/**
 * @brief 兼容旧内部调用入口，并委托 SectionKeys 写入器。
 * @param ole SchLib 根 OLE 写入器。
 * @param components 待写入的组件列表。
 * @param sectionKeys 组件对应的 OLE 存储键列表。
 */
void AltiumSchLibWriter::writeSectionKeys(OLECompoundWriter& ole,
                                          const QList<AltiumSchComponent>& components,
                                          const QStringList& sectionKeys) {
    AltiumSchLibraryHeaderWriter headerWriter(*this);
    headerWriter.writeSectionKeys(ole, components, sectionKeys);
}

/**
 * @brief 写入元件存储
 * @param ole SchLib 根 OLE 写入器。
 * @param component 待写入的原理图元件。
 * @param sectionKey 组件对应的 OLE 存储键。
 */
void AltiumSchLibWriter::writeComponentStorage(OLECompoundWriter& ole,
                                               const AltiumSchComponent& component,
                                               const QString& sectionKey) {
    AltiumSchComponentStorageWriter componentStorageWriter(*this);
    componentStorageWriter.write(ole, component, sectionKey);
}

/**
 * @brief 委托独立校验器检查组件的几何字段和图元编码约束。
 * @param component 待校验的原理图元件。
 * @return 几何数据有效时返回 true。
 */
bool AltiumSchLibWriter::validateGeometry(const AltiumSchComponent& component) {
    return AltiumSchGeometryValidator::validate(*this, component);
}

/**
 * @brief 校验所有图元和参数记录的 OWNERPARTID 是否落在组件部件范围内。
 * @param component 待校验的原理图元件。
 * @return 部件归属有效时返回 true。
 */
bool AltiumSchLibWriter::validatePartOwnership(const AltiumSchComponent& component) {
    return AltiumSchOwnershipValidator::validate(*this, component);
}

/**
 * @brief 写入元件记录 (RECORD=1)
 * @param writer 目标二进制写入器。
 * @param component 原理图元件模型。
 */
void AltiumSchLibWriter::writeComponentRecord(AltiumBinaryWriter& writer, const AltiumSchComponent& component) {
    QMap<QString, QString> params;  // 当前组件的 RECORD=1 参数。
    params["RECORD"] = "1";
    params["LibReference"] = component.name;

    if (!component.description.isEmpty()) {
        params["ComponentDescription"] = component.description;
    }

    params["PartCount"] = QString::number(qMax(1, component.partCount) + 1);
    params["DisplayModeCount"] = "1";
    params["IndexInSheet"] = "-1";
    params["OwnerPartId"] = "-1";
    params["CurrentPartId"] = "1";
    params["LibraryPath"] = "*";
    params["SourceLibraryName"] = "*";
    params["SheetPartFileName"] = "*";
    params["TargetFileName"] = "*";
    params["ALLPINCOUNT"] = QString::number(component.pins.size());
    if (!component.aliases.isEmpty())
        params["Aliases"] = component.aliases.join(",");

    addUniqueID(params);
    writer.writeCStringParameterBlockUtf8(params);
}

/**
 * @brief 写入引脚记录 (RECORD=2, 二进制格式)
 * @param writer 目标二进制写入器。
 * @param pin 引脚模型。
 */
void AltiumSchLibWriter::writePinRecord(AltiumBinaryWriter& writer, const AltiumSchPin& pin) {
    AltiumSchPinRecordWriter pinWriter(*this);
    pinWriter.write(writer, pin);
}

/**
 * @brief 写入矩形记录 (RECORD=14)
 * @param writer 目标二进制写入器。
 * @param rect 矩形模型。
 */
void AltiumSchLibWriter::writeRectangleRecord(AltiumBinaryWriter& writer, const AltiumSchRectangle& rect) {
    AltiumSchPrimitiveRecordWriter primitiveWriter(*this);
    primitiveWriter.writeRectangle(writer, rect);
}

/**
 * @brief 写入圆角矩形记录 (RECORD=10)
 * @param writer 目标二进制写入器。
 * @param rect 圆角矩形模型。
 */
void AltiumSchLibWriter::writeRoundRectangleRecord(AltiumBinaryWriter& writer, const AltiumSchRoundRectangle& rect) {
    AltiumSchPrimitiveRecordWriter primitiveWriter(*this);
    primitiveWriter.writeRoundRectangle(writer, rect);
}

/**
 * @brief 写入线段记录 (RECORD=13)
 * @param writer 目标二进制写入器。
 * @param line 线段模型。
 */
void AltiumSchLibWriter::writeLineRecord(AltiumBinaryWriter& writer, const AltiumSchLine& line) {
    AltiumSchPrimitiveRecordWriter primitiveWriter(*this);
    primitiveWriter.writeLine(writer, line);
}

/**
 * @brief 写入弧线记录 (RECORD=12)
 * @param writer 目标二进制写入器。
 * @param arc 圆弧模型。
 */
void AltiumSchLibWriter::writeArcRecord(AltiumBinaryWriter& writer, const AltiumSchArc& arc) {
    AltiumSchPrimitiveRecordWriter primitiveWriter(*this);
    primitiveWriter.writeArc(writer, arc);
}

/**
 * @brief 写入多边形记录 (RECORD=7)
 * @param writer 目标二进制写入器。
 * @param polygon 多边形模型。
 */
void AltiumSchLibWriter::writePolygonRecord(AltiumBinaryWriter& writer, const AltiumSchPolygon& polygon) {
    AltiumSchPrimitiveRecordWriter primitiveWriter(*this);
    primitiveWriter.writePolygon(writer, polygon);
}

/**
 * @brief 写入椭圆记录 (RECORD=8)
 * @param writer 目标二进制写入器。
 * @param ellipse 椭圆模型。
 */
void AltiumSchLibWriter::writeEllipseRecord(AltiumBinaryWriter& writer, const AltiumSchEllipse& ellipse) {
    AltiumSchPrimitiveRecordWriter primitiveWriter(*this);
    primitiveWriter.writeEllipse(writer, ellipse);
}

/**
 * @brief 写入扇形记录 (RECORD=9)
 * @param writer 目标二进制写入器。
 * @param pie 扇形模型。
 */
void AltiumSchLibWriter::writePieRecord(AltiumBinaryWriter& writer, const AltiumSchPie& pie) {
    AltiumSchPrimitiveRecordWriter primitiveWriter(*this);
    primitiveWriter.writePie(writer, pie);
}

/**
 * @brief 写入椭圆弧记录 (RECORD=11)
 * @param writer 目标二进制写入器。
 * @param arc 椭圆弧模型。
 */
void AltiumSchLibWriter::writeEllipticalArcRecord(AltiumBinaryWriter& writer, const AltiumSchEllipticalArc& arc) {
    AltiumSchPrimitiveRecordWriter primitiveWriter(*this);
    primitiveWriter.writeEllipticalArc(writer, arc);
}

/**
 * @brief 写入折线记录 (RECORD=6)
 * @param writer 目标二进制写入器。
 * @param polyline 折线模型。
 */
void AltiumSchLibWriter::writePolylineRecord(AltiumBinaryWriter& writer, const AltiumSchPolyline& polyline) {
    AltiumSchPrimitiveRecordWriter primitiveWriter(*this);
    primitiveWriter.writePolyline(writer, polyline);
}

/**
 * @brief 写入路径记录（委托给折线记录）
 * @param writer 二进制写入器。
 * @param path 路径数据。
 */
void AltiumSchLibWriter::writePathRecord(AltiumBinaryWriter& writer, const AltiumSchPath& path) {
    AltiumSchPrimitiveRecordWriter primitiveWriter(*this);
    primitiveWriter.writePath(writer, path);
}

/**
 * @brief 写入三次 Bézier 曲线记录 (RECORD=5)
 * @param writer 目标二进制写入器。
 * @param bezier Bézier 曲线模型。
 */
void AltiumSchLibWriter::writeBezierRecord(AltiumBinaryWriter& writer, const AltiumSchBezier& bezier) {
    AltiumSchPrimitiveRecordWriter primitiveWriter(*this);
    primitiveWriter.writeBezier(writer, bezier);
}

/**
 * @brief 写入 IEEE 图形记录 (RECORD=3)
 * @param writer 目标二进制写入器。
 * @param ieee IEEE 图形模型。
 */
void AltiumSchLibWriter::writeIeeeRecord(AltiumBinaryWriter& writer, const AltiumSchIeee& ieee) {
    AltiumSchPrimitiveRecordWriter primitiveWriter(*this);
    primitiveWriter.writeIeee(writer, ieee);
}

/**
 * @brief 将文本记录委托给专用协作者，保持写入器对外行为不变。
 * @param writer 目标二进制写入器。
 * @param text 文本模型。
 */
void AltiumSchLibWriter::writeTextRecord(AltiumBinaryWriter& writer, const AltiumSchText& text) {
    AltiumSchTextRecordWriter textWriter(*this);
    textWriter.writeText(writer, text);
}

/**
 * @brief 将文本框记录委托给专用协作者，保持写入器对外行为不变。
 * @param writer 目标二进制写入器。
 * @param frame 文本框模型。
 */
void AltiumSchLibWriter::writeTextFrameRecord(AltiumBinaryWriter& writer, const AltiumSchTextFrame& frame) {
    AltiumSchTextRecordWriter textWriter(*this);
    textWriter.writeTextFrame(writer, frame);
}

/**
 * @brief 将图片记录委托给专用协作者，保持主写入器的状态边界不变。
 * @param writer 目标二进制写入器。
 * @param image 图片模型。
 */
void AltiumSchLibWriter::writeImageRecord(AltiumBinaryWriter& writer, const AltiumSchImage& image) {
    AltiumSchImageRecordWriter imageWriter(*this);
    imageWriter.write(writer, image);
}

/**
 * @brief 为嵌入图片生成稳定且唯一的 Storage 文件名。
 * @details Altium 的 Storage 以文件名关联图片记录；重复名称会导致多个图元指向同一条目。
 * @param components 待处理的组件列表。
 */
void AltiumSchLibWriter::prepareImageStorageNames(const QList<AltiumSchComponent>& components,
                                                  const QStringList& reservedImageNames) {
    AltiumSchImageStorageWriter imageStorageWriter(*this);
    imageStorageWriter.prepareNames(components, reservedImageNames);
}

/**
 * @brief 向已有 SchLib 文件追加新组件。
 * @param filePath 已有 SchLib 文件路径。
 * @param newComponents 待追加的新组件列表。
 * @param libraryName 库名称。
 * @return 是否成功。
 */
bool AltiumSchLibWriter::writeAppending(const QString& filePath,
                                        const QList<AltiumSchComponent>& newComponents,
                                        const QString& libraryName) {
    m_diagnostics.clear();
    if (filePath.trimmed().isEmpty()) {
        m_diagnostics.append(QStringLiteral("Altium SchLib 追加写入的输出路径为空，已拒绝"));
        qWarning() << "AltiumSchLibWriter: Refusing to append without an output path";
        return false;
    }
    // 追加只面向既有库：目标文件不存在属于调用方错误，显式拒绝而不是静默成功。
    if (!QFile::exists(filePath)) {
        m_diagnostics.append(QStringLiteral("Altium SchLib 追加写入失败，目标文件不存在: %1").arg(filePath));
        qWarning() << "AltiumSchLibWriter: Refusing to append to a missing library file:" << filePath;
        return false;
    }
    if (newComponents.isEmpty()) {
        m_diagnostics.append(QStringLiteral("Altium SchLib 追加写入的组件列表为空，无需追加"));
        return true;
    }

    // 读取既有库：组件目录、FileHeader 参数、字体表、图片 Storage 和每个组件的原始 Data 流。
    AltiumSchLibReader reader;
    if (!reader.open(filePath)) {
        m_diagnostics.append(
            QStringLiteral("Altium SchLib 追加写入失败，无法读取既有库 %1: %2").arg(filePath, reader.errorString()));
        qWarning() << "AltiumSchLibWriter: Failed to read existing library for append:" << reader.errorString();
        return false;
    }
    const QVector<AltiumSchLibReader::ComponentInfo> existingComponents = reader.components();
    const QMap<QString, QString> headerParameters = reader.headerParameters();

    // 按名称过滤新组件：与既有组件同名（不区分大小写）的跳过，保留手工修改。
    QSet<QString> existingNamesFolded;
    for (const auto& existing : existingComponents)
        existingNamesFolded.insert(existing.name.toCaseFolded());
    QList<AltiumSchComponent> componentsToAdd;
    QStringList skippedNames;
    for (const AltiumSchComponent& component : newComponents) {
        if (existingNamesFolded.contains(component.name.toCaseFolded()))
            skippedNames.append(component.name);
        else
            componentsToAdd.append(component);
    }
    if (componentsToAdd.isEmpty()) {
        m_diagnostics.append(
            QStringLiteral("Altium SchLib 追加写入：新增 0 个组件，跳过 %1 个已存在组件（%2），文件未修改")
                .arg(skippedNames.size())
                .arg(skippedNames.join(QStringLiteral(", "))));
        return true;
    }
    if (!AltiumSchInputValidator::validate(*this, componentsToAdd))
        return false;

    // 从同一份快照读取组件记录和扩展流，避免重复打开文件。
    const auto& source = reader.sourceDocument();  ///< 原库的只读快照。
    if (!source.canRebuildDirectory()) {
        m_diagnostics.append(QStringLiteral("SchLib 含无法安全重建的 OLE 目录项或扩展元数据，已保留原库"));
        return false;
    }
    QList<AltiumSchLibraryHeaderWriter::HeaderEntry> headerEntries;
    headerEntries.reserve(existingComponents.size());
    int maxUniqueId = 0;
    for (int i = 0; i < existingComponents.size(); ++i) {
        const auto& existing = existingComponents.at(i);
        QVector<AltiumSchLibReader::Record> records;
        if (!reader.readComponentRecords(i, &records)) {
            m_diagnostics.append(QStringLiteral("Altium SchLib 追加写入失败，无法解析组件 %1 的记录: %2")
                                     .arg(existing.name, reader.errorString()));
            return false;
        }
        for (const auto& record : records) {
            // Altium 实际保存可能把键写成全大写 UNIQUEID，按大小写不敏感读取。
            const QString uniqueIdText =
                AltiumWriterUtils::parameterValueIgnoreCase(record.parameters, QStringLiteral("UniqueID"));
            bool ok = false;
            const int uniqueId = uniqueIdText.toInt(&ok);
            if (ok && uniqueId > maxUniqueId)
                maxUniqueId = uniqueId;
        }
        // 头部字段按大小写折叠读取并原样保留字符串：Altium 实际保存的拼写为
        // PartCount0 等混合大小写，描述可能含换行等非 ASCII 内容，不做整数往返。
        const QString partCountText =
            AltiumWriterUtils::parameterValueIgnoreCase(headerParameters, QStringLiteral("PARTCOUNT%1").arg(i));
        headerEntries.append(
            {existing.name,
             AltiumWriterUtils::parameterValueIgnoreCase(headerParameters, QStringLiteral("COMPDESCR%1").arg(i)),
             partCountText.isEmpty() ? QStringLiteral("2") : partCountText,
             static_cast<int>(records.size())});
    }

    // 初始化写入器状态：既有字体逐条原样入座（不去重，重复项也保留，
    // 避免既有组件记录引用的 FontID 越界或错位），UniqueID 计数器避开既有值。
    m_fontRegistry.clear();
    for (const auto& font : reader.fonts())
        m_fontRegistry.addEntry(font.name, font.size, font.bold, font.italic, font.underline);
    m_uniqueIdCounter = maxUniqueId;
    m_nextIndexInSheet = 0;
    m_libraryName = libraryName;
    m_embeddedImageNames.clear();

    // 既有图片条目原样保留；新组件的图片名避开既有 Storage 名。
    QVector<AltiumSchLibReader::ImageStorageEntry> existingImages;
    if (!reader.readImageStorage(&existingImages)) {
        m_diagnostics.append(
            QStringLiteral("Altium SchLib 追加写入失败，无法读取既有图片 Storage: %1").arg(reader.errorString()));
        return false;
    }
    QStringList existingImageNames;
    for (const auto& image : existingImages)
        existingImageNames.append(image.name);
    prepareImageStorageNames(componentsToAdd, existingImageNames);
    m_fontRegistry.registerTextFonts(componentsToAdd);

    // 既有组件的存储键原样保留；新组件的存储键避开既有键。
    QStringList existingKeys;
    QStringList newNames;
    // 根级扩展流和未登记的目录也占用存储键。
    for (const auto& path : source.storagePaths()) {  // 原始目录路径。
        if (!path.contains('/'))
            existingKeys.append(path);
    }
    for (const auto& path : source.streamPaths()) {  // 原始流路径。
        if (!path.contains('/'))
            existingKeys.append(path);
    }
    for (const auto& component : componentsToAdd)
        newNames.append(component.name);
    const QStringList newKeys = AltiumWriterUtils::makeUniqueSectionKeys(newNames, existingKeys);

    for (const auto& component : componentsToAdd) {
        headerEntries.append({component.name,
                              component.description,
                              QString::number(qMax(1, component.partCount) + 1),
                              componentRecordCount(component)});
    }

    OLECompoundWriter ole;
    if (!ole.create()) {
        m_diagnostics.append(QStringLiteral("Altium SchLib 追加写入失败，无法创建 OLE 文档: %1").arg(filePath));
        qWarning() << "AltiumSchLibWriter: Failed to create OLE document for append:" << filePath;
        return false;
    }

    AltiumSchLibraryHeaderWriter headerWriter(*this);
    headerWriter.writeMergedFileHeader(ole, headerParameters, headerEntries, reader.headerHasNameTail());

    QVector<QPair<QString, QString>> sectionKeyPairs;
    sectionKeyPairs.reserve(existingComponents.size() + componentsToAdd.size());
    for (const auto& existing : existingComponents)
        sectionKeyPairs.append({existing.name, existing.sectionKey});
    for (int i = 0; i < componentsToAdd.size(); ++i)
        sectionKeyPairs.append({componentsToAdd[i].name, newKeys.at(i)});
    headerWriter.writeSectionKeys(ole, sectionKeyPairs);

    // 保留所有目录及非重建流，包括未登记目录、空目录和组件嵌套扩展。
    const auto newImages =
        AltiumSchImageStorageEncoder::collectEntries(componentsToAdd, m_embeddedImageNames);  ///< 本次需要合并的图片。
    if (!ole.setStorageTimes(QString(), source.storageTimes(QString()))) {
        m_diagnostics.append(ole.errorString());
        return false;
    }
    for (const QString& path : source.storagePaths()) {  // 父目录先于子目录创建。
        const int slash = path.lastIndexOf('/');  ///< 父路径分隔符。
        if (!ole.addStorage(slash < 0 ? QString() : path.left(slash), path.mid(slash + 1)) ||
            !ole.setStorageTimes(path, source.storageTimes(path))) {
            m_diagnostics.append(QStringLiteral("SchLib 无法保留目录 %1: %2").arg(path, ole.errorString()));
            return false;
        }
    }
    for (const QString& path : source.streamPaths()) {  // 待逐字节保留的流。
        if (path == QStringLiteral("FileHeader") || path == QStringLiteral("SectionKeys") ||
            (!newImages.isEmpty() && path == QStringLiteral("Storage")))
            continue;
        const int slash = path.lastIndexOf('/');  ///< 流名称前的路径分隔符。
        QByteArray data;  ///< 原始流内容。
        if (!source.readStream(path, &data) ||
            !ole.writeStream(slash < 0 ? QString() : path.left(slash), path.mid(slash + 1), data)) {
            m_diagnostics.append(QStringLiteral("SchLib 无法保留流 %1: %2").arg(path, ole.errorString()));
            return false;
        }
    }
    for (int i = 0; i < componentsToAdd.size(); ++i)
        writeComponentStorage(ole, componentsToAdd.at(i), newKeys.at(i));

    if (!newImages.isEmpty()) {
        QList<AltiumSchImageStorageEncoder::StorageImageEntry> mergedImages;
        mergedImages.reserve(existingImages.size() + newImages.size());
        for (const auto& image : existingImages)
            mergedImages.append({image.name, image.compressedData});
        mergedImages.append(newImages);
        AltiumSchImageStorageWriter imageStorageWriter(*this);
        imageStorageWriter.write(ole, mergedImages);
    }

    if (ole.hasError()) {
        m_diagnostics.append(QStringLiteral("Altium SchLib 追加写入失败，OLE 文档构建错误: %1").arg(ole.errorString()));
        qWarning() << "AltiumSchLibWriter: Failed to construct OLE document for append:" << ole.errorString();
        return false;
    }
    if (!ole.saveToFile(filePath)) {
        m_diagnostics.append(QStringLiteral("Altium SchLib 追加写入失败，无法保存文件: %1").arg(filePath));
        qWarning() << "AltiumSchLibWriter: Failed to save appended library:" << filePath;
        return false;
    }
    m_diagnostics.append(QStringLiteral("Altium SchLib 追加完成：新增 %1 个组件，跳过 %2 个已存在组件")
                             .arg(componentsToAdd.size())
                             .arg(skippedNames.size()));
    return true;
}

/**
 * @brief 写入 SchLib 根 /Storage 图片流
 * @details 图片内容使用 Qt zlib 压缩结果（去除 qCompress 的四字节长度头），
 *          并按 Altium 的 D0 标记和 Pascal 文件名组织条目。
 * @param ole SchLib 根 OLE 写入器。
 * @param components 待写入嵌入图片的组件列表。
 */
void AltiumSchLibWriter::writeImageStorage(OLECompoundWriter& ole, const QList<AltiumSchComponent>& components) {
    AltiumSchImageStorageWriter imageStorageWriter(*this);
    imageStorageWriter.write(ole, components);
}

/**
 * @brief 写入元件参数记录（Designator、Value 和自定义参数）
 * @param writer 二进制写入器
 * @param component 元件数据
 */
void AltiumSchLibWriter::writeComponentParameterRecords(AltiumBinaryWriter& writer,
                                                        const AltiumSchComponent& component) {
    AltiumSchComponentRecordWriter recordWriter(*this);
    recordWriter.writeParameters(writer, component);
}

/**
 * @brief 写入实现记录 (RECORD=44-48)
 * @param writer 目标二进制写入器。
 * @param component 原理图元件模型。
 */
void AltiumSchLibWriter::writeImplementationRecords(AltiumBinaryWriter& writer, const AltiumSchComponent& component) {
    AltiumSchComponentRecordWriter recordWriter(*this);
    recordWriter.writeImplementations(writer, component);
}

/**
 * @brief 计算元件的记录总数（用于 FileHeader WEIGHT 字段）
 * @param component 元件数据
 * @return 记录数（含元件记录、图元、参数和实现记录）
 */
int AltiumSchLibWriter::componentRecordCount(const AltiumSchComponent& component) const {
    int validBezierCount = 0;  // 具有四个控制点、可写出的 Bezier 数量。
    for (const AltiumSchBezier& bezier : component.beziers) {
        if (bezier.controlPoints.size() == 4)
            ++validBezierCount;
    }
    const int graphics =  // 所有图元记录数量。
        component.pins.size() + component.rectangles.size() + component.roundRectangles.size() +  // 所有图元记录数量。
        component.lines.size() + component.arcs.size() + component.polygons.size() + component.ellipses.size() +
        component.pies.size() + component.ellipticalArcs.size() + component.polylines.size() + component.paths.size() +
        validBezierCount + component.ieeeSymbols.size() + component.texts.size() + component.textFrames.size() +
        component.images.size();
    // Component + graphics + 参数字段 + ImplementationList + implementation records.
    // 每个实现包含 RECORD=45、46、48，以及每个符号引脚对应的 RECORD=47。
    return 1 + graphics + componentParameterRecordCount(component) + 1 +
           component.implementations.size() * (3 + component.pins.size());
}

/**
 * @brief 计算元件参数记录数。
 * @param component 元件数据
 * @return Designator、Value 和自定义参数记录总数
 */
int AltiumSchLibWriter::componentParameterRecordCount(const AltiumSchComponent& component) const {
    return AltiumSchComponentRecordWriter::parameterRecordCount(component);
}

/**
 * @brief 向内容记录添加共享的 IndexInSheet 序号
 * @param params 参数映射（输出）
 * @details 首条内容记录的索引 0 由 Altium 隐含表示，因此不写出字段。
 */
void AltiumSchLibWriter::addContentIndex(QMap<QString, QString>& params) {
    if (m_nextIndexInSheet != 0)
        params["IndexInSheet"] = QString::number(m_nextIndexInSheet);
    ++m_nextIndexInSheet;
}

/**
 * @brief 向参数映射中添加 OwnerPartId 和 ISNOTACCESIBLE 字段
 * @param params 参数映射（输出）。
 * @param ownerPartId 所属部件 ID。
 * @param context 部件编号的语义上下文。
 */
int AltiumSchLibWriter::normalizeOwnerPartId(int ownerPartId, const QString& context) {
    if (ownerPartId == 0 || ownerPartId < -1 || ownerPartId > 32767) {
        const int normalized = ownerPartId < 0 ? -1 : qBound(1, ownerPartId, 32767);  // 规范化后的部件编号。
        const QString diagnostic =
            QStringLiteral("Altium SchLib %1 OWNERPARTID=%2 无效，已规范化为 %3")  // 部件编号修正诊断。
                .arg(context)
                .arg(ownerPartId)
                .arg(normalized);
        m_diagnostics.append(diagnostic);
        qWarning() << "AltiumSchLibWriter:" << diagnostic;
        return normalized;
    }
    return ownerPartId;
}

/**
 * @brief 将非法角度归一化为回退值，并向调用方报告诊断信息。
 * @param angle 待校验的角度。
 * @param fallback 非法角度使用的回退值。
 * @param context 角度字段的语义上下文。
 * @return 有限角度原值，或非法时的回退值。
 */
double AltiumSchLibWriter::normalizeFiniteAngle(double angle, double fallback, const QString& context) {
    if (std::isfinite(angle))
        return angle;

    const QString diagnostic =  // 非法角度的规范化诊断。
        QStringLiteral("Altium SchLib %1无效，已规范化为 %2 度").arg(context).arg(fallback, 0, 'f', 3);
    m_diagnostics.append(diagnostic);
    qWarning() << "AltiumSchLibWriter:" << diagnostic;
    return fallback;
}

/**
 * @brief 写入图元通用的可见性、内容索引和部件归属参数。
 * @param params 参数映射（输出）。
 * @param ownerPartId 所属部件 ID。
 */
void AltiumSchLibWriter::addOwnerParams(QMap<QString, QString>& params, int ownerPartId) {
    params["ISNOTACCESIBLE"] = "T";
    addContentIndex(params);
    // Altium 样本中的图元不携带 OWNERPARTDISPLAYMODE；写入该参数会把图元
    // 限定到不存在的显示模式而导致不可见。
    params["OWNERPARTID"] = QString::number(normalizeOwnerPartId(ownerPartId, QStringLiteral("图元")));
}

}  // namespace EasyKiConverter
