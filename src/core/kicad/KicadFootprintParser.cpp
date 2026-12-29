#include "KicadFootprintParser.h"

#include "core/parser/TextParsers.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QList>
#include <QStringList>

#include <cmath>
#include <optional>
#include <utility>

namespace EasyKiConverter::Parser {

namespace {

/** 圆周率，避免依赖 M_PI 的平台差异。 */
constexpr double kPi = 3.14159265358979323846;

/**
 * @brief 查找关键字匹配的列表子节点。
 * @param node 父 S 表达式节点。
 * @param keyword 子节点关键字。
 * @return 命中的子节点指针；不存在时返回空指针。
 */
const SExpressionNode* findListChild(const SExpressionNode& node, const QString& keyword) {
    for (const SExpressionNode& child : node.children) {  ///< 遍历当前节点的子节点。
        if (child.isList() && child.atom == keyword)
            return &child;
    }
    return nullptr;
}

/**
 * @brief 收集列表节点中的标量子节点文本。
 * @param node 待收集的 S-expression 列表节点。
 * @return 按源顺序排列的标量文本。
 */
QStringList scalarArgs(const SExpressionNode& node) {
    QStringList args;  ///< 收集到的标量参数列表。
    for (const SExpressionNode& child : node.children) {  ///< 遍历当前节点的子节点。
        if (!child.isList())
            args.append(child.atom);
    }
    return args;
}

/**
 * @brief 严格解析双精度参数，失败时写诊断。
 * @param text 参数原文。
 * @param diagnostics 诊断接收器。
 * @param field 字段名。
 * @param line 行号。
 * @return 解析值；非法返回 0。
 */
double parseNum(const QString& text, ParseDiagnostics* diagnostics, const QString& field, int line) {
    return StrictNumberParser::parseDouble(text, diagnostics, field, line);
}

/**
 * @brief 解析 (at x y [angle]) 为二维点与角度。
 * @param atNode at 节点。
 * @param x 输出 X 坐标（mm）。
 * @param y 输出 Y 坐标（mm）。
 * @param angle 输出角度（度）。
 * @param diagnostics 诊断接收器。
 */
void parseAtNode(const SExpressionNode& atNode, double& x, double& y, double& angle, ParseDiagnostics* diagnostics) {
    const QStringList args = scalarArgs(atNode);  ///< at 参数列表。
    if (args.size() >= 2) {
        x = parseNum(args.at(0), diagnostics, QStringLiteral("at.x"), atNode.line);
        y = parseNum(args.at(1), diagnostics, QStringLiteral("at.y"), atNode.line);
    }
    if (args.size() >= 3)
        angle = parseNum(args.at(2), diagnostics, QStringLiteral("at.angle"), atNode.line);
}

/**
 * @brief 将 KiCad 层名映射为 IR 层类型。
 * @param layerName KiCad 层名。
 * @param ok 输出是否成功映射；未知层为 false 且返回 Unknown。
 * @return IR 层类型；未知层返回 Unknown。
 */
IR::LayerType toLayerType(const QString& layerName, bool* ok = nullptr) {
    if (ok)
        *ok = true;
    if (layerName == QLatin1String("F.Cu") || layerName.startsWith(QLatin1String("F.Cu.")))
        return IR::LayerType::TopCopper;
    if (layerName == QLatin1String("B.Cu") || layerName.startsWith(QLatin1String("B.Cu.")))
        return IR::LayerType::BottomCopper;
    // 通孔焊盘的 *.Cu 表示多层铜，映射为 MultiLayer 而非误写顶层丝印。
    if (layerName == QLatin1String("*.Cu") || layerName == QLatin1String("*.Cu.*"))
        return IR::LayerType::MultiLayer;
    if (layerName == QLatin1String("F.SilkS"))
        return IR::LayerType::TopSilk;
    if (layerName == QLatin1String("B.SilkS"))
        return IR::LayerType::BottomSilk;
    if (layerName == QLatin1String("F.Paste"))
        return IR::LayerType::TopPaste;
    if (layerName == QLatin1String("B.Paste"))
        return IR::LayerType::BottomPaste;
    if (layerName == QLatin1String("F.Mask"))
        return IR::LayerType::TopMask;
    if (layerName == QLatin1String("B.Mask"))
        return IR::LayerType::BottomMask;
    if (layerName == QLatin1String("F.Fab"))
        return IR::LayerType::TopAssembly;
    if (layerName == QLatin1String("B.Fab"))
        return IR::LayerType::BottomAssembly;
    if (layerName == QLatin1String("F.CrtYd"))
        return IR::LayerType::TopOverlay;
    if (layerName == QLatin1String("B.CrtYd"))
        return IR::LayerType::BottomOverlay;
    if (layerName == QLatin1String("Edge.Cuts"))
        return IR::LayerType::EdgeCuts;
    if (ok)
        *ok = false;
    return IR::LayerType::Unknown;
}

/**
 * @brief 解析层名并写入未知层诊断。
 * @param layerName KiCad 层名。
 * @param diagnostics 诊断接收器。
 * @param field 诊断字段名。
 * @param line 行号。
 * @return IR 层类型；未知层返回 Unknown 并记 Warning。
 */
IR::LayerType parseLayerName(const QString& layerName, ParseDiagnostics* diagnostics, const QString& field, int line) {
    bool ok = false;  ///< 映射是否成功。
    const IR::LayerType layer = toLayerType(layerName, &ok);  ///< 映射结果。
    if (!ok && diagnostics) {
        diagnostics->add(ParseSeverity::Warning,
                         ParseScope::Field,
                         QStringLiteral("不支持的图层 %1，记为 Unknown").arg(layerName),
                         field,
                         line);
    }
    return layer;
}

/**
 * @brief 将焊盘形状 token 映射为 IR 枚举。
 * @param shapeToken 形状 token。
 * @return IR 焊盘形状。
 */
std::optional<IR::PadShape> toPadShape(const QString& shapeToken) {
    if (shapeToken == QLatin1String("circle"))
        return IR::PadShape::Ellipse;
    if (shapeToken == QLatin1String("oval"))
        return IR::PadShape::Oval;
    if (shapeToken == QLatin1String("roundrect"))
        return IR::PadShape::RoundRect;
    if (shapeToken == QLatin1String("custom"))
        return IR::PadShape::Polygon;
    if (shapeToken == QLatin1String("rect"))
        return IR::PadShape::Rect;
    return std::nullopt;
}

/**
 * @brief 解析 (fp_line ...) 走线。
 * @param node fp_line 节点。
 * @param footprint 输出封装。
 * @param diagnostics 诊断接收器。
 */
void parseFpLineNode(const SExpressionNode& node, IR::FootprintComponentIR& footprint, ParseDiagnostics* diagnostics) {
    const SExpressionNode* startNode = findListChild(node, QStringLiteral("start"));  ///< start 子节点。
    const SExpressionNode* endNode = findListChild(node, QStringLiteral("end"));  ///< end 子节点。
    const SExpressionNode* strokeNode = findListChild(node, QStringLiteral("stroke"));  ///< stroke 子节点。
    const SExpressionNode* layerNode = findListChild(node, QStringLiteral("layer"));  ///< layer 子节点。

    IR::FootprintTrackIR track;  ///< 走线 IR。
    double sx = 0.0;  ///< 起点 X。
    double sy = 0.0;  ///< 起点 Y。
    double ex = 0.0;  ///< 终点 X。
    double ey = 0.0;  ///< 终点 Y。
    if (startNode) {
        const QStringList args = scalarArgs(*startNode);  ///< start 参数。
        if (args.size() >= 2) {
            sx = parseNum(args.at(0), diagnostics, QStringLiteral("fp_line.start"), startNode->line);
            sy = parseNum(args.at(1), diagnostics, QStringLiteral("fp_line.start"), startNode->line);
        }
    }
    if (endNode) {
        const QStringList args = scalarArgs(*endNode);  ///< end 参数。
        if (args.size() >= 2) {
            ex = parseNum(args.at(0), diagnostics, QStringLiteral("fp_line.end"), endNode->line);
            ey = parseNum(args.at(1), diagnostics, QStringLiteral("fp_line.end"), endNode->line);
        }
    }
    track.points = {QPointF(sx, sy), QPointF(ex, ey)};
    if (strokeNode) {
        const SExpressionNode* widthNode = findListChild(*strokeNode, QStringLiteral("width"));  ///< width 子节点。
        if (widthNode) {
            const QStringList widthArgs = scalarArgs(*widthNode);  ///< width 参数。
            if (!widthArgs.isEmpty())
                track.width =
                    parseNum(widthArgs.first(), diagnostics, QStringLiteral("fp_line.width"), widthNode->line);
        }
    }
    if (layerNode) {
        const QStringList layerArgs = scalarArgs(*layerNode);  ///< layer 参数。
        if (!layerArgs.isEmpty())
            track.layer =
                parseLayerName(layerArgs.first(), diagnostics, QStringLiteral("fp_line.layer"), layerNode->line);
    }
    footprint.tracks.append(track);
}

/**
 * @brief 读取闭合图形的描边和填充，避免空心轮廓与实心铜面相互替换。
 * @param node 闭合图形记录。
 * @param shape 保留层、线宽及填充状态的目标图元。
 * @param diagnostics 无法安全解释的样式诊断。
 */
template <typename Shape>
void parseClosedStyle(const SExpressionNode& node, Shape& shape, ParseDiagnostics* diagnostics) {
    const auto* stroke = findListChild(node, "stroke");  ///< 新版描边列表，旧版线宽直接位于图元下。
    const auto* width = findListChild(stroke ? *stroke : node, "width");  ///< 单位毫米的边界宽度。
    const auto* type = stroke ? findListChild(*stroke, "type") : nullptr;  ///< 不支持虚线的实线写入路径。
    const auto* layer = findListChild(node, "layer");  ///< 原始图层，不能将未知内层回退为丝印。
    const auto* fill = findListChild(node, "fill");  ///< 显式填充优先于旧版本缺省规则。
    const auto reject = [&](const QString& reason) {  // 报告图元和行号以便定位。
        if (diagnostics)
            diagnostics->add(ParseSeverity::Error, ParseScope::Field, node.atom + ": " + reason, {}, node.line);
    };
    if (layer && scalarArgs(*layer).value(0).endsWith(".Cu") && shape.layer != IR::LayerType::TopCopper &&
        shape.layer != IR::LayerType::BottomCopper)
        reject(QStringLiteral("无法保留铜层 %1").arg(scalarArgs(*layer).value(0)));
    if (type && scalarArgs(*type).value(0) != "default" && scalarArgs(*type).value(0) != "solid")
        reject(QStringLiteral("无法保留描边类型 %1").arg(scalarArgs(*type).value(0)));
    if (width) {
        shape.strokeWidth = parseNum(scalarArgs(*width).value(0), diagnostics, node.atom + ".width", width->line);
        if (shape.strokeWidth < 0)
            reject(QStringLiteral("描边宽度不能为负"));
    }
    if (!fill) {
        shape.filled = node.atom == "fp_poly" ? shape.layer != IR::LayerType::EdgeCuts : shape.strokeWidth == 0;
        return;
    }
    const auto mode = scalarArgs(*fill).value(0);  ///< 兼容早期的布尔填充标记。
    if (mode == "solid" || mode == "yes")
        shape.filled = true;
    else if (mode == "none" || mode == "no")
        shape.filled = false;
    else
        reject(QStringLiteral("无法保留填充类型 %1").arg(mode));
}

/**
 * @brief 解析 (fp_rect ...) 矩形。
 * @param node fp_rect 节点。
 * @param footprint 输出封装。
 * @param diagnostics 诊断接收器。
 */
void parseFpRectNode(const SExpressionNode& node, IR::FootprintComponentIR& footprint, ParseDiagnostics* diagnostics) {
    const SExpressionNode* startNode = findListChild(node, QStringLiteral("start"));  ///< start 子节点。
    const SExpressionNode* endNode = findListChild(node, QStringLiteral("end"));  ///< end 子节点。
    const SExpressionNode* layerNode = findListChild(node, QStringLiteral("layer"));  ///< layer 子节点。

    double sx = 0.0;  ///< 起点 X。
    double sy = 0.0;  ///< 起点 Y。
    double ex = 0.0;  ///< 终点 X。
    double ey = 0.0;  ///< 终点 Y。
    if (startNode) {
        const QStringList args = scalarArgs(*startNode);  ///< start 参数。
        if (args.size() >= 2) {
            sx = parseNum(args.at(0), diagnostics, QStringLiteral("fp_rect.start"), startNode->line);
            sy = parseNum(args.at(1), diagnostics, QStringLiteral("fp_rect.start"), startNode->line);
        }
    }
    if (endNode) {
        const QStringList args = scalarArgs(*endNode);  ///< end 参数。
        if (args.size() >= 2) {
            ex = parseNum(args.at(0), diagnostics, QStringLiteral("fp_rect.end"), endNode->line);
            ey = parseNum(args.at(1), diagnostics, QStringLiteral("fp_rect.end"), endNode->line);
        }
    }

    IR::FootprintRectangleIR rect;  ///< 矩形 IR。
    rect.bounds = QRectF(QPointF(std::min(sx, ex), std::min(sy, ey)), QPointF(std::max(sx, ex), std::max(sy, ey)));
    if (layerNode) {
        const QStringList layerArgs = scalarArgs(*layerNode);  ///< layer 参数。
        if (!layerArgs.isEmpty())
            rect.layer =
                parseLayerName(layerArgs.first(), diagnostics, QStringLiteral("fp_rect.layer"), layerNode->line);
    }
    parseClosedStyle(node, rect, diagnostics);
    footprint.rectangles.append(rect);
}

/**
 * @brief 解析 (fp_circle ...) 圆。
 * @param node fp_circle 节点。
 * @param footprint 输出封装。
 * @param diagnostics 诊断接收器。
 */
void parseFpCircleNode(const SExpressionNode& node,
                       IR::FootprintComponentIR& footprint,
                       ParseDiagnostics* diagnostics) {
    const SExpressionNode* centerNode = findListChild(node, QStringLiteral("center"));  ///< center 子节点。
    const SExpressionNode* endNode = findListChild(node, QStringLiteral("end"));  ///< end 子节点。
    const SExpressionNode* layerNode = findListChild(node, QStringLiteral("layer"));  ///< layer 子节点。

    double cx = 0.0;  ///< 圆心 X。
    double cy = 0.0;  ///< 圆心 Y。
    double ex = 0.0;  ///< 圆周点 X。
    double ey = 0.0;  ///< 圆周点 Y。
    if (centerNode) {
        const QStringList args = scalarArgs(*centerNode);  ///< center 参数。
        if (args.size() >= 2) {
            cx = parseNum(args.at(0), diagnostics, QStringLiteral("fp_circle.center"), centerNode->line);
            cy = parseNum(args.at(1), diagnostics, QStringLiteral("fp_circle.center"), centerNode->line);
        }
    }
    if (endNode) {
        const QStringList args = scalarArgs(*endNode);  ///< end 参数。
        if (args.size() >= 2) {
            ex = parseNum(args.at(0), diagnostics, QStringLiteral("fp_circle.end"), endNode->line);
            ey = parseNum(args.at(1), diagnostics, QStringLiteral("fp_circle.end"), endNode->line);
        }
    }

    IR::FootprintCircleIR circle;  ///< 圆 IR。
    circle.center = QPointF(cx, cy);
    circle.radius = std::hypot(ex - cx, ey - cy);
    if (layerNode) {
        const QStringList layerArgs = scalarArgs(*layerNode);  ///< layer 参数。
        if (!layerArgs.isEmpty())
            circle.layer =
                parseLayerName(layerArgs.first(), diagnostics, QStringLiteral("fp_circle.layer"), layerNode->line);
    }
    parseClosedStyle(node, circle, diagnostics);
    footprint.circles.append(circle);
}

/**
 * @brief 解析 (fp_text ...) 文本。
 * @param node fp_text 节点。
 * @param footprint 输出封装。
 * @param diagnostics 诊断接收器。
 */
void parseFpTextNode(const SExpressionNode& node, IR::FootprintComponentIR& footprint, ParseDiagnostics* diagnostics) {
    const QStringList scalars = scalarArgs(node);  ///< 标量：type 与文本。
    IR::FootprintTextIR text;  ///< 文本 IR。
    QString textType;  ///< reference/value/user。
    if (scalars.size() >= 2) {
        textType = scalars.at(0);
        text.text = scalars.at(1);
    }
    text.isFabrication = textType == QLatin1String("value");
    text.isDisplayed = true;

    const SExpressionNode* atNode = findListChild(node, QStringLiteral("at"));  ///< at 子节点。
    double x = 0.0;  ///< 位置 X。
    double y = 0.0;  ///< 位置 Y。
    double angle = 0.0;  ///< 旋转角。
    if (atNode)
        parseAtNode(*atNode, x, y, angle, diagnostics);
    text.position = QPointF(x, y);
    text.rotation = angle;

    const SExpressionNode* layerNode = findListChild(node, QStringLiteral("layer"));  ///< layer 子节点。
    if (layerNode) {
        const QStringList layerArgs = scalarArgs(*layerNode);  ///< layer 参数。
        if (!layerArgs.isEmpty())
            text.layer =
                parseLayerName(layerArgs.first(), diagnostics, QStringLiteral("fp_text.layer"), layerNode->line);
    }

    const SExpressionNode* effectsNode = findListChild(node, QStringLiteral("effects"));  ///< effects 子节点。
    if (effectsNode) {
        const SExpressionNode* fontNode = findListChild(*effectsNode, QStringLiteral("font"));  ///< font 子节点。
        if (fontNode) {
            const SExpressionNode* sizeNode = findListChild(*fontNode, QStringLiteral("size"));  ///< size 子节点。
            if (sizeNode) {
                const QStringList sizeArgs = scalarArgs(*sizeNode);  ///< size 参数。
                if (!sizeArgs.isEmpty())
                    text.fontSize =
                        parseNum(sizeArgs.first(), diagnostics, QStringLiteral("fp_text.size"), sizeNode->line);
            }
            const SExpressionNode* thicknessNode =
                findListChild(*fontNode, QStringLiteral("thickness"));  ///< thickness 子节点。
            if (thicknessNode) {
                const QStringList thicknessArgs = scalarArgs(*thicknessNode);  ///< thickness 参数。
                if (!thicknessArgs.isEmpty())
                    text.strokeWidth = parseNum(
                        thicknessArgs.first(), diagnostics, QStringLiteral("fp_text.thickness"), thicknessNode->line);
            }
        }
    }
    footprint.texts.append(text);
}

/**
 * @brief 解析 (pad ...) 焊盘。
 * @param node pad 节点。
 * @param footprint 输出封装。
 * @param diagnostics 诊断接收器。
 */
/**
 * @brief 解析自定义焊盘 (primitives ...) 多边形（定义见后）。
 * @param padNode pad 根节点。
 * @param pad 输出焊盘。
 * @param diagnostics 诊断接收器。
 */
bool parseCustomPadPrimitives(const SExpressionNode& padNode, IR::FootprintPadIR& pad, ParseDiagnostics* diagnostics);

/**
 * @brief 按源文件版本解析独立的开窗覆盖值。
 * @param node 封装或焊盘记录。
 * @param legacyZero 旧版零值是否表示继承。
 * @param diagnostics 字段格式错误。
 */
IR::ApertureMargins parseMargins(const SExpressionNode& node, bool legacyZero, ParseDiagnostics* diagnostics) {
    IR::ApertureMargins margins;  ///< 保留来源层级，不把默认值复制到每个焊盘。
    for (const auto& field : node.children) {  // 只读取当前层级的开窗字段。
        if (!field.isList())
            continue;
        std::optional<double>* target = nullptr;  ///< 当前字段对应的可选值。
        if (field.atom == "solder_mask_margin")
            target = &margins.maskMm;
        else if (field.atom == "solder_paste_margin")
            target = &margins.pasteMm;
        else if (field.atom == "solder_paste_margin_ratio" || field.atom == "solder_paste_ratio")
            target = &margins.pasteRatio;
        else
            continue;
        const auto args = scalarArgs(field);  ///< 开窗量必须是单个有限数值。
        if (args.size() != 1 || target->has_value()) {
            if (diagnostics)
                diagnostics->add(ParseSeverity::Error,
                                 ParseScope::Field,
                                 QStringLiteral("开窗参数 %1 重复或缺少数值").arg(field.atom),
                                 {},
                                 field.line);
            continue;
        }
        const double value = parseNum(args.first(), diagnostics, field.atom, field.line);  ///< 保留原始符号和比例。
        if (value != 0 || !legacyZero)
            *target = value;
    }
    return margins;
}

/**
 * @brief 解析焊盘编号、形状、层和钻孔属性。
 * @param node 焊盘节点。
 * @param footprint 接收焊盘的封装。
 * @param legacyZero 旧版开窗零值表示继承。
 * @param diagnostics 解析诊断。
 */
void parsePadNode(const SExpressionNode& node,
                  IR::FootprintComponentIR& footprint,
                  bool legacyZero,
                  ParseDiagnostics* diagnostics) {
    const QStringList scalars = scalarArgs(node);  ///< 标量：number type shape。
    IR::FootprintPadIR pad;  ///< 焊盘 IR。
    pad.localGeometry = true;
    pad.margins = parseMargins(node, legacyZero, diagnostics);
    pad.number = scalars.value(0);
    const auto reject = [&](const QString& reason) {  // 错误必须能定位到具体焊盘。
        if (diagnostics)
            diagnostics->add(ParseSeverity::Error,
                             ParseScope::Field,
                             QStringLiteral("KiCad 焊盘 %1：%2").arg(pad.number, reason),
                             pad.number,
                             node.line);
    };
    const QString type = scalars.value(1);  ///< 原始焊盘用途，connect 不能等同贴片。
    const auto shape = toPadShape(scalars.value(2));  ///< 梯形缺少可写回的差值表示。
    if (!shape || (type != "smd" && type != "thru_hole" && type != "np_thru_hole")) {
        reject(QStringLiteral("不支持的类型或形状 %1 %2").arg(type, scalars.value(2)));
        return;
    }
    pad.padType = type == "smd" ? IR::PadType::Smd : IR::PadType::ThroughHole;
    pad.isPlated = type != "np_thru_hole";
    pad.shape = *shape;

    if (findListChild(node, "chamfer_ratio") || findListChild(node, "chamfer")) {
        reject(QStringLiteral("暂不支持独立倒角"));
        return;
    }
    if (const auto* ratio = findListChild(node, "roundrect_rratio")) {  // 圆角按短边的比例记录。
        const auto values = scalarArgs(*ratio);  ///< 只能有一个半径比例。
        if (pad.shape != IR::PadShape::RoundRect || values.size() != 1) {
            reject(QStringLiteral("圆角比例与焊盘形状不匹配"));
            return;
        }
        pad.cornerRadiusRatio = parseNum(values.first(), diagnostics, "pad.roundrect_rratio", ratio->line);
        if (!(pad.cornerRadiusRatio >= 0 && pad.cornerRadiusRatio <= 0.5)) {
            reject(QStringLiteral("圆角半径超过短边的一半或为负值"));
            return;
        }
    }

    const SExpressionNode* atNode = findListChild(node, QStringLiteral("at"));  ///< at 子节点。
    double x = 0.0;  ///< 焊盘 X。
    double y = 0.0;  ///< 焊盘 Y。
    double angle = 0.0;  ///< 焊盘旋转。
    if (atNode)
        parseAtNode(*atNode, x, y, angle, diagnostics);
    pad.position = QPointF(x, y);
    pad.rotation = angle;

    const SExpressionNode* sizeNode = findListChild(node, QStringLiteral("size"));  ///< size 子节点。
    if (sizeNode) {
        const QStringList sizeArgs = scalarArgs(*sizeNode);  ///< size 参数。
        if (sizeArgs.size() >= 2) {
            pad.size = QSizeF(parseNum(sizeArgs.at(0), diagnostics, QStringLiteral("pad.size"), sizeNode->line),
                              parseNum(sizeArgs.at(1), diagnostics, QStringLiteral("pad.size"), sizeNode->line));
        }
    }

    const SExpressionNode* drillNode = findListChild(node, QStringLiteral("drill"));  ///< drill 子节点。
    if (!atNode || scalarArgs(*atNode).size() < 2 || !pad.size.isValid() || pad.size.isEmpty() ||
        (pad.shape == IR::PadShape::Ellipse && pad.size.width() != pad.size.height()) ||
        (pad.isThroughHole() != bool(drillNode))) {
        reject(QStringLiteral("位置、尺寸或钻孔与焊盘类型不符"));
        return;
    }
    if (drillNode) {
        const QStringList drillArgs = scalarArgs(*drillNode);  ///< drill 参数。
        const bool oval = drillArgs.value(0) == "oval";  ///< 槽孔的两个参数分别是局部 X/Y 总尺寸。
        const auto* offset = findListChild(*drillNode, "offset");  ///< 铜形相对孔中心的位置。
        const auto coords = offset ? scalarArgs(*offset) : QStringList{};  ///< 偏移必须成对。
        if (drillArgs.size() != (oval ? 3 : 1) || (offset && coords.size() != 2)) {
            if (diagnostics)
                diagnostics->add(ParseSeverity::Error,
                                 ParseScope::Field,
                                 QStringLiteral("pad.drill 尺寸或偏移数量无效"),
                                 pad.number,
                                 drillNode->line);
            return;
        }
        const double dx =
            parseNum(drillArgs.at(oval ? 1 : 0), diagnostics, "pad.drill.x", drillNode->line);  ///< 局部横向尺寸。
        const double dy =
            oval ? parseNum(drillArgs.at(2), diagnostics, "pad.drill.y", drillNode->line) : dx;  ///< 局部纵向尺寸。
        if (!(dx > 0 && dy > 0)) {
            if (diagnostics)
                diagnostics->add(ParseSeverity::Error,
                                 ParseScope::Field,
                                 QStringLiteral("pad.drill 孔径必须为正"),
                                 pad.number,
                                 drillNode->line);
            return;
        }
        pad.holeSize = qMin(dx, dy);
        pad.holeLength = dx == dy ? 0 : qMax(dx, dy);
        pad.drillAxis = dx == dy ? IR::DrillAxis::Round : dx > dy ? IR::DrillAxis::LocalX : IR::DrillAxis::LocalY;
        if (offset)
            pad.copperOffset = QPointF(parseNum(coords[0], diagnostics, "pad.drill.offset.x", offset->line),
                                       parseNum(coords[1], diagnostics, "pad.drill.offset.y", offset->line));
    }

    const SExpressionNode* layersNode = findListChild(node, QStringLiteral("layers"));  ///< layers 子节点。
    const auto layers = layersNode ? scalarArgs(*layersNode) : QStringList{};  ///< 不能用首层推断整个层集合。
    const QString side = pad.isThroughHole()       ? "*"
                         : layers.contains("B.Cu") ? "B"
                                                   : "F";  ///< 通孔跨所有铜层，贴片只能位于一侧。
    const QString copper = side + ".Cu";  ///< 必须出现的铜层。
    const QString mask = side + ".Mask";  ///< 与铜层同侧的阻焊。
    const QString paste = side + ".Paste";  ///< 与铜层同侧的钢网。
    if (!layers.contains(copper)) {
        reject(QStringLiteral("缺少匹配的铜层 %1").arg(copper));
        return;
    }
    for (const auto& layer : layers) {  // 不把额外铜层、异侧开窗或未知层静默丢弃。
        if (layer != copper && layer != mask && layer != paste) {
            reject(QStringLiteral("不支持的层组合 %1").arg(layers.join(' ')));
            return;
        }
    }
    pad.layer = parseLayerName(copper, diagnostics, "pad.layers", node.line);
    pad.solderMaskEnabled = layers.contains(mask);
    pad.pasteMaskEnabled = layers.contains(paste);

    if (!parseCustomPadPrimitives(node, pad, diagnostics)) {
        reject(QStringLiteral("自定义焊盘必须是单个有效的实心 gr_poly，且锚点和间隙模式可表达"));
        return;
    }
    footprint.pads.append(pad);
}

/**
 * @brief 解析三维模型引用及变换，文件读取由导入服务限制在已选择的目录。
 * @param node model 节点。
 * @param footprint 输出封装。
 * @param diagnostics 诊断接收器。
 */
void parseModelNode(const SExpressionNode& node, IR::FootprintComponentIR& footprint, ParseDiagnostics* diagnostics) {
    IR::Model3DIR model;  ///< 三维模型 IR。
    const QStringList scalars = scalarArgs(node);  ///< 模型路径标量。
    QString path;  ///< 模型路径原文。
    if (!scalars.isEmpty())
        path = scalars.first();
    path.replace(QLatin1Char('\\'), QLatin1Char('/'));
    model.sourceReference = path;
    model.setName(QFileInfo(path).fileName());

    const SExpressionNode* offsetNode = findListChild(node, QStringLiteral("offset"));  ///< offset 子节点。
    if (offsetNode) {
        const SExpressionNode* xyzNode = findListChild(*offsetNode, QStringLiteral("xyz"));  ///< xyz 子节点。
        if (xyzNode) {
            const QStringList xyzArgs = scalarArgs(*xyzNode);  ///< xyz 参数。
            if (xyzArgs.size() >= 3) {
                model.setTranslation(
                    {parseNum(xyzArgs.at(0), diagnostics, QStringLiteral("model.offset"), xyzNode->line),
                     parseNum(xyzArgs.at(1), diagnostics, QStringLiteral("model.offset"), xyzNode->line),
                     parseNum(xyzArgs.at(2), diagnostics, QStringLiteral("model.offset"), xyzNode->line)});
            }
        }
    }
    const SExpressionNode* rotateNode = findListChild(node, QStringLiteral("rotate"));  ///< rotate 子节点。
    if (rotateNode) {
        const SExpressionNode* xyzNode = findListChild(*rotateNode, QStringLiteral("xyz"));  ///< xyz 子节点。
        if (xyzNode) {
            const QStringList xyzArgs = scalarArgs(*xyzNode);  ///< xyz 参数。
            if (xyzArgs.size() >= 3) {
                model.setRotation(
                    {parseNum(xyzArgs.at(0), diagnostics, QStringLiteral("model.rotate"), xyzNode->line),
                     parseNum(xyzArgs.at(1), diagnostics, QStringLiteral("model.rotate"), xyzNode->line),
                     parseNum(xyzArgs.at(2), diagnostics, QStringLiteral("model.rotate"), xyzNode->line)});
            }
        }
    }

    if (const auto* scale = findListChild(node, QStringLiteral("scale"))) {  // 三轴缩放节点。
        if (const auto* xyz = findListChild(*scale, QStringLiteral("xyz"))) {  // 比例向量。
            const auto args = scalarArgs(*xyz);  ///< 原始比例值。
            if (args.size() == 3) {
                model.scale = {parseNum(args[0], diagnostics, QStringLiteral("model.scale"), xyz->line),
                               parseNum(args[1], diagnostics, QStringLiteral("model.scale"), xyz->line),
                               parseNum(args[2], diagnostics, QStringLiteral("model.scale"), xyz->line)};
            } else if (diagnostics) {
                diagnostics->add(ParseSeverity::Error, ParseScope::Field, QStringLiteral("模型缩放需要三个数值"));
            }
        }
    }
    footprint.models3d.append(model);
}

/**
 * @brief 解析 (fp_arc ...) 圆弧。
 * @param node fp_arc 节点。
 * @param footprint 输出封装。
 * @param diagnostics 诊断接收器。
 */
void parseFpArcNode(const SExpressionNode& node, IR::FootprintComponentIR& footprint, ParseDiagnostics* diagnostics) {
    const SExpressionNode* startNode = findListChild(node, QStringLiteral("start"));  ///< start 子节点。
    const SExpressionNode* midNode = findListChild(node, QStringLiteral("mid"));  ///< mid 子节点。
    const SExpressionNode* endNode = findListChild(node, QStringLiteral("end"));  ///< end 子节点。
    const SExpressionNode* strokeNode = findListChild(node, QStringLiteral("stroke"));  ///< stroke 子节点。
    const SExpressionNode* layerNode = findListChild(node, QStringLiteral("layer"));  ///< layer 子节点。

    double sx = 0.0;  ///< 起点 X。
    double sy = 0.0;  ///< 起点 Y。
    double mx = 0.0;  ///< 中点 X。
    double my = 0.0;  ///< 中点 Y。
    double ex = 0.0;  ///< 终点 X。
    double ey = 0.0;  ///< 终点 Y。
    if (startNode) {
        const QStringList args = scalarArgs(*startNode);  ///< start 参数。
        if (args.size() >= 2) {
            sx = parseNum(args.at(0), diagnostics, QStringLiteral("fp_arc.start"), startNode->line);
            sy = parseNum(args.at(1), diagnostics, QStringLiteral("fp_arc.start"), startNode->line);
        }
    }
    if (midNode) {
        const QStringList args = scalarArgs(*midNode);  ///< mid 参数。
        if (args.size() >= 2) {
            mx = parseNum(args.at(0), diagnostics, QStringLiteral("fp_arc.mid"), midNode->line);
            my = parseNum(args.at(1), diagnostics, QStringLiteral("fp_arc.mid"), midNode->line);
        }
    }
    if (endNode) {
        const QStringList args = scalarArgs(*endNode);  ///< end 参数。
        if (args.size() >= 2) {
            ex = parseNum(args.at(0), diagnostics, QStringLiteral("fp_arc.end"), endNode->line);
            ey = parseNum(args.at(1), diagnostics, QStringLiteral("fp_arc.end"), endNode->line);
        }
    }

    // 三点圆弧：外心为圆心，半径到起点；角度按 atan2。
    const double ax = sx - mx;  ///< 起点相对中点向量 X。
    const double ay = sy - my;  ///< 起点相对中点向量 Y。
    const double bx = ex - mx;  ///< 终点相对中点向量 X。
    const double by = ey - my;  ///< 终点相对中点向量 Y。
    const double denominator = 2.0 * (ax * by - ay * bx);  ///< 外心公式分母。
    if (std::abs(denominator) < 1e-9) {
        if (diagnostics)
            diagnostics->add(
                ParseSeverity::Warning, ParseScope::Field, QStringLiteral("三点共线的 fp_arc 无法确定圆心"));
        return;
    }
    const double ux = mx + (by * (ax * ax + ay * ay) - ay * (bx * bx + by * by)) / denominator;  ///< 圆心 X。
    const double uy = my + (ax * (bx * bx + by * by) - bx * (ax * ax + ay * ay)) / denominator;  ///< 圆心 Y。

    IR::FootprintArcIR arc;  ///< 圆弧 IR。
    arc.center = QPointF(ux, uy);
    arc.radius = std::hypot(sx - ux, sy - uy);
    // IR 约定：startAngle→endAngle 为逆时针扫掠；用中间点判定真实扫掠方向与角程。
    const double a0 = std::atan2(sy - uy, sx - ux) * 180.0 / kPi;  ///< 起点极角（度）。
    const double a1 = std::atan2(my - uy, mx - ux) * 180.0 / kPi;  ///< 中点极角（度）。
    const double a2 = std::atan2(ey - uy, ex - ux) * 180.0 / kPi;  ///< 终点极角（度）。
    const auto ccwDelta = [](double from, double to) {  ///< 从 from 逆时针到 to 的角程（0..360）。
        double delta = std::fmod(to - from, 360.0);
        if (delta < 0.0)
            delta += 360.0;
        return delta;
    };
    if (ccwDelta(a0, a1) <= ccwDelta(a0, a2)) {
        // 中点落在 start→end 的逆时针路径上。
        arc.startAngle = a0;
        arc.endAngle = a0 + ccwDelta(a0, a2);
    } else {
        // 实际为顺时针扫掠，按逆时针等价表示为 end→start。
        arc.startAngle = a2;
        arc.endAngle = a2 + ccwDelta(a2, a0);
    }
    if (strokeNode) {
        const SExpressionNode* widthNode = findListChild(*strokeNode, QStringLiteral("width"));  ///< width 子节点。
        if (widthNode) {
            const QStringList widthArgs = scalarArgs(*widthNode);  ///< width 参数。
            if (!widthArgs.isEmpty())
                arc.width = parseNum(widthArgs.first(), diagnostics, QStringLiteral("fp_arc.width"), widthNode->line);
        }
    }
    if (layerNode) {
        const QStringList layerArgs = scalarArgs(*layerNode);  ///< layer 参数。
        if (!layerArgs.isEmpty())
            arc.layer = parseLayerName(layerArgs.first(), diagnostics, QStringLiteral("fp_arc.layer"), layerNode->line);
    }
    footprint.arcs.append(arc);
}

/**
 * @brief 解析 (fp_poly ...) 多边形。
 * @param node fp_poly 节点。
 * @param footprint 输出封装。
 * @param diagnostics 诊断接收器。
 */
void parseFpPolyNode(const SExpressionNode& node, IR::FootprintComponentIR& footprint, ParseDiagnostics* diagnostics) {
    const SExpressionNode* ptsNode = findListChild(node, QStringLiteral("pts"));  ///< pts 子节点。
    const SExpressionNode* layerNode = findListChild(node, QStringLiteral("layer"));  ///< layer 子节点。

    IR::FootprintRegionIR region;  ///< 区域 IR。
    if (ptsNode) {
        for (const SExpressionNode& xy : ptsNode->children) {  // 当前顶点节点。
            if (!xy.isList() || xy.atom != QStringLiteral("xy")) {
                if (diagnostics)
                    diagnostics->add(
                        ParseSeverity::Error, ParseScope::Field, QStringLiteral("fp_poly 包含不支持的顶点"));
                continue;
            }
            const QStringList args = scalarArgs(xy);  ///< xy 参数。
            if (args.size() >= 2) {
                region.vertices.append(
                    QPointF(parseNum(args.at(0), diagnostics, QStringLiteral("fp_poly.pts"), xy.line),
                            parseNum(args.at(1), diagnostics, QStringLiteral("fp_poly.pts"), xy.line)));
            }
        }
    }
    if (region.vertices.size() < 3) {
        if (diagnostics)
            diagnostics->add(ParseSeverity::Error, ParseScope::Field, QStringLiteral("fp_poly 顶点不足 3 个"));
        return;
    }
    if (layerNode) {
        const QStringList layerArgs = scalarArgs(*layerNode);  ///< layer 参数。
        if (!layerArgs.isEmpty())
            region.layer =
                parseLayerName(layerArgs.first(), diagnostics, QStringLiteral("fp_poly.layer"), layerNode->line);
    }
    parseClosedStyle(node, region, diagnostics);
    footprint.regions.append(region);
}

/**
 * @brief 解析自定义焊盘 (primitives ...) 多边形。
 * @param padNode pad 根节点。
 * @param pad 输出焊盘。
 * @param diagnostics 诊断接收器。
 */
bool parseCustomPadPrimitives(const SExpressionNode& padNode, IR::FootprintPadIR& pad, ParseDiagnostics* diagnostics) {
    const SExpressionNode* primitives = findListChild(padNode, QStringLiteral("primitives"));  ///< primitives 子节点。
    if (pad.shape != IR::PadShape::Polygon)
        return !primitives;
    if (!primitives)
        return false;
    if (const auto* options = findListChild(padNode, "options")) {  // 保留锚点形状，拒绝不能表达的间隙算法。
        for (const auto& option : options->children) {  // 每项仅允许一个选项值。
            const auto values = scalarArgs(option);  ///< 原始选项。
            if (values.size() != 1)
                return false;
            if (option.atom == "anchor" && values.first() == "circle")
                pad.customAnchor = IR::PadShape::Ellipse;
            else if (!(option.atom == "anchor" && values.first() == "rect") &&
                     !(option.atom == "clearance" && values.first() == "outline"))
                return false;
        }
    }
    if (primitives->children.size() != 1)
        return false;
    const auto& polygon = primitives->children.first();  ///< IR 只保留单轮廓。
    if (!polygon.isList() || polygon.atom != "gr_poly")
        return false;
    for (const auto& field : polygon.children) {  // 不遗漏轮廓中的额外几何。
        if (!field.isList())
            return false;
        const auto args = scalarArgs(field);  ///< 当前多边形字段。
        if (field.atom == "width" && args.size() == 1) {
            pad.customStrokeWidth = parseNum(args.first(), diagnostics, "pad.gr_poly.width", field.line);
            if (pad.customStrokeWidth < 0)
                return false;
        } else if (field.atom == "pts" && pad.customShapePoints.isEmpty()) {
            for (const auto& xy : field.children) {  // 保持局部坐标，旋转由焊盘自身承担。
                const auto coords = scalarArgs(xy);  ///< 局部顶点的横纵坐标。
                if (!xy.isList() || xy.atom != "xy" || coords.size() != 2)
                    return false;
                pad.customShapePoints.append({parseNum(coords[0], diagnostics, "pad.gr_poly.x", xy.line),
                                              parseNum(coords[1], diagnostics, "pad.gr_poly.y", xy.line)});
            }
        } else if (field.atom != "fill" || args != QStringList{"yes"}) {
            return false;
        }
    }
    if (pad.customShapePoints.size() < 3)
        return false;
    double twiceArea = 0.0;  ///< 排除共线或零面积轮廓。
    QPointF previous = pad.customShapePoints.last();  ///< 闭合边起点。
    for (const auto& point : std::as_const(pad.customShapePoints)) {  // 按原始顶点顺序累计有向面积。
        twiceArea += previous.x() * point.y() - previous.y() * point.x();
        previous = point;
    }
    return std::isfinite(twiceArea) && twiceArea != 0;
}

}  // namespace

/**
 * @brief 从内存文本解析封装。
 * @param content UTF-8 或 ASCII 封装文本。
 * @param filePath 可选源文件路径，写入诊断。
 * @return 封装 IR 与诊断。
 */
KicadFootprintDocument KicadFootprintParser::parse(const QString& content, const QString& filePath) {
    KicadFootprintDocument document;  ///< 解析结果。
    document.diagnostics.setFilePath(filePath);
    if (content.trimmed().isEmpty()) {
        document.diagnostics.add(ParseSeverity::Error, ParseScope::File, QStringLiteral("封装文件内容为空"));
        return document;
    }

    const QList<SExpressionNode> roots = SExpressionParser::parse(content, &document.diagnostics);  ///< 根节点列表。
    const SExpressionNode* root = nullptr;  ///< footprint 根节点。
    for (const SExpressionNode& node : roots) {
        if (node.isList() && node.atom == QStringLiteral("footprint")) {
            root = &node;
            break;
        }
    }
    if (!root) {
        document.diagnostics.add(ParseSeverity::Error, ParseScope::File, QStringLiteral("未找到 footprint 根节点"));
        return document;
    }
    document.recognized = true;
    document.footprint.preserveLogicalOrigin = true;

    const QStringList rootScalars = scalarArgs(*root);  ///< 根标量（封装名，可能带库前缀）。
    QString rawName;  ///< 原始封装名。
    if (!rootScalars.isEmpty())
        rawName = rootScalars.first();
    // 去掉 lib:name 中的库前缀。
    const int colonIndex = rawName.lastIndexOf(QLatin1Char(':'));  ///< 库前缀分隔符位置。
    document.footprint.name = colonIndex >= 0 ? rawName.mid(colonIndex + 1) : rawName;

    const SExpressionNode* descrNode = findListChild(*root, QStringLiteral("descr"));  ///< descr 子节点。
    if (descrNode) {
        const QStringList descrArgs = scalarArgs(*descrNode);  ///< descr 参数。
        if (!descrArgs.isEmpty())
            document.footprint.description = descrArgs.first();
    }

    const auto* version = findListChild(*root, "version");  ///< 旧文件用零值表示沿用默认开窗。
    const bool legacyZero = version && scalarArgs(*version).value(0).toInt() <= 20240201;  ///< 区分显式零和未指定。
    document.footprint.margins = parseMargins(*root, legacyZero, &document.diagnostics);
    for (const SExpressionNode& child : root->children) {  ///< 遍历封装子节点。
        if (!child.isList())
            continue;
        if (child.atom == QStringLiteral("pad"))
            parsePadNode(child, document.footprint, legacyZero, &document.diagnostics);
        else if (child.atom == QStringLiteral("fp_line"))
            parseFpLineNode(child, document.footprint, &document.diagnostics);
        else if (child.atom == QStringLiteral("fp_rect"))
            parseFpRectNode(child, document.footprint, &document.diagnostics);
        else if (child.atom == QStringLiteral("fp_circle"))
            parseFpCircleNode(child, document.footprint, &document.diagnostics);
        else if (child.atom == QStringLiteral("fp_arc"))
            parseFpArcNode(child, document.footprint, &document.diagnostics);
        else if (child.atom == QStringLiteral("fp_poly"))
            parseFpPolyNode(child, document.footprint, &document.diagnostics);
        else if (child.atom == QStringLiteral("fp_text"))
            parseFpTextNode(child, document.footprint, &document.diagnostics);
        else if (child.atom == QStringLiteral("model"))
            parseModelNode(child, document.footprint, &document.diagnostics);
    }
    return document;
}

/**
 * @brief 从原始字节检测编码后解析封装。
 * @param data 原始文件字节。
 * @param filePath 可选源文件路径。
 * @return 封装 IR 与诊断。
 */
KicadFootprintDocument KicadFootprintParser::parseBytes(const QByteArray& data, const QString& filePath) {
    return parse(QString::fromUtf8(data), filePath);
}

}  // namespace EasyKiConverter::Parser
