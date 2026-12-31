#include "core/cadstar/ExporterCadstarLibrary.h"
#include "core/parser/CadstarModel.h"

#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

using namespace EasyKiConverter;

class TestCadstarExporter final : public QObject {
    Q_OBJECT

private slots:
    /**
     * @brief 验证完整 CADSTAR ASCII 库包含符号、封装、焊盘和 Part 关联。
     */
    void writesAndReadsCompleteLibrary();

    /**
     * @brief 验证仅符号导出不会生成缺少封装的 Part 关联。
     */
    void writesSymbolOnlyLibrary();

    /**
     * @brief 验证 CADSTAR writer 不会静默退化不支持的焊盘形状。
     */
    void rejectsUnsupportedPadShape();

    /**
     * @brief 验证完整 CADSTAR 组件拒绝缺失的 Pin-Pad 关联。
     */
    void rejectsMissingPinPadAssociation();
    /**
     * @brief 符号与完整器件均不能丢弃单元分组。
     */
    void rejectsMultipartBeforeOverwrite();
};

/**
 * @brief 验证完整库可以被项目解析器回读并保持关键关联。
 */
void TestCadstarExporter::writesAndReadsCompleteLibrary() {
    // component：测试使用的缓存或元器件对象。
    IR::ComponentIR component;
    component.name = QStringLiteral("C2040");
    component.description = QStringLiteral("CADSTAR round trip");
    component.symbol.name = QStringLiteral("C2040_SYMBOL");
    component.symbol.designatorPrefix = QStringLiteral("U");
    component.symbol.rectangles.append({-2.0, -1.0, 2.0, 1.0});
    // symbolPin：测试用符号数据。
    IR::SymbolPinIR symbolPin;
    symbolPin.designator = QStringLiteral("1");
    symbolPin.name = QStringLiteral("VDD");
    symbolPin.position = QPointF(-2.0, 0.0);
    symbolPin.length = 1.0;
    symbolPin.direction = IR::PinDirection::Left;
    symbolPin.electricalType = IR::PinElectricalType::Power;
    component.symbol.pins.append(symbolPin);
    component.footprint.name = QStringLiteral("QFN-24");
    component.footprint.description = QStringLiteral("QFN fixture");

    // pad：测试用焊盘数据。
    IR::FootprintPadIR pad;
    pad.number = QStringLiteral("1");
    pad.position = QPointF(-1.0, -1.0);
    pad.shape = IR::PadShape::Rect;
    pad.size = QSizeF(0.8, 1.2);
    component.footprint.pads.append(pad);
    component.footprint.circles.append({QPointF(0.0, 0.0), 2.0, 0.15});

    // directory：测试使用的文件系统路径。
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    // path：测试使用的文件系统路径。
    const QString path = directory.filePath(QStringLiteral("library.lib"));
    // exporter：负责生成测试输出的导出器实例。
    ExporterCadstarLibrary exporter;
    QVERIFY(exporter.exportComponentLibrary({component}, QStringLiteral("Library"), path));
    QVERIFY2(exporter.diagnostics().isEmpty(), qPrintable(exporter.diagnostics().join('\n')));

    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    // parsed：解析得到的格式数据。
    const Parser::CadstarLibrary parsed = Parser::CadstarParser::parseBytes(file.readAll(), path);
    QCOMPARE(parsed.components.size(), 1);
    QCOMPARE(parsed.packages.size(), 1);
    QCOMPARE(parsed.parts.size(), 1);
    QCOMPARE(parsed.pads.size(), 1);
    QCOMPARE(parsed.parts.first().componentName, QStringLiteral("C2040_SYMBOL"));
    QCOMPARE(parsed.parts.first().packageName, QStringLiteral("QFN-24"));
    QVERIFY(!parsed.diagnostics.hasErrors());
    file.close();
    component.definitionSource = "source.lib";
    component.sourceSymbolName = component.symbol.name;
    component.sourceFootprintName = component.footprint.name;
    auto second = component;  ///< 同一库中引用同一符号与封装的第二个器件。
    second.name = "C2041";
    QVERIFY(exporter.exportComponentLibrary({component, second}, "Shared", path));
    QVERIFY(file.open(QIODevice::ReadOnly));
    const auto shared = Parser::CadstarParser::parseBytes(file.readAll(), path);  ///< 共享定义只写一次。
    QVERIFY(!shared.diagnostics.hasErrors());
    QCOMPARE(shared.components.size(), 1);
    QCOMPARE(shared.packages.size(), 1);
    QCOMPARE(shared.parts.size(), 2);
    QCOMPARE(shared.parts.last().componentName, shared.components.first().name);
    QCOMPARE(shared.parts.last().packageName, shared.packages.first().name);
    file.close();
    second.definitionSource = "unrelated.lib";
    QVERIFY(!exporter.exportComponentLibrary({component, second}, "Conflict", path));
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(Parser::CadstarParser::parseBytes(file.readAll(), path).parts.size(), 2);
}

/**
 * @brief 验证 CADSTAR 符号单独导出保留 Component 定义并省略 Package 与 Part。
 */
