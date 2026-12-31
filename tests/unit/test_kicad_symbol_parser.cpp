#include "core/kicad/ExporterSymbol.h"
#include "core/kicad/KicadSymbolConverter.h"
#include "core/kicad/KicadSymbolParser.h"
#include "core/parser/ImporterRegistry.h"
#include "core/parser/TextParsers.h"
#include "tests/common/TestPaths.hpp"

#include <QTemporaryDir>
#include <QTest>

#include <cmath>

using namespace EasyKiConverter;
using namespace EasyKiConverter::Parser;
using namespace EasyKiConverter::Test;

namespace {

/**
 * @brief 判断两个坐标或长度在导出精度内等价。
 * @param a 第一个数值。
 * @param b 第二个数值。
 * @return 差值小于 1e-6 时返回 true。
 */
bool nearlyEqual(double a, double b) {
    return std::abs(a - b) < 1e-6;
}

/**
 * @brief 归一化引脚名称：空名、"~" 与回退到编号的名称视为等价。
 * @param name IR 引脚名称。
 * @param designator IR 引脚编号。
 * @return 归一化后的比较键。
 */
QString canonicalPinName(const QString& name, const QString& designator) {
    if (name.isEmpty() || name == QLatin1String("~") || name == designator)
        return QString();
    return name;
}

/**
 * @brief 应用导出器的引脚长度取绝对值与最小长度回退。
 * @param length IR 引脚长度。
 * @return 导出器实际写出的长度。
 */
double canonicalPinLength(double length) {
    const double magnitude = std::abs(length);  ///< 长度绝对值。
    return magnitude < 0.01 ? 2.54 : magnitude;
}

/**
 * @brief 比较两个符号 IR 的可往返字段，返回差异描述。
 * @param first 解析黄金文件得到的 IR。
 * @param second 写回后再次解析得到的 IR。
 * @return 差异列表；语义等价时为空。
 */
QStringList compareSymbolIr(const IR::SymbolComponentIR& first, const IR::SymbolComponentIR& second) {
    QStringList diffs;  ///< 收集到的字段差异。
    if (first.name != second.name)
        diffs.append(QStringLiteral("name: %1 vs %2").arg(first.name, second.name));
    if (first.designatorPrefix != second.designatorPrefix)
        diffs.append(QStringLiteral("designatorPrefix: %1 vs %2").arg(first.designatorPrefix, second.designatorPrefix));
    if (first.description != second.description)
        diffs.append(QStringLiteral("description: %1 vs %2").arg(first.description, second.description));
    if (first.footprintName != second.footprintName)
        diffs.append(QStringLiteral("footprintName: %1 vs %2").arg(first.footprintName, second.footprintName));
    if (first.sourceMetadata.value(QStringLiteral("lcscId")) != second.sourceMetadata.value(QStringLiteral("lcscId")))
        diffs.append(QStringLiteral("lcscId 不一致"));
    if (first.partCount != second.partCount)
        diffs.append(QStringLiteral("partCount: %1 vs %2").arg(first.partCount).arg(second.partCount));

    if (first.pins.size() != second.pins.size()) {
        diffs.append(QStringLiteral("pins.size: %1 vs %2").arg(first.pins.size()).arg(second.pins.size()));
    } else {
        for (int i = 0; i < first.pins.size(); ++i) {  ///< 遍历引脚做逐字段比较。
            const IR::SymbolPinIR& pinA = first.pins.at(i);  ///< 黄金解析出的引脚。
            const IR::SymbolPinIR& pinB = second.pins.at(i);  ///< 写回后解析出的引脚。
            if (canonicalPinName(pinA.name, pinA.designator) != canonicalPinName(pinB.name, pinB.designator))
                diffs.append(QStringLiteral("pin%1 name").arg(i));
            if (pinA.designator != pinB.designator)
                diffs.append(QStringLiteral("pin%1 designator").arg(i));
            if (!nearlyEqual(pinA.position.x(), pinB.position.x()) ||
                !nearlyEqual(pinA.position.y(), pinB.position.y()))
                diffs.append(QStringLiteral("pin%1 position").arg(i));
            if (!nearlyEqual(canonicalPinLength(pinA.length), canonicalPinLength(pinB.length)))
                diffs.append(QStringLiteral("pin%1 length").arg(i));
            if (pinA.direction != pinB.direction)
                diffs.append(QStringLiteral("pin%1 direction").arg(i));
            if (pinA.electricalType != pinB.electricalType)
                diffs.append(QStringLiteral("pin%1 electricalType").arg(i));
            if (pinA.style.inverted != pinB.style.inverted || pinA.style.clock != pinB.style.clock)
                diffs.append(QStringLiteral("pin%1 style").arg(i));
            if (pinA.partIndex != pinB.partIndex)
                diffs.append(QStringLiteral("pin%1 partIndex").arg(i));
        }
    }

    if (first.rectangles.size() != second.rectangles.size()) {
        diffs.append(
            QStringLiteral("rectangles.size: %1 vs %2").arg(first.rectangles.size()).arg(second.rectangles.size()));
    } else {
        for (int i = 0; i < first.rectangles.size(); ++i) {  ///< 遍历矩形比较几何。
            const IR::SymbolRectangleIR& rectA = first.rectangles.at(i);  ///< 黄金解析出的矩形。
            const IR::SymbolRectangleIR& rectB = second.rectangles.at(i);  ///< 写回后解析出的矩形。
            if (!nearlyEqual(rectA.x0, rectB.x0) || !nearlyEqual(rectA.y0, rectB.y0) ||
                !nearlyEqual(rectA.x1, rectB.x1) || !nearlyEqual(rectA.y1, rectB.y1))
                diffs.append(QStringLiteral("rectangle%1 geometry").arg(i));
            if (!nearlyEqual(rectA.strokeWidth, rectB.strokeWidth))
                diffs.append(QStringLiteral("rectangle%1 strokeWidth").arg(i));
        }
    }

    if (first.polylines.size() != second.polylines.size()) {
        diffs.append(
            QStringLiteral("polylines.size: %1 vs %2").arg(first.polylines.size()).arg(second.polylines.size()));
    } else {
        for (int i = 0; i < first.polylines.size(); ++i) {  ///< 遍历折线比较顶点。
            const IR::SymbolPolylineIR& lineA = first.polylines.at(i);  ///< 黄金解析出的折线。
            const IR::SymbolPolylineIR& lineB = second.polylines.at(i);  ///< 写回后解析出的折线。
            if (lineA.points.size() != lineB.points.size()) {
                diffs.append(QStringLiteral("polyline%1 points.size").arg(i));
                continue;
            }
            for (int p = 0; p < lineA.points.size(); ++p) {  ///< 遍历折线顶点。
                if (!nearlyEqual(lineA.points.at(p).x(), lineB.points.at(p).x()) ||
                    !nearlyEqual(lineA.points.at(p).y(), lineB.points.at(p).y()))
                    diffs.append(QStringLiteral("polyline%1 point%2").arg(i).arg(p));
            }
            if (lineA.isFilled != lineB.isFilled)
                diffs.append(QStringLiteral("polyline%1 isFilled").arg(i));
        }
    }

    if (first.arcs.size() != second.arcs.size()) {
        diffs.append(QStringLiteral("arcs.size: %1 vs %2").arg(first.arcs.size()).arg(second.arcs.size()));
    } else {
        for (int i = 0; i < first.arcs.size(); ++i) {  ///< 遍历圆弧比较三点。
            const IR::SymbolArcIR& arcA = first.arcs.at(i);  ///< 黄金解析出的圆弧。
            const IR::SymbolArcIR& arcB = second.arcs.at(i);  ///< 写回后解析出的圆弧。
            if (!nearlyEqual(arcA.startPoint.x(), arcB.startPoint.x()) ||
                !nearlyEqual(arcA.startPoint.y(), arcB.startPoint.y()) ||
                !nearlyEqual(arcA.midPoint.x(), arcB.midPoint.x()) ||
                !nearlyEqual(arcA.midPoint.y(), arcB.midPoint.y()) ||
                !nearlyEqual(arcA.endPoint.x(), arcB.endPoint.x()) ||
                !nearlyEqual(arcA.endPoint.y(), arcB.endPoint.y()))
                diffs.append(QStringLiteral("arc%1 geometry").arg(i));
            if (arcA.isFilled != arcB.isFilled)
                diffs.append(QStringLiteral("arc%1 isFilled").arg(i));
        }
    }

    if (first.circles.size() != second.circles.size()) {
        diffs.append(QStringLiteral("circles.size: %1 vs %2").arg(first.circles.size()).arg(second.circles.size()));
    } else {
        for (int i = 0; i < first.circles.size(); ++i) {  ///< 遍历圆形比较圆心与半径。
            const IR::SymbolCircleIR& circleA = first.circles.at(i);  ///< 黄金解析出的圆形。
            const IR::SymbolCircleIR& circleB = second.circles.at(i);  ///< 写回后解析出的圆形。
            if (!nearlyEqual(circleA.center.x(), circleB.center.x()) ||
                !nearlyEqual(circleA.center.y(), circleB.center.y()) || !nearlyEqual(circleA.radius, circleB.radius))
                diffs.append(QStringLiteral("circle%1 geometry").arg(i));
        }
    }

    if (first.texts.size() != second.texts.size()) {
        diffs.append(QStringLiteral("texts.size: %1 vs %2").arg(first.texts.size()).arg(second.texts.size()));
    } else {
        for (int i = 0; i < first.texts.size(); ++i) {  ///< 遍历文本比较内容与可见性。
            const IR::SymbolTextIR& textA = first.texts.at(i);  ///< 黄金解析出的文本。
            const IR::SymbolTextIR& textB = second.texts.at(i);  ///< 写回后解析出的文本。
            if (textA.text != textB.text)
                diffs.append(QStringLiteral("text%1 content").arg(i));
            if (textA.visible != textB.visible)
                diffs.append(QStringLiteral("text%1 visible").arg(i));
        }
    }
    return diffs;
}

/**
 * @brief 解析黄金文件并转换为 IR。
 * @param relativePath tests/golden/kicad 下的相对路径。
 * @param diagnostics 诊断接收器。
 * @return 转换得到的符号 IR 列表。
 */
QList<IR::SymbolComponentIR> loadGoldenAsIr(const QString& relativePath, ParseDiagnostics* diagnostics) {
    QString readError;  ///< 读取失败时的错误文本。
    const QString content = TestPaths::readText(TestPaths::goldenPath(relativePath), &readError);  ///< 黄金文件文本。
    if (!readError.isEmpty() && diagnostics)
        diagnostics->add(ParseSeverity::Error, ParseScope::File, readError);
    const KicadSymbolLibrary library = KicadSymbolParser::parse(content, diagnostics);  ///< 解析得到的库模型。
    return KicadSymbolConverter::toIR(library, diagnostics).symbols;
}

/**
 * @brief 解析任意符号库文本并转换为 IR。
 * @param content 符号库文本。
 * @param diagnostics 诊断接收器。
 * @return 转换得到的符号 IR 列表。
 */
QList<IR::SymbolComponentIR> loadTextAsIr(const QString& content, ParseDiagnostics* diagnostics) {
    const KicadSymbolLibrary library = KicadSymbolParser::parse(content, diagnostics);  ///< 解析得到的库模型。
    return KicadSymbolConverter::toIR(library, diagnostics).symbols;
}

/**
 * @brief 统计诊断中是否存在指定级别。
 * @param diagnostics 诊断集合。
 * @param severity 目标严重级别。
 * @return 命中时返回 true。
 */
bool hasSeverity(const ParseDiagnostics& diagnostics, ParseSeverity severity) {
    for (const ParseDiagnostic& item : diagnostics.items()) {  ///< 遍历诊断条目。
        if (item.severity == severity)
            return true;
    }
    return false;
}

}  // namespace

