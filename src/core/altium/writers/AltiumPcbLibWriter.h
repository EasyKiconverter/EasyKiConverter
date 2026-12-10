#pragma once

#include "compound/OLECompoundWriter.h"
#include "models/AltiumPcbComponent.h"
#include "utils/AltiumBinaryWriter.h"

#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

namespace EasyKiConverter {

class AltiumPcbPrimitiveWriter;
class AltiumPcbInputValidator;
class OLECompoundReader;

/**
 * @brief Altium PcbLib 文件写入器
 * @details 分层生成 CFB 容器、库级配置、封装目录和强类型图元记录；每一层均保持
 *          自己的长度与索引不变量，避免依赖不可审查的二进制模板。
 */
class AltiumPcbLibWriter {
public:
    /**
     * @brief 写入 PcbLib 文件
     * @param components 封装列表
     * @param filePath 输出文件路径
     * @param libraryName 库名称
     * @return 是否成功
     */
    bool write(const QList<AltiumPcbComponent>& components,
               const QString& filePath,
               const QString& libraryName = QString());

    /**
     * @brief 向既有 PcbLib 库追加封装
     * @details 既有封装 Storage、Library 资源与 FileHeader 按原始字节复制；
     *          与既有封装同名（不区分大小写）的条目跳过，保留手工修改；
     *          目标文件不存在或既有库损坏时返回 false 且不修改目标文件。
     * @param filePath 既有库文件路径
     * @param newComponents 待追加的封装列表
     * @return 写入成功时返回 true；全部同名跳过时不修改文件并返回 true
     */
    bool writeAppending(const QString& filePath, const QList<AltiumPcbComponent>& newComponents);

    /**
     * @brief 获取最近一次写入产生的非致命诊断
     * @return 被修正的非有限浮点字段诊断列表
     */
    QStringList diagnostics() const {
        return m_diagnostics;
    }

private:
    // ---- 文件级写入 ----
    void writeFileHeader(OLECompoundWriter& ole);
    void writeSectionKeys(OLECompoundWriter& ole,
                          const QList<AltiumPcbComponent>& components,
                          const QStringList& sectionKeys);
    void writeLibraryStorage(OLECompoundWriter& ole,
                             const QList<AltiumPcbComponent>& components,
                             const QString& filePath);
    void writeLibraryData(QByteArray& buffer, const QList<AltiumPcbComponent>& components, const QString& filePath);
    void writeModelsStorage(OLECompoundWriter& ole, const QList<AltiumPcbComponent>& components);

    // ---- 封装级写入 ----
    void writeFootprintStorage(OLECompoundWriter& ole,
                               const AltiumPcbComponent& component,
                               const QString& sectionKey,
                               const QString& uidStorageName = QStringLiteral("UniqueIdPrimitiveInformation"));
    void writeFootprintParameters(QByteArray& buffer, const AltiumPcbComponent& component);
    void writeFootprintData(QByteArray& buffer, const AltiumPcbComponent& component);
    void writeWideStrings(QByteArray& buffer, const AltiumPcbComponent& component);

    // ---- 追加合并 ----
    bool writeMergedSectionKeys(OLECompoundWriter& ole,
                                const OLECompoundReader& source,
                                const QList<AltiumPcbComponent>& componentsToAdd,
                                const QStringList& newKeys);
    static QVector<QPair<QString, QString>> collectSectionKeyMappings(const QList<AltiumPcbComponent>& components,
                                                                      const QStringList& sectionKeys);
    QString probeUidStorageName(const QStringList& sourcePaths, const QSet<QString>& footprintKeysFolded);
    bool existingModelBaseline(const OLECompoundReader& source,
                               const QStringList& sourcePaths,
                               quint32* existingModelCount,
                               int* modelNumberBase);
    bool mergeLibraryData(OLECompoundWriter& ole, const OLECompoundReader& source, const QStringList& newNames);
    bool copyStorageStreams(OLECompoundWriter& ole,
                            const OLECompoundReader& source,
                            const QStringList& sourcePaths,
                            const QString& storagePath,
                            const QStringList& excludedRelativePaths,
                            QSet<QString>& createdStorages);
    bool ensureStorage(OLECompoundWriter& ole, const QString& storagePath, QSet<QString>& createdStorages);
    QByteArray buildModelMetadataEntry(const AltiumPcbComponent::Model3D& model);

    // ---- 辅助 ----
    void writeCommonPrimitiveHeader(AltiumBinaryWriter& writer, uint8_t layer, uint16_t flags);
    static uint16_t encodePrimitiveFlags(bool isLocked, bool isTentingTop, bool isTentingBottom, bool isKeepout);
    void writeUniqueIdPrimitiveInformation(QByteArray& buffer, const AltiumPcbComponent& component);
    void writeExtendedPrimitiveInformation(QByteArray& buffer, const AltiumPcbComponent& component);
    uint32_t toV7LayerId(uint8_t layer) const;
    double normalizeFiniteValue(double value, double fallback, const QString& context);
    bool validateComponents(const QList<AltiumPcbComponent>& components, const QString& filePath);
    int countPrimitives(const AltiumPcbComponent& component) const;
    QString buildLibraryMetadata(const QString& filePath) const;

    /**
     * @brief 允许图元写入器复用文件级校验、层映射和字符串状态。
     */
    friend class AltiumPcbPrimitiveWriter;
    friend class AltiumPcbInputValidator;

    // 广字符串管理
    int addWideString(const QString& text);
    QStringList m_wideStrings;  ///< 当前库待写入的宽字符串列表。
    QStringList m_diagnostics;  ///< 最近一次写入产生的非致命诊断列表。
};

}  // namespace EasyKiConverter
