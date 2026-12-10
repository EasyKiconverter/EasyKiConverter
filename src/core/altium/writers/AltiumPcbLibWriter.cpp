#include "AltiumPcbLibWriter.h"

#include "AltiumPcbInputValidator.h"
#include "AltiumPcbPrimitiveWriter.h"
#include "compound/OLECompoundReader.h"
#include "readers/AltiumPcbLibReader.h"
#include "utils/AltiumBinaryReader.h"
#include "utils/AltiumConstants.h"
#include "utils/AltiumCoord.h"
#include "utils/AltiumLayerMap.h"
#include "utils/AltiumWriterUtils.h"

#include <QDateTime>
#include <QDebug>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QSet>
#include <QtEndian>

#include <cmath>

namespace EasyKiConverter {
/**
 * @brief 统计封装中的图元数量
 * @param component 待统计的封装
 */
int AltiumPcbLibWriter::countPrimitives(const AltiumPcbComponent& component) const {
    return component.pads.size() + component.tracks.size() + component.arcs.size() + component.texts.size() +
           component.fills.size() + component.regions.size() + component.bodies.size();
}

/**
 * @brief 添加宽字符串并返回索引
 * @param text 待添加的文本
 */
int AltiumPcbLibWriter::addWideString(const QString& text) {
    const int existing = m_wideStrings.indexOf(text);  // 已存在文本的索引。
    if (existing >= 0) {
        return existing;
    }
    int idx = m_wideStrings.size();  // 新文本在宽字符串表中的索引。
    m_wideStrings.append(text);
    return idx;
}

/**
 * @brief V7 Layer ID 转换
 * @param layer Altium 层编号
 */
uint32_t AltiumPcbLibWriter::toV7LayerId(uint8_t layer) const {
    return AltiumLayerMap::toV7LayerId(layer);
}

/**
 * @brief 将非有限浮点值回退为可写入数值，并记录诊断信息
 * @param value 待检查的浮点值
 * @param fallback 无效值的回退值
 * @param context 诊断中的字段上下文
 * @return 有效值或回退值
 */
double AltiumPcbLibWriter::normalizeFiniteValue(double value, double fallback, const QString& context) {
    if (std::isfinite(value))
        return value;

    const QString diagnostic =
        QStringLiteral("Altium PcbLib %1无效，已规范化为 %2").arg(context).arg(fallback, 0, 'f', 6);
    m_diagnostics.append(diagnostic);
    qWarning() << "AltiumPcbLibWriter:" << diagnostic;
    return fallback;
}

/**
 * @brief 委托独立校验器检查封装输入和输出路径
 * @param components 待校验的封装列表
 * @param filePath 输出文件路径
 * @return 输入有效时返回 true
 */
bool AltiumPcbLibWriter::validateComponents(const QList<AltiumPcbComponent>& components, const QString& filePath) {
    return AltiumPcbInputValidator::validate(*this, components, filePath);
}

/**
 * @brief 写入 PcbLib 文件
 * @param components 封装列表
 * @param filePath 输出文件路径
 * @param libraryName 库名称
 * @return 写入成功时返回 true
 */
bool AltiumPcbLibWriter::write(const QList<AltiumPcbComponent>& components,
                               const QString& filePath,
                               const QString& libraryName) {
    m_diagnostics.clear();
    if (!validateComponents(components, filePath)) {
        return false;
    }
    m_wideStrings.clear();

    qDebug() << "AltiumPcbLibWriter::write: components:" << components.size() << "filePath:" << filePath;

    OLECompoundWriter ole;  // 当前输出文件的 OLE 写入器。
    if (!ole.create()) {
        qWarning() << "AltiumPcbLibWriter::write: Failed to create OLE compound document";
        return false;
    }

    QStringList names;  // 原始封装名称列表。
    for (const AltiumPcbComponent& component : components) {
        names.append(component.name);
    }
    const QStringList sectionKeys = AltiumWriterUtils::makeUniqueSectionKeys(names);  // 唯一 OLE 节名称列表。

    // 只输出 PcbLib 核心流。未知或不完整的可选 storage 比缺省更危险，
    // 因为 Altium 会尝试按其声明的版本反序列化它们。
    writeFileHeader(ole);
    writeSectionKeys(ole, components, sectionKeys);
    writeLibraryStorage(ole, components, filePath);

    // 写入每个封装
    for (int i = 0; i < components.size(); ++i) {
        writeFootprintStorage(ole, components[i], sectionKeys[i]);
    }

    if (ole.hasError()) {
        qWarning() << "AltiumPcbLibWriter: Failed to construct OLE document:" << ole.errorString();
        return false;
    }

    bool result = ole.saveToFile(filePath);  // OLE 文件保存结果。
    qDebug() << "AltiumPcbLibWriter::write: saveToFile result:" << result << "filePath:" << filePath;
    return result;
}

/**
 * @brief 向既有 PcbLib 库追加封装
 * @param filePath 既有库文件路径
 * @param newComponents 待追加的封装列表
 * @return 写入成功时返回 true
 * @details 既有封装 Storage、Library 资源与文件级流按原始字节复制，保留手工修改与
 *          Altium 特有结构（嵌套图元标识存储、嵌入字体、编号 3D 模型等）；同名封装
 *          （不区分大小写）跳过；新封装按既有编码路径写入，3D 模型编号自既有基线延续。
 */
bool AltiumPcbLibWriter::writeAppending(const QString& filePath, const QList<AltiumPcbComponent>& newComponents) {
    m_diagnostics.clear();
    if (filePath.trimmed().isEmpty()) {
        m_diagnostics.append(QStringLiteral("Altium PcbLib 追加写入的输出路径为空，已拒绝"));
        qWarning() << "AltiumPcbLibWriter: Refusing to append without an output path";
        return false;
    }
    // 追加只面向既有库：目标文件不存在属于调用方错误，显式拒绝而不是静默成功。
    if (!QFile::exists(filePath)) {
        m_diagnostics.append(QStringLiteral("Altium PcbLib 追加写入失败，目标文件不存在: %1").arg(filePath));
        qWarning() << "AltiumPcbLibWriter: Refusing to append to a missing library file:" << filePath;
        return false;
    }
    if (newComponents.isEmpty()) {
        m_diagnostics.append(QStringLiteral("Altium PcbLib 追加写入的封装列表为空，无需追加"));
        return true;
    }

    // 读取既有库：封装目录与全部原始流字节。
    AltiumPcbLibReader reader;
    if (!reader.open(filePath)) {
        m_diagnostics.append(
            QStringLiteral("Altium PcbLib 追加写入失败，无法读取既有库 %1: %2").arg(filePath, reader.errorString()));
        qWarning() << "AltiumPcbLibWriter: Failed to read existing library for append:" << reader.errorString();
        return false;
    }
    OLECompoundReader source;
    if (!source.open(filePath)) {
        m_diagnostics.append(
            QStringLiteral("Altium PcbLib 追加写入失败，无法打开 OLE 容器 %1: %2").arg(filePath, source.errorString()));
        qWarning() << "AltiumPcbLibWriter: Failed to open OLE container for append:" << filePath;
        return false;
    }
    const QVector<AltiumPcbLibReader::ComponentInfo> existingComponents = reader.components();
    const QStringList sourcePaths = source.streamPaths();

    // 按名称过滤新封装：与既有封装同名（不区分大小写）的跳过，保留手工修改。
    QSet<QString> existingNamesFolded;
    for (const auto& existing : existingComponents)
        existingNamesFolded.insert(existing.name.toCaseFolded());
    QList<AltiumPcbComponent> componentsToAdd;
    QStringList skippedNames;
    for (const AltiumPcbComponent& component : newComponents) {
        if (existingNamesFolded.contains(component.name.toCaseFolded()))
            skippedNames.append(component.name);
        else
            componentsToAdd.append(component);
    }
    if (componentsToAdd.isEmpty()) {
        m_diagnostics.append(
            QStringLiteral("Altium PcbLib 追加写入：新增 0 个封装，跳过 %1 个已存在封装（%2），文件未修改")
                .arg(skippedNames.size())
                .arg(skippedNames.join(QStringLiteral(", "))));
        return true;
    }
    if (!validateComponents(componentsToAdd, filePath))
        return false;

    // 根存储首现顺序；目录之外的孤儿存储（含手工添加）原样保留。
    QStringList rootStorageOrder;
    QSet<QString> seenRootStorages;
    for (const QString& path : sourcePaths) {
        const int slash = path.indexOf(QLatin1Char('/'));
        if (slash <= 0)
            continue;
        const QString storage = path.left(slash);
        if (!seenRootStorages.contains(storage)) {
            seenRootStorages.insert(storage);
            rootStorageOrder.append(storage);
        }
    }
    QSet<QString> footprintKeysFolded;
    for (const auto& existing : existingComponents)
        footprintKeysFolded.insert(existing.sectionKey.toCaseFolded());
    QStringList orphanStorages;
    for (const QString& storage : rootStorageOrder) {
        if (storage != QLatin1String("Library") && !footprintKeysFolded.contains(storage.toCaseFolded()))
            orphanStorages.append(storage);
    }

    // 新封装存储键避开全部既有根存储。
    QStringList newNames;
    for (const AltiumPcbComponent& component : componentsToAdd)
        newNames.append(component.name);
    const QStringList newKeys = AltiumWriterUtils::makeUniqueSectionKeys(newNames, rootStorageOrder);

    // 新封装镜像源库唯一标识嵌套存储的拼写（真实库使用大写 ID）。
    const QString uidStorageName = probeUidStorageName(sourcePaths, footprintKeysFolded);

    // 既有 3D 模型基线：Header 计数与最大编号流。
    quint32 existingModelCount = 0;
    int modelNumberBase = 0;
    if (!existingModelBaseline(source, sourcePaths, &existingModelCount, &modelNumberBase))
        return false;

    QList<AltiumPcbComponent::Model3D> newModels;
    for (const AltiumPcbComponent& component : componentsToAdd) {
        for (const AltiumPcbComponent::Model3D& model : component.models)
            newModels.append(model);
    }

    if (!skippedNames.isEmpty()) {
        m_diagnostics.append(QStringLiteral("Altium PcbLib 追加写入：新增 %1 个封装，跳过 %2 个已存在封装（%3）")
                                 .arg(componentsToAdd.size())
                                 .arg(skippedNames.size())
                                 .arg(skippedNames.join(QStringLiteral(", "))));
    }

    m_wideStrings.clear();
    OLECompoundWriter ole;
    if (!ole.create()) {
        m_diagnostics.append(QStringLiteral("Altium PcbLib 追加写入失败，无法创建 OLE 文档: %1").arg(filePath));
        qWarning() << "AltiumPcbLibWriter: Failed to create OLE document for append:" << filePath;
        return false;
    }
    QSet<QString> createdStorages;

    // 说明：本函数内对 ole.writeStream 的直接调用不逐一检查返回值，写入失败会记录在
    // OLE 文档错误中，由保存前的 hasError 检查统一兜底；合并与复制辅助函数内部仍
    // 逐项检查以便尽早失败。此间任何显式失败路径都发生在写入目标文件之前。

    // FileHeader 逐字节复制（含版本尾部记录与库标识）。
    QByteArray fileHeader;
    if (!source.readStream(QStringLiteral("FileHeader"), &fileHeader)) {
        m_diagnostics.append(QStringLiteral("Altium PcbLib 追加写入失败，无法读取 FileHeader"));
        return false;
    }
    ole.writeStream(QStringLiteral("FileHeader"), fileHeader);

    // 其余文件级流原样复制（SectionKeys 单独走合并路径）。
    for (const QString& path : sourcePaths) {
        if (path.contains(QLatin1Char('/')) || path == QLatin1String("FileHeader") ||
            path == QLatin1String("SectionKeys"))
            continue;
        QByteArray data;
        if (!source.readStream(path, &data)) {
            m_diagnostics.append(QStringLiteral("Altium PcbLib 追加写入失败，无法读取流 %1").arg(path));
            return false;
        }
        ole.writeStream(path, data);
    }

    // SectionKeys：既有映射条目按原始块字节保留，新映射追加在后。
    if (!writeMergedSectionKeys(ole, source, componentsToAdd, newKeys))
        return false;

    // Library 存储：Data 合并扩展，Models 单独处理，其余子树（含 Header）递归原样复制。
    if (!ensureStorage(ole, QStringLiteral("Library"), createdStorages))
        return false;

    // Library/Data：参数块与既有目录字节原样保留，计数与新名称扩展。
    if (!mergeLibraryData(ole, source, newNames))
        return false;

    // Library 子树：Data 与 Models 单独处理，其余（嵌入字体、纹理、参考库等）原样复制。
    if (!copyStorageStreams(ole,
                            source,
                            sourcePaths,
                            QStringLiteral("Library"),
                            {QStringLiteral("Data"), QStringLiteral("Models")},
                            createdStorages))
        return false;

    // Models 存储：无新模型时全部原样复制；有新模型时 Header/Data 扩展、编号流延续。
    if (newModels.isEmpty()) {
        if (!copyStorageStreams(ole, source, sourcePaths, QStringLiteral("Library/Models"), {}, createdStorages))
            return false;
    } else {
        if (!ensureStorage(ole, QStringLiteral("Library/Models"), createdStorages))
            return false;
        if (!copyStorageStreams(ole,
                                source,
                                sourcePaths,
                                QStringLiteral("Library/Models"),
                                {QStringLiteral("Header"), QStringLiteral("Data")},
                                createdStorages))
            return false;
        QByteArray modelsHeader;
        AltiumBinaryWriter modelsHeaderWriter(modelsHeader);
        modelsHeaderWriter.writeUInt32(existingModelCount + static_cast<quint32>(newModels.size()));
        ole.writeStream(QStringLiteral("Library/Models"), QStringLiteral("Header"), modelsHeader);
        QByteArray modelData;
        if (source.containsStream(QStringLiteral("Library/Models/Data"))) {
            if (!source.readStream(QStringLiteral("Library/Models/Data"), &modelData)) {
                m_diagnostics.append(QStringLiteral("Altium PcbLib 追加写入失败，无法读取 Library/Models/Data"));
                return false;
            }
        }
        for (const AltiumPcbComponent::Model3D& model : newModels)
            modelData.append(buildModelMetadataEntry(model));
        ole.writeStream(QStringLiteral("Library/Models"), QStringLiteral("Data"), modelData);
        for (int i = 0; i < newModels.size(); ++i) {
            if (!newModels[i].stepData.isEmpty()) {
                QByteArray compressed = qCompress(newModels[i].stepData, 6);  // STEP 压缩数据。
                ole.writeStream(
                    QStringLiteral("Library/Models"), QString::number(modelNumberBase + i), compressed.mid(4));
            }
        }
    }

    // 既有封装 Storage：全部子流（含嵌套图元标识存储）递归按原始字节复制。
    for (const auto& existing : existingComponents) {
        if (!copyStorageStreams(ole, source, sourcePaths, existing.sectionKey, {}, createdStorages))
            return false;
    }

    // 孤儿存储：目录之外的根存储原样保留。
    for (const QString& orphan : orphanStorages) {
        if (!copyStorageStreams(ole, source, sourcePaths, orphan, {}, createdStorages))
            return false;
    }

    // 新封装：按既有编码路径写入，唯一标识嵌套存储拼写镜像源库。
    for (int i = 0; i < componentsToAdd.size(); ++i)
        writeFootprintStorage(ole, componentsToAdd.at(i), newKeys.at(i), uidStorageName);

    if (ole.hasError()) {
        m_diagnostics.append(QStringLiteral("Altium PcbLib 追加写入失败，OLE 文档结构错误: %1").arg(ole.errorString()));
        qWarning() << "AltiumPcbLibWriter: Failed to construct OLE document for append:" << ole.errorString();
        return false;
    }

    if (!ole.saveToFile(filePath)) {
        m_diagnostics.append(QStringLiteral("Altium PcbLib 追加写入失败，无法保存文件: %1").arg(filePath));
        qWarning() << "AltiumPcbLibWriter: Failed to save appended library:" << filePath;
        return false;
    }
    m_diagnostics.append(QStringLiteral("Altium PcbLib 追加完成：新增 %1 个封装，跳过 %2 个已存在封装")
                             .arg(componentsToAdd.size())
                             .arg(skippedNames.size()));
    return true;
}

/**
 * @brief 收集名称与存储键不同、需要显式记录的映射
 * @param components 封装列表
 * @param sectionKeys 封装对应的唯一存储键列表
 * @return 键与名称不同的映射列表
 * @details 全新写入与追加合并两条路径共用同一筛选口径。
 */
QVector<QPair<QString, QString>> AltiumPcbLibWriter::collectSectionKeyMappings(
    const QList<AltiumPcbComponent>& components,
    const QStringList& sectionKeys) {
    QVector<QPair<QString, QString>> mappings;  // 名称到存储键的映射列表。
    for (int i = 0; i < components.size(); ++i) {
        if (sectionKeys.at(i) != components.at(i).name)
            mappings.append({components.at(i).name, sectionKeys.at(i)});
    }
    return mappings;
}

/**
 * @brief 探测源库唯一标识嵌套存储的拼写
 * @param sourcePaths 源文件全部流路径列表
 * @param footprintKeysFolded 既有封装存储键集合（大小写折叠）
 * @return 新封装应使用的嵌套存储拼写
 * @details 拼写取自第一个命中既有封装的嵌套存储（真实库使用大写或小写 ID 拼写）；
 *          源库拼写混杂或缺失时沿用默认拼写。
 */
QString AltiumPcbLibWriter::probeUidStorageName(const QStringList& sourcePaths,
                                                const QSet<QString>& footprintKeysFolded) {
    QString uidStorageName = QStringLiteral("UniqueIdPrimitiveInformation");
    for (const QString& path : sourcePaths) {
        const int firstSlash = path.indexOf(QLatin1Char('/'));
        const int secondSlash = path.indexOf(QLatin1Char('/'), firstSlash + 1);
        if (firstSlash <= 0 || secondSlash <= firstSlash)
            continue;
        if (!footprintKeysFolded.contains(path.left(firstSlash).toCaseFolded()))
            continue;
        const QString nested = path.mid(firstSlash + 1, secondSlash - firstSlash - 1);
        if (nested.compare(QStringLiteral("UniqueIdPrimitiveInformation"), Qt::CaseInsensitive) == 0) {
            uidStorageName = nested;
            break;
        }
    }
    return uidStorageName;
}

/**
 * @brief 计算既有 3D 模型的编号基线
 * @param source 源 OLE 读取器
 * @param sourcePaths 源文件全部流路径列表
 * @param existingModelCount 输出：Header 中的既有模型数量（Header 缺失时为 0）
 * @param modelNumberBase 输出：新模型编号流的起始编号
 * @return 成功时返回 true
 * @details 基线以 Header 计数与最大编号流两者取大，避免与既有编号流冲突；
 *          异常库（Header 缺失或流名非数字）下基线可能偏低，但既有流已按原始
 *          字节复制且读取端以流为准解析。
 */
bool AltiumPcbLibWriter::existingModelBaseline(const OLECompoundReader& source,
                                               const QStringList& sourcePaths,
                                               quint32* existingModelCount,
                                               int* modelNumberBase) {
    *existingModelCount = 0;
    if (source.containsStream(QStringLiteral("Library/Models/Header"))) {
        QByteArray modelsHeader;
        if (!source.readStream(QStringLiteral("Library/Models/Header"), &modelsHeader)) {
            m_diagnostics.append(QStringLiteral("Altium PcbLib 追加写入失败，无法读取 Library/Models/Header"));
            return false;
        }
        AltiumBinaryReader modelsHeaderReader(modelsHeader);
        if (!modelsHeaderReader.readUInt32(existingModelCount)) {
            m_diagnostics.append(QStringLiteral("Altium PcbLib 追加写入失败，Library/Models/Header 无效"));
            return false;
        }
    }
    int maxModelNumber = -1;
    const QString modelsPrefix = QStringLiteral("Library/Models/");
    for (const QString& path : sourcePaths) {
        if (!path.startsWith(modelsPrefix))
            continue;
        const QString leaf = path.mid(modelsPrefix.size());
        if (leaf.contains(QLatin1Char('/')))
            continue;
        bool ok = false;
        const int number = leaf.toInt(&ok);
        if (ok && number > maxModelNumber)
            maxModelNumber = number;
    }
    *modelNumberBase = qMax<int>(static_cast<int>(*existingModelCount), maxModelNumber + 1);
    return true;
}

/**
 * @brief 合并写入 Library/Data 流
 * @param ole 目标 OLE 写入器
 * @param source 源 OLE 读取器
 * @param newNames 待追加封装的名称列表
 * @return 写入成功时返回 true
 * @details 参数块与既有目录名称字节原样保留，仅重写条目计数并追加新名称。
 */
bool AltiumPcbLibWriter::mergeLibraryData(OLECompoundWriter& ole,
                                          const OLECompoundReader& source,
                                          const QStringList& newNames) {
    QByteArray libraryData;
    if (!source.readStream(QStringLiteral("Library/Data"), &libraryData)) {
        m_diagnostics.append(QStringLiteral("Altium PcbLib 追加写入失败，无法读取 Library/Data"));
        return false;
    }
    AltiumBinaryReader libraryReader(libraryData);
    QByteArray metadata;
    if (!libraryReader.readBlock(&metadata)) {
        m_diagnostics.append(
            QStringLiteral("Altium PcbLib 追加写入失败，Library/Data 参数块无效: %1").arg(libraryReader.errorString()));
        return false;
    }
    quint32 existingCatalogCount = 0;
    if (!libraryReader.readUInt32(&existingCatalogCount)) {
        m_diagnostics.append(QStringLiteral("Altium PcbLib 追加写入失败，Library/Data 目录计数无效"));
        return false;
    }
    const int catalogNamesOffset = libraryData.size() - libraryReader.remaining();  // 目录名称区偏移。
    QByteArray mergedData = libraryData.left(catalogNamesOffset - 4);  // 参数块原始字节。
    AltiumBinaryWriter mergedWriter(mergedData);
    mergedWriter.writeUInt32(existingCatalogCount + static_cast<quint32>(newNames.size()));
    mergedData.append(libraryData.mid(catalogNamesOffset));  // 既有目录名称原样保留。
    for (const QString& name : newNames)
        mergedWriter.writeStringBlock(name);
    if (!ole.writeStream(QStringLiteral("Library"), QStringLiteral("Data"), mergedData)) {
        m_diagnostics.append(QStringLiteral("Altium PcbLib 追加写入失败，无法写入 Library/Data"));
        return false;
    }
    return true;
}

/**
 * @brief 合并写入 SectionKeys 流
 * @param ole 目标 OLE 写入器
 * @param source 源 OLE 读取器
 * @param componentsToAdd 待追加的封装列表
 * @param newKeys 新封装的存储键列表
 * @return 写入成功时返回 true
 * @details 既有条目按原始块字节保留；键与名称不同的新映射按 Altium 的既有编码追加
 *          （名称为带终止字节的 Pascal 块，键为字符串块，与全新写入路径一致）；
 *          无既有流且无新映射时不写流。
 */
bool AltiumPcbLibWriter::writeMergedSectionKeys(OLECompoundWriter& ole,
                                                const OLECompoundReader& source,
                                                const QList<AltiumPcbComponent>& componentsToAdd,
                                                const QStringList& newKeys) {
    const QVector<QPair<QString, QString>> newMappings = collectSectionKeyMappings(componentsToAdd, newKeys);

    // 解析既有条目，逐块记录原始字节。
    QByteArray existingEntries;  // 既有条目的原始字节（不含计数）。
    quint32 existingCount = 0;  // 既有条目数量。
    const bool hasSectionKeys = source.containsStream(QStringLiteral("SectionKeys"));
    if (hasSectionKeys) {
        QByteArray sectionKeyData;
        if (!source.readStream(QStringLiteral("SectionKeys"), &sectionKeyData)) {
            m_diagnostics.append(QStringLiteral("Altium PcbLib 追加写入失败，无法读取 SectionKeys"));
            return false;
        }
        AltiumBinaryReader sectionReader(sectionKeyData);
        if (!sectionReader.readUInt32(&existingCount)) {
            m_diagnostics.append(QStringLiteral("Altium PcbLib 追加写入失败，SectionKeys 计数无效"));
            return false;
        }
        AltiumBinaryWriter entryWriter(existingEntries);
        for (quint32 i = 0; i < existingCount; ++i) {
            for (int block = 0; block < 2; ++block) {
                quint32 blockSize = 0;
                if (!sectionReader.readUInt32(&blockSize) || blockSize < 1 ||
                    blockSize > static_cast<quint32>(sectionReader.remaining())) {
                    m_diagnostics.append(QStringLiteral("Altium PcbLib 追加写入失败，SectionKeys 条目 %1 无效").arg(i));
                    return false;
                }
                QByteArray blockData;
                if (!sectionReader.readBytes(static_cast<int>(blockSize), &blockData)) {
                    m_diagnostics.append(QStringLiteral("Altium PcbLib 追加写入失败，SectionKeys 条目 %1 无效").arg(i));
                    return false;
                }
                entryWriter.writeUInt32(blockSize);
                entryWriter.writeBytes(blockData);
            }
        }
        if (sectionReader.hasError() || sectionReader.remaining() != 0) {
            m_diagnostics.append(QStringLiteral("Altium PcbLib 追加写入失败，SectionKeys 末尾包含无效数据"));
            return false;
        }
    }

    if (!hasSectionKeys && newMappings.isEmpty())
        return true;  // 无既有流且无新映射，不写流（与全新写入行为一致）。

    QByteArray data;
    AltiumBinaryWriter writer(data);
    writer.writeUInt32(existingCount + static_cast<quint32>(newMappings.size()));
    writer.writeBytes(existingEntries);
    for (const auto& mapping : newMappings) {
        writer.writePascalString(mapping.first);
        writer.writeStringBlock(mapping.second);
    }
    if (!ole.writeStream(QStringLiteral("SectionKeys"), data)) {
        m_diagnostics.append(QStringLiteral("Altium PcbLib 追加写入失败，无法写入 SectionKeys"));
        return false;
    }
    return true;
}

/**
 * @brief 递归复制存储下的全部流（原始字节）
 * @param ole 目标 OLE 写入器
 * @param source 源 OLE 读取器
 * @param sourcePaths 源文件全部流路径列表
 * @param storagePath 源存储路径
 * @param excludedRelativePaths 排除的相对路径列表（精确匹配或路径前缀）
 * @param createdStorages 已创建存储路径集合（避免重复创建）
 * @return 复制成功时返回 true
 * @details 存储本身仅在出现第一条需要写入的流时创建，避免生成源文件中不存在的空存储。
 */
bool AltiumPcbLibWriter::copyStorageStreams(OLECompoundWriter& ole,
                                            const OLECompoundReader& source,
                                            const QStringList& sourcePaths,
                                            const QString& storagePath,
                                            const QStringList& excludedRelativePaths,
                                            QSet<QString>& createdStorages) {
    const QString prefix = storagePath + QLatin1Char('/');
    for (const QString& path : sourcePaths) {
        if (!path.startsWith(prefix))
            continue;
        const QString relative = path.mid(prefix.size());
        bool excluded = false;
        for (const QString& exclusion : excludedRelativePaths) {
            if (relative == exclusion || relative.startsWith(exclusion + QLatin1Char('/'))) {
                excluded = true;
                break;
            }
        }
        if (excluded)
            continue;
        QByteArray data;
        if (!source.readStream(path, &data)) {
            m_diagnostics.append(
                QStringLiteral("Altium PcbLib 追加写入失败，无法读取流 %1: %2").arg(path, source.errorString()));
            return false;
        }
        // 拆分存储路径与流名称；中间存储按需逐级创建。
        const int slash = relative.lastIndexOf(QLatin1Char('/'));
        QString storageForStream = storagePath;
        QString streamName = relative;
        if (slash >= 0) {
            streamName = relative.mid(slash + 1);
            storageForStream = storagePath + QLatin1Char('/') + relative.left(slash);
            if (!ensureStorage(ole, storageForStream, createdStorages))
                return false;
        }
        if (!ensureStorage(ole, storagePath, createdStorages))
            return false;
        if (!ole.writeStream(storageForStream, streamName, data)) {
            m_diagnostics.append(QStringLiteral("Altium PcbLib 追加写入失败，无法写入流 %1").arg(path));
            return false;
        }
    }
    return true;
}

/**
 * @brief 确保存储存在于目标文档（逐级创建父存储）
 * @param ole 目标 OLE 写入器
 * @param storagePath 存储路径
 * @param createdStorages 已创建存储路径集合
 * @return 创建成功时返回 true
 */
bool AltiumPcbLibWriter::ensureStorage(OLECompoundWriter& ole,
                                       const QString& storagePath,
                                       QSet<QString>& createdStorages) {
    if (storagePath.isEmpty() || createdStorages.contains(storagePath))
        return true;
    const int slash = storagePath.lastIndexOf(QLatin1Char('/'));
    bool ok = false;
    if (slash < 0) {
        ok = ole.addStorage(storagePath);
    } else {
        if (!ensureStorage(ole, storagePath.left(slash), createdStorages))
            return false;
        ok = ole.addStorage(storagePath.left(slash), storagePath.mid(slash + 1));
    }
    if (!ok) {
        m_diagnostics.append(QStringLiteral("Altium PcbLib 追加写入失败，无法创建存储 %1").arg(storagePath));
        return false;
    }
    createdStorages.insert(storagePath);
    return true;
}

/**
 * @brief 写入 PcbLib v6 FileHeader 流
 * @param ole 目标 OLE 写入器
 */
void AltiumPcbLibWriter::writeFileHeader(OLECompoundWriter& ole) {
    QByteArray header;  // FileHeader 流数据。
    AltiumBinaryWriter writer(header);

    // 此流的第一个 i32 是版本文本本身的长度，随后是 Pascal short string。
    // 它不是通用 string block，后面也没有版本 double 或随机 ID。
    QByteArray versionStr = "PCB 6.0 Binary Library File";  // PcbLib 版本文本。
    writer.writeInt32(versionStr.size());
    writer.writePascalShortString(QString::fromLatin1(versionStr));

    ole.writeStream("FileHeader", header);
}

/**
 * @brief 写入 SectionKeys 流
 * @param ole 目标 OLE 写入器
 * @param components 封装列表
 * @param sectionKeys 唯一 OLE 节名称列表
 */
void AltiumPcbLibWriter::writeSectionKeys(OLECompoundWriter& ole,
                                          const QList<AltiumPcbComponent>& components,
                                          const QStringList& sectionKeys) {
    QByteArray data;  // SectionKeys 流数据。
    AltiumBinaryWriter writer(data);

    const QVector<QPair<QString, QString>> mappings = collectSectionKeyMappings(components, sectionKeys);

    writer.writeUInt32(static_cast<uint32_t>(mappings.size()));
    for (const auto& mapping : mappings) {
        writer.writePascalString(mapping.first);
        writer.writeStringBlock(mapping.second);
    }

    if (!mappings.isEmpty()) {
        ole.writeStream("SectionKeys", data);
    }
}

/**
 * @brief 写入 Library 存储
 * @param ole 目标 OLE 写入器
 * @param components 封装列表
 * @param filePath 输出文件路径
 */
void AltiumPcbLibWriter::writeLibraryStorage(OLECompoundWriter& ole,
                                             const QList<AltiumPcbComponent>& components,
                                             const QString& filePath) {
    ole.addStorage("Library");

    // Header 流
    QByteArray headerData;  // Library/Header 流数据。
    AltiumBinaryWriter headerWriter(headerData);  // Library/Header 写入器。
    headerWriter.writeUInt32(1);
    ole.writeStream("Library", "Header", headerData);

    // Data 流
    QByteArray libData;  // Library/Data 流数据。
    writeLibraryData(libData, components, filePath);
    ole.writeStream("Library", "Data", libData);

    // Models 存储
    writeModelsStorage(ole, components);

    // Textures 存储（空）
    {
        ole.addStorage("Library", "Textures");
        QByteArray hdrData;  // Textures/Header 流数据。
        AltiumBinaryWriter hdr(hdrData);  // Textures/Header 写入器。
        hdr.writeUInt32(0);
        ole.writeStream("Library/Textures", "Header", hdrData);
        ole.writeStream("Library/Textures", "Data", QByteArray());
    }

    // ModelsNoEmbed 存储（空）
    {
        ole.addStorage("Library", "ModelsNoEmbed");
        QByteArray hdrData;  // ModelsNoEmbed/Header 流数据。
        AltiumBinaryWriter hdr(hdrData);  // ModelsNoEmbed/Header 写入器。
        hdr.writeUInt32(0);
        ole.writeStream("Library/ModelsNoEmbed", "Header", hdrData);
        ole.writeStream("Library/ModelsNoEmbed", "Data", QByteArray());
    }
}

/**
 * @brief 写入 Library/Data 流
 * @param buffer 目标数据缓冲区
 * @param components 封装列表
 * @param filePath 输出文件路径
 */
void AltiumPcbLibWriter::writeLibraryData(QByteArray& buffer,
                                          const QList<AltiumPcbComponent>& components,
                                          const QString& filePath) {
    AltiumBinaryWriter writer(buffer);

    writer.beginBlock();
    QByteArray metadata = buildLibraryMetadata(filePath).toLatin1();  // 库元数据编码结果。
    metadata.append('\0');
    writer.writeBytes(metadata);
    writer.endBlock();

    // 元件数量
    writer.writeUInt32(static_cast<uint32_t>(components.size()));

    // 每个元件名称
    for (const AltiumPcbComponent& comp : components) {
        writer.writeStringBlock(comp.name);
    }
}

/**
 * @brief 构建 Library/Data 流使用的参数元数据，并清理参数分隔符
 * @param filePath 输出文件路径
 * @return 序列化后的库元数据
 */
QString AltiumPcbLibWriter::buildLibraryMetadata(const QString& filePath) const {
    auto safeValue = [](QString value) {  // 清理元数据中的分隔符。
        value.replace('|', ' ');
        value.replace('\0', ' ');
        return value;
    };
    auto append = [&safeValue](QStringList& fields, const QString& key, const QString& value) {  // 追加一个键值字段。
        fields.append(key + "=" + safeValue(value));
    };

    QString absolutePath = QFileInfo(filePath).absoluteFilePath();  // 规范化后的绝对文件路径。
    absolutePath.replace('/', '\\');
    const QDateTime now = QDateTime::currentDateTime();  // 生成元数据时刻。

    // Altium serializes library settings as a sequence of Board records. We build
    // that profile from typed defaults so it remains reviewable and evolvable
    // instead of embedding an opaque captured blob.
    QList<QStringList> records;  // Board 记录列表。
    records.append(QStringList{});
    QStringList& identity = records.last();  // 库身份记录。
    append(identity, "FILENAME", absolutePath);
    append(identity, "KIND", "Protel_Advanced_PCB_Library");
    append(identity, "VERSION", "3.00");
    append(identity, "DATE", QLocale::c().toString(now.date(), "M/d/yyyy"));
    append(identity, "TIME", QLocale::c().toString(now.time(), "h:mm:ss AP"));
    append(identity, "TOPTYPE", "3");
    append(identity, "TOPCONST", "3.500");
    append(identity, "TOPHEIGHT", "0.4mil");
    append(identity, "TOPMATERIAL", "Solder Resist");
    append(identity, "BOTTOMTYPE", "3");
    append(identity, "BOTTOMCONST", "3.500");
    append(identity, "BOTTOMHEIGHT", "0.4mil");
    append(identity, "BOTTOMMATERIAL", "Solder Resist");
    append(identity, "LAYERSTACKSTYLE", "0");

    auto layerName = [](int layer) -> QString {  // 将层编号转换为 Altium 层名称。
        if (layer == 1)
            return "Top Layer";
        if (layer >= 2 && layer <= 31)
            return QString("Mid-Layer %1").arg(layer - 1);
        if (layer == 32)
            return "Bottom Layer";
        static const QStringList standardNames = {// 标准覆盖层名称。
                                                  "Top Overlay",
                                                  "Bottom Overlay",
                                                  "Top Paste",
                                                  "Bottom Paste",
                                                  "Top Solder",
                                                  "Bottom Solder"};
        if (layer >= 33 && layer <= 38)
            return standardNames[layer - 33];
        if (layer >= 39 && layer <= 54)
            return QString("Internal Plane %1").arg(layer - 38);
        if (layer == 55)
            return "Drill Guide";
        if (layer == 56)
            return "Keep-Out Layer";
        if (layer >= 57 && layer <= 72)
            return QString("Mechanical %1").arg(layer - 56);
        static const QStringList auxiliaryNames = {// 辅助层名称。
                                                   "Drill Drawing",
                                                   "Multi-Layer",
                                                   "Connections",
                                                   "Background",
                                                   "DRC Error Markers",
                                                   "Selections",
                                                   "Visible Grid 1",
                                                   "Visible Grid 2",
                                                   "Pad Holes",
                                                   "Via Holes"};
        return auxiliaryNames.value(layer - 73, QString("Layer %1").arg(layer));
    };

    for (int layer = 1; layer <= 82; ++layer) {
        if ((layer - 1) % 5 == 0 && layer != 1) {
            records.append(QStringList{});
        }
        QStringList& fields = records.last();  // 当前层的字段列表。
        const QString prefix = QString("LAYER%1").arg(layer);  // 当前层字段前缀。
        append(fields, prefix + "NAME", layerName(layer));
        append(fields, prefix + "PREV", layer == 1 ? "0" : (layer == 32 ? "1" : "0"));
        append(fields, prefix + "NEXT", layer == 1 ? "32" : "0");
        append(fields, prefix + "MECHENABLED", layer == 57 ? "TRUE" : "FALSE");
        append(fields, prefix + "COPTHICK", "1.4mil");
        append(fields, prefix + "DIELTYPE", "0");
        append(fields, prefix + "DIELCONST", "4.800");
        append(fields, prefix + "DIELHEIGHT", "12.6mil");
        append(fields, prefix + "DIELMATERIAL", "FR-4");
    }

    records.append(QStringList{});
    QStringList& grid = records.last();  // 网格设置记录。
    append(grid, "BIGVISIBLEGRIDSIZE", "0.000000");
    append(grid, "VISIBLEGRIDSIZE", "0.000000");
    append(grid, "SNAPGRIDSIZE", "50000.000000");
    append(grid, "SNAPGRIDSIZEX", "50000.000000");
    append(grid, "SNAPGRIDSIZEY", "50000.000000");
    append(grid, "ELECTRICALGRIDRANGE", "8mil");
    append(grid, "ELECTRICALGRIDENABLED", "TRUE");
    append(grid, "DISPLAYUNIT", "1");
    append(grid, "CURRENT2D3DVIEWSTATE", "2D");

    QStringList serializedRecords;  // 已序列化的 Board 记录。
    for (const QStringList& record : records) {
        if (!record.isEmpty()) {
            serializedRecords.append(record.join('|'));
        }
    }
    return serializedRecords.join("\r|RECORD=Board|");
}

/**
 * @brief 编码单个 3D 模型的 Models/Data 元数据条目
 * @param model 3D 模型数据
 * @return i32 长度前缀加元数据文本与终止字节的完整条目
 * @details 元数据字段以竖线分隔；校验和按 Altium 3D 引擎算法计算（uint32），
 *          以无符号 32 位十进制写入。
 */
QByteArray AltiumPcbLibWriter::buildModelMetadataEntry(const AltiumPcbComponent::Model3D& model) {
    const auto safeMetadataValue = [](QString value) {  // 清理模型元数据分隔符。
        value.replace('|', ' ');
        value.replace('\0', ' ');
        value.replace('\r', ' ');
        value.replace('\n', ' ');
        return value;
    };
    const QString id = safeMetadataValue(model.id.isEmpty() ? model.name : model.id);  // 模型标识。
    const QString checksum = QString::number(AltiumWriterUtils::stepModelChecksum(model.stepData));
    const QString metadata =
        QString("EMBED=TRUE|MODELSOURCE=Undefined|ID=%1|ROTX=%2|ROTY=%3|ROTZ=%4|DZ=%5|CHECKSUM=%6|NAME=%7")
            .arg(id,
                 QString::number(normalizeFiniteValue(model.rotX, 0.0, QStringLiteral("3D 模型 X 旋转")), 'f', 3),
                 QString::number(normalizeFiniteValue(model.rotY, 0.0, QStringLiteral("3D 模型 Y 旋转")), 'f', 3),
                 QString::number(normalizeFiniteValue(model.rotZ, 0.0, QStringLiteral("3D 模型 Z 旋转")), 'f', 3),
                 QString::number(
                     AltiumCoord::mmToRaw(normalizeFiniteValue(model.dz, 0.0, QStringLiteral("3D 模型 Z 偏移")))),
                 checksum,
                 safeMetadataValue(model.name));
    QByteArray entry;  // 完整元数据条目。
    QByteArray encoded = metadata.toLatin1();  // 模型元数据编码结果。
    encoded.append('\0');
    AltiumBinaryWriter writer(entry);
    writer.writeInt32(encoded.size());
    writer.writeBytes(encoded);
    return entry;
}

/**
 * @brief 写入 Models 存储
 * @param ole 目标 OLE 写入器
 * @param components 封装列表
 */
void AltiumPcbLibWriter::writeModelsStorage(OLECompoundWriter& ole, const QList<AltiumPcbComponent>& components) {
    ole.addStorage("Library", "Models");

    // 收集所有 3D 模型
    QList<AltiumPcbComponent::Model3D> allModels;  // 所有封装去重前的模型列表。
    for (const AltiumPcbComponent& comp : components) {
        for (const AltiumPcbComponent::Model3D& model : comp.models) {
            allModels.append(model);
        }
    }

    // Header 流
    QByteArray hdrData;  // Models/Header 流数据。
    AltiumBinaryWriter hdr(hdrData);  // Models/Header 写入器。
    hdr.writeUInt32(static_cast<uint32_t>(allModels.size()));
    ole.writeStream("Library/Models", "Header", hdrData);

    // Data 流（模型元数据）
    QByteArray modelData;  // Models/Data 流数据。
    for (const AltiumPcbComponent::Model3D& model : allModels)
        modelData.append(buildModelMetadataEntry(model));
    ole.writeStream("Library/Models", "Data", modelData);

    // 写入压缩的 STEP 数据（去掉 qCompress 的 4 字节头，Altium 期望原始 zlib 流）。
    // 使用 zlib 默认级别（流头 0x78 0x9C），与 Altium 自身写入的流一致。
    for (int i = 0; i < allModels.size(); ++i) {
        if (!allModels[i].stepData.isEmpty()) {
            QByteArray compressed = qCompress(allModels[i].stepData, 6);  // STEP 压缩数据。
            ole.writeStream("Library/Models", QString::number(i), compressed.mid(4));
        }
    }
}

/**
 * @brief 写入封装存储
 * @param ole 目标 OLE 写入器
 * @param component 封装数据
 * @param sectionKey 封装存储节名称
 * @param uidStorageName 唯一标识嵌套存储名称；追加合并时镜像源库的拼写
 */
void AltiumPcbLibWriter::writeFootprintStorage(OLECompoundWriter& ole,
                                               const AltiumPcbComponent& component,
                                               const QString& sectionKey,
                                               const QString& uidStorageName) {
    ole.addStorage(sectionKey);
    QString basePath = sectionKey;  // 封装存储根路径。

    // Header 流（图元数量）
    QByteArray hdrData;  // 封装 Header 流数据。
    AltiumBinaryWriter hdr(hdrData);  // 封装 Header 写入器。
    hdr.writeUInt32(static_cast<uint32_t>(countPrimitives(component)));
    ole.writeStream(basePath, "Header", hdrData);

    // Parameters 流
    QByteArray paramsData;  // Parameters 流数据。
    writeFootprintParameters(paramsData, component);
    ole.writeStream(basePath, "Parameters", paramsData);

    // WideStrings 流
    QByteArray wsData;  // WideStrings 流数据。
    writeWideStrings(wsData, component);
    ole.writeStream(basePath, "WideStrings", wsData);

    // Data 流
    QByteArray dataData;  // Data 流数据。
    writeFootprintData(dataData, component);
    ole.writeStream(basePath, "Data", dataData);

    // 唯一标识嵌套存储
    ole.addStorage(basePath, uidStorageName);
    const QString uidBase = basePath + QLatin1Char('/') + uidStorageName;  // 唯一标识存储路径。
    QByteArray uidHdrData;  // 唯一标识 Header 流数据。
    AltiumBinaryWriter uidHdr(uidHdrData);  // 唯一标识 Header 写入器。
    uidHdr.writeUInt32(static_cast<uint32_t>(countPrimitives(component)));
    ole.writeStream(uidBase, "Header", uidHdrData);

    QByteArray uidData;  // 唯一标识 Data 流数据。
    writeUniqueIdPrimitiveInformation(uidData, component);
    ole.writeStream(uidBase, "Data", uidData);

    // ExtendedPrimitiveInformation 流（仅当有扩展信息时写入）
    if (!component.extendedPrimitives.isEmpty()) {
        ole.addStorage(basePath, "ExtendedPrimitiveInformation");
        QByteArray extHdrData;  // 扩展信息 Header 流数据。
        AltiumBinaryWriter extHdr(extHdrData);  // 扩展信息 Header 写入器。
        extHdr.writeUInt32(static_cast<uint32_t>(component.extendedPrimitives.size()));
        ole.writeStream(basePath + "/ExtendedPrimitiveInformation", "Header", extHdrData);

        QByteArray extData;  // 扩展信息 Data 流数据。
        writeExtendedPrimitiveInformation(extData, component);
        ole.writeStream(basePath + "/ExtendedPrimitiveInformation", "Data", extData);
    }
}

/**
 * @brief 写入封装参数
 * @param buffer 目标数据缓冲区
 * @param component 封装数据
 */
void AltiumPcbLibWriter::writeFootprintParameters(QByteArray& buffer, const AltiumPcbComponent& component) {
    AltiumBinaryWriter writer(buffer);

    QMap<QString, QString> params;  // 封装参数键值表。
    params["PATTERN"] = component.name;
    params["HEIGHT"] = QString::number(AltiumCoord::mmToRaw(component.height));
    if (!component.description.isEmpty()) {
        params["DESCRIPTION"] = component.description;
    }
    params["ITEMGUID"] = "";
    params["REVISIONGUID"] = "";

    writer.writeCStringParameterBlock(params);
}

/**
 * @brief 写入封装数据（二进制图元）
 * @param buffer 目标数据缓冲区
 * @param component 封装数据
 */
void AltiumPcbLibWriter::writeFootprintData(QByteArray& buffer, const AltiumPcbComponent& component) {
    AltiumBinaryWriter writer(buffer);
    AltiumPcbPrimitiveWriter primitiveWriter(*this);

    // 写入封装名称
    writer.writeStringBlock(component.name);

    // 写入所有图元
    for (const AltiumPcbPad& pad : component.pads) {
        primitiveWriter.writePad(writer, pad);
    }
    for (const AltiumPcbTrack& track : component.tracks) {
        primitiveWriter.writeTrack(writer, track, 0);
    }
    for (const AltiumPcbArc& arc : component.arcs) {
        primitiveWriter.writeArc(writer, arc);
    }
    for (const AltiumPcbText& text : component.texts) {
        primitiveWriter.writeText(writer, text);
    }
    for (const AltiumPcbFill& fill : component.fills) {
        primitiveWriter.writeFill(writer, fill);
    }
    for (const AltiumPcbRegion& region : component.regions) {
        primitiveWriter.writeRegion(writer, region);
    }
    for (const AltiumPcbComponentBody& body : component.bodies) {
        primitiveWriter.writeComponentBody(writer, body);
    }
}

/**
 * @brief 写入宽字符串流
 * @param buffer 目标数据缓冲区
 * @param component 封装数据
 */
void AltiumPcbLibWriter::writeWideStrings(QByteArray& buffer, const AltiumPcbComponent& component) {
    AltiumBinaryWriter writer(buffer);

    // 收集所有需要广字符串的文本
    m_wideStrings.clear();
    for (const AltiumPcbText& text : component.texts) {
        addWideString(text.text);
    }

    QMap<QString, QString> params;  // 宽字符串参数键值表。
    for (int i = 0; i < m_wideStrings.size(); ++i) {
        QString encoded;  // 当前文本的 Unicode 编码串。
        const QString& text = m_wideStrings[i];  // 当前宽字符串。
        for (int j = 0; j < text.size(); ++j) {
            if (j > 0)
                encoded += ",";
            encoded += QString::number(static_cast<int>(text.at(j).unicode()));
        }
        params[QString("ENCODEDTEXT%1").arg(i)] = encoded;
    }

    writer.writeCStringParameterBlock(params);
}

/**
 * @brief 写入通用图元头部（13 字节）
 * @param writer 二进制写入器
 * @param layer 图元层编号
 * @param flags 图元标志位
 */
void AltiumPcbLibWriter::writeCommonPrimitiveHeader(AltiumBinaryWriter& writer, uint8_t layer, uint16_t flags) {
    writer.writeUInt8(layer);
    writer.writeUInt16(flags);
    // PcbLib 图元不属于已放置的 board component/net/polygon，五个索引均为 -1。
    writer.writeBytes(QByteArray(10, static_cast<char>(0xFF)));
}

/**
 * @brief 编码图元标志位
 * @param isLocked 是否锁定图元
 * @param isTentingTop 是否覆盖顶层阻焊
 * @param isTentingBottom 是否覆盖底层阻焊
 * @param isKeepout 是否为禁止区图元
 * @details 根据图元属性生成 Altium 标志字：
 *   Bit 2 = Unlocked, Bit 3 = Saved, Bit 5 = TentingTop, Bit 6 = TentingBottom, Bit 9 = Keepout
 */
uint16_t AltiumPcbLibWriter::encodePrimitiveFlags(bool isLocked,
                                                  bool isTentingTop,
                                                  bool isTentingBottom,
                                                  bool isKeepout) {
    uint16_t flags = AltiumConstants::PCB_FLAG_SAVED;  // 已编码的图元标志位。
    if (!isLocked) {
        flags |= 0x04;  // Unlocked
    }
    if (isTentingTop) {
        flags |= AltiumConstants::PCB_FLAG_TENTING_TOP;
    }
    if (isTentingBottom) {
        flags |= AltiumConstants::PCB_FLAG_TENTING_BOTTOM;
    }
    if (isKeepout) {
        flags |= AltiumConstants::PCB_FLAG_KEEPOUT;
    }
    return flags;
}

/**
 * @brief 写入元件图元的唯一标识索引表
 * @param buffer 目标数据缓冲区
 * @param component 封装数据
 */
void AltiumPcbLibWriter::writeUniqueIdPrimitiveInformation(QByteArray& buffer, const AltiumPcbComponent& component) {
    AltiumBinaryWriter writer(buffer);

    // 按图元顺序写入唯一标识信息，确保后续记录可以通过索引稳定关联。
    auto writeEntry = [&](const char* objectName, int index) {
        QMap<QString, QString> params;  // 当前图元唯一标识参数。
        if (index > 0) {
            params["PRIMITIVEINDEX"] = QString::number(index);
        }
        params["PRIMITIVEOBJECTID"] = QString::fromLatin1(objectName);
        writer.writeCStringParameterBlock(params);
    };

    int idx = 0;  // 当前图元序号。
    for (int i = 0; i < component.pads.size(); ++i, ++idx)
        writeEntry("Pad", idx);
    for (int i = 0; i < component.tracks.size(); ++i, ++idx)
        writeEntry("Track", idx);
    for (int i = 0; i < component.arcs.size(); ++i, ++idx)
        writeEntry("Arc", idx);
    for (int i = 0; i < component.texts.size(); ++i, ++idx)
        writeEntry("Text", idx);
    for (int i = 0; i < component.fills.size(); ++i, ++idx)
        writeEntry("Fill", idx);
    for (int i = 0; i < component.regions.size(); ++i, ++idx)
        writeEntry("Region", idx);
    for (int i = 0; i < component.bodies.size(); ++i, ++idx)
        writeEntry("ComponentBody", idx);
}

/**
 * @brief 写入图元扩展信息
 * @details 为需要额外属性的图元（如自定义焊盘遮罩扩展）写入参数块。
 * @param buffer 目标数据缓冲区
 * @param component 封装数据
 */
void AltiumPcbLibWriter::writeExtendedPrimitiveInformation(QByteArray& buffer, const AltiumPcbComponent& component) {
    AltiumBinaryWriter writer(buffer);

    for (const AltiumPcbExtendedPrimitiveInfo& info : component.extendedPrimitives) {
        QMap<QString, QString> params;  // 当前扩展图元参数。
        params["PRIMITIVEINDEX"] = QString::number(info.primitiveIndex);
        params["PRIMITIVEOBJECTID"] = info.objectName;
        for (auto it = info.params.constBegin(); it != info.params.constEnd(); ++it) {
            params[it.key()] = it.value();
        }
        writer.writeCStringParameterBlock(params);
    }
}

}  // namespace EasyKiConverter