class TestKiCadSymbolParser : public QObject {
    Q_OBJECT

private slots:

    // 验证 golden_symbol_library 可解析出符号名、属性与位号前缀。
    /**
     * @brief 验证 parsesGoldenSymbolLibrary 测试场景。
     */
    void parsesGoldenSymbolLibrary() {
        // diagnostics：测试期间收集的错误或诊断信息。
        ParseDiagnostics diagnostics;
        // symbols：解析转换得到的符号 IR 列表。
        const QList<IR::SymbolComponentIR> symbols =
            loadGoldenAsIr(QStringLiteral("kicad/golden_symbol_library.kicad_sym"), &diagnostics);
        QVERIFY(!diagnostics.hasErrors());
        QCOMPARE(symbols.size(), 1);
        QCOMPARE(symbols.first().name, QStringLiteral("GOLDEN_SYMBOL"));
        QCOMPARE(symbols.first().designatorPrefix, QStringLiteral("U"));
        QCOMPARE(symbols.first().footprintName, QStringLiteral("GOLDEN_FOOTPRINT"));
        QCOMPARE(symbols.first().sourceMetadata.value(QStringLiteral("lcscId")), QStringLiteral("C12345"));
        QCOMPARE(symbols.first().sourceMetadata.value(QStringLiteral("footprint")),
                 QStringLiteral("GoldenLib:GOLDEN_FOOTPRINT"));
        QCOMPARE(symbols.first().pins.size(), 0);
    }

