/**
 * @file KicadSymbolParser.cpp
 * @brief KicadSymbolParser 的实现。
 */
#include "KicadSymbolParser.h"

#include "core/parser/EncodingDetector.h"

#include <QRegularExpression>
#include <QSet>

#include <cmath>

namespace EasyKiConverter::Parser {

namespace {

/**
 * @brief 返回节点中匹配关键字的列表子节点。
 * @param node 待检索的 S-expression 列表节点。
 * @param keyword 列表关键字（如 at、effects）。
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
 * @brief 收集列表节点中的标量子节点文本（不含嵌套列表）。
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
 * @brief 严格解析节点中的双精度参数，失败时写入诊断。
 * @param text 参数原文。
 * @param diagnostics 诊断接收器。
 * @param field 字段名称。
 * @param line 源文件行号。
 * @return 解析出的数值；非法输入返回 0 并记错误。
 */
double parseStrictDouble(const QString& text, ParseDiagnostics* diagnostics, const QString& field, int line) {
    return StrictNumberParser::parseDouble(text, diagnostics, field, line);
}

/**
 * @brief 严格解析节点中的整数参数，失败时写入诊断。
 * @param text 参数原文。
 * @param diagnostics 诊断接收器。
 * @param field 字段名称。
 * @param line 源文件行号。
 * @return 解析出的整数；非法输入返回 0 并记错误。
 */
qint64 parseStrictInteger(const QString& text, ParseDiagnostics* diagnostics, const QString& field, int line) {
    return StrictNumberParser::parseInteger(text, diagnostics, field, line);
}

/**
 * @brief 解析 (at x y [angle]) 节点到坐标与角度字段。
 * @param atNode at 节点。
 * @param x 输出 X 坐标（mm）。
 * @param y 输出 Y 坐标（mm）。
 * @param angle 输出角度（度），缺省保持 0。
 * @param fieldName 字段名称，写入诊断。
 * @param diagnostics 诊断接收器。
 */
void parseAtNode(const SExpressionNode& atNode,
                 double& x,
                 double& y,
                 double& angle,
                 const QString& fieldName,
                 ParseDiagnostics* diagnostics) {
    const QStringList args = scalarArgs(atNode);  ///< at 节点的标量参数。
    if (args.size() < 2) {
        if (diagnostics)
            diagnostics->add(
                ParseSeverity::Error, ParseScope::Field, QStringLiteral("at 节点缺少坐标参数"), fieldName, atNode.line);
        return;
    }
    x = parseStrictDouble(args.at(0), diagnostics, fieldName + QStringLiteral(".x"), atNode.line);
    y = parseStrictDouble(args.at(1), diagnostics, fieldName + QStringLiteral(".y"), atNode.line);
    if (args.size() >= 3)
        angle = parseStrictDouble(args.at(2), diagnostics, fieldName + QStringLiteral(".angle"), atNode.line);
}

/**
 * @brief 解析 (stroke (width w) (type t)) 节点。
 * @param strokeNode stroke 节点。
 * @param strokeWidth 输出描边宽度（mm）。
 * @param strokeType 输出线型 token。
 * @param fieldName 字段名称，写入诊断。
 * @param diagnostics 诊断接收器。
 */
void parseStrokeNode(const SExpressionNode& strokeNode,
                     double& strokeWidth,
                     QString& strokeType,
                     const QString& fieldName,
                     ParseDiagnostics* diagnostics) {
    const SExpressionNode* widthNode = findListChild(strokeNode, QStringLiteral("width"));  ///< width 子节点。
    if (widthNode) {
        const QStringList widthArgs = scalarArgs(*widthNode);  ///< width 参数列表。
        if (!widthArgs.isEmpty())
            strokeWidth = parseStrictDouble(
                widthArgs.first(), diagnostics, fieldName + QStringLiteral(".strokeWidth"), widthNode->line);
    }
    const SExpressionNode* typeNode = findListChild(strokeNode, QStringLiteral("type"));  ///< type 子节点。
    if (typeNode) {
        const QStringList typeArgs = scalarArgs(*typeNode);  ///< type 参数列表。
        if (!typeArgs.isEmpty())
            strokeType = typeArgs.first();
    }
}

/**
 * @brief 解析 (fill (type t)) 节点。
 * @param fillNode fill 节点。
 * @param fillType 输出填充类型 token。
 */
void parseFillNode(const SExpressionNode& fillNode, QString& fillType) {
    const SExpressionNode* typeNode = findListChild(fillNode, QStringLiteral("type"));  ///< type 子节点。
    if (typeNode) {
        const QStringList typeArgs = scalarArgs(*typeNode);  ///< type 参数列表。
        if (!typeArgs.isEmpty())
            fillType = typeArgs.first();
    }
}

/**
 * @brief 解析 effects 节点中的字号、笔画宽度和隐藏标志。
 * @param effectsNode effects 节点。
 * @param fontSizeMm 输出字号（mm）。
 * @param thicknessMm 输出笔画宽度（mm）。
 * @param hidden 输出隐藏标志。
 * @param diagnostics 诊断接收器，字体数值非法时记录错误。
 */
void parseEffectsNode(const SExpressionNode& effectsNode,
                      double& fontSizeMm,
                      double& thicknessMm,
                      bool& hidden,
                      ParseDiagnostics* diagnostics) {
    for (const QString& token : scalarArgs(effectsNode)) {  ///< effects 的标量参数（如 hide）。
        if (token == QStringLiteral("hide"))
            hidden = true;
    }
    const SExpressionNode* fontNode = findListChild(effectsNode, QStringLiteral("font"));  ///< font 子节点。
    if (!fontNode)
        return;
    const SExpressionNode* sizeNode = findListChild(*fontNode, QStringLiteral("size"));  ///< size 子节点。
    if (sizeNode) {
        const QStringList sizeArgs = scalarArgs(*sizeNode);  ///< 字号参数列表。
        if (!sizeArgs.isEmpty())
            fontSizeMm = parseStrictDouble(sizeArgs.first(), diagnostics, QStringLiteral("font.size"), sizeNode->line);
    }
    const SExpressionNode* thicknessNode =
        findListChild(*fontNode, QStringLiteral("thickness"));  ///< thickness 子节点。
    if (thicknessNode) {
        const QStringList thicknessArgs = scalarArgs(*thicknessNode);  ///< 笔画宽度参数列表。
        if (!thicknessArgs.isEmpty())
            thicknessMm = parseStrictDouble(
                thicknessArgs.first(), diagnostics, QStringLiteral("font.thickness"), thicknessNode->line);
    }
}

/**
 * @brief 解析 (pts (xy x y) ...) 节点为顶点列表。
 * @param ptsNode pts 节点。
 * @param points 输出顶点列表。
 * @param fieldName 字段名称，写入诊断。
 * @param diagnostics 诊断接收器。
 */
void parsePtsNode(const SExpressionNode& ptsNode,
                  QList<QPointF>& points,
                  const QString& fieldName,
                  ParseDiagnostics* diagnostics) {
    for (const SExpressionNode& child : ptsNode.children) {  ///< pts 的子节点（xy）。
        if (!child.isList() || child.atom != QStringLiteral("xy"))
            continue;
        const QStringList xy = scalarArgs(child);  ///< xy 坐标参数。
        if (xy.size() < 2) {
            if (diagnostics)
                diagnostics->add(
                    ParseSeverity::Error, ParseScope::Field, QStringLiteral("xy 顶点缺少坐标"), fieldName, child.line);
            continue;
        }
        const double px =
            parseStrictDouble(xy.at(0), diagnostics, fieldName + QStringLiteral(".x"), child.line);  ///< 顶点 X。
        const double py =
            parseStrictDouble(xy.at(1), diagnostics, fieldName + QStringLiteral(".y"), child.line);  ///< 顶点 Y。
        points.append(QPointF(px, py));
    }
}

/**
 * @brief 解析单个属性节点。
 * @param node property 列表节点。
 * @param property 输出属性模型。
 * @param diagnostics 诊断接收器。
 * @return 属性是否解析成功。
 */
bool parsePropertyNode(const SExpressionNode& node, KicadSymbolProperty& property, ParseDiagnostics* diagnostics) {
    const QStringList args = scalarArgs(node);  ///< 属性名称与值参数。
    if (args.isEmpty()) {
        if (diagnostics)
            diagnostics->add(ParseSeverity::Error, ParseScope::Field, QStringLiteral("属性缺少名称"), {}, node.line);
        return false;
    }
    property.name = args.at(0);
    property.value = args.size() >= 2 ? args.at(1) : QString();
    property.line = node.line;
    if (args.size() < 2 && diagnostics)
        diagnostics->add(ParseSeverity::Warning,
                         ParseScope::Field,
                         QStringLiteral("属性缺少值，按空值处理"),
                         property.name,
                         node.line);
    const SExpressionNode* idNode = findListChild(node, QStringLiteral("id"));  ///< id 子节点。
    if (idNode) {
        const QStringList idArgs = scalarArgs(*idNode);  ///< id 参数列表。
        if (!idArgs.isEmpty()) {
            // 属性编号。
            const qint64 idValue =
                parseStrictInteger(idArgs.first(), diagnostics, QStringLiteral("property.id"), idNode->line);
            property.id = static_cast<int>(idValue);
        }
    }
    const SExpressionNode* atNode = findListChild(node, QStringLiteral("at"));  ///< at 子节点。
    if (atNode)
        parseAtNode(*atNode, property.x, property.y, property.angle, property.name, diagnostics);
    const SExpressionNode* effectsNode = findListChild(node, QStringLiteral("effects"));  ///< effects 子节点。
    if (effectsNode)
        parseEffectsNode(*effectsNode, property.fontSizeMm, property.thicknessMm, property.hidden, diagnostics);
    return true;
}

/**
 * @brief 解析单个引脚节点。
 * @param node pin 列表节点。
 * @param pin 输出引脚模型。
 * @param diagnostics 诊断接收器。
 */
void parsePinNode(const SExpressionNode& node, KicadSymbolPin& pin, ParseDiagnostics* diagnostics) {
    const QStringList args = scalarArgs(node);  ///< 电气类型与样式 token。
    pin.line = node.line;
    if (args.isEmpty()) {
        if (diagnostics)
            diagnostics->add(ParseSeverity::Warning,
                             ParseScope::Symbol,
                             QStringLiteral("引脚缺少电气类型与样式 token"),
                             {},
                             node.line);
    } else {
        pin.etype = args.at(0);
        if (args.size() >= 2)
            pin.style = args.at(1);
        else if (diagnostics)
            diagnostics->add(
                ParseSeverity::Warning, ParseScope::Symbol, QStringLiteral("引脚缺少样式 token"), pin.etype, node.line);
    }
    const SExpressionNode* atNode = findListChild(node, QStringLiteral("at"));  ///< at 子节点。
    if (atNode) {
        parseAtNode(*atNode, pin.x, pin.y, pin.angle, QStringLiteral("pin.at"), diagnostics);
    } else if (diagnostics) {
        diagnostics->add(ParseSeverity::Error, ParseScope::Field, QStringLiteral("引脚缺少 at 坐标"), {}, node.line);
    }
    const SExpressionNode* lengthNode = findListChild(node, QStringLiteral("length"));  ///< length 子节点。
    if (lengthNode) {
        const QStringList lengthArgs = scalarArgs(*lengthNode);  ///< 长度参数列表。
        if (!lengthArgs.isEmpty())
            pin.length =
                parseStrictDouble(lengthArgs.first(), diagnostics, QStringLiteral("pin.length"), lengthNode->line);
    } else if (diagnostics) {
        diagnostics->add(
            ParseSeverity::Warning, ParseScope::Field, QStringLiteral("引脚缺少 length 字段"), {}, node.line);
    }
    const SExpressionNode* nameNode = findListChild(node, QStringLiteral("name"));  ///< name 子节点。
    if (nameNode) {
        const QStringList nameArgs = scalarArgs(*nameNode);  ///< 名称参数列表。
        if (nameArgs.isEmpty()) {
            if (diagnostics)
                diagnostics->add(
                    ParseSeverity::Error, ParseScope::Field, QStringLiteral("引脚名称缺少文本"), {}, nameNode->line);
        } else {
            pin.name = nameArgs.first();
        }
        for (const QString& token : nameArgs) {  ///< 名称节点标量参数中的隐藏标记。
            if (token == QStringLiteral("name_hide"))
                pin.nameHidden = true;
        }
        const SExpressionNode* nameEffects = findListChild(*nameNode, QStringLiteral("effects"));  ///< 名称 effects。
        if (nameEffects) {
            double nameSize = 0.0;  ///< 名称字号占位。
            double nameThickness = 0.0;  ///< 名称笔画宽度占位。
            parseEffectsNode(*nameEffects, nameSize, nameThickness, pin.nameHidden, diagnostics);
        }
    } else if (diagnostics) {
        diagnostics->add(ParseSeverity::Error, ParseScope::Field, QStringLiteral("引脚缺少 name 字段"), {}, node.line);
    }
    const SExpressionNode* numberNode = findListChild(node, QStringLiteral("number"));  ///< number 子节点。
    if (numberNode) {
        const QStringList numberArgs = scalarArgs(*numberNode);  ///< 编号参数列表。
        if (numberArgs.isEmpty()) {
            if (diagnostics)
                diagnostics->add(
                    ParseSeverity::Error, ParseScope::Field, QStringLiteral("引脚编号缺少文本"), {}, numberNode->line);
        } else {
            pin.number = numberArgs.first();
        }
        for (const QString& token : numberArgs) {  ///< 编号节点标量参数中的隐藏标记。
            if (token == QStringLiteral("num_hide"))
                pin.numHidden = true;
        }
        const SExpressionNode* numberEffects =
            findListChild(*numberNode, QStringLiteral("effects"));  ///< 编号 effects。
        if (numberEffects) {
            double numberSize = 0.0;  ///< 编号字号占位。
            double numberThickness = 0.0;  ///< 编号笔画宽度占位。
            parseEffectsNode(*numberEffects, numberSize, numberThickness, pin.numHidden, diagnostics);
        }
    } else if (diagnostics) {
        diagnostics->add(
            ParseSeverity::Error, ParseScope::Field, QStringLiteral("引脚缺少 number 字段"), {}, node.line);
    }
    for (const QString& token : args) {  ///< 引脚级隐藏标记。
        if (token == QStringLiteral("hide"))
            pin.hidden = true;
    }
    for (const SExpressionNode& child : node.children) {  ///< 引脚子节点中的裸 hide 标记。
        if (!child.isList() && child.atom == QStringLiteral("hide"))
            pin.hidden = true;
    }
}

/**
 * @brief 解析矩形节点。
 * @param node rectangle 列表节点。
 * @param rectangle 输出矩形模型。
 * @param diagnostics 诊断接收器。
 */
void parseRectangleNode(const SExpressionNode& node, KicadSymbolRectangle& rectangle, ParseDiagnostics* diagnostics) {
    rectangle.line = node.line;
    const SExpressionNode* startNode = findListChild(node, QStringLiteral("start"));  ///< start 子节点。
    const SExpressionNode* endNode = findListChild(node, QStringLiteral("end"));  ///< end 子节点。
    if (!startNode || !endNode) {
        if (diagnostics)
            diagnostics->add(
                ParseSeverity::Error, ParseScope::Field, QStringLiteral("矩形缺少 start 或 end"), {}, node.line);
        return;
    }
    const QStringList startArgs = scalarArgs(*startNode);  ///< 起点参数列表。
    const QStringList endArgs = scalarArgs(*endNode);  ///< 终点参数列表。
    if (startArgs.size() < 2 || endArgs.size() < 2) {
        if (diagnostics)
            diagnostics->add(
                ParseSeverity::Error, ParseScope::Field, QStringLiteral("矩形坐标参数不完整"), {}, node.line);
        return;
    }
    rectangle.x0 =
        parseStrictDouble(startArgs.at(0), diagnostics, QStringLiteral("rectangle.start.x"), startNode->line);
    rectangle.y0 =
        parseStrictDouble(startArgs.at(1), diagnostics, QStringLiteral("rectangle.start.y"), startNode->line);
    rectangle.x1 = parseStrictDouble(endArgs.at(0), diagnostics, QStringLiteral("rectangle.end.x"), endNode->line);
    rectangle.y1 = parseStrictDouble(endArgs.at(1), diagnostics, QStringLiteral("rectangle.end.y"), endNode->line);
    const SExpressionNode* strokeNode = findListChild(node, QStringLiteral("stroke"));  ///< stroke 子节点。
    if (strokeNode)
        parseStrokeNode(
            *strokeNode, rectangle.strokeWidth, rectangle.strokeType, QStringLiteral("rectangle"), diagnostics);
    const SExpressionNode* fillNode = findListChild(node, QStringLiteral("fill"));  ///< fill 子节点。
    if (fillNode)
        parseFillNode(*fillNode, rectangle.fillType);
}

/**
 * @brief 解析折线节点。
 * @param node polyline 列表节点。
 * @param polyline 输出折线模型。
 * @param diagnostics 诊断接收器。
 */
void parsePolylineNode(const SExpressionNode& node, KicadSymbolPolyline& polyline, ParseDiagnostics* diagnostics) {
    polyline.line = node.line;
    const SExpressionNode* ptsNode = findListChild(node, QStringLiteral("pts"));  ///< pts 子节点。
    if (!ptsNode) {
        if (diagnostics)
            diagnostics->add(ParseSeverity::Error, ParseScope::Field, QStringLiteral("折线缺少 pts"), {}, node.line);
        return;
    }
    parsePtsNode(*ptsNode, polyline.points, QStringLiteral("polyline"), diagnostics);
    const SExpressionNode* strokeNode = findListChild(node, QStringLiteral("stroke"));  ///< stroke 子节点。
    if (strokeNode)
        parseStrokeNode(
            *strokeNode, polyline.strokeWidth, polyline.strokeType, QStringLiteral("polyline"), diagnostics);
    const SExpressionNode* fillNode = findListChild(node, QStringLiteral("fill"));  ///< fill 子节点。
    if (fillNode)
        parseFillNode(*fillNode, polyline.fillType);
}

/**
 * @brief 解析圆形节点。
 * @param node circle 列表节点。
 * @param circle 输出圆形模型。
 * @param diagnostics 诊断接收器。
 */
void parseCircleNode(const SExpressionNode& node, KicadSymbolCircle& circle, ParseDiagnostics* diagnostics) {
    circle.line = node.line;
    const SExpressionNode* centerNode = findListChild(node, QStringLiteral("center"));  ///< center 子节点。
    const SExpressionNode* radiusNode = findListChild(node, QStringLiteral("radius"));  ///< radius 子节点。
    if (!centerNode || !radiusNode) {
        if (diagnostics)
            diagnostics->add(
                ParseSeverity::Error, ParseScope::Field, QStringLiteral("圆形缺少 center 或 radius"), {}, node.line);
        return;
    }
    const QStringList centerArgs = scalarArgs(*centerNode);  ///< 圆心参数列表。
    const QStringList radiusArgs = scalarArgs(*radiusNode);  ///< 半径参数列表。
    if (centerArgs.size() < 2 || radiusArgs.isEmpty()) {
        if (diagnostics)
            diagnostics->add(
                ParseSeverity::Error, ParseScope::Field, QStringLiteral("圆形坐标或半径不完整"), {}, node.line);
        return;
    }
    circle.x = parseStrictDouble(centerArgs.at(0), diagnostics, QStringLiteral("circle.center.x"), centerNode->line);
    circle.y = parseStrictDouble(centerArgs.at(1), diagnostics, QStringLiteral("circle.center.y"), centerNode->line);
    circle.radius =
        parseStrictDouble(radiusArgs.first(), diagnostics, QStringLiteral("circle.radius"), radiusNode->line);
    const SExpressionNode* strokeNode = findListChild(node, QStringLiteral("stroke"));  ///< stroke 子节点。
    if (strokeNode)
        parseStrokeNode(*strokeNode, circle.strokeWidth, circle.strokeType, QStringLiteral("circle"), diagnostics);
    const SExpressionNode* fillNode = findListChild(node, QStringLiteral("fill"));  ///< fill 子节点。
    if (fillNode)
        parseFillNode(*fillNode, circle.fillType);
}

/**
 * @brief 解析三点圆弧节点。
 * @param node arc 列表节点。
 * @param arc 输出圆弧模型。
 * @param diagnostics 诊断接收器。
 */
void parseArcNode(const SExpressionNode& node, KicadSymbolArc& arc, ParseDiagnostics* diagnostics) {
    arc.line = node.line;
    const SExpressionNode* startNode = findListChild(node, QStringLiteral("start"));  ///< start 子节点。
    const SExpressionNode* midNode = findListChild(node, QStringLiteral("mid"));  ///< mid 子节点。
    const SExpressionNode* endNode = findListChild(node, QStringLiteral("end"));  ///< end 子节点。
    if (!startNode || !midNode || !endNode) {
        if (diagnostics)
            diagnostics->add(
                ParseSeverity::Error, ParseScope::Field, QStringLiteral("圆弧缺少 start、mid 或 end"), {}, node.line);
        return;
    }
    const QStringList startArgs = scalarArgs(*startNode);  ///< 起点参数列表。
    const QStringList midArgs = scalarArgs(*midNode);  ///< 中点参数列表。
    const QStringList endArgs = scalarArgs(*endNode);  ///< 终点参数列表。
    if (startArgs.size() < 2 || midArgs.size() < 2 || endArgs.size() < 2) {
        if (diagnostics)
            diagnostics->add(
                ParseSeverity::Error, ParseScope::Field, QStringLiteral("圆弧坐标参数不完整"), {}, node.line);
        return;
    }
    arc.x0 = parseStrictDouble(startArgs.at(0), diagnostics, QStringLiteral("arc.start.x"), startNode->line);
    arc.y0 = parseStrictDouble(startArgs.at(1), diagnostics, QStringLiteral("arc.start.y"), startNode->line);
    arc.xm = parseStrictDouble(midArgs.at(0), diagnostics, QStringLiteral("arc.mid.x"), midNode->line);
    arc.ym = parseStrictDouble(midArgs.at(1), diagnostics, QStringLiteral("arc.mid.y"), midNode->line);
    arc.x1 = parseStrictDouble(endArgs.at(0), diagnostics, QStringLiteral("arc.end.x"), endNode->line);
    arc.y1 = parseStrictDouble(endArgs.at(1), diagnostics, QStringLiteral("arc.end.y"), endNode->line);
    const SExpressionNode* strokeNode = findListChild(node, QStringLiteral("stroke"));  ///< stroke 子节点。
    if (strokeNode)
        parseStrokeNode(*strokeNode, arc.strokeWidth, arc.strokeType, QStringLiteral("arc"), diagnostics);
    const SExpressionNode* fillNode = findListChild(node, QStringLiteral("fill"));  ///< fill 子节点。
    if (fillNode)
        parseFillNode(*fillNode, arc.fillType);
}

/**
 * @brief 解析文本节点。
 * @param node text 列表节点。
 * @param text 输出文本模型。
 * @param diagnostics 诊断接收器。
 */
void parseTextNode(const SExpressionNode& node, KicadSymbolText& text, ParseDiagnostics* diagnostics) {
    text.line = node.line;
    const QStringList args = scalarArgs(node);  ///< 文本内容参数。
    if (args.isEmpty()) {
        if (diagnostics)
            diagnostics->add(
                ParseSeverity::Error, ParseScope::Field, QStringLiteral("文本图元缺少内容"), {}, node.line);
    } else {
        text.text = args.first();
    }
    const SExpressionNode* atNode = findListChild(node, QStringLiteral("at"));  ///< at 子节点。
    if (atNode) {
        parseAtNode(*atNode, text.x, text.y, text.angle, QStringLiteral("text.at"), diagnostics);
    } else if (diagnostics) {
        diagnostics->add(
            ParseSeverity::Error, ParseScope::Field, QStringLiteral("文本图元缺少 at 坐标"), {}, node.line);
    }
    const SExpressionNode* effectsNode = findListChild(node, QStringLiteral("effects"));  ///< effects 子节点。
    if (effectsNode) {
        parseEffectsNode(*effectsNode, text.fontSizeMm, text.thicknessMm, text.hidden, diagnostics);
        for (const QString& token : scalarArgs(*effectsNode)) {  ///< effects 中的字型标记。
            if (token == QStringLiteral("bold"))
                text.bold = true;
            else if (token == QStringLiteral("italic"))
                text.italic = true;
        }
    }
    const SExpressionNode* fontNode =
        effectsNode ? findListChild(*effectsNode, QStringLiteral("font")) : nullptr;  ///< font 子节点。
    if (fontNode) {
        for (const QString& token : scalarArgs(*fontNode)) {  ///< font 中的字型标记。
            if (token == QStringLiteral("bold"))
                text.bold = true;
            else if (token == QStringLiteral("italic"))
                text.italic = true;
        }
    }
}

/**
 * @brief 解析子单元内部的图形与引脚。
 * @param node 子单元或符号节点。
 * @param unit 输出子单元模型。
 * @param diagnostics 诊断接收器。
 */
void parseUnitChildren(const SExpressionNode& node, KicadSymbolUnit& unit, ParseDiagnostics* diagnostics) {
    for (const SExpressionNode& child : node.children) {  ///< 遍历子节点。
        if (!child.isList()) {
            if (!child.atom.isEmpty() && diagnostics)
                diagnostics->add(ParseSeverity::Warning,
                                 ParseScope::Symbol,
                                 QStringLiteral("子单元包含未知标量字段：%1").arg(child.atom),
                                 unit.name,
                                 child.line);
            continue;
        }
        const QString& keyword = child.atom;  ///< 当前子节点关键字。
        if (keyword == QStringLiteral("pin")) {
            KicadSymbolPin pin;  ///< 待填充的引脚模型。
            parsePinNode(child, pin, diagnostics);
            unit.pins.append(pin);
        } else if (keyword == QStringLiteral("rectangle")) {
            KicadSymbolRectangle rectangle;  ///< 待填充的矩形模型。
            parseRectangleNode(child, rectangle, diagnostics);
            unit.rectangles.append(rectangle);
        } else if (keyword == QStringLiteral("polyline")) {
            KicadSymbolPolyline polyline;  ///< 待填充的折线模型。
            parsePolylineNode(child, polyline, diagnostics);
            unit.polylines.append(polyline);
        } else if (keyword == QStringLiteral("circle")) {
            KicadSymbolCircle circle;  ///< 待填充的圆形模型。
            parseCircleNode(child, circle, diagnostics);
            unit.circles.append(circle);
        } else if (keyword == QStringLiteral("arc")) {
            KicadSymbolArc arc;  ///< 待填充的圆弧模型。
            parseArcNode(child, arc, diagnostics);
            unit.arcs.append(arc);
        } else if (keyword == QStringLiteral("text")) {
            KicadSymbolText text;  ///< 待填充的文本模型。
            parseTextNode(child, text, diagnostics);
            unit.texts.append(text);
        } else {
            unit.unknownItems.append(child);
            if (diagnostics)
                diagnostics->add(ParseSeverity::Warning,
                                 ParseScope::Symbol,
                                 QStringLiteral("未知符号图元：%1，已降级保留").arg(keyword),
                                 unit.name,
                                 child.line);
        }
    }
}

/**
 * @brief 解析嵌套子单元节点（NAME_u_s）。
 * @param node 嵌套 symbol 列表节点。
 * @param unit 输出子单元模型。
 * @param diagnostics 诊断接收器。
 */
void parseSubUnitNode(const SExpressionNode& node, KicadSymbolUnit& unit, ParseDiagnostics* diagnostics) {
    const QStringList args = scalarArgs(node);  ///< 子单元名称参数。
    unit.line = node.line;
    if (args.isEmpty()) {
        if (diagnostics)
            diagnostics->add(ParseSeverity::Error, ParseScope::Symbol, QStringLiteral("子单元缺少名称"), {}, node.line);
    } else {
        unit.name = args.first();
    }
    static const QRegularExpression unitPattern(QStringLiteral("^(.+)_(\\d+)_(\\d+)$"));  ///< 子单元命名模式。
    const QRegularExpressionMatch match = unitPattern.match(unit.name);  ///< 命名模式匹配结果。
    if (match.hasMatch()) {
        bool unitOk = false;  ///< 单元编号是否解析成功。
        bool styleOk = false;  ///< 外形样式编号是否解析成功。
        unit.unitIndex = match.captured(2).toInt(&unitOk);
        unit.bodyStyle = match.captured(3).toInt(&styleOk);
        if (!unitOk || !styleOk) {
            unit.unitIndex = 1;
            unit.bodyStyle = 1;
            if (diagnostics)
                diagnostics->add(ParseSeverity::Warning,
                                 ParseScope::Symbol,
                                 QStringLiteral("子单元名称中的单元编号非法：%1").arg(unit.name),
                                 unit.name,
                                 node.line);
        }
    } else {
        unit.unitIndex = 1;
        unit.bodyStyle = 1;
        if (diagnostics)
            diagnostics->add(ParseSeverity::Warning,
                             ParseScope::Symbol,
                             QStringLiteral("子单元名称不符合 NAME_u_s 约定，按单元 1 处理：%1").arg(unit.name),
                             unit.name,
                             node.line);
    }
    parseUnitChildren(node, unit, diagnostics);
}

/**
 * @brief 解析顶层符号节点。
 * @param node symbol 列表节点。
 * @param symbol 输出符号模型。
 * @param diagnostics 诊断接收器。
 */
void parseSymbolNode(const SExpressionNode& node, KicadSymbolModel& symbol, ParseDiagnostics* diagnostics) {
    symbol.line = node.line;
    const QStringList args = scalarArgs(node);  ///< 符号名称参数。
    if (args.isEmpty()) {
        if (diagnostics)
            diagnostics->add(ParseSeverity::Error, ParseScope::Symbol, QStringLiteral("符号缺少名称"), {}, node.line);
    } else {
        symbol.name = args.first();
    }
    if (args.size() >= 2 && diagnostics)
        diagnostics->add(ParseSeverity::Warning,
                         ParseScope::Symbol,
                         QStringLiteral("符号节点包含多余标量参数：%1").arg(args.at(1)),
                         symbol.name,
                         node.line);

    KicadSymbolUnit implicitCommon;  ///< 父级直接图元（存在子单元时视为公共单元）。
    implicitCommon.name = symbol.name + QStringLiteral("_0_1");
    implicitCommon.unitIndex = 0;
    implicitCommon.bodyStyle = 1;
    implicitCommon.line = node.line;
    bool hasSubUnits = false;  ///< 是否存在嵌套子单元。
    bool hasParentDrawings = false;  ///< 父级是否直接包含图元。

    for (const SExpressionNode& child : node.children) {  ///< 遍历符号子节点。
        if (!child.isList()) {
            if (!child.atom.isEmpty() && diagnostics)
                diagnostics->add(ParseSeverity::Warning,
                                 ParseScope::Symbol,
                                 QStringLiteral("符号包含未知标量字段：%1").arg(child.atom),
                                 symbol.name,
                                 child.line);
            continue;
        }
        const QString& keyword = child.atom;  ///< 当前子节点关键字。
        if (keyword == QStringLiteral("property")) {
            KicadSymbolProperty property;  ///< 待填充的属性模型。
            if (parsePropertyNode(child, property, diagnostics))
                symbol.properties.append(property);
        } else if (keyword == QStringLiteral("symbol")) {
            KicadSymbolUnit unit;  ///< 待填充的子单元模型。
            parseSubUnitNode(child, unit, diagnostics);
            symbol.units.append(unit);
            hasSubUnits = true;
        } else if (keyword == QStringLiteral("extends")) {
            const QStringList extendsArgs = scalarArgs(child);  ///< 父符号名称参数。
            if (extendsArgs.isEmpty()) {
                if (diagnostics)
                    diagnostics->add(ParseSeverity::Error,
                                     ParseScope::Symbol,
                                     QStringLiteral("extends 缺少父符号名称"),
                                     symbol.name,
                                     child.line);
            } else {
                symbol.extendsName = extendsArgs.first();
            }
        } else if (keyword == QStringLiteral("pin_names")) {
            for (const QString& token : scalarArgs(child)) {  ///< pin_names 标量参数。
                if (token == QStringLiteral("hide"))
                    symbol.pinNamesHidden = true;
            }
        } else if (keyword == QStringLiteral("pin_numbers")) {
            for (const QString& token : scalarArgs(child)) {  ///< pin_numbers 标量参数。
                if (token == QStringLiteral("hide"))
                    symbol.pinNumbersHidden = true;
            }
        } else if (keyword == QStringLiteral("in_bom")) {
            const QStringList bomArgs = scalarArgs(child);  ///< in_bom 参数。
            if (!bomArgs.isEmpty()) {
                if (bomArgs.first() == QStringLiteral("yes") || bomArgs.first() == QStringLiteral("true"))
                    symbol.inBom = true;
                else if (bomArgs.first() == QStringLiteral("no") || bomArgs.first() == QStringLiteral("false"))
                    symbol.inBom = false;
                else if (diagnostics)
                    diagnostics->add(ParseSeverity::Warning,
                                     ParseScope::Symbol,
                                     QStringLiteral("in_bom 取值无法识别：%1").arg(bomArgs.first()),
                                     symbol.name,
                                     child.line);
            }
        } else if (keyword == QStringLiteral("on_board")) {
            const QStringList boardArgs = scalarArgs(child);  ///< on_board 参数。
            if (!boardArgs.isEmpty()) {
                if (boardArgs.first() == QStringLiteral("yes") || boardArgs.first() == QStringLiteral("true"))
                    symbol.onBoard = true;
                else if (boardArgs.first() == QStringLiteral("no") || boardArgs.first() == QStringLiteral("false"))
                    symbol.onBoard = false;
                else if (diagnostics)
                    diagnostics->add(ParseSeverity::Warning,
                                     ParseScope::Symbol,
                                     QStringLiteral("on_board 取值无法识别：%1").arg(boardArgs.first()),
                                     symbol.name,
                                     child.line);
            }
        } else if (keyword == QStringLiteral("pin") || keyword == QStringLiteral("rectangle") ||
                   keyword == QStringLiteral("polyline") || keyword == QStringLiteral("circle") ||
                   keyword == QStringLiteral("arc") || keyword == QStringLiteral("text")) {
            parseUnitChildren(SExpressionNode{QString(), {child}, node.line, true}, implicitCommon, diagnostics);
            hasParentDrawings = true;
        } else {
            symbol.unknownItems.append(child);
            if (diagnostics)
                diagnostics->add(ParseSeverity::Warning,
                                 ParseScope::Symbol,
                                 QStringLiteral("未知符号字段：%1，已降级保留").arg(keyword),
                                 symbol.name,
                                 child.line);
        }
    }

    if (hasParentDrawings) {
        if (hasSubUnits && diagnostics)
            diagnostics->add(ParseSeverity::Warning,
                             ParseScope::Symbol,
                             QStringLiteral("符号同时包含父级图元与子单元，父级图元按公共单元处理"),
                             symbol.name,
                             symbol.line);
        symbol.units.append(implicitCommon);
    }
    if (symbol.units.isEmpty()) {
        KicadSymbolUnit implicitUnit;  ///< 无子单元符号的隐式单元。
        implicitUnit.name = symbol.name + QStringLiteral("_1_1");
        implicitUnit.unitIndex = 1;
        implicitUnit.bodyStyle = 1;
        implicitUnit.line = symbol.line;
        symbol.units.append(implicitUnit);
    }
}

}  // namespace

/**
 * @brief 解析符号库文本并收集诊断。
 * @param content 已解码的符号库文本。
 * @param diagnostics 可选诊断接收器。
 * @param symbolDiagnostics 可选符号归属诊断映射；parseSymbolNode 调用期间产生的诊断按符号名归属记录。
 * @return 解析出的符号库模型。
 */
KicadSymbolLibrary KicadSymbolParser::parse(const QString& content,
                                            ParseDiagnostics* diagnostics,
                                            SymbolDiagnosticsMap* symbolDiagnostics) {
    KicadSymbolLibrary library;  ///< 解析结果模型。
    if (content.trimmed().isEmpty()) {
        if (diagnostics)
            diagnostics->add(ParseSeverity::Error, ParseScope::File, QStringLiteral("符号库文件内容为空"));
        return library;
    }
    const QList<SExpressionNode> roots = SExpressionParser::parse(content, diagnostics);  ///< 根节点列表。
    const SExpressionNode* root = nullptr;  ///< kicad_symbol_lib 根节点。
    for (const SExpressionNode& node : roots) {
        if (node.isList() && node.atom == QStringLiteral("kicad_symbol_lib")) {
            if (!root) {
                root = &node;
            } else if (diagnostics) {
                diagnostics->add(
                    ParseSeverity::Warning, ParseScope::File, QStringLiteral("忽略额外的 kicad_symbol_lib 根节点"));
            }
        } else if (diagnostics) {
            diagnostics->add(ParseSeverity::Warning,
                             ParseScope::File,
                             QStringLiteral("忽略非 kicad_symbol_lib 根节点：%1").arg(node.atom));
        }
    }
    if (!root) {
        if (diagnostics)
            diagnostics->add(ParseSeverity::Error, ParseScope::File, QStringLiteral("未找到 kicad_symbol_lib 根节点"));
        return library;
    }

    QSet<QString> seenNames;  ///< 已出现的顶层符号名称。
    for (const SExpressionNode& child : root->children) {  ///< 遍历库级子节点。
        if (!child.isList()) {
            if (!child.atom.isEmpty() && diagnostics)
                diagnostics->add(ParseSeverity::Warning,
                                 ParseScope::File,
                                 QStringLiteral("库级节点包含未知标量字段：%1").arg(child.atom));
            continue;
        }
        const QString& keyword = child.atom;  ///< 当前库级关键字。
        if (keyword == QStringLiteral("version")) {
            const QStringList versionArgs = scalarArgs(child);  ///< version 参数。
            if (!versionArgs.isEmpty()) {
                // 文件版本号。
                const qint64 versionValue =
                    parseStrictInteger(versionArgs.first(), diagnostics, QStringLiteral("version"), child.line);
                library.version = static_cast<int>(versionValue);
            }
        } else if (keyword == QStringLiteral("generator")) {
            const QStringList generatorArgs = scalarArgs(child);  ///< generator 参数。
            if (!generatorArgs.isEmpty())
                library.generator = generatorArgs.first();
        } else if (keyword == QStringLiteral("symbol")) {
            KicadSymbolModel symbol;  ///< 待填充的符号模型。
            ParseDiagnostics ownedDiagnostics;  ///< 当前符号解析期间的独立诊断收集器（按符号归属）。
            if (diagnostics)
                ownedDiagnostics.setFilePath(diagnostics->filePath());
            parseSymbolNode(child, symbol, &ownedDiagnostics);
            if (diagnostics)
                diagnostics->append(ownedDiagnostics);
            if (symbol.name.isEmpty()) {
                if (diagnostics)
                    diagnostics->add(ParseSeverity::Error,
                                     ParseScope::Symbol,
                                     QStringLiteral("跳过缺少名称的符号定义"),
                                     {},
                                     child.line);
                continue;
            }
            if (seenNames.contains(symbol.name)) {
                if (diagnostics)
                    diagnostics->add(ParseSeverity::Error,
                                     ParseScope::Symbol,
                                     QStringLiteral("重复的符号名称，已保留首个定义：%1").arg(symbol.name),
                                     symbol.name,
                                     child.line);
                continue;
            }
            seenNames.insert(symbol.name);
            library.symbols.append(symbol);
            // 符号内产生的诊断（含字段级错误）归属到保留符号名下，跳过的定义不参与归属。
            if (symbolDiagnostics && !ownedDiagnostics.isEmpty())
                symbolDiagnostics->insert(symbol.name, ownedDiagnostics);
        } else {
            library.unknownItems.append(child);
            if (diagnostics)
                diagnostics->add(ParseSeverity::Warning,
                                 ParseScope::File,
                                 QStringLiteral("未知库级字段：%1，已降级保留").arg(keyword),
                                 {},
                                 child.line);
        }
    }
    if (library.symbols.isEmpty() && diagnostics)
        diagnostics->add(ParseSeverity::Warning, ParseScope::File, QStringLiteral("符号库中没有符号定义"));
    return library;
}

/**
 * @brief 解码字节流后解析符号库。
 * @param data 原始文件字节。
 * @param filePath 可选源文件路径。
 * @param diagnostics 可选诊断接收器。
 * @param symbolDiagnostics 可选符号归属诊断映射，语义同 parse。
 * @return 解析出的符号库模型。
 */
KicadSymbolLibrary KicadSymbolParser::parseBytes(const QByteArray& data,
                                                 const QString& filePath,
                                                 ParseDiagnostics* diagnostics,
                                                 SymbolDiagnosticsMap* symbolDiagnostics) {
    ParseDiagnostics localDiagnostics;  ///< 未提供外部接收器时的本地诊断集合。
    ParseDiagnostics* sink = diagnostics ? diagnostics : &localDiagnostics;  ///< 实际使用的诊断接收器。
    if (!filePath.isEmpty())
        sink->setFilePath(filePath);
    const QString content = EncodingDetector::decode(data, sink, filePath);  ///< 解码后的符号库文本。
    return parse(content, sink, symbolDiagnostics);
}

}  // namespace EasyKiConverter::Parser
