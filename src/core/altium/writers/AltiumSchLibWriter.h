#pragma once

#include "AltiumSchFontRegistry.h"
#include "compound/OLECompoundWriter.h"
#include "models/AltiumSchComponent.h"
#include "utils/AltiumBinaryWriter.h"

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

namespace EasyKiConverter {

/**
 * @brief Altium SchLib 文件写入器
 * @details 将 AltiumSchComponent 列表写入 .SchLib 格式的 OLE 复合文档。
 *
 * OLE 流结构：
 * Root/
 *   FileHeader          — 库头参数 + 元件名称列表
 *   SectionKeys         — 元件名到存储键的映射（可选）
 *   <SectionKey>/       — 每个元件一个存储区
 *     Data              — 所有图元记录
 *   Storage             — 嵌入图像数据（可选）
 *
 * 文件索引、组件记录及子图元归属在同一模型上计算，保证 Header 的计数与 Data 流一致。
 */
class AltiumSchLibWriter {
public:
    /**
     * @brief 写入 SchLib 文件
     * @param components 元件列表
     * @param filePath 输出文件路径
     * @param libraryName 库名称
     * @return 是否成功
     */
    bool write(const QList<AltiumSchComponent>& components,
               const QString& filePath,
               const QString& libraryName = QString());

    /**
     * @brief 向已有 SchLib 文件追加新组件
     * @param filePath 已有 SchLib 文件路径；合并结果写回同一路径
     * @param newComponents 待追加的新组件列表
     * @param libraryName 库名称
     * @return 成功返回 true；既有文件无法读取或校验失败返回 false
     * @details 追加语义：名称与既有组件相同（不区分大小写）的组件被跳过；
     *          既有组件的 Data 流按原始字节复制，手工修改不会被改写；
     *          没有可追加的组件时不写文件。FileHeader、SectionKeys 和 Storage
     *          按合并结果重写，既有库的其余头部字段原样保留。
     */
    bool writeAppending(const QString& filePath,
                        const QList<AltiumSchComponent>& newComponents,
                        const QString& libraryName = QString());

    /**
     * @brief 获取最近一次写入产生的非致命诊断
     * @return 图片、字体、Owner、几何和文本等输入被跳过、规范化或回退时的诊断列表
     */
    QStringList diagnostics() const {
        return m_diagnostics;
    }

private:
    friend class AltiumSchGraphicOrderWriter;
    friend class AltiumSchImageRecordWriter;
    friend class AltiumSchPinRecordWriter;
    friend class AltiumSchPrimitiveRecordWriter;
    friend class AltiumSchComponentRecordWriter;
    friend class AltiumSchTextRecordWriter;
    friend class AltiumSchLibraryHeaderWriter;
    friend class AltiumSchImageStorageWriter;
    friend class AltiumSchComponentStorageWriter;
    friend class AltiumSchOwnershipValidator;
    friend class AltiumSchGeometryValidator;
    friend class AltiumSchInputValidator;

    // ---- 文件级写入 ----
    void writeFileHeader(OLECompoundWriter& ole, const QList<AltiumSchComponent>& components);
    void writeSectionKeys(OLECompoundWriter& ole,
                          const QList<AltiumSchComponent>& components,
                          const QStringList& sectionKeys);
    void writeComponentStorage(OLECompoundWriter& ole, const AltiumSchComponent& component, const QString& sectionKey);

    // ---- 记录写入 ----
    void writeComponentRecord(AltiumBinaryWriter& writer, const AltiumSchComponent& component);
    void writePinRecord(AltiumBinaryWriter& writer, const AltiumSchPin& pin);
    void writeRectangleRecord(AltiumBinaryWriter& writer, const AltiumSchRectangle& rect);
    void writeRoundRectangleRecord(AltiumBinaryWriter& writer, const AltiumSchRoundRectangle& rect);
    void writeLineRecord(AltiumBinaryWriter& writer, const AltiumSchLine& line);
    void writeArcRecord(AltiumBinaryWriter& writer, const AltiumSchArc& arc);
    void writePolygonRecord(AltiumBinaryWriter& writer, const AltiumSchPolygon& polygon);
    void writeEllipseRecord(AltiumBinaryWriter& writer, const AltiumSchEllipse& ellipse);
    void writePieRecord(AltiumBinaryWriter& writer, const AltiumSchPie& pie);
    void writeEllipticalArcRecord(AltiumBinaryWriter& writer, const AltiumSchEllipticalArc& arc);
    void writePolylineRecord(AltiumBinaryWriter& writer, const AltiumSchPolyline& polyline);
    void writePathRecord(AltiumBinaryWriter& writer, const AltiumSchPath& path);
    void writeBezierRecord(AltiumBinaryWriter& writer, const AltiumSchBezier& bezier);
    void writeIeeeRecord(AltiumBinaryWriter& writer, const AltiumSchIeee& ieee);
    void writeTextRecord(AltiumBinaryWriter& writer, const AltiumSchText& text);
    void writeTextFrameRecord(AltiumBinaryWriter& writer, const AltiumSchTextFrame& frame);
    void writeImageRecord(AltiumBinaryWriter& writer, const AltiumSchImage& image);
    void prepareImageStorageNames(const QList<AltiumSchComponent>& components,
                                  const QStringList& reservedImageNames = QStringList());
    void writeImageStorage(OLECompoundWriter& ole, const QList<AltiumSchComponent>& components);
    void writeComponentParameterRecords(AltiumBinaryWriter& writer, const AltiumSchComponent& component);
    void writeImplementationRecords(AltiumBinaryWriter& writer, const AltiumSchComponent& component);
    bool validateGeometry(const AltiumSchComponent& component);
    bool validatePartOwnership(const AltiumSchComponent& component);

    // ---- 辅助 ----
    QString getSectionKey(const QString& name) const;
    void addCoordParam(QMap<QString, QString>& params, const QString& key, int raw);
    void addColorParam(QMap<QString, QString>& params, const QString& key, uint32_t color);
    void addUniqueID(QMap<QString, QString>& params);
    void addContentIndex(QMap<QString, QString>& params);
    int componentRecordCount(const AltiumSchComponent& component) const;
    int componentParameterRecordCount(const AltiumSchComponent& component) const;
    int normalizeOwnerPartId(int ownerPartId, const QString& context);
    double normalizeFiniteAngle(double angle, double fallback, const QString& context);
    void addOwnerParams(QMap<QString, QString>& params, int ownerPartId);

    // 字体表管理
    AltiumSchFontRegistry m_fontRegistry;
    QHash<const AltiumSchImage*, QString> m_embeddedImageNames;  ///< 图片对象到 Storage 文件名的映射。
    int m_uniqueIdCounter = 0;  ///< 当前库文件的记录唯一标识计数器。
    int m_nextIndexInSheet = 0;  ///< 当前组件 Data 流的共享内容记录序号。
    QString m_libraryName;  ///< 当前输出 PcbLib 引用名称。
    QStringList m_diagnostics;  ///< 最近一次写入产生的诊断信息。
};

}  // namespace EasyKiConverter