    // 验证 golden_multi_component_lib 的两个符号、引脚与图形数量。
    /**
     * @brief 验证 parsesGoldenMultiComponentLib 测试场景。
     */
    void parsesGoldenMultiComponentLib() {
        // diagnostics：测试期间收集的错误或诊断信息。
        ParseDiagnostics diagnostics;
        // symbols：解析转换得到的符号 IR 列表。
        const QList<IR::SymbolComponentIR> symbols =
            loadGoldenAsIr(QStringLiteral("kicad/golden_multi_component_lib.kicad_sym"), &diagnostics);
        QVERIFY(!diagnostics.hasErrors());
        QCOMPARE(symbols.size(), 2);
        QCOMPARE(symbols.at(0).name, QStringLiteral("CAPACITOR_0402"));
        QCOMPARE(symbols.at(0).pins.size(), 2);
        QCOMPARE(symbols.at(0).polylines.size(), 2);
        QCOMPARE(symbols.at(0).designatorPrefix, QStringLiteral("C"));
        QCOMPARE(symbols.at(1).name, QStringLiteral("INDUCTOR_0603"));
        QCOMPARE(symbols.at(1).pins.size(), 2);
        QCOMPARE(symbols.at(1).arcs.size(), 2);
        QCOMPARE(symbols.at(1).sourceMetadata.value(QStringLiteral("lcscId")), QStringLiteral("C34567"));
    }

    // 验证 golden_multi_part_symbol 的子单元划分、部件数与引脚归属。
    /**
     * @brief 验证 parsesGoldenMultiPartSymbol 测试场景。
     */
    void parsesGoldenMultiPartSymbol() {
        // diagnostics：测试期间收集的错误或诊断信息。
        ParseDiagnostics diagnostics;
        // symbols：解析转换得到的符号 IR 列表。
        const QList<IR::SymbolComponentIR> symbols =
            loadGoldenAsIr(QStringLiteral("kicad/golden_multi_part_symbol.kicad_sym"), &diagnostics);
        QVERIFY(!diagnostics.hasErrors());
        QCOMPARE(symbols.size(), 1);
        const IR::SymbolComponentIR& symbol = symbols.first();  ///< 多部件符号 IR。
        QCOMPARE(symbol.name, QStringLiteral("MULTI_PART_LOGIC"));
        QCOMPARE(symbol.partCount, 2);
        QCOMPARE(symbol.pins.size(), 4);
        QCOMPARE(symbol.pins.at(0).designator, QStringLiteral("1"));
        QCOMPARE(symbol.pins.at(0).partIndex, 0);
        QCOMPARE(symbol.pins.at(1).partIndex, 0);
        QCOMPARE(symbol.pins.at(2).partIndex, 1);
        QCOMPARE(symbol.pins.at(3).partIndex, 1);
        QCOMPARE(symbol.pins.at(0).style.inverted, true);
        QCOMPARE(symbol.pins.at(1).style.clock, true);
        QCOMPARE(symbol.pins.at(2).style.inverted, true);
        QCOMPARE(symbol.pins.at(2).style.clock, true);
        QCOMPARE(symbol.texts.size(), 1);
        QCOMPARE(symbol.texts.first().text, QStringLiteral("A"));
        QCOMPARE(symbol.polylines.size(), 2);
    }

