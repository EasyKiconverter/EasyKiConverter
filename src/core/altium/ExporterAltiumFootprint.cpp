#include "ExporterAltiumFootprint.h"

#include "AltiumFootprintGeometryNormalizer.h"
#include "AltiumStepSeating.h"
#include "utils/AltiumConstants.h"
#include "utils/AltiumCoord.h"
#include "utils/AltiumLayerMap.h"
#include "utils/AltiumModelPlacement.h"
#include "utils/AltiumWriterUtils.h"

#include <QDebug>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>
#include <limits>

namespace EasyKiConverter {

/** @brief 跨平台计算使用的圆周率。 */
constexpr double kPi = 3.14159265358979323846;

/**
 * @brief 规范化 STEP 头部（ISO-10303-21 HEADER 段）——见头文件说明。
 */
QByteArray ExporterAltiumFootprint::normalizeStepHeader(const QByteArray& step) {
    const int dataStart = step.indexOf("DATA;");
    if (dataStart < 0) {
        return step;
    }
    QString header = QString::fromLatin1(step.left(dataStart));  ///< DATA 段之前的 STEP 头部。
    const QByteArray tail = step.mid(dataStart);
    static const QRegularExpression schemaRe(QStringLiteral(
        "FILE_SCHEMA\\s*\\(\\s*\\(\\s*'AUTOMOTIVE_DESIGN'\\s*\\)\\s*\\)\\s*;?"));  ///< EasyEDA 裸 AP214 声明。
    const auto schema = schemaRe.match(header);  ///< 允许规范化的 schema 记录。
    if (!schema.hasMatch()) {
        return step;
    }
    header.replace(schema.capturedStart(),
                   schema.capturedLength(),
                   QStringLiteral("FILE_SCHEMA(('AUTOMOTIVE_DESIGN { 1 0 10303 214 1 1 1 1 }'));"));
    // implementation_level：'1' → '2;1'，description 组原样保留。
    static const QRegularExpression descRe(
        QStringLiteral("FILE_DESCRIPTION\\s*\\(\\s*(\\([^)]*\\))\\s*,\\s*'([^']*)'\\s*\\)\\s*;?"));
    auto descIt = descRe.match(header);
    if (descIt.hasMatch() && descIt.captured(2) == QStringLiteral("1")) {
        header.replace(descIt.capturedStart(),
                       descIt.capturedLength(),
                       QStringLiteral("FILE_DESCRIPTION(\n/* description */ %1,\n/* implementation_level */ '2;1');")
                           .arg(descIt.captured(1)));
    }
    return header.toLatin1() + tail;
}

static bool stepVertexBounds(const QByteArray& step,
                             double* minX,
                             double* maxX,
                             double* minY,
                             double* maxY,
                             double* minZ,
                             double* maxZ,
                             double* legCenterX = nullptr,
                             double* legCenterY = nullptr);

namespace {

/**
 * @brief 将封装图元整体按 Y 轴镜像。
 * @details EasyEDA 封装画布是俯视且 Y 轴向下，而 Altium PCB 俯视坐标系 Y 轴向上。
 *          若不做镜像，导出的封装相对 3D 模型呈镜像（焊盘排布上下颠倒）。
 *          3D 模型几何不受影响：模型按原始 STEP 坐标渲染（与 Altium 放置后的
 *          焊盘图案同向）；模型放置偏移与底面贴板的
 *          DZ 抬升由 generateComponentBody 按 STEP 包围盒与孔通行 seating 计算。
 * @param component 待转换的 Altium 封装组件。
 */
void mirrorPrimitivesForAltium(AltiumPcbComponent& component) {
    for (auto& pad : component.pads) {
        pad.locationY = -pad.locationY;
        pad.rotation = -pad.rotation;
    }
    for (auto& track : component.tracks) {
        track.startY = -track.startY;
        track.endY = -track.endY;
    }
    for (auto& arc : component.arcs) {
        arc.centerY = -arc.centerY;
        // Y 镜像取负角度即可保住弧段方向，是否交换起止角取决于弧在画布中的扫掠方向：
        // 存储的 endAngle − startAngle 是带符号扫掠。逆时针数值扫掠（SVG sweep=1，含 0→360
        // 整圆）镜像后在 Altium 逆时针坐标系中需要交换起止角（与原实现一致）；顺时针扫掠
        // （SVG sweep=0，如封装轮廓中的大半径短弧）交换会得到互补弧（接近整圆），仅取负即可。
        const double startAngle = arc.startAngle;
        const double endAngle = arc.endAngle;
        const bool swapAngles = endAngle > startAngle;
        arc.startAngle = swapAngles ? -endAngle : -startAngle;
        arc.endAngle = swapAngles ? -startAngle : -endAngle;
    }
    for (auto& fill : component.fills) {
        fill.corner1Y = -fill.corner1Y;
        fill.corner2Y = -fill.corner2Y;
    }
    for (auto& region : component.regions) {
        for (QPointF& vertex : region.vertices)
            vertex = QPointF(vertex.x(), -vertex.y());
    }
    for (auto& text : component.texts) {
        text.locationY = -text.locationY;
        text.rotation = -text.rotation;
    }
}

}  // namespace

/**
 * @brief 导出单个封装
 * @param footprint 待导出的封装 IR。
 * @param filePath 输出文件路径。
 * @param model3DPath 可选的 STEP 文件路径。
 * @return 导出是否成功。
 */
bool ExporterAltiumFootprint::exportFootprint(const IR::FootprintComponentIR& footprint,
                                              const QString& filePath,
                                              const QString& model3DPath) {
    m_diagnostics.clear();
    QList<AltiumPcbComponent> components;  // 待写入单个封装文件的组件列表。
    AltiumPcbComponent converted = convertFootprint(footprint, model3DPath, true);  ///< 转换结果。
    if (m_convertFailed) {
        return false;
    }
    components.append(converted);
    bool ok = m_writer.write(components, filePath);  // PcbLib 写入结果。
    m_diagnostics.append(m_writer.diagnostics());
    if (!ok) {
        qWarning() << "ExporterAltiumFootprint: Failed to write footprint to" << filePath;
    }
    return ok;
}

/**
 * @brief 导出封装库
 * @param footprints 待导出的封装列表。
 * @param libName 输出库名称。
 * @param filePath 输出文件路径。
 * @param preferWrl 是否优先使用 WRL 模型。
 * @param exportStep 是否导出 STEP 模型。
 * @param libraryDescription 库描述。
 * @param libraryKeywords 库关键词。
 * @param useAbsolutePaths 是否使用绝对模型路径。
 * @param model3DBaseDir 3D 模型基础目录。
 * @return 导出是否成功。
 */
bool ExporterAltiumFootprint::exportFootprintLibrary(const QList<IR::FootprintComponentIR>& footprints,
                                                     const QString& libName,
                                                     const QString& filePath,
                                                     bool preferWrl,
                                                     bool exportStep,
                                                     bool appendMode,
                                                     bool updateMode,
                                                     const QString& libraryDescription,
                                                     const QString& libraryKeywords,
                                                     bool useAbsolutePaths,
                                                     const QString& model3DBaseDir) {
    m_diagnostics.clear();
    const bool targetExists = QFile::exists(filePath);
    if (targetExists && updateMode) {
        // 更新模式会覆盖既有封装的手工修改，须作为独立的显式操作开放，此处显式拒绝。
        const QString diagnostic = QStringLiteral("Altium PcbLib 暂不支持在已有库上更新，已拒绝覆盖: %1").arg(filePath);
        m_diagnostics.append(diagnostic);
        qWarning() << "ExporterAltiumFootprint:" << diagnostic;
        return false;
    }
    QList<AltiumPcbComponent> components;  // 待写入封装库的组件列表。
    for (const IR::FootprintComponentIR& fp : footprints) {
        // 已加载模型只代表数据可用，是否嵌入由本次导出选项决定。
        AltiumPcbComponent converted = convertFootprint(fp, {}, exportStep);  ///< 转换结果。
        if (m_convertFailed) {
            return false;
        }
        components.append(converted);
    }
    bool ok;  // PcbLib 写入结果。
    if (targetExists && appendMode) {
        // 追加模式：在既有库上合并新封装，既有封装保持原始字节。
        ok = m_writer.writeAppending(filePath, components);
    } else {
        if (appendMode && !targetExists) {
            // 目标库不存在时追加请求退化为全新创建（例如既有库在复制前已被移除）。
            const QString diagnostic =
                QStringLiteral("Altium PcbLib 目标库不存在，追加请求退化为全新创建: %1").arg(filePath);
            m_diagnostics.append(diagnostic);
            qWarning() << "ExporterAltiumFootprint:" << diagnostic;
        }
        ok = m_writer.write(components, filePath, libName);
    }
    m_diagnostics.append(m_writer.diagnostics());
    if (!ok) {
        if (m_diagnostics.isEmpty()) {
            m_diagnostics.append(QStringLiteral("Altium PcbLib 封装库写入失败: %1").arg(filePath));
        }
        qWarning() << "ExporterAltiumFootprint: Failed to write footprint library to" << filePath;
    }
    return ok;
}

/**
 * @brief FootprintComponentIR → AltiumPcbComponent
 * @param data 封装组件 IR。
 * @param model3DPath 可选的 STEP 文件路径。
 * @return 转换后的 Altium 封装组件。
 */
/**
 * @brief 将线宽钳制为 Altium 合法正数。
 * @param width 源线宽（mm）。
 * @param clamped 输出是否发生有损钳制。
 * @return 正数线宽；非法或零值回退 0.1mm 并置位 clamped。
 */
double clampStrokeWidthMm(double width, bool* clamped = nullptr) {
    if (std::isfinite(width) && width > 0.0) {
        if (clamped)
            *clamped = false;
        return width;
    }
    if (clamped)
        *clamped = true;
    return 0.1;
}

/**
 * @brief 将层号映射为 Altium 合法范围 1..74。
 * @param layer 源层号。
 * @return 合法层号；无法映射时返回 0，由调用方诊断并跳过图元。
 */
uint8_t toAltiumLayerOrInvalid(int layer) {
    if (layer < 1 || layer > 74)
        return 0;
    return static_cast<uint8_t>(layer);
}

/**
 * @brief 将封装及模型转换为原生记录，无法保留制造属性时设置失败状态。
 * @param data 来源封装及局部钻孔几何。
 * @param model3DPath 可选的外部模型路径。
 * @param exportStep 是否嵌入 STEP 数据。
 */
AltiumPcbComponent ExporterAltiumFootprint::convertFootprint(const IR::FootprintComponentIR& data,
                                                             const QString& model3DPath,
                                                             bool exportStep) {
    m_convertFailed = false;  ///< 本次转换是否遇到不可恢复错误。
    AltiumPcbComponent component;  // 转换后的 Altium 封装组件。
    // 名称/描述折算为 Latin-1（与符号导出同一折算，保证 Altium 按名称匹配的两者一致）。
    component.name = AltiumWriterUtils::toAltiumLatin1(data.name);
    component.description = AltiumWriterUtils::toAltiumLatin1(data.description);
    component.height = data.height;  // IR height 已经是 mm

    // 转换焊盘：任一焊盘层映射失败则整封装转换失败，不写入电气属性错误的库。
    for (const IR::FootprintPadIR& pad : data.pads) {
        if (pad.localGeometry && pad.shape == IR::PadShape::Polygon) {
            m_diagnostics.append(
                QStringLiteral("Altium PcbLib 暂无法保留封装 %1 焊盘 %2 的局部多边形铜形").arg(data.name, pad.number));
            m_convertFailed = true;
            return component;
        }
        if (!pad.copperOffset.isNull()) {
            m_diagnostics.append(
                QStringLiteral("Altium PcbLib 暂无法保留封装 %1 焊盘 %2 的钻孔与铜形偏移").arg(data.name, pad.number));
            m_convertFailed = true;
            return component;
        }
        AltiumPcbPad altiumPad = convertPad(pad);  ///< 转换后的焊盘。
        if (m_convertFailed) {
            return component;
        }
        component.pads.append(altiumPad);
    }

    // IR 折线必须逐段展开。PcbLib Track 原语只表示一个起点和终点，
    // 直接取首尾点会把折线错误地压成一条对角线。
    for (const IR::FootprintTrackIR& track : data.tracks) {
        const auto layer = toAltiumLayerOrInvalid(AltiumLayerMap::fromLayerTypeToAltium(track.layer));  ///< 映射层号。
        if (layer == 0) {
            m_diagnostics.append(QStringLiteral("封装 %1 走线层 %2 无法映射到 Altium，已跳过该图元")
                                     .arg(data.name)
                                     .arg(static_cast<int>(track.layer)));
            continue;
        }
        for (int i = 1; i < track.points.size(); ++i) {
            IR::FootprintTrackIR segment = track;  // 当前折线段的临时 IR 表示。
            segment.points = {track.points[i - 1], track.points[i]};
            component.tracks.append(convertTrack(segment));
        }
    }

    // 独立安装孔用非电镀 MultiLayer pad 表示，使孔径、钻孔属性和图元归属
    // 都进入同一套已验证的 pad 序列化路径。
    for (const IR::FootprintHoleIR& hole : data.holes) {
        AltiumPcbPad pad;  // 由独立机械孔生成的非电镀焊盘。
        pad.locationX = AltiumCoord::mmToRaw(hole.center.x());
        pad.locationY = AltiumCoord::mmToRaw(hole.center.y());
        pad.holeSize = AltiumCoord::mmToRaw(hole.radius * 2.0);
        pad.sizeTopX = pad.sizeMidX = pad.sizeBotX = pad.holeSize;
        pad.sizeTopY = pad.sizeMidY = pad.sizeBotY = pad.holeSize;
        pad.shapeTop = pad.shapeMid = pad.shapeBot = AltiumConstants::PCB_PAD_SHAPE_ROUND;
        pad.layer = AltiumConstants::PCB_LAYER_MULTI;
        pad.isSMD = false;
        pad.isPlated = false;
        pad.isLocked = hole.isLocked;
        component.pads.append(pad);
    }

    // 转换圆
    for (const IR::FootprintCircleIR& circle : data.circles) {
        if (toAltiumLayerOrInvalid(AltiumLayerMap::fromLayerTypeToAltium(circle.layer)) == 0) {
            m_diagnostics.append(QStringLiteral("封装 %1 圆图层 %2 无法映射到 Altium，已跳过该图元")
                                     .arg(data.name)
                                     .arg(static_cast<int>(circle.layer)));
            continue;
        }
        component.arcs.append(convertCircle(circle));
    }

    // 转换弧线
    for (const IR::FootprintArcIR& arc : data.arcs) {
        if (toAltiumLayerOrInvalid(AltiumLayerMap::fromLayerTypeToAltium(arc.layer)) == 0) {
            m_diagnostics.append(QStringLiteral("封装 %1 圆弧层 %2 无法映射到 Altium，已跳过该图元")
                                     .arg(data.name)
                                     .arg(static_cast<int>(arc.layer)));
            continue;
        }
        component.arcs.append(convertArc(arc));
    }

    // 转换矩形
    for (const IR::FootprintRectangleIR& rect : data.rectangles) {
        if (toAltiumLayerOrInvalid(AltiumLayerMap::fromLayerTypeToAltium(rect.layer)) == 0) {
            m_diagnostics.append(QStringLiteral("封装 %1 矩形层 %2 无法映射到 Altium，已跳过该图元")
                                     .arg(data.name)
                                     .arg(static_cast<int>(rect.layer)));
            continue;
        }
        component.fills.append(convertRectangle(rect));
    }

    // 转换文本
    for (const IR::FootprintTextIR& text : data.texts) {
        if (toAltiumLayerOrInvalid(AltiumLayerMap::fromLayerTypeToAltium(text.layer)) == 0) {
            m_diagnostics.append(QStringLiteral("封装 %1 文本层 %2 无法映射到 Altium，已跳过该图元")
                                     .arg(data.name)
                                     .arg(static_cast<int>(text.layer)));
            continue;
        }
        component.texts.append(convertText(text));
    }

    // 保留原始区域。EasyEDA 的 99 层无法可靠区分外形与禁布，按 IR 的禁止区语义输出并报告。
    for (const IR::FootprintRegionIR& region : data.regions) {
        if (toAltiumLayerOrInvalid(AltiumLayerMap::fromLayerTypeToAltium(region.layer)) == 0) {
            m_diagnostics.append(QStringLiteral("封装 %1 区域层 %2 无法映射到 Altium，已跳过该图元")
                                     .arg(data.name)
                                     .arg(static_cast<int>(region.layer)));
            continue;
        }
        if (region.ambiguousKeepOut) {
            m_diagnostics.append(
                QStringLiteral("封装 %1 的 EasyEDA 99 层区域语义不明确，已按禁止区保留").arg(data.name));
        }
        component.regions.append(convertSolidRegion(region));
    }

    // 板框同样是逐段线原语；保留 IR 的层和线宽，不引入导入器特有假设。
    for (const IR::FootprintOutlineIR& outline : data.outlines) {
        for (int i = 1; i < outline.points.size(); ++i) {
            IR::FootprintTrackIR segment;  // 当前板框线段的临时 IR 表示。
            segment.points = {outline.points[i - 1], outline.points[i]};
            // 轮廓线宽可能为 0（来源未声明）；钳制为最小合法线宽并记有损转换诊断。
            bool outlineWidthClamped = false;  ///< 轮廓线宽是否发生有损钳制。
            segment.width = clampStrokeWidthMm(outline.strokeWidth, &outlineWidthClamped);
            if (outlineWidthClamped) {
                m_diagnostics.append(
                    QStringLiteral("轮廓线宽 %1 非法或为零，已钳制为 0.1mm（有损转换）").arg(outline.strokeWidth));
            }
            segment.layer = outline.layer;
            segment.isLocked = outline.isLocked;
            if (toAltiumLayerOrInvalid(AltiumLayerMap::fromLayerTypeToAltium(outline.layer)) == 0) {
                m_diagnostics.append(QStringLiteral("封装 %1 轮廓层 %2 无法映射到 Altium，已跳过该线段")
                                         .arg(data.name)
                                         .arg(static_cast<int>(outline.layer)));
                continue;
            }
            component.tracks.append(convertTrack(segment));
        }
    }

    // 加载 3D 模型
    QByteArray stepData;  // 待嵌入的 STEP 文件数据。
    QString modelName;  // 3D 模型显示名称。
    // 图元包围盒中心（镜像前的原始坐标），用于把模型放置换算为相对封装中心的偏移。
    const AltiumFootprintBounds placeBounds = AltiumFootprintGeometryNormalizer::computeBounds(component, false);
    const double centerRawX = placeBounds.valid ? (placeBounds.minX + placeBounds.maxX) / 2.0 : 0.0;
    const double centerRawY = placeBounds.valid ? (placeBounds.minY + placeBounds.maxY) / 2.0 : 0.0;
    // 焊盘铜面 AABB 中心（毫米，画布坐标）：3D 模型应对齐到铜面中心而非位置点
    // 中心——不对称封装（大散热盘 5.71mm 对小信号盘 2.41mm）两者中心差 0.84mm。
    double padMinX = 0.0, padMaxX = 0.0, padMinY = 0.0, padMaxY = 0.0;
    bool padsValid = false;
    for (const IR::FootprintPadIR& pad : data.pads) {
        const double halfW = pad.size.width() / 2.0;
        const double halfH = pad.size.height() / 2.0;
        const double rad = pad.rotation * kPi / 180.0;
        const double ac = std::abs(std::cos(rad));
        const double as = std::abs(std::sin(rad));
        const double ex = ac * halfW + as * halfH;  // 旋转矩形 AABB 半宽。
        const double ey = as * halfW + ac * halfH;
        const double x0 = pad.position.x() - ex;
        const double x1 = pad.position.x() + ex;
        const double y0 = pad.position.y() - ey;
        const double y1 = pad.position.y() + ey;
        if (!padsValid) {
            padMinX = x0;
            padMaxX = x1;
            padMinY = y0;
            padMaxY = y1;
            padsValid = true;
        } else {
            padMinX = qMin(padMinX, x0);
            padMaxX = qMax(padMaxX, x1);
            padMinY = qMin(padMinY, y0);
            padMaxY = qMax(padMaxY, y1);
        }
    }
    const double padCenterX = padsValid ? (padMinX + padMaxX) / 2.0 : 0.0;
    const double padCenterY = padsValid ? (padMinY + padMaxY) / 2.0 : 0.0;
    // 通孔封装判定（与 generateComponentBody 的 seating 判定同一条件）：EasyEDA 的
    // THT 模型按封装坐标系 authored，焊接脚/安装柱应与安装孔（最大钻孔的焊盘）
    // 对齐，故 XY 放置取「安装孔中心 − 模型脚尖中心」（见下方模型放置），SMD 的
    // 焊盘中心补偿不适用。脚图案与孔图案的整体错位由 seating 阶段的 computeXYDelta
    // 按孔位脚组质心精确补偿（最终放置 = 各孔 − 对应脚质心）。
    bool hasThroughHolePad = false;  // 是否含通孔焊盘或机械孔。
    double mountHoleMinX = 0.0, mountHoleMaxX = 0.0, mountHoleMinY = 0.0,
           mountHoleMaxY = 0.0;  // 安装孔包围盒（画布绝对毫米）。
    double mountHoleMaxDrill = 0.0;  // 最大钻孔直径（毫米），安装孔判定。
    for (const IR::FootprintPadIR& pad : data.pads) {
        if (pad.holeSize > 0.2) {
            hasThroughHolePad = true;
            if (pad.holeSize >= mountHoleMaxDrill) {
                if (pad.holeSize > mountHoleMaxDrill) {
                    mountHoleMaxDrill = pad.holeSize;
                    mountHoleMinX = mountHoleMaxX = pad.position.x();
                    mountHoleMinY = mountHoleMaxY = pad.position.y();
                } else {
                    mountHoleMinX = qMin(mountHoleMinX, pad.position.x());
                    mountHoleMaxX = qMax(mountHoleMaxX, pad.position.x());
                    mountHoleMinY = qMin(mountHoleMinY, pad.position.y());
                    mountHoleMaxY = qMax(mountHoleMaxY, pad.position.y());
                }
            }
        }
    }
    for (const IR::FootprintHoleIR& hole : data.holes) {
        if (hole.radius * 2.0 > 0.2) {
            hasThroughHolePad = true;
            if (hole.radius * 2.0 >= mountHoleMaxDrill) {
                if (hole.radius * 2.0 > mountHoleMaxDrill) {
                    mountHoleMaxDrill = hole.radius * 2.0;
                    mountHoleMinX = mountHoleMaxX = hole.center.x();
                    mountHoleMinY = mountHoleMaxY = hole.center.y();
                } else {
                    mountHoleMinX = qMin(mountHoleMinX, hole.center.x());
                    mountHoleMaxX = qMax(mountHoleMaxX, hole.center.x());
                    mountHoleMinY = qMin(mountHoleMinY, hole.center.y());
                    mountHoleMaxY = qMax(mountHoleMaxY, hole.center.y());
                }
            }
        }
    }
    constexpr double rawUnitsPerMm = 10000.0 / 0.0254;  // 原始单位/毫米。
    // 安装孔中心相对图元包围盒中心（画布坐标）；Altium Y 镜像后为 (dx, -dy)。
    const double mountHoleRelX =
        mountHoleMaxDrill > 0.2 ? (mountHoleMinX + mountHoleMaxX) / 2.0 - centerRawX / rawUnitsPerMm : 0.0;
    const double mountHoleRelY =
        mountHoleMaxDrill > 0.2 ? (mountHoleMinY + mountHoleMaxY) / 2.0 - centerRawY / rawUnitsPerMm : 0.0;
    // 焊盘中心相对图元中心的偏移仅在小于阈值时补偿：超过阈值的封装（连接器安装脚、
    // 不对称引脚排等）的焊盘包围盒中心远离本体，按 KiCad 语义直接以网格中心对齐原点。
    constexpr double padCenterCompensationLimitMm = 0.6;  // 毫米；焊盘中心补偿上限。
    const double padOffsetX = hasThroughHolePad ? 0.0
                                                : qBound(-padCenterCompensationLimitMm,
                                                         padCenterX - centerRawX / rawUnitsPerMm,
                                                         padCenterCompensationLimitMm);
    const double padOffsetY = hasThroughHolePad ? 0.0
                                                : qBound(-padCenterCompensationLimitMm,
                                                         padCenterY - centerRawY / rawUnitsPerMm,
                                                         padCenterCompensationLimitMm);
    if (exportStep && !model3DPath.isEmpty()) {
        stepData = loadStepData(model3DPath);
        modelName = AltiumWriterUtils::ensureStepExtension(QFileInfo(model3DPath).fileName());
    } else if (exportStep && !data.models3d.isEmpty()) {
        const auto conflict = altiumPlacementConflict(data);  ///< 直接调用导出器也必须保护原始库。
        if (!conflict.isEmpty()) {
            m_diagnostics.append(conflict);
            m_convertFailed = true;
            return {};
        }
        // 从 IR 的 3D 模型中加载 STEP 数据
        for (const IR::Model3DIR& model3d : data.models3d) {
            if (model3d.hasStepData()) {
                AltiumPcbComponent::Model3D model;  // 从 IR 转换的三维模型记录。
                model.name = AltiumWriterUtils::toAltiumLatin1(
                    AltiumWriterUtils::ensureStepExtension(model3d.name()));  // 模型名折算为 Latin-1。
                model.stepData = normalizeStepHeader(model3d.stepData());
                const auto& rot = model3d.rotation();  // 模型旋转变换。
                if (data.preserveLogicalOrigin) {
                    // 本地模型偏移已经位于右手三维坐标系，不能重复执行二维绘图的 Y 镜像。
                    const auto offset = model3d.translation();  ///< 相对于封装原点的毫米平移。
                    model.x = AltiumCoord::mmToRaw(offset.x);
                    model.y = AltiumCoord::mmToRaw(offset.y);
                    model.dz = offset.z;
                    // 两端均按 X、Y、Z 顺序旋转，源文件的角度正方向与目标记录相反。
                    model.rotX = -rot.x;
                    model.rotY = -rot.y;
                    model.rotZ = -rot.z;
                    component.models.append(model);
                    continue;
                }
                model.rotX = rot.x;
                model.rotY = rot.y;
                model.rotZ = rot.z;
                // XY = 焊盘中心相对图元包围盒中心的偏移，减去 STEP 网格顶点包围盒中心
                // （滤除导出器伪影点），使模型按自身几何中心对齐到焊盘中心（与 KiCad
                // 语义一致：模型几何按 STEP 原始坐标渲染，放置补偿仅对齐用）。
                // stepOffset 不使用：它由共享的几何中心计算得出，会被 SolidWorks
                // 构造几何的大坐标顶点污染；EasyEDA 的 translation 也不作用于 STEP。
                double bMinX = 0.0, bMaxX = 0.0, bMinY = 0.0, bMaxY = 0.0, bMinZ = 0.0, bMaxZ = 0.0;
                double legX = 0.0, legY = 0.0;  // 脚尖（最低顶点）中心（毫米，模型原始坐标）。
                const bool boundsOk =
                    stepVertexBounds(model.stepData, &bMinX, &bMaxX, &bMinY, &bMaxY, &bMinZ, &bMaxZ, &legX, &legY);
                // Altium 先按 ROTX/ROTY/ROTZ 旋转网格再平移，故放置补偿要把模型侧
                // 中心投到渲染平面再相减；绕 Z 轴 90/270 的模型（EasyEDA 常见）
                // 脚图案/网格中心随之旋转，忽略旋转会把方形脚图案误判为已对齐。
                const AltiumModelFrame frame = AltiumStepSeating::modelFrame(model.rotX, model.rotY, model.rotZ);
                if (hasThroughHolePad) {
                    // 通孔封装：安装孔（最大钻孔焊盘/机械孔）中心对齐模型脚尖（最低
                    // 顶点带）中心，消除 EasyEDA authoring 中模型与孔位的偏差；
                    // 脚图案与孔图案的残余错位由 seating 阶段按孔位脚组质心补偿。
                    const QPointF legRender = frame.toRender(QPointF(legX, legY));
                    model.x = AltiumCoord::mmToRaw(mountHoleRelX) - AltiumCoord::mmToRaw(legRender.x());
                    // Y：画布偏移镜像后取负，脚尖中心同向补偿（XY = 孔中心 − 脚尖中心）。
                    model.y = AltiumCoord::mmToRaw(-mountHoleRelY) - AltiumCoord::mmToRaw(legRender.y());
                } else {
                    // SMD：XY = 焊盘中心相对图元包围盒中心的偏移（小偏移补偿），减去
                    // STEP 网格顶点包围盒中心使模型按几何中心对齐原点（KiCad 语义）。
                    const QPointF meshCenter = frame.toRender(
                        boundsOk ? QPointF((bMinX + bMaxX) / 2.0, (bMinY + bMaxY) / 2.0) : QPointF(0.0, 0.0));
                    model.x = AltiumCoord::mmToRaw(padOffsetX) - AltiumCoord::mmToRaw(meshCenter.x());
                    // Y：画布偏移镜像后取负。
                    model.y = AltiumCoord::mmToRaw(-padOffsetY) - AltiumCoord::mmToRaw(meshCenter.y());
                }
                component.models.append(model);
            }
        }
        if (!component.models.isEmpty()) {
            stepData = component.models.first().stepData;
            modelName = component.models.first().name;
        }
    }

    // 如果有 3D 模型数据但 models 列表为空，补全
    if (!stepData.isEmpty() && component.models.isEmpty()) {
        AltiumPcbComponent::Model3D model;  // 从单独 STEP 文件补建的三维模型记录。
        model.name = AltiumWriterUtils::toAltiumLatin1(modelName);  // 模型名折算为 Latin-1。
        model.stepData = normalizeStepHeader(stepData);
        component.models.append(model);
    }

    // EasyEDA 封装为俯视且 Y 轴向下；Altium 俯视坐标系 Y 轴向上，图元需整体按 Y 镜像。
    mirrorPrimitivesForAltium(component);

    // 封装图元和 3D 模型必须经过同一原点平移，避免焊盘与模型错位。
    if (!data.preserveLogicalOrigin)
        centerComponent(component);

    // 为 3D 模型生成 ComponentBody（基于封装包围盒）
    if (!component.models.isEmpty()) {
        generateComponentBody(component, data.preserveLogicalOrigin && model3DPath.isEmpty());
    }

    return component;
}

/**
 * @brief FootprintPadIR → AltiumPcbPad
 * @param pad 封装焊盘 IR。
 * @return 转换后的 Altium 焊盘记录。
 */
AltiumPcbPad ExporterAltiumFootprint::convertPad(const IR::FootprintPadIR& pad) {
    AltiumPcbPad altiumPad;  // 转换后的 Altium 焊盘记录。
    altiumPad.designator = AltiumWriterUtils::toAltiumLatin1(pad.number);  // 焊盘编号折算为 Latin-1。
    altiumPad.locationX = AltiumCoord::mmToRaw(pad.position.x());
    altiumPad.locationY = AltiumCoord::mmToRaw(pad.position.y());

    // IR size 已经是 mm
    int width = AltiumCoord::mmToRaw(pad.size.width());  // 焊盘宽度的 Altium 原始单位。
    int height = AltiumCoord::mmToRaw(pad.size.height());  // 焊盘高度的 Altium 原始单位。

    // 确定焊盘类型
    altiumPad.isSMD = pad.isSmd();
    altiumPad.isPlated = pad.isPlated;
    altiumPad.isLocked = pad.isLocked;

    if (pad.isThroughHole()) {
        // 通孔焊盘
        altiumPad.layer = AltiumConstants::PCB_LAYER_MULTI;
        altiumPad.holeSize = AltiumCoord::mmToRaw(pad.holeSize);
        // 焊盘统一旋转一次，钻孔方向始终使用旋转之前的局部坐标。
        altiumPad.rotation = std::fmod(pad.rotation, 360.0);
        if (altiumPad.rotation < 0.0) {
            altiumPad.rotation += 360.0;
        }

        const bool explicitSlot =
            pad.drillAxis == IR::DrillAxis::LocalX || pad.drillAxis == IR::DrillAxis::LocalY;  ///< 来源明确指定的槽孔。
        if (explicitSlot || (pad.drillAxis == IR::DrillAxis::Unspecified && pad.holeLength > pad.holeSize + 0.001)) {
            altiumPad.holeType = 2;  // Slot
            altiumPad.holeSlotLengthRaw = AltiumCoord::mmToRaw(pad.holeLength);
            const bool vertical = explicitSlot ? pad.drillAxis == IR::DrillAxis::LocalY
                                               : pad.size.height() > pad.size.width();  ///< 仅未提供方向时使用旧规则。
            altiumPad.holeRotation = vertical ? 90.0 : 0.0;
        }
    } else {
        // 表贴焊盘：从 IR LayerType 映射到 Altium 层字节
        altiumPad.layer = toAltiumLayerOrInvalid(AltiumLayerMap::fromLayerTypeToAltium(pad.layer));
        if (altiumPad.layer == 0) {
            // 焊盘是电气图元，禁止静默改层；由调用方判定封装转换失败。
            m_diagnostics.append(QStringLiteral("焊盘 %1 层 %2 无法映射到 Altium，封装转换失败")
                                     .arg(pad.number)
                                     .arg(static_cast<int>(pad.layer)));
            m_convertFailed = true;
        }
    }

    // 形状：从 IR PadShape 映射到 Altium 焊盘形状字节
    uint8_t shape = AltiumLayerMap::toAltiumPadShape(pad.shape);  // Altium 焊盘形状编号。
    altiumPad.shapeTop = shape;
    altiumPad.shapeMid = shape;
    altiumPad.shapeBot = shape;

    // 原生百分比以短边的一半为基准，旧来源未指定时仍取 50%。
    if (shape == AltiumConstants::PCB_PAD_SHAPE_ROUNDED_RECT) {
        const double ratio = pad.cornerRadiusRatio;  ///< 短边比例，负一表示省略。
        if (!std::isfinite(ratio) || (ratio < 0 && ratio != -1) || ratio > 0.5) {
            m_convertFailed = true;
            m_diagnostics.append(QStringLiteral("Altium 焊盘 %1 圆角比例非法").arg(pad.number));
            return altiumPad;
        }
        const double percent = ratio < 0 ? 50 : ratio * 200;  ///< 转换前的精确百分比。
        altiumPad.cornerRadiusPercentage = static_cast<quint8>(qRound(percent));
        if (std::abs(percent - altiumPad.cornerRadiusPercentage) > 1e-9)
            m_diagnostics.append(QStringLiteral("Altium 焊盘 %1 圆角百分比从 %2 舍入为 %3")
                                     .arg(pad.number)
                                     .arg(percent)
                                     .arg(altiumPad.cornerRadiusPercentage));
    }

    // 尺寸
    altiumPad.sizeTopX = width;
    altiumPad.sizeTopY = height;
    altiumPad.sizeMidX = width;
    altiumPad.sizeMidY = height;
    altiumPad.sizeBotX = width;
    altiumPad.sizeBotY = height;

    altiumPad.rotation = pad.rotation;

    return altiumPad;
}

/**
 * @brief FootprintTrackIR → AltiumPcbTrack
 * @param track 封装走线 IR。
 * @return 转换后的 Altium 走线记录。
 */
/**
 * @brief 将图形线宽钳制为 Altium 合法正数。
 * @param width 源线宽（mm）。
 * @return 正数线宽；非法值回退 0.1mm。
 */

AltiumPcbTrack ExporterAltiumFootprint::convertTrack(const IR::FootprintTrackIR& track) {
    AltiumPcbTrack altiumTrack;  // 转换后的 Altium 走线记录。
    altiumTrack.layer = toAltiumLayerOrInvalid(AltiumLayerMap::fromLayerTypeToAltium(track.layer));
    bool widthClamped = false;  ///< 线宽是否发生有损钳制。
    altiumTrack.width = AltiumCoord::mmToRaw(clampStrokeWidthMm(track.width, &widthClamped));
    if (widthClamped) {
        m_diagnostics.append(QStringLiteral("走线线宽 %1 非法或为零，已钳制为 0.1mm（有损转换）").arg(track.width));
    }

    // IR points 已经是解析后的 QList<QPointF>，单位 mm
    if (track.points.size() >= 2) {
        altiumTrack.startX = AltiumCoord::mmToRaw(track.points.first().x());
        altiumTrack.startY = AltiumCoord::mmToRaw(track.points.first().y());
        altiumTrack.endX = AltiumCoord::mmToRaw(track.points.last().x());
        altiumTrack.endY = AltiumCoord::mmToRaw(track.points.last().y());
    }

    return altiumTrack;
}

/**
 * @brief FootprintCircleIR → AltiumPcbArc（360° 圆弧）
 * @param circle 封装圆形图元 IR。
 * @return 转换后的 Altium 圆弧记录。
 */
AltiumPcbArc ExporterAltiumFootprint::convertCircle(const IR::FootprintCircleIR& circle) {
    AltiumPcbArc altiumArc;  // 转换后的 Altium 整圆弧记录。
    altiumArc.centerX = AltiumCoord::mmToRaw(circle.center.x());
    altiumArc.centerY = AltiumCoord::mmToRaw(circle.center.y());
    altiumArc.radius = AltiumCoord::mmToRaw(circle.radius);
    altiumArc.startAngle = 0.0;
    altiumArc.endAngle = 360.0;
    bool circleWidthClamped = false;  ///< 圆线宽是否发生有损钳制。
    altiumArc.width = AltiumCoord::mmToRaw(clampStrokeWidthMm(circle.strokeWidth, &circleWidthClamped));
    if (circleWidthClamped) {
        m_diagnostics.append(
            QStringLiteral("圆线宽 %1 非法或为零，已钳制为 0.1mm（有损转换）").arg(circle.strokeWidth));
    }
    altiumArc.layer = toAltiumLayerOrInvalid(AltiumLayerMap::fromLayerTypeToAltium(circle.layer));
    return altiumArc;
}

/**
 * @brief FootprintArcIR → AltiumPcbArc
 * @param arc 封装圆弧图元 IR。
 * @return 转换后的 Altium 圆弧记录。
 */
AltiumPcbArc ExporterAltiumFootprint::convertArc(const IR::FootprintArcIR& arc) {
    AltiumPcbArc altiumArc;  // 转换后的 Altium 圆弧记录。
    altiumArc.centerX = AltiumCoord::mmToRaw(arc.center.x());
    altiumArc.centerY = AltiumCoord::mmToRaw(arc.center.y());
    altiumArc.radius = AltiumCoord::mmToRaw(arc.radius);
    altiumArc.startAngle = arc.startAngle;
    altiumArc.endAngle = arc.endAngle;
    bool arcWidthClamped = false;  ///< 圆弧线宽是否发生有损钳制。
    altiumArc.width = AltiumCoord::mmToRaw(clampStrokeWidthMm(arc.width, &arcWidthClamped));
    if (arcWidthClamped) {
        m_diagnostics.append(QStringLiteral("圆弧线宽 %1 非法或为零，已钳制为 0.1mm（有损转换）").arg(arc.width));
    }
    altiumArc.layer = toAltiumLayerOrInvalid(AltiumLayerMap::fromLayerTypeToAltium(arc.layer));
    return altiumArc;
}

/**
 * @brief FootprintRectangleIR → AltiumPcbFill
 * @param rect 封装矩形图元 IR。
 * @return 转换后的 Altium 填充记录。
 */
AltiumPcbFill ExporterAltiumFootprint::convertRectangle(const IR::FootprintRectangleIR& rect) {
    AltiumPcbFill altiumFill;  // 转换后的 Altium 填充记录。
    altiumFill.corner1X = AltiumCoord::mmToRaw(rect.bounds.left());
    altiumFill.corner1Y = AltiumCoord::mmToRaw(rect.bounds.top());
    altiumFill.corner2X = AltiumCoord::mmToRaw(rect.bounds.right());
    altiumFill.corner2Y = AltiumCoord::mmToRaw(rect.bounds.bottom());
    altiumFill.layer = toAltiumLayerOrInvalid(AltiumLayerMap::fromLayerTypeToAltium(rect.layer));
    return altiumFill;
}

/**
 * @brief FootprintTextIR → AltiumPcbText
 * @param text 封装文本图元 IR。
 * @return 转换后的 Altium 文本记录。
 */
AltiumPcbText ExporterAltiumFootprint::convertText(const IR::FootprintTextIR& text) {
    AltiumPcbText altiumText;  // 转换后的 Altium 文本记录。
    altiumText.locationX = AltiumCoord::mmToRaw(text.position.x());
    altiumText.locationY = AltiumCoord::mmToRaw(text.position.y());
    altiumText.text = AltiumWriterUtils::toAltiumLatin1(text.text);  // 文本折算为 Latin-1。
    altiumText.rotation = text.rotation;
    altiumText.height = AltiumCoord::mmToRaw(text.fontSize);
    altiumText.strokeWidth = AltiumCoord::mmToRaw(text.strokeWidth);
    altiumText.isMirrored = text.mirror;
    altiumText.layer = toAltiumLayerOrInvalid(AltiumLayerMap::fromLayerTypeToAltium(text.layer));
    return altiumText;
}

/**
 * @brief FootprintRegionIR → AltiumPcbRegion
 * @param region 封装区域图元 IR。
 * @return 转换后的 Altium 区域记录。
 */
AltiumPcbRegion ExporterAltiumFootprint::convertSolidRegion(const IR::FootprintRegionIR& region) {
    AltiumPcbRegion altiumRegion;  // 转换后的 Altium 区域记录。
    altiumRegion.layer = toAltiumLayerOrInvalid(AltiumLayerMap::fromLayerTypeToAltium(region.layer));
    // 禁止区用原生图元标志表示，并保留显式的铜层范围。
    altiumRegion.isKeepOut = region.isKeepOut || region.layer == IR::LayerType::KeepOut;
    altiumRegion.isLocked = region.isLocked;
    altiumRegion.v7LayerName = AltiumLayerMap::toLayerName(altiumRegion.layer);

    // IR vertices 已经是解析后的 QList<QPointF>，单位 mm
    for (const QPointF& point : region.vertices) {
        altiumRegion.vertices.append(QPointF(static_cast<double>(AltiumCoord::mmToRaw(point.x())),
                                             static_cast<double>(AltiumCoord::mmToRaw(point.y()))));
    }

    return altiumRegion;
}

/**
 * @brief 加载 STEP 文件数据
 * @param stepPath STEP 文件路径。
 * @return 文件内容；打开失败时返回空数组。
 */
QByteArray ExporterAltiumFootprint::loadStepData(const QString& stepPath) {
    QFile file(stepPath);
    if (!file.open(QIODevice::ReadOnly)) {
        qWarning() << "ExporterAltiumFootprint: Failed to open STEP file:" << stepPath;
        return QByteArray();
    }
    return file.readAll();
}

/**
 * @brief 将封装图元坐标居中到原点附近
 * @details 计算所有焊盘/走线/区域的包围盒中心，将所有坐标平移使中心对齐原点。
 *          Altium Designer 标准库的封装通常以原点为参考点。
 * @param component 待居中的 Altium 封装组件。
 */
void ExporterAltiumFootprint::centerComponent(AltiumPcbComponent& component) {
    const AltiumFootprintBounds bounds =
        AltiumFootprintGeometryNormalizer::computeBounds(component, false);  // 封装图元包围盒。
    if (!bounds.valid)
        return;
    const int offsetX = static_cast<int>((bounds.minX + bounds.maxX) / 2);  // X 方向中心偏移。
    const int offsetY = static_cast<int>((bounds.minY + bounds.maxY) / 2);  // Y 方向中心偏移。
    AltiumFootprintGeometryNormalizer::translate(component, offsetX, offsetY);
}

/**
 * @brief 从 STEP 提取几何顶点（VERTEX_POINT 引用的 CARTESIAN_POINT）的三维包围盒（毫米）。
 * @details Altium 重新导入 STEP 时把元件体轮廓与 standoff/overallheight 设为模型网格
 *          顶点（VERTEX_POINT）的包围盒，忽略轴线/曲面等建筑参考点（未被任何
 *          VERTEX_POINT 引用的 CARTESIAN_POINT）。与此行为保持一致可让生成的记录
 *          与 Altium 自身保存的记录字节一致（可见性的根因是 STEP 头部声明，见
 *          normalizeStepHeader；轮廓差异本身不影响渲染）。
 * @param step STEP 文件原始字节。
 * @param minX 输出最小 X（毫米）。
 * @param maxX 输出最大 X（毫米）。
 * @param minY 输出最小 Y（毫米）。
 * @param maxY 输出最大 Y（毫米）。
 * @param minZ 输出最小 Z（毫米）。
 * @param maxZ 输出最大 Z（毫米）。
 * @param legCenterX 输出最低顶点（脚/安装柱尖端）的 XY 中心（毫米），可为 nullptr。
 * @param legCenterY 输出最低顶点的 XY 中心 Y（毫米），可为 nullptr。
 * @return 成功提取到至少一个顶点时返回 true。
 */
static bool stepVertexBounds(const QByteArray& step,
                             double* minX,
                             double* maxX,
                             double* minY,
                             double* maxY,
                             double* minZ,
                             double* maxZ,
                             double* legCenterX,
                             double* legCenterY) {
    // 唯一解析内核：AltiumStepSeating::parseStepVertices（VERTEX_POINT→
    // CARTESIAN_POINT 映射、outlier 过滤、空格与 `$` 空名无关、悬空引用跳过）。
    // 此处此前维护同一语法的第二份拷贝——两个解析器对“同一个模型”的畸形输入
    // 给出过不同几何（悬空引用代 (0,0,0) 就是一例），合并为单一实现。
    const std::vector<AltiumStepPoint> vertices = AltiumStepSeating::parseStepVertices(step);
    if (vertices.empty()) {
        return false;
    }
    double loX = vertices[0].x, hiX = vertices[0].x;
    double loY = vertices[0].y, hiY = vertices[0].y;
    double loZ = vertices[0].z, hiZ = vertices[0].z;
    for (const AltiumStepPoint& point : vertices) {
        loX = qMin(loX, point.x);
        hiX = qMax(hiX, point.x);
        loY = qMin(loY, point.y);
        hiY = qMax(hiY, point.y);
        loZ = qMin(loZ, point.z);
        hiZ = qMax(hiZ, point.z);
    }
    *minX = loX;
    *maxX = hiX;
    *minY = loY;
    *maxY = hiY;
    *minZ = loZ;
    *maxZ = hiZ;
    if (legCenterX && legCenterY) {
        // 最低顶点（引脚/安装柱尖端，Z 贴近底面）XY 顶点均值中心：通孔元件
        // 的焊接脚/安装柱应与安装孔对齐。不用包围盒中心——不对称脚图案（信号
        // 腿加偏置安装腿、脚尖带状）的 bbox 中心偏离真实脚位中心，会把既有
        // 放置平移 1mm 以上；采样密度偏置造成的脚↔孔整体错位由 seating 阶段
        // 的 computeXYDelta 按脚组质心补偿，不靠放置规则修正（SMD 分支用网格
        // 包围盒中心所以不受影响）。
        double sumX = 0.0, sumY = 0.0;
        int count = 0;
        for (const AltiumStepPoint& point : vertices) {
            if (point.z <= loZ + 0.05) {
                sumX += point.x;
                sumY += point.y;
                ++count;
            }
        }
        *legCenterX = count > 0 ? sumX / count : 0.0;
        *legCenterY = count > 0 ? sumY / count : 0.0;
    }
    return true;
}

/**
 * @brief 从 3D 模型生成 ComponentBody
 * @details 在 MECHANICAL1 层为每个嵌入的 STEP 模型创建一个矩形轮廓。
 *          轮廓取自模型网格顶点（VERTEX_POINT）的三维包围盒（与 Altium 重新导入 STEP
 *          的行为一致），解析失败时退回所有图元的包围盒。
 * @param component 待生成 ComponentBody 的 Altium 封装组件。
     * @param explicitPlacement 来源是否已给出相对于封装原点的放置变换。
 */
void ExporterAltiumFootprint::generateComponentBody(AltiumPcbComponent& component, bool explicitPlacement) {
    if (component.models.isEmpty())
        return;

    const AltiumFootprintBounds bounds =
        AltiumFootprintGeometryNormalizer::computeBounds(component, true);  // 用于生成轮廓的包围盒。
    if (!bounds.valid)
        return;  // 无图元，无法生成轮廓

    const auto makeModelId = [&component](int modelIndex) {
        // 使用组件名称和模型序号构造稳定的模型标识种子。
        const QString seed = modelIndex == 0 ? component.name + QStringLiteral("|body")
                                             : component.name + QStringLiteral("|body|") + QString::number(modelIndex);
        const QByteArray seedBytes = seed.toUtf8();  // 稳定 UUID 计算用的 UTF-8 种子。
        uint64_t hash = 0xCBF29CE484222325ULL;  // FNV-1a 哈希初始值。
        for (char byte : seedBytes) {
            hash ^= static_cast<uint8_t>(byte);
            hash *= 0x100000001B3ULL;
        }
        // Altium 自身的 GUID 均为 UUID v4 形式；按相同格式构造标识符
        // （第三组首 nibble = 4 版本，第四组首 nibble ∈ 8..B 变体）。
        return QString("{%1-%2-%3-%4-%5}")
            .arg((hash >> 32) & 0xFFFFFFFF, 8, 16, QChar('0'))
            .arg((hash >> 16) & 0xFFFF, 4, 16, QChar('0'))
            .arg((hash & 0x0FFF) | 0x4000, 4, 16, QChar('0'))
            .arg((((~hash) >> 48) & 0x0FFF) | 0x8000, 4, 16, QChar('0'))
            .arg((~hash) & 0xFFFFFFFFFFFFLL, 12, 16, QChar('0'))
            .toUpper();
    };

    // 每个模型都需要独立的 ComponentBody，否则虽然模型数据写入了 Library/Models，
    // Altium 仍然只会通过第一个元件体显示第一个模型。
    for (int modelIndex = 0; modelIndex < component.models.size(); ++modelIndex) {
        auto& model = component.models[modelIndex];  // 当前待关联的三维模型。
        const QString modelId = makeModelId(modelIndex);  // 当前模型的稳定标识符。
        model.id = modelId;

        // 通孔封装判定：存在带孔焊盘（含螺钉/定位孔）时，EasyEDA 模型坐标已相对
        // 焊盘平面 authored——引脚/安装柱应穿过板下方。此类元件的高度完全由孔通行
        // seating（下降首触）决定（见下方 lift），不再做本体底面检测。SMD 封装保持
        // 包围盒底面贴板的抬升规则。
        bool hasThroughHolePad = false;  // 是否含通孔焊盘（钻孔 > 0.2mm）。
        for (const auto& pad : component.pads) {
            if (pad.holeSize > AltiumCoord::mmToRaw(0.2)) {
                hasThroughHolePad = true;
            }
        }
        AltiumPcbComponentBody body;  // 当前模型对应的 ComponentBody 记录。
        body.modelId = modelId;
        body.modelName = model.name;
        body.identifier = AltiumWriterUtils::bodyIdentifierCodes(component.name);
        body.modelChecksum = static_cast<int32_t>(AltiumWriterUtils::stepModelChecksum(model.stepData));
        body.model2dRotX = model.x;
        body.model2dRotY = model.y;
        body.model3dRotX = model.rotX;
        body.model3dRotY = model.rotY;
        body.model3dRotZ = model.rotZ;
        body.model3dDzRaw = AltiumCoord::mmToRaw(model.dz);
        body.overallHeightRaw = AltiumCoord::mmToRaw(qMax(component.height, 0.2));
        // Altium 重新导入 STEP 时把元件体轮廓与 standoff/overallheight 设为模型网格顶点
        // （VERTEX_POINT）的包围盒；按该行为设置使记录与 Altium 自身保存的字节一致。
        const auto stepVertices =
            AltiumStepSeating::parseStepVertices(model.stepData);  ///< 放置计算共用的 STEP 网格顶点。
        const AltiumModelFrame frame =
            AltiumStepSeating::modelFrame(model.rotX, model.rotY, model.rotZ);  ///< 模型旋转投影。
        std::vector<AltiumSeatingHole> seatingHoles;  ///< STEP 坐标系中的孔腔。
        if (!explicitPlacement && !stepVertices.empty()) {
            // Altium 渲染 = M·p_step + XY 平移（M 见 modelFrame）：孔的 STEP 坐标
            // 必须按 M⁻¹ 投回模型坐标系，否则绕 Z 旋转 90/270 的模型脚图案与孔
            // 图案正交却因方形图案误判为“已对齐”。图元镜像后焊盘坐标已是 Altium
            // 渲染坐标系，故先取 (焊盘 − 模型 XY)，再逆投影；槽/方孔角度同样经
            // M⁻¹ 折算。
            const auto buildHoles = [&]() {
                std::vector<AltiumSeatingHole> holes;
                const bool holeDebug = AltiumStepSeating::debugEnabled();
                for (const auto& pad : component.pads) {
                    if (pad.holeSize > AltiumCoord::mmToRaw(0.2)) {
                        AltiumSeatingHole hole;
                        hole.center = frame.toStep(QPointF((pad.locationX - model.x) * 0.0254 / 10000.0,
                                                           (pad.locationY - model.y) * 0.0254 / 10000.0));
                        hole.radius = pad.holeSize * 0.0254 / 10000.0 / 2.0;
                        const double slotLengthMm = pad.holeSlotLengthRaw * 0.0254 / 10000.0;
                        if (pad.holeType == 2 && slotLengthMm > hole.radius * 2.0) {
                            // 槽孔：胶囊形，中心线段总长 = 槽总长 − 钻孔直径。渲染系
                            // 角度 = 焊盘局部孔角 + 焊盘旋转（画布 CCW），Y 镜像取负，
                            // 再经模型旋转帧逆投影回 STEP 系。
                            hole.shape = AltiumSeatingHole::Shape::Slot;
                            hole.segmentHalfLength = (slotLengthMm - hole.radius * 2.0) / 2.0;
                            hole.rotationDeg = frame.angleToStep(-(pad.holeRotation + pad.rotation));
                        } else if (pad.holeType == 1) {
                            // 方孔：边长 = 钻孔直径。
                            hole.shape = AltiumSeatingHole::Shape::Square;
                            hole.rotationDeg = frame.angleToStep(-(pad.holeRotation + pad.rotation));
                        }
                        if (holeDebug) {
                            qWarning().noquote() << QString::asprintf(
                                "[holes] %s hole x=%.2f y=%.2f r=%.2f shape=%d slotHalf=%.2f rot=%.1f",
                                component.name.toLatin1().constData(),
                                hole.center.x(),
                                hole.center.y(),
                                hole.radius,
                                static_cast<int>(hole.shape),
                                hole.segmentHalfLength,
                                hole.rotationDeg);
                        }
                        holes.push_back(hole);
                    }
                }
                return holes;
            };
            if (hasThroughHolePad) {
                seatingHoles = buildHoles();
            }
            // 平面判定（脚柱识别、下降首触、XY 对位）要求 2×2 投影块完整表达
            // 渲染映射，即 exact=true；mirrored（绕 X/Y 180°）还会翻转 Z。任一
            // 条件不满足，比较就发生在错误的坐标系里——宁可回退包围盒底面贴板，
            // 也不猜几何。
            if (!frame.exact || frame.mirrored) {
                if (hasThroughHolePad) {
                    qWarning().noquote() << QString::asprintf(
                        "[warn] %s XY: model frame unusable for planar checks (ROTX=%.0f ROTY=%.0f%s); "
                        "leg-to-hole alignment and hole-passability seating do not apply, "
                        "bbox-bottom lift fallback",
                        component.name.toLatin1().constData(),
                        model.rotX,
                        model.rotY,
                        frame.mirrored ? ", flipped about X/Y" : ", tilted");
                }
                seatingHoles.clear();
            }
            // 通孔元件 XY 自动对位：脚↔孔图案的全候选刚体平移搜索（见
            // computeXYDelta）——所有脚落进各自孔且所有孔有脚才无告警；覆盖不
            // 足时按最大覆盖平移并逐脚/逐孔警告。部分覆盖的平移超 8mm 视为数
            // 据异常不移动；全部脚进孔的平移不受上限（authoring 错位可达 9.7mm）。
            if (hasThroughHolePad && !seatingHoles.empty()) {
                const AltiumXYAlign xyAlign = AltiumStepSeating::computeXYDelta(stepVertices, seatingHoles);
                if (AltiumStepSeating::debugEnabled()) {
                    qWarning().noquote() << QString::asprintf("[xy] %s legs=%zu/%zu holes=%zu/%zu round=%s",
                                                              component.name.toLatin1().constData(),
                                                              xyAlign.legsPlaced,
                                                              xyAlign.legsTotal,
                                                              xyAlign.holesFilled,
                                                              xyAlign.holesTotal,
                                                              xyAlign.chordRound ? "chord" : "solid");
                }
                if (!xyAlign.warning.isEmpty()) {
                    qWarning().noquote() << QString::asprintf("[warn] %s XY: %s",
                                                              component.name.toLatin1().constData(),
                                                              xyAlign.warning.toLatin1().constData());
                }
                if (std::hypot(xyAlign.delta.x(), xyAlign.delta.y()) > 1e-6) {
                    qWarning().noquote() << QString::asprintf("[xyadj] %s delta=(%.3f,%.3f)",
                                                              component.name.toLatin1().constData(),
                                                              xyAlign.delta.x(),
                                                              xyAlign.delta.y());
                    // δ 在 STEP 坐标系里算出，平移作用在渲染平面：t += M·δ。
                    const QPointF deltaRender = frame.toRender(xyAlign.delta);
                    model.x += AltiumCoord::mmToRaw(deltaRender.x());
                    model.y += AltiumCoord::mmToRaw(deltaRender.y());
                    seatingHoles = buildHoles();
                }
            }
            // SMD 端子自检（只报告、不移动）：模型底面接触带应触及焊盘。只有当
            // “换一个轴向就全对上了”才告警——那是可证伪的陈述（存储的 ROTZ 与
            // 焊盘图案不符：当前朝向全部端子一个盘都不沾，而某个 ΔROTZ 全沾）；
            // 各朝向都对不上的情况沉默，理由见 checkSmdTerminals 文档。
            // 是否据此改放置交由人工目检确认，这里不猜。接触带按 STEP z 取、
            // ΔROTZ 作用在 STEP 平面——两者都要求 2×2 投影块完整（exact）且手性
            // 未反转（mirrored 时镜像使报告的 ROTZ± 符号相反）。框架不合格时
            // 整段跳过：宁可不报，也不报错朝向。
            if (!hasThroughHolePad && frame.exact && !frame.mirrored) {
                std::vector<AltiumSmdPadRect> padRects;
                padRects.reserve(static_cast<std::size_t>(component.pads.size()));
                for (const auto& pad : component.pads) {
                    // 只数顶层 SMD 焊盘：底层盘的 sizeTop 常为 0（退化出 0.3mm 假
                    // 盒），keep-out/多层盘会虚增分母——两者都让“触及比例”失真。
                    if (pad.layer != AltiumConstants::PCB_LAYER_TOP) {
                        continue;
                    }
                    AltiumSmdPadRect rect;
                    rect.center = QPointF(pad.locationX, pad.locationY) * (0.0254 / 10000.0);
                    rect.halfX = pad.sizeTopX * (0.0254 / 10000.0) / 2.0;
                    rect.halfY = pad.sizeTopY * (0.0254 / 10000.0) / 2.0;
                    rect.rotDeg = pad.rotation;
                    rect.round = pad.shapeTop == 1;
                    padRects.push_back(rect);
                }
                const AltiumSmdTerminalCheck smdCheck = AltiumStepSeating::checkSmdTerminals(
                    stepVertices, frame, QPointF(model.x, model.y) * (0.0254 / 10000.0), padRects);
                if (AltiumStepSeating::debugEnabled()) {
                    qWarning().noquote() << QString::asprintf(
                        "[smdchk] %s band-skipped=%d touched=%zu/%zu best-alt ROTZ+%d->%zu (variants=%d)",
                        component.name.toLatin1().constData(),
                        smdCheck.skipped ? 1 : 0,
                        smdCheck.padsTouched,
                        smdCheck.padsTotal,
                        smdCheck.altDeg,
                        smdCheck.altTouched,
                        smdCheck.altVariants);
                }
                // 开口条件与声称严格一致：存在 ΔROTZ 使【全部】焊盘被接触带触及，
                // 而当前朝向没有全触及——“换一个朝向就全盘对上”是可证伪的陈述。
                // 旧门是“当前<50% 且替代≥50%”：5/8 这类半对半错的替代也会开口，
                // 说的却不是这件事；半个都对不上的情况保持沉默——底部接触带
                // 常常只是壳体塑料缘（一整圈顶点围成环，真触点在更高平面落在盘上），
                // 顶点采样区分不了“缘”与“错位端子”，报出来是噪声。数字留在 [smdchk]。
                if (!smdCheck.skipped && smdCheck.padsTotal > 0 && smdCheck.padsTouched < smdCheck.padsTotal &&
                    smdCheck.altDeg != 0 && smdCheck.altTouched == smdCheck.padsTotal) {
                    if (smdCheck.altVariants == 1) {
                        qWarning().noquote() << QString::asprintf(
                            "[warn] %s SMD terminals: %zu/%zu pads touched; ROTZ+%d would touch %zu/%zu "
                            "(stored model orientation does not match pads)",
                            component.name.toLatin1().constData(),
                            smdCheck.padsTouched,
                            smdCheck.padsTotal,
                            smdCheck.altDeg,
                            smdCheck.altTouched,
                            smdCheck.padsTotal);
                    } else {
                        qWarning().noquote() << QString::asprintf(
                            "[warn] %s SMD terminals: %zu/%zu pads touched; ROTZ+%d and %d other "
                            "orientations tie at %zu/%zu - ambiguous, not moved",
                            component.name.toLatin1().constData(),
                            smdCheck.padsTouched,
                            smdCheck.padsTotal,
                            smdCheck.altDeg,
                            smdCheck.altVariants - 1,
                            smdCheck.altTouched,
                            smdCheck.padsTotal);
                    }
                }
            }
        }
        // 孔通行 seating（独立几何模块，下降首触）：坐面 = 最低不可通过孔的切片。
        const AltiumSeatingResult seatingResult = hasThroughHolePad && !seatingHoles.empty()
                                                      ? AltiumStepSeating::computeSeat(stepVertices, seatingHoles)
                                                      : AltiumSeatingResult{};
        if (!stepVertices.empty()) {
            body.model2dRotX = model.x;  // XY 自动对位可能修改放置，元件体记录取最终值。
            body.model2dRotY = model.y;
            double bottom = std::numeric_limits<double>::infinity();  ///< 旋转后最低顶点的高度（毫米）。
            double top = -bottom;  ///< 旋转后最高顶点的高度（毫米）。
            double stepMinX = stepVertices.front().x;  ///< 原始模型的左边界。
            double stepMaxX = stepMinX;  ///< 原始模型的右边界。
            double stepMinY = stepVertices.front().y;  ///< 原始模型的 Y 下界。
            double stepMaxY = stepMinY;  ///< 原始模型的 Y 上界。
            for (const AltiumStepPoint& vertex : stepVertices) {
                const double z = frame.zx * vertex.x + frame.zy * vertex.y + frame.zz * vertex.z;  ///< 旋转后顶点高度。
                bottom = qMin(bottom, z);
                top = qMax(top, z);
                stepMinX = qMin(stepMinX, vertex.x);
                stepMaxX = qMax(stepMaxX, vertex.x);
                stepMinY = qMin(stepMinY, vertex.y);
                stepMaxY = qMax(stepMaxY, vertex.y);
            }
            const double height = top - bottom;  ///< 旋转后模型高度（毫米）。
            // 通孔元件高度完全由 seating 坐面（下降首触）抬升贴板：可通过孔的
            // 切片（引脚直段）穿入板下方；无坐面（无可解析顶点或全部切片可
            // 通过）时回退包围盒底面贴板。SMD 保持包围盒底面贴板的抬升规则。
            const double lift =
                explicitPlacement
                    ? model.dz
                    : (hasThroughHolePad && seatingResult.valid ? -seatingResult.seat : -bottom);  ///< 最终离板平移量。
            if (!explicitPlacement && hasThroughHolePad) {
                if (AltiumStepSeating::debugEnabled()) {
                    qWarning().noquote() << QString::asprintf("[seating] %s seat=%.3f(valid=%d) lift=%.3f",
                                                              component.name.toLatin1().constData(),
                                                              seatingResult.seat,
                                                              seatingResult.valid ? 1 : 0,
                                                              lift);
                }
                if (!seatingResult.valid) {
                    qWarning().noquote() << QString::asprintf(
                        "[warn] %s seating: no first-touch slice resolved; fell back to bbox-bottom lift",
                        component.name.toLatin1().constData());
                }
            }
            body.model3dDzRaw = AltiumCoord::mmToRaw(lift);
            model.dz = lift;  // Models/Data 索引的 DZ 与元件体保持一致。
            body.standoffHeightRaw = 0;
            body.overallHeightRaw = AltiumCoord::mmToRaw(height);
            // 矩形轮廓：与模型 XY 包围盒一致（原始坐标单位）。
            body.outline = {QPointF(AltiumCoord::mmToRaw(stepMinX), AltiumCoord::mmToRaw(stepMinY)),
                            QPointF(AltiumCoord::mmToRaw(stepMaxX), AltiumCoord::mmToRaw(stepMinY)),
                            QPointF(AltiumCoord::mmToRaw(stepMaxX), AltiumCoord::mmToRaw(stepMaxY)),
                            QPointF(AltiumCoord::mmToRaw(stepMinX), AltiumCoord::mmToRaw(stepMaxY))};
        } else {
            // 无法解析 STEP 包围盒时退回图元包围盒轮廓。
            body.outline = {QPointF(bounds.minX, bounds.minY),
                            QPointF(bounds.maxX, bounds.minY),
                            QPointF(bounds.maxX, bounds.maxY),
                            QPointF(bounds.minX, bounds.maxY)};
        }

        component.bodies.append(body);
    }
}

}  // namespace EasyKiConverter