void TestCadstarExporter::writesSymbolOnlyLibrary() {
    // symbol：测试用符号数据。
    IR::SymbolComponentIR symbol;
    symbol.name = QStringLiteral("U_SYMBOL_ONLY");
    symbol.designatorPrefix = QStringLiteral("U");
    symbol.rectangles.append({-1.0, -1.0, 1.0, 1.0});
    // pin：测试用引脚数据。
    IR::SymbolPinIR pin;
    pin.designator = QStringLiteral("1");
    pin.name = QStringLiteral("IN");
    pin.position = QPointF(-2.0, 0.0);
    pin.length = 1.0;
    pin.direction = IR::PinDirection::Left;
    symbol.pins.append(pin);

    // directory：测试使用的文件系统路径。
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    // path：测试使用的文件系统路径。
    const QString path = directory.filePath(QStringLiteral("symbols.lib"));
    // exporter：负责生成测试输出的导出器实例。
    ExporterCadstarLibrary exporter;
    QVERIFY(exporter.exportSymbolLibrary({symbol}, QStringLiteral("Symbols"), path));

    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    // content：测试使用的文本或数据内容。
    const QByteArray content = file.readAll();
    QVERIFY(content.contains("COMPONENT \"U_SYMBOL_ONLY\""));
    QVERIFY(!content.contains("PACKAGE "));
    QVERIFY(!content.contains("PART "));
}

/**
 * @brief 验证不支持的焊盘形状会失败并生成明确诊断。
 */
void TestCadstarExporter::rejectsUnsupportedPadShape() {
    // footprint：测试用封装数据。
    IR::FootprintComponentIR footprint;
    footprint.name = QStringLiteral("BAD_PAD");
    // pad：测试用焊盘数据。
    IR::FootprintPadIR pad;
    pad.number = QStringLiteral("1");
    pad.shape = IR::PadShape::RoundRect;
    pad.size = QSizeF(1.0, 1.0);
    footprint.pads.append(pad);

    // directory：测试使用的文件系统路径。
    QTemporaryDir directory;
    // exporter：负责生成测试输出的导出器实例。
    ExporterCadstarLibrary exporter;
    QVERIFY(!exporter.exportFootprint(footprint, directory.filePath(QStringLiteral("bad.lib"))));
    QVERIFY(exporter.diagnostics().join('\n').contains(QStringLiteral("禁止静默降级")));
}

/**
 * @brief 验证 Part 关联不能引用不存在的封装焊盘。
 */
void TestCadstarExporter::rejectsMissingPinPadAssociation() {
    // component：测试使用的缓存或元器件对象。
    IR::ComponentIR component;
    component.name = QStringLiteral("MISSING_PAD");
    component.symbol.name = QStringLiteral("MISSING_PAD_SYMBOL");
    component.symbol.rectangles.append({-1.0, -1.0, 1.0, 1.0});
    // pin：测试用引脚数据。
    IR::SymbolPinIR pin;
    pin.designator = QStringLiteral("99");
    pin.name = QStringLiteral("UNCONNECTED");
    component.symbol.pins.append(pin);
    component.footprint.name = QStringLiteral("PACKAGE");
    // pad：测试用焊盘数据。
    IR::FootprintPadIR pad;
    pad.number = QStringLiteral("1");
    pad.shape = IR::PadShape::Rect;
    pad.size = QSizeF(1.0, 1.0);
    component.footprint.pads.append(pad);

    // directory：测试使用的文件系统路径。
    QTemporaryDir directory;
    // exporter：负责生成测试输出的导出器实例。
    ExporterCadstarLibrary exporter;
    QVERIFY(!exporter.exportComponentLibrary(
        {component}, QStringLiteral("library"), directory.filePath(QStringLiteral("missing.lib"))));
    QVERIFY(exporter.diagnostics().join('\n').contains(QStringLiteral("找不到对应封装焊盘")));
}

/**
 * @brief 拒绝不支持的多部件时保留已有文件。
 */
void TestCadstarExporter::rejectsMultipartBeforeOverwrite() {
    QTemporaryDir directory;  ///< 隔离既有库。
    QVERIFY(directory.isValid());
    QFile file(directory.filePath("prior.lib"));  ///< 不能被截断的目标库。
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write("prior"), 5);
    file.close();
    IR::ComponentIR source;  ///< 两个单元的同名输入端。
    source.name = "Dual";
    source.symbol.name = "Dual";
    source.symbol.partCount = 2;
    source.footprint.name = "Package";
    for (int unit = 0; unit < 2; ++unit) {  // 每个单元具有不同的物理引脚。
        IR::SymbolPinIR pin;  ///< 单元输入引脚。
        pin.partIndex = unit;
        pin.name = "IN";
        pin.designator = QString::number(unit + 1);
        source.symbol.pins.append(pin);
    }
    ExporterCadstarLibrary writer;  ///< 实际 ASCII 库写入器。
    QVERIFY(!writer.exportSymbolLibrary({source.symbol}, "Test", file.fileName()));
    QVERIFY(writer.diagnostics().join(' ').contains("多部件"));
    QVERIFY(!writer.exportComponentLibrary({source}, "Test", file.fileName(), false, {}));
    QVERIFY(writer.diagnostics().join(' ').contains("多部件"));
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), QByteArray("prior"));
}

QTEST_GUILESS_MAIN(TestCadstarExporter)
#include "test_cadstar_exporter.moc"