    // 验证 golden_symbol_with_special_chars 的转义引号与非 ASCII 描述。
    /**
     * @brief 验证 parsesGoldenSpecialChars 测试场景。
     */
    void parsesGoldenSpecialChars() {
        // diagnostics：测试期间收集的错误或诊断信息。
        ParseDiagnostics diagnostics;
        // symbols：解析转换得到的符号 IR 列表。
        const QList<IR::SymbolComponentIR> symbols =
            loadGoldenAsIr(QStringLiteral("kicad/golden_symbol_with_special_chars.kicad_sym"), &diagnostics);
        QVERIFY(!diagnostics.hasErrors());
        QCOMPARE(symbols.size(), 1);
        const IR::SymbolComponentIR& symbol = symbols.first();  ///< 含特殊字符的符号 IR。
        QCOMPARE(symbol.name, QStringLiteral("RESISTOR_0402"));
        QCOMPARE(symbol.description, QStringLiteral("10K \"thin film\" ±1%"));
        QCOMPARE(symbol.rectangles.size(), 1);
        QCOMPARE(symbol.polylines.size(), 2);
        QCOMPARE(symbol.pins.size(), 2);
    }

    // 验证四个黄金库经过 解析→IR→写回→再解析 后语义一致。
    /**
     * @brief 验证 roundTripGoldensThroughExporter 测试场景。
     */
    void roundTripGoldensThroughExporter() {
        const QStringList goldens = {
            QStringLiteral("kicad/golden_symbol_library.kicad_sym"),
            QStringLiteral("kicad/golden_multi_component_lib.kicad_sym"),
            QStringLiteral("kicad/golden_multi_part_symbol.kicad_sym"),
            QStringLiteral("kicad/golden_symbol_with_special_chars.kicad_sym")};  ///< 参与往返的黄金文件。
        for (const QString& golden : goldens) {  ///< 遍历黄金文件执行往返。
            // diagnostics：测试期间收集的错误或诊断信息。
            ParseDiagnostics diagnostics;
            // firstPass：黄金文件解析得到的 IR。
            const QList<IR::SymbolComponentIR> firstPass = loadGoldenAsIr(golden, &diagnostics);
            QVERIFY2(!diagnostics.hasErrors(), qPrintable(golden));
            QVERIFY(!firstPass.isEmpty());
            // tempDir：测试使用的文件系统路径。
            QTemporaryDir tempDir;
            QVERIFY(tempDir.isValid());
            // outputPath：写回生成的符号库路径。
            const QString outputPath = tempDir.filePath(QStringLiteral("roundtrip.kicad_sym"));
            // exporter：负责写回的 KiCad 符号导出器。
            ExporterSymbol exporter;
            QString libName = QStringLiteral("TestLib");  ///< 写回使用的库名前缀。
            const QString footprintPath =
                firstPass.first().sourceMetadata.value(QStringLiteral("footprint"));  ///< 完整封装路径。
            const int separator = footprintPath.indexOf(QChar(':'));  ///< 库名与封装名的分隔位置。
            if (separator > 0)
                libName = footprintPath.left(separator);
            QVERIFY2(exporter.exportSymbolLibrary(firstPass, libName, outputPath, false, false, QString()),
                     qPrintable(golden));
            // writeError：读取写回文件失败时的错误文本。
            QString writeError;
            // rewritten：写回生成的符号库文本。
            const QString rewritten = TestPaths::readText(outputPath, &writeError);
            QVERIFY2(writeError.isEmpty(), qPrintable(golden));
            // secondPass：写回后再次解析得到的 IR。
            const QList<IR::SymbolComponentIR> secondPass = loadTextAsIr(rewritten, &diagnostics);
            QVERIFY2(!diagnostics.hasErrors(), qPrintable(golden));
            QCOMPARE(secondPass.size(), firstPass.size());
            for (int i = 0; i < firstPass.size(); ++i) {  ///< 逐符号比较往返语义。
                // diffs：往返字段差异列表。
                const QStringList diffs = compareSymbolIr(firstPass.at(i), secondPass.at(i));
                QVERIFY2(diffs.isEmpty(),
                         qPrintable(golden + QStringLiteral(" 差异: ") + diffs.join(QStringLiteral("; "))));
            }
        }
    }

    // 验证空内容解析产生错误诊断而不是静默成功。
    /**
     * @brief 验证 rejectsEmptyContent 测试场景。
     */
    void rejectsEmptyContent() {
        // diagnostics：测试期间收集的错误或诊断信息。
        ParseDiagnostics diagnostics;
        // library：解析得到的库模型。
        const KicadSymbolLibrary library = KicadSymbolParser::parse(QStringLiteral("   \n  "), &diagnostics);
        QVERIFY(library.symbols.isEmpty());
        QVERIFY(!diagnostics.isEmpty());
        QVERIFY(hasSeverity(diagnostics, ParseSeverity::Error));
        QVERIFY(diagnostics.hasErrors());
    }

    // 验证只有库头的空库产生诊断而不是静默成功。
    /**
     * @brief 验证 warnsEmptyLibrary 测试场景。
     */
    void warnsEmptyLibrary() {
        // diagnostics：测试期间收集的错误或诊断信息。
        ParseDiagnostics diagnostics;
        // library：解析得到的库模型。
        const KicadSymbolLibrary library =
            KicadSymbolParser::parse(QStringLiteral("(kicad_symbol_lib\n  (version 20211014)\n)\n"), &diagnostics);
        QVERIFY(library.symbols.isEmpty());
        QVERIFY(!diagnostics.isEmpty());
        QVERIFY(hasSeverity(diagnostics, ParseSeverity::Warning) || hasSeverity(diagnostics, ParseSeverity::Error));
    }

    // 验证括号不匹配返回错误诊断且不崩溃。
    /**
     * @brief 验证 reportsUnbalancedParenthesis 测试场景。
     */
    void reportsUnbalancedParenthesis() {
        // diagnostics：测试期间收集的错误或诊断信息。
        ParseDiagnostics diagnostics;
        // library：解析得到的库模型。
        const KicadSymbolLibrary library = KicadSymbolParser::parse(
            QStringLiteral("(kicad_symbol_lib\n  (symbol \"BROKEN\"\n    (pin input line\n"), &diagnostics);
        Q_UNUSED(library);
        QVERIFY(!diagnostics.isEmpty());
        QVERIFY(diagnostics.hasErrors());
    }

