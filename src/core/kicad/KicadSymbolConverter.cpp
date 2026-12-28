/**
 * @file KicadSymbolConverter.cpp
 * @brief KicadSymbolConverter 的实现。
 */
#include "KicadSymbolConverter.h"

#include <QRegularExpression>
#include <QSet>

#include <cmath>

namespace EasyKiConverter {

using Parser::KicadSymbolArc;
using Parser::KicadSymbolCircle;
using Parser::KicadSymbolLibrary;
using Parser::KicadSymbolModel;
using Parser::KicadSymbolPin;
using Parser::KicadSymbolPolyline;
using Parser::KicadSymbolProperty;
using Parser::KicadSymbolRectangle;
using Parser::KicadSymbolText;
using Parser::KicadSymbolUnit;
using Parser::ParseDiagnostics;
using Parser::ParseScope;
using Parser::ParseSeverity;

namespace {

/**
 * @brief 将 KiCad 引脚角度映射为 IR 外指方向，与 toKicadAngle 互逆。
 * @param kicadAngle KiCad 引脚角度（度，指向主体）。
 * @param diagnostics 诊断接收器，可为空。
 * @param line 源文件行号。
 * @return IR 引脚方向。
 */
IR::PinDirection toPinDirection(double kicadAngle, ParseDiagnostics* diagnostics, int line) {
    const double rounded = std::round(kicadAngle / 90.0) * 90.0;  ///< 就近对齐到 90 度栅格。
    if (std::abs(rounded - kicadAngle) > 0.01 && diagnostics)
        diagnostics->add(ParseSeverity::Warning,
                         ParseScope::Symbol,
                         QStringLiteral("引脚角度不是 90 度的倍数，已就近对齐：%1").arg(kicadAngle),
                         {},
                         line);
    const int normalized = ((static_cast<int>(rounded) % 360) + 360) % 360;  ///< 归一化到 [0,360) 的角度。
    // 角度到外指方向的映射与导出器 toKicadAngle 互逆。
    switch (normalized) {
        case 0:
            return IR::PinDirection::Left;
        case 90:
            return IR::PinDirection::Down;
        case 180:
            return IR::PinDirection::Right;
        case 270:
            return IR::PinDirection::Up;
        default:
            return IR::PinDirection::Right;
    }
}

/**
 * @brief 将 KiCad 电气类型 token 映射为 IR 枚举，无法表达的取值降级并记诊断。
 * @param etype KiCad 电气类型 token。
 * @param diagnostics 诊断接收器，可为空。
 * @param line 源文件行号。
 * @return IR 引脚电气类型。
 */
IR::PinElectricalType toElectricalType(const QString& etype, ParseDiagnostics* diagnostics, int line) {
    if (etype == QLatin1String("input"))
        return IR::PinElectricalType::Input;
    if (etype == QLatin1String("output"))
        return IR::PinElectricalType::Output;
    if (etype == QLatin1String("bidirectional"))
        return IR::PinElectricalType::Bidirectional;
    if (etype == QLatin1String("passive"))
        return IR::PinElectricalType::Passive;
    if (etype == QLatin1String("power_in"))
        return IR::PinElectricalType::Power;
    if (etype == QLatin1String("open_collector"))
        return IR::PinElectricalType::OpenCollector;
    if (etype == QLatin1String("open_emitter"))
        return IR::PinElectricalType::OpenEmitter;
    if (etype == QLatin1String("unspecified"))
        return IR::PinElectricalType::Unspecified;
    if (etype == QLatin1String("tri_state")) {
        if (diagnostics)
            diagnostics->add(ParseSeverity::Warning,
                             ParseScope::Symbol,
                             QStringLiteral("tri_state 在 IR 中降级为 bidirectional"),
                             {},
                             line);
        return IR::PinElectricalType::Bidirectional;
    }
    if (etype == QLatin1String("power_out")) {
        if (diagnostics)
            diagnostics->add(
                ParseSeverity::Warning, ParseScope::Symbol, QStringLiteral("power_out 在 IR 中降级为 power"), {}, line);
        return IR::PinElectricalType::Power;
    }
    if (etype == QLatin1String("free") || etype == QLatin1String("no_connect")) {
        if (diagnostics)
            diagnostics->add(ParseSeverity::Warning,
                             ParseScope::Symbol,
                             QStringLiteral("电气类型 %1 在 IR 中降级为 unspecified").arg(etype),
                             {},
                             line);
        return IR::PinElectricalType::Unspecified;
    }
    if (diagnostics)
        diagnostics->add(ParseSeverity::Warning,
                         ParseScope::Symbol,
                         QStringLiteral("未知引脚电气类型：%1，降级为 unspecified").arg(etype),
                         {},
                         line);
    return IR::PinElectricalType::Unspecified;
}

/**
 * @brief 将 KiCad 引脚样式 token 映射为 IR 语义样式。
 * @param style KiCad 引脚样式 token。
 * @param diagnostics 诊断接收器，可为空。
 * @param line 源文件行号。
 * @return IR 引脚样式。
 */
IR::SymbolPinStyle toPinStyle(const QString& style, ParseDiagnostics* diagnostics, int line) {
    IR::SymbolPinStyle result;  ///< 映射得到的引脚样式。
    if (style.isEmpty() || style == QLatin1String("line"))
        return result;
    if (style == QLatin1String("inverted")) {
        result.inverted = true;
        result.decoration = IR::PinDecoration::Dot;
        return result;
    }
    if (style == QLatin1String("clock")) {
        result.clock = true;
        result.decoration = IR::PinDecoration::Clock;
        return result;
    }
    if (style == QLatin1String("inverted_clock")) {
        result.inverted = true;
        result.clock = true;
        result.decoration = IR::PinDecoration::InvertedClock;
        return result;
    }
    if (diagnostics)
        diagnostics->add(ParseSeverity::Warning,
                         ParseScope::Symbol,
                         QStringLiteral("未知引脚样式：%1，降级为 line").arg(style),
                         {},
                         line);
    return result;
}

/**
 * @brief 将 KiCad 描边线型 token 映射为 IR 线型。
 * @param strokeType KiCad 线型 token。
 * @param diagnostics 诊断接收器，可为空。
 * @param line 源文件行号。
 * @return IR 描边线型。
 */
IR::StrokeStyle toStrokeStyle(const QString& strokeType, ParseDiagnostics* diagnostics, int line) {
    if (strokeType.isEmpty() || strokeType == QLatin1String("default"))
        return IR::StrokeStyle::Solid;
    if (strokeType == QLatin1String("dash"))
        return IR::StrokeStyle::Dashed;
    if (strokeType == QLatin1String("dot"))
        return IR::StrokeStyle::Dotted;
    if (diagnostics)
        diagnostics->add(ParseSeverity::Warning,
                         ParseScope::Symbol,
                         QStringLiteral("未知描边线型：%1，降级为实线").arg(strokeType),
                         {},
                         line);
    return IR::StrokeStyle::Solid;
}

/**
 * @brief 将 KiCad 填充 token 映射为是否填充。
 * @param fillType KiCad 填充 token。
 * @param diagnostics 诊断接收器，可为空。
 * @param line 源文件行号。
 * @return 填充类型为 background 或 outline 时返回 true。
 */
bool isFilledToken(const QString& fillType, ParseDiagnostics* diagnostics, int line) {
    if (fillType.isEmpty() || fillType == QLatin1String("none"))
        return false;
    if (fillType == QLatin1String("background") || fillType == QLatin1String("outline"))
        return true;
    if (diagnostics)
        diagnostics->add(ParseSeverity::Warning,
                         ParseScope::Symbol,
                         QStringLiteral("未知填充类型：%1，按未填充处理").arg(fillType),
                         {},
                         line);
    return false;
}

/**
 * @brief 归一化引脚名称：KiCad 用 "~" 表示空名称。
 * @param rawName 模型中的引脚名称原文。
 * @return IR 引脚名称。
 */
QString normalizePinName(const QString& rawName) {
    return rawName == QLatin1String("~") ? QString() : rawName;
}

/**
 * @brief 归一化文本旋转角，与导出器的 360-rotation 写出约定互逆。
 * @param kicadAngle 文件中的文本角度（度）。
 * @return IR 文本旋转角（度）。
 */
double toIrTextRotation(double kicadAngle) {
    if (std::abs(kicadAngle) < 1e-9)
        return 0.0;
    double result = 360.0 - kicadAngle;  ///< 互逆变换后的旋转角。
    while (result < 0.0)
        result += 360.0;
    while (result >= 360.0)
        result -= 360.0;
    return result;
}

/**
 * @brief 在参数列表中按名称更新或追加一个参数。
 * @param parameters 目标参数列表。
 * @param parameter 待写入的参数。
 */
void upsertParameter(QList<IR::SymbolParameterIR>& parameters, const IR::SymbolParameterIR& parameter) {
    for (IR::SymbolParameterIR& existing : parameters) {  ///< 遍历已有参数。
        if (existing.name == parameter.name) {
            existing = parameter;
            return;
        }
    }
    parameters.append(parameter);
}

/**
 * @brief 将符号属性映射到 IR 元数据、封装关联和参数列表。
 * @param symbol 源符号模型。
 * @param ir 目标符号 IR。
 * @param diagnostics 诊断接收器，可为空。
 */
void applyProperties(const KicadSymbolModel& symbol, IR::SymbolComponentIR& ir, ParseDiagnostics* diagnostics) {
    for (const KicadSymbolProperty& property : symbol.properties) {  ///< 遍历符号属性。
        IR::SymbolParameterIR parameter;  ///< 对应的 IR 参数条目。
        parameter.name = property.name;
        parameter.value = property.value;
        parameter.visible = !property.hidden;
        parameter.position = QPointF(property.x, property.y);
        parameter.fontSizeMm = property.fontSizeMm;
        parameter.rotation = property.angle;
        upsertParameter(ir.parameters, parameter);

        if (property.name == QLatin1String("Reference")) {
            ir.designatorPrefix = property.value;
        } else if (property.name == QLatin1String("Footprint")) {
            ir.sourceMetadata[QStringLiteral("footprint")] = property.value;
            const int separator = property.value.indexOf(QChar(':'));  ///< 库名与封装名的分隔位置。
            ir.footprintName = separator >= 0 ? property.value.mid(separator + 1) : property.value;
            ir.footprintNames = QStringList{ir.footprintName};
        } else if (property.name == QLatin1String("Datasheet")) {
            ir.sourceMetadata[QStringLiteral("datasheet")] = property.value;
        } else if (property.name == QLatin1String("LCSC Part")) {
            ir.sourceMetadata[QStringLiteral("lcscId")] = property.value;
        } else if (property.name == QLatin1String("Description") && !property.value.trimmed().isEmpty()) {
            ir.description = property.value;
        } else if (property.name == QLatin1String("ki_description") && ir.description.trimmed().isEmpty()) {
            ir.description = property.value;
        }
    }
    Q_UNUSED(diagnostics);
}

/**
 * @brief 将一个子单元的引脚和图形追加到符号 IR。
 * @param unit 源子单元模型。
 * @param symbol 所属符号模型（提供隐藏标志）。
 * @param ir 目标符号 IR。
 * @param partIndex 子单元映射到的部件索引。
 * @param commonToAllParts 是否属于多部件公共单元。
 * @param diagnostics 诊断接收器，可为空。
 */
void appendUnitContents(const KicadSymbolUnit& unit,
                        const KicadSymbolModel& symbol,
                        IR::SymbolComponentIR& ir,
                        int partIndex,
                        bool commonToAllParts,
                        ParseDiagnostics* diagnostics) {
    if (unit.bodyStyle != 1) {
        if (diagnostics)
            diagnostics->add(
                ParseSeverity::Warning,
                ParseScope::Symbol,
                QStringLiteral("子单元 %1 使用替代外形样式 %2，内容未导入").arg(unit.name).arg(unit.bodyStyle),
                symbol.name,
                unit.line);
        return;
    }
    for (const KicadSymbolPin& pin : unit.pins) {  ///< 遍历子单元引脚。
        IR::SymbolPinIR converted;  ///< 转换后的引脚 IR。
        converted.name = normalizePinName(pin.name);
        converted.designator = pin.number;
        converted.position = QPointF(pin.x, pin.y);
        converted.length = std::abs(pin.length);
        converted.direction = toPinDirection(pin.angle, diagnostics, pin.line);
        converted.electricalType = toElectricalType(pin.etype, diagnostics, pin.line);
        converted.style = toPinStyle(pin.style, diagnostics, pin.line);
        converted.display.showName = !symbol.pinNamesHidden && !pin.nameHidden;
        converted.display.showDesignator = !symbol.pinNumbersHidden && !pin.numHidden;
        converted.display.isVisible = !pin.hidden;
        converted.showName = converted.display.showName;
        converted.showDesignator = converted.display.showDesignator;
        converted.hasDot = converted.style.inverted;
        converted.hasClock = converted.style.clock;
        converted.partIndex = partIndex;
        converted.commonToAllParts = commonToAllParts;
        ir.pins.append(converted);
    }
    for (const KicadSymbolRectangle& rect : unit.rectangles) {  ///< 遍历子单元矩形。
        IR::SymbolRectangleIR converted;  ///< 转换后的矩形 IR。
        converted.x0 = rect.x0;
        converted.y0 = rect.y0;
        converted.x1 = rect.x1;
        converted.y1 = rect.y1;
        converted.strokeWidth = rect.strokeWidth;
        converted.strokeStyle = toStrokeStyle(rect.strokeType, diagnostics, rect.line);
        converted.isFilled = isFilledToken(rect.fillType, diagnostics, rect.line);
        converted.partIndex = partIndex;
        ir.rectangles.append(converted);
    }
    for (const KicadSymbolPolyline& polyline : unit.polylines) {  ///< 遍历子单元折线。
        IR::SymbolPolylineIR converted;  ///< 转换后的折线 IR。
        for (const QPointF& point : polyline.points)
            converted.points.append(point);
        converted.strokeWidth = polyline.strokeWidth;
        converted.strokeStyle = toStrokeStyle(polyline.strokeType, diagnostics, polyline.line);
        converted.isFilled = isFilledToken(polyline.fillType, diagnostics, polyline.line);
        converted.partIndex = partIndex;
        ir.polylines.append(converted);
    }
    for (const KicadSymbolCircle& circle : unit.circles) {  ///< 遍历子单元圆形。
        IR::SymbolCircleIR converted;  ///< 转换后的圆形 IR。
        converted.center = QPointF(circle.x, circle.y);
        converted.radius = circle.radius;
        converted.strokeWidth = circle.strokeWidth;
        converted.strokeStyle = toStrokeStyle(circle.strokeType, diagnostics, circle.line);
        converted.isFilled = isFilledToken(circle.fillType, diagnostics, circle.line);
        converted.partIndex = partIndex;
        ir.circles.append(converted);
    }
    for (const KicadSymbolArc& arc : unit.arcs) {  ///< 遍历子单元圆弧。
        IR::SymbolArcIR converted;  ///< 转换后的圆弧 IR。
        converted.startPoint = QPointF(arc.x0, arc.y0);
        converted.midPoint = QPointF(arc.xm, arc.ym);
        converted.endPoint = QPointF(arc.x1, arc.y1);
        converted.strokeWidth = arc.strokeWidth;
        converted.strokeStyle = toStrokeStyle(arc.strokeType, diagnostics, arc.line);
        converted.isFilled = isFilledToken(arc.fillType, diagnostics, arc.line);
        converted.partIndex = partIndex;
        ir.arcs.append(converted);
    }
    for (const KicadSymbolText& text : unit.texts) {  ///< 遍历子单元文本。
        IR::SymbolTextIR converted;  ///< 转换后的文本 IR。
        converted.text = text.text;
        converted.position = QPointF(text.x, text.y);
        converted.rotation = toIrTextRotation(text.angle);
        converted.fontSizeMm = text.fontSizeMm;
        converted.bold = text.bold;
        converted.italic = text.italic;
        converted.visible = !text.hidden;
        converted.partIndex = partIndex;
        ir.texts.append(converted);
    }
}

/**
 * @brief 将符号的全部子单元写入 IR，并返回部件数。
 * @param symbol 源符号模型。
 * @param ir 目标符号 IR。
 * @param diagnostics 诊断接收器，可为空。
 * @return 部件数（至少为 1）。
 */
int appendAllUnits(const KicadSymbolModel& symbol, IR::SymbolComponentIR& ir, ParseDiagnostics* diagnostics) {
    int partCount = 1;  ///< 部件数量。
    for (const KicadSymbolUnit& unit : symbol.units) {  ///< 遍历符号子单元。
        const bool isCommon = unit.unitIndex <= 0;  ///< 是否为公共单元。
        const int partIndex = isCommon ? 0 : unit.unitIndex - 1;  ///< 映射后的部件索引。
        if (!isCommon)
            partCount = qMax(partCount, unit.unitIndex);
        appendUnitContents(unit, symbol, ir, partIndex, isCommon, diagnostics);
    }
    return partCount;
}

/**
 * @brief 将子符号自身的图元叠加到已展开的父符号 IR 上。
 * @param symbol 子符号模型。
 * @param ir 目标符号 IR。
 * @param diagnostics 诊断接收器，可为空。
 * @return 叠加后得到的部件数下限。
 */
int overlayChildContents(const KicadSymbolModel& symbol, IR::SymbolComponentIR& ir, ParseDiagnostics* diagnostics) {
    int partCount = 1;  ///< 子符号贡献的部件数量。
    QList<IR::SymbolPinIR> appendedPins;  ///< 子符号新增的引脚。
    for (const KicadSymbolUnit& unit : symbol.units) {  ///< 遍历子符号子单元。
        const bool isCommon = unit.unitIndex <= 0;  ///< 是否为公共单元。
        const int partIndex = isCommon ? 0 : unit.unitIndex - 1;  ///< 映射后的部件索引。
        if (!isCommon)
            partCount = qMax(partCount, unit.unitIndex);
        IR::SymbolComponentIR buffer;  ///< 用于暂存当前子单元转换结果。
        appendUnitContents(unit, symbol, buffer, partIndex, isCommon, diagnostics);
        for (IR::SymbolPinIR& pin : buffer.pins) {  ///< 同编号引脚覆盖父符号，其余追加。
            bool replaced = false;  ///< 是否覆盖了父符号引脚。
            for (IR::SymbolPinIR& existing : ir.pins) {
                if (!existing.designator.isEmpty() && existing.designator == pin.designator) {
                    pin.partIndex = existing.partIndex;
                    pin.commonToAllParts = existing.commonToAllParts;
                    existing = pin;
                    replaced = true;
                    break;
                }
            }
            if (!replaced)
                appendedPins.append(pin);
        }
        ir.rectangles.append(buffer.rectangles);
        ir.polylines.append(buffer.polylines);
        ir.circles.append(buffer.circles);
        ir.arcs.append(buffer.arcs);
        ir.texts.append(buffer.texts);
    }
    ir.pins.append(appendedPins);
    return partCount;
}

/**
 * @brief 在库内查找派生父符号。
 * @param library 符号库模型。
 * @param name 父符号名称。
 * @return 父符号指针；不存在时返回空指针。
 */
const KicadSymbolModel* findParentSymbol(const KicadSymbolLibrary& library, const QString& name) {
    for (const KicadSymbolModel& candidate : library.symbols) {  ///< 遍历库内符号。
        if (candidate.name == name)
            return &candidate;
    }
    return nullptr;
}

/**
 * @brief 转换单个符号（含派生展开）到 IR。
 * @param symbol 源符号模型。
 * @param library 所属符号库。
 * @param ir 目标符号 IR。
 * @param diagnostics 诊断接收器，可为空。
 */
void convertSymbol(const KicadSymbolModel& symbol,
                   const KicadSymbolLibrary& library,
                   IR::SymbolComponentIR& ir,
                   ParseDiagnostics* diagnostics) {
    ir.clear();
    ir.name = symbol.name;
    // .kicad_sym 坐标已经是 KiCad 空间（Y 向上、mm），导出器不得再次按几何居中。
    ir.preserveLogicalOrigin = true;
    ir.originX = 0.0;
    ir.originY = 0.0;
    ir.sourceMetadata[QStringLiteral("kicadInBom")] = symbol.inBom ? QStringLiteral("yes") : QStringLiteral("no");
    ir.sourceMetadata[QStringLiteral("kicadOnBoard")] = symbol.onBoard ? QStringLiteral("yes") : QStringLiteral("no");
    if (symbol.pinNamesHidden)
        ir.sourceMetadata[QStringLiteral("kicadPinNamesHidden")] = QStringLiteral("yes");
    if (symbol.pinNumbersHidden)
        ir.sourceMetadata[QStringLiteral("kicadPinNumbersHidden")] = QStringLiteral("yes");

    int partCount = 1;  ///< 部件数量。
    if (symbol.extendsName.isEmpty()) {
        applyProperties(symbol, ir, diagnostics);
        partCount = appendAllUnits(symbol, ir, diagnostics);
    } else {
        const KicadSymbolModel* parent = findParentSymbol(library, symbol.extendsName);  ///< 同库父符号。
        if (!parent) {
            if (diagnostics)
                diagnostics->add(
                    ParseSeverity::Warning,
                    ParseScope::Symbol,
                    QStringLiteral("派生父符号 %1 未在同一库中找到，按独立符号导入").arg(symbol.extendsName),
                    symbol.name,
                    symbol.line);
            applyProperties(symbol, ir, diagnostics);
            partCount = appendAllUnits(symbol, ir, diagnostics);
        } else {
            if (diagnostics)
                diagnostics->add(ParseSeverity::Warning,
                                 ParseScope::Symbol,
                                 QStringLiteral("派生符号 %1 按同库父符号 %2 简化展开，未完整还原 KiCad 派生语义")
                                     .arg(symbol.name, symbol.extendsName),
                                 symbol.name,
                                 symbol.line);
            if (!parent->extendsName.isEmpty() && diagnostics)
                diagnostics->add(ParseSeverity::Warning,
                                 ParseScope::Symbol,
                                 QStringLiteral("父符号 %1 自身也是派生符号，未继续向上传递").arg(parent->name),
                                 symbol.name,
                                 symbol.line);
            applyProperties(*parent, ir, diagnostics);
            partCount = appendAllUnits(*parent, ir, diagnostics);
            applyProperties(symbol, ir, diagnostics);
            const int childPartCount = overlayChildContents(symbol, ir, diagnostics);  ///< 子符号部件数。
            partCount = qMax(partCount, childPartCount);
        }
    }
    ir.partCount = partCount;
}

}  // namespace

/**
 * @brief 将整个符号库转换为 IR 符号列表。
 * @param library 已解析的符号库模型。
 * @param diagnostics 可选诊断接收器。
 * @return 转换结果。
 */
KicadSymbolIrConversionResult KicadSymbolConverter::toIR(const KicadSymbolLibrary& library,
                                                         ParseDiagnostics* diagnostics) {
    KicadSymbolIrConversionResult result;  ///< 转换结果。
    for (const KicadSymbolModel& symbol : library.symbols) {  ///< 遍历库内符号。
        IR::SymbolComponentIR converted;  ///< 转换后的符号 IR。
        convertSymbol(symbol, library, converted, diagnostics);
        result.symbols.append(converted);
    }
    return result;
}

}  // namespace EasyKiConverter