    // 验证非法数字写入错误诊断而不是静默归零。
    /**
     * @brief 验证 reportsIllegalNumber 测试场景。
     */
    void reportsIllegalNumber() {
        // diagnostics：测试期间收集的错误或诊断信息。
        ParseDiagnostics diagnostics;
        // library：解析得到的库模型。
        const KicadSymbolLibrary library = KicadSymbolParser::parse(
            QStringLiteral("(kicad_symbol_lib\n"
                           "  (symbol \"BADNUM\"\n"
                           "    (pin input line (at abc 1.00 0) (length 2.54)\n"
                           "      (name \"A\" (effects (font (size 1.27 1.27) (thickness 0) )))\n"
                           "      (number \"1\" (effects (font (size 1.27 1.27) (thickness 0) )))\n"
                           "    )\n"
                           "  )\n"
                           ")\n"),
            &diagnostics);
        QCOMPARE(library.symbols.size(), 1);
        QVERIFY(!diagnostics.isEmpty());
        QVERIFY(hasSeverity(diagnostics, ParseSeverity::Error));
    }

    // 验证字体字号或笔画宽度非法时产生错误诊断，不允许静默归零。
    /**
     * @brief 验证 reportsIllegalFontEffects 测试场景。
     */
    void reportsIllegalFontEffects() {
        // diagnostics：测试期间收集的错误或诊断信息。
        ParseDiagnostics diagnostics;
        // library：解析得到的库模型，属性字号为非法字符串。
        const KicadSymbolLibrary library =
            KicadSymbolParser::parse(QStringLiteral("(kicad_symbol_lib\n"
                                                    "  (symbol \"BADFONT\"\n"
                                                    "    (property \"Reference\" \"U\" (at 0 0 0)\n"
                                                    "      (effects (font (size abc 1.27) (thickness 0.25) ))\n"
                                                    "    )\n"
                                                    "  )\n"
                                                    ")\n"),
                                     &diagnostics);
        QCOMPARE(library.symbols.size(), 1);
        QVERIFY(!diagnostics.isEmpty());
        QVERIFY(hasSeverity(diagnostics, ParseSeverity::Error));
    }

    // 验证引脚缺少编号或名称时产生错误诊断。
    /**
     * @brief 验证 reportsMissingPinFields 测试场景。
     */
    void reportsMissingPinFields() {
        // diagnostics：测试期间收集的错误或诊断信息。
        ParseDiagnostics diagnostics;
        // library：解析得到的库模型。
        const KicadSymbolLibrary library = KicadSymbolParser::parse(
            QStringLiteral("(kicad_symbol_lib\n"
                           "  (symbol \"NOPINNUM\"\n"
                           "    (pin input line (at 0 0 0) (length 2.54)\n"
                           "      (name \"A\" (effects (font (size 1.27 1.27) (thickness 0) )))\n"
                           "    )\n"
                           "    (pin input line (at 5 0 0) (length 2.54)\n"
                           "      (number \"2\" (effects (font (size 1.27 1.27) (thickness 0) )))\n"
                           "    )\n"
                           "  )\n"
                           ")\n"),
            &diagnostics);
        QCOMPARE(library.symbols.size(), 1);
        QCOMPARE(library.symbols.first().units.first().pins.size(), 2);
        QVERIFY(!diagnostics.isEmpty());
        QVERIFY(hasSeverity(diagnostics, ParseSeverity::Error));
    }

    // 验证未知图元降级保留并产生警告诊断。
    /**
     * @brief 验证 reportsUnknownGraphic 测试场景。
     */
    void reportsUnknownGraphic() {
        // diagnostics：测试期间收集的错误或诊断信息。
        ParseDiagnostics diagnostics;
        // library：解析得到的库模型。
        const KicadSymbolLibrary library = KicadSymbolParser::parse(
            QStringLiteral(
                "(kicad_symbol_lib\n"
                "  (symbol \"WEIRD\"\n"
                "    (bezier (pts (xy 0 0) (xy 1 1)))\n"
                "    (rectangle (start 0 0) (end 1 1) (stroke (width 0) (type default)) (fill (type none)))\n"
                "  )\n"
                ")\n"),
            &diagnostics);
        QCOMPARE(library.symbols.size(), 1);
        QCOMPARE(library.symbols.first().units.first().rectangles.size(), 1);
        QCOMPARE(library.symbols.first().unknownItems.size(), 1);
        QCOMPARE(library.symbols.first().unknownItems.first().atom, QStringLiteral("bezier"));
        QVERIFY(!diagnostics.isEmpty());
        QVERIFY(hasSeverity(diagnostics, ParseSeverity::Warning));
    }

    // 验证重复符号名产生错误诊断且保留首个定义。
    /**
     * @brief 验证 reportsDuplicateSymbolNames 测试场景。
     */
    void reportsDuplicateSymbolNames() {
        // diagnostics：测试期间收集的错误或诊断信息。
        ParseDiagnostics diagnostics;
        // library：解析得到的库模型。
        const KicadSymbolLibrary library =
            KicadSymbolParser::parse(QStringLiteral("(kicad_symbol_lib\n"
                                                    "  (symbol \"DUP\" (property \"Reference\" \"U\" (id 0) (at 0 0 0) "
                                                    "(effects (font (size 1.27 1.27) (thickness 0) ))))\n"
                                                    "  (symbol \"DUP\" (property \"Reference\" \"R\" (id 0) (at 0 0 0) "
                                                    "(effects (font (size 1.27 1.27) (thickness 0) ))))\n"
                                                    ")\n"),
                                     &diagnostics);
        QCOMPARE(library.symbols.size(), 1);
        QCOMPARE(library.symbols.first().properties.first().value, QStringLiteral("U"));
        QVERIFY(!diagnostics.isEmpty());
        QVERIFY(hasSeverity(diagnostics, ParseSeverity::Error));
    }

    // 验证 0/90/180/270 引脚角度映射到互逆的 PinDirection。
    /**
     * @brief 验证 mapsPinRotationAngles 测试场景。
     */
    void mapsPinRotationAngles() {
        // diagnostics：测试期间收集的错误或诊断信息。
        ParseDiagnostics diagnostics;
        // library：解析得到的库模型。
        const KicadSymbolLibrary library = KicadSymbolParser::parse(
            QStringLiteral(
                "(kicad_symbol_lib\n"
                "  (symbol \"ANG\"\n"
                "    (pin input line (at -5.00 0 0) (length 2.54) (name \"L\" (effects (font (size 1.27 1.27) "
                "(thickness 0) ))) (number \"1\" (effects (font (size 1.27 1.27) (thickness 0) ))))\n"
                "    (pin input line (at 0 -5.00 90) (length 2.54) (name \"D\" (effects (font (size 1.27 1.27) "
                "(thickness 0) ))) (number \"2\" (effects (font (size 1.27 1.27) (thickness 0) ))))\n"
                "    (pin input line (at 5.00 0 180) (length 2.54) (name \"R\" (effects (font (size 1.27 1.27) "
                "(thickness 0) ))) (number \"3\" (effects (font (size 1.27 1.27) (thickness 0) ))))\n"
                "    (pin input line (at 0 5.00 270) (length 2.54) (name \"U\" (effects (font (size 1.27 1.27) "
                "(thickness 0) ))) (number \"4\" (effects (font (size 1.27 1.27) (thickness 0) ))))\n"
                "  )\n"
                ")\n"),
            &diagnostics);
        QVERIFY(!diagnostics.hasErrors());
        QCOMPARE(library.symbols.size(), 1);
        // symbols：角度映射后的符号 IR 列表。
        const QList<IR::SymbolComponentIR> symbols = KicadSymbolConverter::toIR(library, &diagnostics).symbols;
        QCOMPARE(symbols.first().pins.size(), 4);
        QCOMPARE(symbols.first().pins.at(0).direction, IR::PinDirection::Left);
        QCOMPARE(symbols.first().pins.at(1).direction, IR::PinDirection::Down);
        QCOMPARE(symbols.first().pins.at(2).direction, IR::PinDirection::Right);
        QCOMPARE(symbols.first().pins.at(3).direction, IR::PinDirection::Up);
    }

    // 验证现代 .kicad_sym 坐标按毫米 1:1 进入 IR，无缩放或 Y 翻转。
    /**
     * @brief 验证 keepsMillimeterCoordinates 测试场景。
     */
    void keepsMillimeterCoordinates() {
        // diagnostics：测试期间收集的错误或诊断信息。
        ParseDiagnostics diagnostics;
        // library：解析得到的库模型。
        const KicadSymbolLibrary library = KicadSymbolParser::parse(
            QStringLiteral("(kicad_symbol_lib\n"
                           "  (version 20211014)\n"
                           "  (symbol \"UNITCHECK\"\n"
                           "    (rectangle (start -1.27 -2.54) (end 1.27 2.54) (stroke (width 0.127) (type default)) "
                           "(fill (type none)))\n"
                           "  )\n"
                           ")\n"),
            &diagnostics);
        QCOMPARE(library.lengthUnit, KicadSymbolLengthUnit::Millimeter);
        QVERIFY(!diagnostics.hasErrors());
        QCOMPARE(library.symbols.first().units.first().rectangles.first().x0, -1.27);
        QCOMPARE(library.symbols.first().units.first().rectangles.first().y0, -2.54);
        // symbols：单位映射后的符号 IR 列表。
        const QList<IR::SymbolComponentIR> symbols = KicadSymbolConverter::toIR(library, &diagnostics).symbols;
        QVERIFY(nearlyEqual(symbols.first().rectangles.first().x0, -1.27));
        QVERIFY(nearlyEqual(symbols.first().rectangles.first().y1, 2.54));
    }

    // 验证派生符号在同库父符号存在时展开，并保留降级诊断。
    /**
     * @brief 验证 expandsDerivedSymbolWithDiagnostics 测试场景。
     */
    void expandsDerivedSymbolWithDiagnostics() {
        // diagnostics：测试期间收集的错误或诊断信息。
        ParseDiagnostics diagnostics;
        // library：解析得到的库模型。
        const KicadSymbolLibrary library = KicadSymbolParser::parse(
            QStringLiteral(
                "(kicad_symbol_lib\n"
                "  (symbol \"BASE\"\n"
                "    (property \"Reference\" \"U\" (id 0) (at 0 0 0) (effects (font (size 1.27 1.27) (thickness 0) "
                ")))\n"
                "    (rectangle (start -2 0) (end 2 2) (stroke (width 0) (type default)) (fill (type none)))\n"
                "    (pin input line (at -5 1 0) (length 2.54) (name \"IN\" (effects (font (size 1.27 1.27) "
                "(thickness 0) ))) (number \"1\" (effects (font (size 1.27 1.27) (thickness 0) ))))\n"
                "  )\n"
                "  (symbol \"DERIVED\" (extends \"BASE\")\n"
                "    (property \"Reference\" \"U\" (id 0) (at 0 0 0) (effects (font (size 1.27 1.27) (thickness 0) "
                ")))\n"
                "  )\n"
                ")\n"),
            &diagnostics);
        QVERIFY(!diagnostics.hasErrors());
        QCOMPARE(library.symbols.size(), 2);
        QCOMPARE(library.symbols.at(1).extendsName, QStringLiteral("BASE"));
        // symbols：派生展开后的符号 IR 列表。
        const QList<IR::SymbolComponentIR> symbols = KicadSymbolConverter::toIR(library, &diagnostics).symbols;
        QCOMPARE(symbols.size(), 2);
        QCOMPARE(symbols.at(1).name, QStringLiteral("DERIVED"));
        QCOMPARE(symbols.at(1).pins.size(), 1);
        QCOMPARE(symbols.at(1).rectangles.size(), 1);
        QVERIFY(!diagnostics.isEmpty());
        QVERIFY(hasSeverity(diagnostics, ParseSeverity::Warning));
    }

    // 验证找不到父符号的派生符号降级为独立符号并记诊断，不静默丢弃。
    /**
     * @brief 验证 degradesOrphanDerivedSymbol 测试场景。
     */
    void degradesOrphanDerivedSymbol() {
        // diagnostics：测试期间收集的错误或诊断信息。
        ParseDiagnostics diagnostics;
        // library：解析得到的库模型。
        const KicadSymbolLibrary library = KicadSymbolParser::parse(
            QStringLiteral("(kicad_symbol_lib\n"
                           "  (symbol \"ORPHAN\" (extends \"MISSING\")\n"
                           "    (pin input line (at -5 0 0) (length 2.54) (name \"A\" (effects (font (size 1.27 1.27) "
                           "(thickness 0) ))) (number \"1\" (effects (font (size 1.27 1.27) (thickness 0) ))))\n"
                           "  )\n"
                           ")\n"),
            &diagnostics);
        QCOMPARE(library.symbols.size(), 1);
        // symbols：降级导入后的符号 IR 列表。
        const QList<IR::SymbolComponentIR> symbols = KicadSymbolConverter::toIR(library, &diagnostics).symbols;
        QCOMPARE(symbols.size(), 1);
        QCOMPARE(symbols.first().name, QStringLiteral("ORPHAN"));
        QCOMPARE(symbols.first().pins.size(), 1);
        QVERIFY(!diagnostics.isEmpty());
        QVERIFY(hasSeverity(diagnostics, ParseSeverity::Warning));
    }

    // 验证格式探测与导入器注册表识别 kicad-symbol-lib。
    /**
     * @brief 验证 detectsAndRegistersKicadSymbolLib 测试场景。
     */
    void detectsAndRegistersKicadSymbolLib() {
        // content：用于探测的符号库内容。
        const QByteArray content = QByteArray("(kicad_symbol_lib\n  (version 20211014)\n)\n");
        QCOMPARE(FormatDetector::detect(QStringLiteral("parts.kicad_sym"), content), DetectedFormat::KicadSymbolLib);
        QCOMPARE(FormatDetector::detect(QStringLiteral("parts.txt"), content), DetectedFormat::Unknown);
        // registry：导入器注册表。
        ImporterRegistry registry;
        QVERIFY(registry.registerBuiltInImporters());
        // importer：命中的导入器描述。
        const ImporterDescriptor* importer = registry.detect(QStringLiteral("parts.kicad_sym"), content);
        QVERIFY(importer != nullptr);
        QCOMPARE(importer->id, QStringLiteral("kicad-symbol-lib"));
        QCOMPARE(importer->format, DetectedFormat::KicadSymbolLib);
    }

    // 验证电气类型、样式 token 与 name/number 隐藏标志映射到 IR。
    /**
     * @brief 验证 mapsPinTypesAndHiddenEffects 测试场景。
     */
    void mapsPinTypesAndHiddenEffects() {
        // diagnostics：测试期间收集的错误或诊断信息。
        ParseDiagnostics diagnostics;
        // library：解析得到的库模型。
        const KicadSymbolLibrary library = KicadSymbolParser::parse(
            QStringLiteral(
                "(kicad_symbol_lib\n"
                "  (symbol \"TYPES\"\n"
                "    (pin power_in line (at -5 0 0) (length 2.54) (name \"VCC\" (effects (font (size 1.27 1.27) "
                "(thickness 0)) hide)) (number \"1\" (effects (font (size 1.27 1.27) (thickness 0) ))))\n"
                "    (pin open_collector inverted_clock (at 5 0 180) (length 2.54) (name \"OD\" (effects "
                "(font (size 1.27 1.27) (thickness 0) ))) (number \"2\" (effects (font (size 1.27 1.27) "
                "(thickness 0)) hide)))\n"
                "    (pin tri_state line (at 0 -5 90) (length 2.54) (name \"IO\" (effects (font (size 1.27 1.27) "
                "(thickness 0) ))) (number \"3\" (effects (font (size 1.27 1.27) (thickness 0) ))))\n"
                "    (pin no_connect line (at 0 5 270) (length 2.54) (name \"NC\" (effects (font (size 1.27 1.27) "
                "(thickness 0) ))) (number \"4\" (effects (font (size 1.27 1.27) (thickness 0) ))))\n"
                "  )\n"
                ")\n"),
            &diagnostics);
        QCOMPARE(library.symbols.size(), 1);
        // symbols：类型映射后的符号 IR 列表。
        const QList<IR::SymbolComponentIR> symbols = KicadSymbolConverter::toIR(library, &diagnostics).symbols;
        QCOMPARE(symbols.first().pins.size(), 4);
        QCOMPARE(symbols.first().pins.at(0).electricalType, IR::PinElectricalType::Power);
        QCOMPARE(symbols.first().pins.at(0).display.showName, false);
        QCOMPARE(symbols.first().pins.at(0).display.showDesignator, true);
        QCOMPARE(symbols.first().pins.at(1).electricalType, IR::PinElectricalType::OpenCollector);
        QCOMPARE(symbols.first().pins.at(1).style.inverted, true);
        QCOMPARE(symbols.first().pins.at(1).style.clock, true);
        QCOMPARE(symbols.first().pins.at(1).display.showName, true);
        QCOMPARE(symbols.first().pins.at(1).display.showDesignator, false);
        QTemporaryDir root;  ///< 检查实际导出文本中的三态编码。
        QVERIFY(root.isValid());
        const QString path = root.filePath("Types.kicad_sym");  ///< 回读的符号库。
        ExporterSymbol writer;  ///< 三态引脚不能降级为双向。
        QVERIFY(writer.exportSymbolLibrary(symbols, "Types", path, false));
        QVERIFY(TestPaths::readBytes(path).contains("(pin tri_state "));
        QCOMPARE(symbols.first().pins.at(2).electricalType, IR::PinElectricalType::TriState);
        QCOMPARE(symbols.first().pins.at(3).electricalType, IR::PinElectricalType::Unspecified);
        QVERIFY(hasSeverity(diagnostics, ParseSeverity::Warning));
    }

    /**
     * @brief 隐藏普通引脚不改变编号，隐藏电源不能静默引入隐式全局网络。
     */
    void hiddenPowerDoesNotIntroduceGlobalNet() {
        QTemporaryDir root;  ///< 本地跨格式符号库。
        QVERIFY(root.isValid());
        IR::SymbolComponentIR symbol;  ///< 未声明全局连接语义的外部符号。
        symbol.name = "Visibility";
        IR::SymbolPinIR pin;  ///< 普通隐藏输入端。
        pin.name = "EN";
        pin.designator = "1";
        pin.length = 2.54;
        pin.display.isVisible = false;
        pin.electricalType = IR::PinElectricalType::Input;
        symbol.pins.append(pin);
        pin.name = "VCC";
        pin.designator = "2";
        pin.position = QPointF(0, 2.54);
        pin.electricalType = IR::PinElectricalType::Power;
        symbol.pins.append(pin);
        const QString path = root.filePath("Hidden.kicad_sym");  ///< 实际写出的库。
        ExporterSymbol writer;  ///< KiCad 符号导出器。
        QVERIFY(writer.exportSymbolLibrary({symbol}, "Hidden", path, false));
        ParseDiagnostics diagnostics;  ///< 回读时的语法诊断。
        const auto parsed =
            KicadSymbolParser::parse(QString::fromUtf8(TestPaths::readBytes(path)), &diagnostics);  ///< 库模型。
        const auto result = KicadSymbolConverter::toIR(parsed, &diagnostics);  ///< 回读可见性与连接编号。
        QVERIFY(!diagnostics.hasErrors());
        QCOMPARE(result.symbols.size(), 1);
        const auto& pins = result.symbols.first().pins;  ///< 两个引脚都应保留。
        QCOMPARE(pins.size(), 2);
        QCOMPARE(pins.first().designator, QString("1"));
        QVERIFY(!pins.first().display.isVisible);
        QCOMPARE(pins.last().designator, QString("2"));
        QCOMPARE(pins.last().name, QString("VCC"));
        QCOMPARE(pins.last().electricalType, IR::PinElectricalType::Power);
        QVERIFY(pins.last().display.isVisible);
        QVERIFY(writer.diagnostics().join(' ').contains("VCC"));
    }

    // 验证超长符号名与引脚显示隐藏标志被完整保留。
    /**
     * @brief 验证 parsesLongNameAndVisibilityFlags 测试场景。
     */
    void parsesLongNameAndVisibilityFlags() {
        // longName：超长符号名称，验证不截断。
        const QString longName = QStringLiteral("VERY_LONG_SYMBOL_NAME_").repeated(20) + QStringLiteral("END");
        // content：内联符号库内容。
        const QString content = QStringLiteral(
                                    "(kicad_symbol_lib\n"
                                    "  (symbol \"%1\"\n"
                                    "    (pin_names hide)\n"
                                    "    (pin_numbers hide)\n"
                                    "    (pin input inverted (at -5 0 0) (length 2.54)\n"
                                    "      (name \"A\" (effects (font (size 1.27 1.27) (thickness 0) )))\n"
                                    "      (number \"1\" (effects (font (size 1.27 1.27) (thickness 0) )))\n"
                                    "    )\n"
                                    "  )\n"
                                    ")\n")
                                    .arg(longName);
        // diagnostics：测试期间收集的错误或诊断信息。
        ParseDiagnostics diagnostics;
        // library：解析得到的库模型。
        const KicadSymbolLibrary library = KicadSymbolParser::parse(content, &diagnostics);
        QVERIFY(!diagnostics.hasErrors());
        QCOMPARE(library.symbols.size(), 1);
        QCOMPARE(library.symbols.first().name, longName);
        QCOMPARE(library.symbols.first().pinNamesHidden, true);
        QCOMPARE(library.symbols.first().pinNumbersHidden, true);
        // symbols：转换后的符号 IR 列表。
        const QList<IR::SymbolComponentIR> symbols = KicadSymbolConverter::toIR(library, &diagnostics).symbols;
        QCOMPARE(symbols.first().pins.first().display.showName, false);
        QCOMPARE(symbols.first().pins.first().display.showDesignator, false);
        QCOMPARE(symbols.first().pins.first().style.inverted, true);
    }
};

QTEST_MAIN(TestKiCadSymbolParser)
#include "test_kicad_symbol_parser.moc"
