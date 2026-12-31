#include "core/eagle/ExporterEagleFootprint.h"

#include <QFile>
#include <QTemporaryDir>
#include <QXmlStreamReader>
#include <QtTest>

using namespace EasyKiConverter;

class TestEagleExporter final : public QObject {
    Q_OBJECT

private slots:
    /**
     * @brief 验证 Eagle XML library 包含 package、Pad 和独立机械孔。
     */
    void writesXmlLibrary();
    /**
     * @brief 验证清洗名称冲突会阻止生成歧义 package。
     */
    void rejectsNameCollision();
    /**
     * @brief 验证完整 Eagle XML 库包含符号、器件集和引脚映射。
     */
    void writesCompleteComponentLibrary();
    /**
     * @brief 验证仅符号导出不会伪造封装和器件关联。
     */
    void writesSymbolOnlyLibrary();
    /**
     * @brief 验证缺失封装焊盘时拒绝生成无效器件关联。
     */
    void rejectsMissingPadMapping();
    /**
     * @brief 同名信号的不同物理引脚必须对应不同的连接键。
     */
    void distinctPhysicalPins();
    /**
     * @brief 验证圆弧会写入 Eagle wire 的 curve 属性。
     */
    void writesArcAsCurvedWire();
    /**
     * @brief 验证非法圆弧参数会失败并生成诊断。
     */
    void rejectsInvalidArc();
    /**
     * @brief 验证符号三点圆弧会写入 Eagle wire 的 curve 属性。
     */
    void writesSymbolArcAsCurvedWire();
    /**
     * @brief 验证 Eagle 不会静默丢弃符号圆弧的填充和线型语义。
     */
    void rejectsUnsupportedSymbolArcStyle();
    /**
     * @brief 验证清洗后的 DeviceSet 名称冲突会阻止生成歧义器件集。
     */
    void rejectsDeviceSetNameCollision();
    /**
     * @brief 验证封装旋转矩形会保留旋转后的端点坐标。
     */
    void writesRotatedRectangle();
    /**
     * @brief 验证非圆形通孔焊盘不会被静默压成圆形。
     */
    void rejectsNonCircularThroughHole();
};

static IR::FootprintComponentIR makeFixture(const QString& name) {
    // footprint：测试用封装数据。
    IR::FootprintComponentIR footprint;
    footprint.name = name;
    footprint.description = QStringLiteral("Eagle XML fixture");

    // smd：测试用 SMD 焊盘。
    IR::FootprintPadIR smd;
    smd.number = QStringLiteral("1");
    smd.position = QPointF(-1.0, 0.0);
    smd.shape = IR::PadShape::RoundRect;
    smd.size = QSizeF(1.2, 0.8);
    footprint.pads.append(smd);

    // through：测试用通孔焊盘。
    IR::FootprintPadIR through;
    through.number = QStringLiteral("2");
    through.position = QPointF(1.0, 0.0);
    through.padType = IR::PadType::ThroughHole;
    through.shape = IR::PadShape::Ellipse;
    through.size = QSizeF(1.8, 1.8);
    through.holeSize = 0.9;
    footprint.pads.append(through);
    footprint.holes.append({QPointF(0.0, 2.0), 0.4, false});
    footprint.circles.append({QPointF(0.0, 0.0), 2.0, 0.15, IR::LayerType::TopSilk, false});
    footprint.arcs.append({QPointF(0.0, 0.0), 2.0, 0.0, 90.0, 0.15, IR::LayerType::TopSilk, {}, false});
    footprint.rectangles.append({QRectF(10.0, 10.0, 2.0, 1.0), 0.15, IR::LayerType::TopSilk, 90.0, false});
    return footprint;
}

static IR::ComponentIR makeComponentFixture() {
    // component：测试使用的缓存或元器件对象。
    IR::ComponentIR component;
    component.name = QStringLiteral("R_10K");
    component.description = QStringLiteral("完整 Eagle 组件测试");
    component.prefix = QStringLiteral("R");
    component.symbol.name = QStringLiteral("R_10K_SYMBOL");
    component.symbol.designatorPrefix = QStringLiteral("R");
    component.symbol.description = component.description;
    component.symbol.rectangles.append({-1.27, -2.54, 1.27, 2.54, 0.15});
    component.symbol.arcs.append({{2.0, 0.0},
                                  {1.414213562, 1.414213562},
                                  {0.0, 2.0},
                                  Qt::black,
                                  0.15,
                                  IR::StrokeStyle::Solid,
                                  Qt::transparent,
                                  false,
                                  0});
    // pin：测试用引脚数据。
    IR::SymbolPinIR pin;
    pin.name = QStringLiteral("1");
    pin.designator = QStringLiteral("1");
    pin.position = QPointF(-3.81, 0.0);
    pin.direction = IR::PinDirection::Left;
    pin.partIndex = 0;
    component.symbol.pins.append(pin);
    component.footprint = makeFixture(QStringLiteral("R_10K_PACKAGE"));
    component.footprint.pads.removeLast();
    component.footprint.pads.first().number = QStringLiteral("1");
    return component;
}

/**
 * @brief 验证 Eagle XML library 可解析且包含基础封装元素。
 */
void TestEagleExporter::writesXmlLibrary() {
    // temporary：测试隔离环境中的临时对象。
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    // exporter：负责生成测试输出的导出器实例。
    ExporterEagleFootprint exporter;
    // path：测试使用的文件系统路径。
    const QString path = temporary.path() + QStringLiteral("/library.lbr");
    QVERIFY(exporter.exportFootprintLibrary({makeFixture(QStringLiteral("QFN 4"))}, QStringLiteral("library"), path));

    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QXmlStreamReader reader(&file);
    // packageSeen：已观察到的封装集合。
    bool packageSeen = false;
    // smdSeen：已观察到的 SMD 焊盘。
    bool smdSeen = false;
    // padSeen：测试用焊盘数据。
    bool padSeen = false;
    // holeSeen：已观察到的孔。
    bool holeSeen = false;
    while (!reader.atEnd()) {
        reader.readNext();
        if (!reader.isStartElement())
            continue;
        if (reader.name() == QStringLiteral("package"))
            packageSeen = true;
        if (reader.name() == QStringLiteral("smd"))
            smdSeen = true;
        if (reader.name() == QStringLiteral("pad"))
            padSeen = true;
        if (reader.name() == QStringLiteral("hole"))
            holeSeen = true;
    }
    QVERIFY2(!reader.hasError(), qPrintable(reader.errorString()));
    QVERIFY(packageSeen);
    QVERIFY(smdSeen);
    QVERIFY(padSeen);
    QVERIFY(holeSeen);
}

/**
 * @brief 验证不同原名清洗为同一 package 名称时会失败。
 */
void TestEagleExporter::rejectsNameCollision() {
    // temporary：测试隔离环境中的临时对象。
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    // exporter：负责生成测试输出的导出器实例。
    ExporterEagleFootprint exporter;
    QVERIFY(!exporter.exportFootprintLibrary({makeFixture(QStringLiteral("A B")), makeFixture(QStringLiteral("A/B"))},
                                             QStringLiteral("library"),
                                             temporary.path() + QStringLiteral("/library.lbr")));
    QVERIFY(exporter.diagnostics().join(QStringLiteral("\n")).contains(QStringLiteral("冲突")));
}

/**
 * @brief 验证完整 Eagle XML library 可被回读并保留组件关联关系。
 */
void TestEagleExporter::writesCompleteComponentLibrary() {
    // temporary：测试隔离环境中的临时对象。
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    // exporter：负责生成测试输出的导出器实例。
    ExporterEagleFootprint exporter;
    // path：测试使用的文件系统路径。
    const QString path = temporary.path() + QStringLiteral("/complete.lbr");
    QVERIFY(exporter.exportComponentLibrary({makeComponentFixture()}, QStringLiteral("complete"), path));

    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QXmlStreamReader reader(&file);
    // symbolSeen：已观察到的符号集合。
    bool symbolSeen = false;
    // devicesetSeen：已观察到的器件集合。
    bool devicesetSeen = false;
    // gateSeen：已观察到的门。
    bool gateSeen = false;
    // deviceSeen：已观察到的器件。
    bool deviceSeen = false;
    // connectSeen：已观察到的连接集合。
    bool connectSeen = false;
    while (!reader.atEnd()) {
        reader.readNext();
        if (!reader.isStartElement())
            continue;
        symbolSeen = symbolSeen || reader.name() == QStringLiteral("symbol");
        devicesetSeen = devicesetSeen || reader.name() == QStringLiteral("deviceset");
        gateSeen = gateSeen || reader.name() == QStringLiteral("gate");
        deviceSeen = deviceSeen || reader.name() == QStringLiteral("device");
        connectSeen = connectSeen || reader.name() == QStringLiteral("connect");
    }
    QVERIFY2(!reader.hasError(), qPrintable(reader.errorString()));
    QVERIFY(symbolSeen);
    QVERIFY(devicesetSeen);
    QVERIFY(gateSeen);
    QVERIFY(deviceSeen);
    QVERIFY(connectSeen);
    file.close();
    auto source = makeComponentFixture();  ///< 已有明确库键的器件。
    source.definitionSource = "fixture";
    source.sourceSymbolName = source.symbol.name;
    source.sourceFootprintName = source.footprint.name;
    auto other = source;  ///< 只共享定义，器件单独生成。
    other.name = "SECOND";
    QVERIFY(exporter.exportComponentLibrary({source, other}, "Shared", path));
    QVERIFY(file.open(QIODevice::ReadOnly));
    const auto shared = file.readAll();  ///< 核对每个定义和实际设备引用。
    QCOMPARE(shared.count("<symbol "), 1);
    QCOMPARE(shared.count("<package "), 1);
    QCOMPARE(shared.count("<deviceset "), 2);
    QCOMPARE(shared.count("<connect "), 2);
    QCOMPARE(shared.count("package=\"R_10K_PACKAGE\""), 2);
    file.close();
    other.definitionSource = "another";
    QVERIFY(!exporter.exportComponentLibrary({source, other}, "Conflict", path));
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), shared);
}

/**
 * @brief 验证 Eagle 符号单独导出仍生成可回读 XML，且不包含未选择的关联段。
 */
void TestEagleExporter::writesSymbolOnlyLibrary() {
    // temporary：测试隔离环境中的临时对象。
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    // component：测试使用的缓存或元器件对象。
    const IR::ComponentIR component = makeComponentFixture();
    // exporter：负责生成测试输出的导出器实例。
    ExporterEagleFootprint exporter;
    // path：测试使用的文件系统路径。
    const QString path = temporary.path() + QStringLiteral("/symbols.lbr");
    QVERIFY(exporter.exportSymbolLibrary({component.symbol}, QStringLiteral("symbols"), path));

    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QXmlStreamReader reader(&file);
    // symbolSeen：已观察到的符号集合。
    bool symbolSeen = false;
    // packageSeen：已观察到的封装集合。
    bool packageSeen = false;
    // deviceSetSeen：已观察到的器件集合。
    bool deviceSetSeen = false;
    while (!reader.atEnd()) {
        reader.readNext();
        if (!reader.isStartElement())
            continue;
        symbolSeen = symbolSeen || reader.name() == QStringLiteral("symbol");
        packageSeen = packageSeen || reader.name() == QStringLiteral("package");
        deviceSetSeen = deviceSetSeen || reader.name() == QStringLiteral("deviceset");
    }
    QVERIFY2(!reader.hasError(), qPrintable(reader.errorString()));
    QVERIFY(symbolSeen);
    QVERIFY(!packageSeen);
    QVERIFY(!deviceSetSeen);
}

/**
 * @brief 验证 pin-to-pad 关联缺失时导出失败且报告原因。
 */
void TestEagleExporter::rejectsMissingPadMapping() {
    // temporary：测试隔离环境中的临时对象。
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    // exporter：负责生成测试输出的导出器实例。
    ExporterEagleFootprint exporter;
    // component：测试使用的缓存或元器件对象。
    IR::ComponentIR component = makeComponentFixture();
    component.symbol.pins.first().designator = QStringLiteral("99");
    QVERIFY(!exporter.exportComponentLibrary(
        {component}, QStringLiteral("invalid"), temporary.path() + QStringLiteral("/invalid.lbr")));
    QVERIFY(exporter.diagnostics().join(QStringLiteral("\n")).contains(QStringLiteral("找不到对应焊盘")));
}

/**
 * @brief 验证 Eagle XML 圆弧使用端点和 curve 属性保留扫掠角。
 */
void TestEagleExporter::writesArcAsCurvedWire() {
    // temporary：测试隔离环境中的临时对象。
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    // exporter：负责生成测试输出的导出器实例。
    ExporterEagleFootprint exporter;
    // path：测试使用的文件系统路径。
    const QString path = temporary.path() + QStringLiteral("/arc.lbr");
    QVERIFY(exporter.exportFootprintLibrary({makeFixture(QStringLiteral("ARC_PACKAGE"))}, QStringLiteral("arc"), path));

    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QXmlStreamReader reader(&file);
    // curvedWireSeen：已观察到的曲线导线。
    bool curvedWireSeen = false;
    while (!reader.atEnd()) {
        reader.readNext();
        if (reader.isStartElement() && reader.name() == QStringLiteral("wire") &&
            reader.attributes().hasAttribute(QStringLiteral("curve"))) {
            QCOMPARE(reader.attributes().value(QStringLiteral("curve")).toDouble(), 90.0);
            curvedWireSeen = true;
        }
    }
    QVERIFY2(!reader.hasError(), qPrintable(reader.errorString()));
    QVERIFY(curvedWireSeen);
}

/**
 * @brief 验证起止角度相同的圆弧不会被静默写成不确定几何。
 */
void TestEagleExporter::rejectsInvalidArc() {
    // temporary：测试隔离环境中的临时对象。
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    // exporter：负责生成测试输出的导出器实例。
    ExporterEagleFootprint exporter;
    // footprint：测试用封装数据。
    IR::FootprintComponentIR footprint = makeFixture(QStringLiteral("INVALID_ARC"));
    footprint.arcs.first().endAngle = footprint.arcs.first().startAngle;
    QVERIFY(!exporter.exportFootprintLibrary(
        {footprint}, QStringLiteral("invalid"), temporary.path() + QStringLiteral("/invalid.lbr")));
    QVERIFY(exporter.diagnostics().join(QStringLiteral("\n")).contains(QStringLiteral("起止角度相同")));
}

/**
 * @brief 验证 Eagle Symbol 的三点圆弧被序列化为带曲率的 wire。
 */
void TestEagleExporter::writesSymbolArcAsCurvedWire() {
    // temporary：测试隔离环境中的临时对象。
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    // exporter：负责生成测试输出的导出器实例。
    ExporterEagleFootprint exporter;
    // path：测试使用的文件系统路径。
    const QString path = temporary.path() + QStringLiteral("/symbol-arc.lbr");
    QVERIFY(exporter.exportComponentLibrary({makeComponentFixture()}, QStringLiteral("symbol-arc"), path));

    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QXmlStreamReader reader(&file);
    // symbolArcSeen：测试用符号数据。
    bool symbolArcSeen = false;
    while (!reader.atEnd()) {
        reader.readNext();
        if (reader.isStartElement() && reader.name() == QStringLiteral("wire") &&
            reader.attributes().value(QStringLiteral("layer")) == QStringLiteral("94") &&
            reader.attributes().hasAttribute(QStringLiteral("curve"))) {
            symbolArcSeen = true;
            break;
        }
    }
    QVERIFY2(!reader.hasError(), qPrintable(reader.errorString()));
    QVERIFY(symbolArcSeen);
}

/**
 * @brief 验证符号圆弧的不可表达样式会失败并生成诊断。
 */
void TestEagleExporter::rejectsUnsupportedSymbolArcStyle() {
    // temporary：测试隔离环境中的临时对象。
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    // exporter：负责生成测试输出的导出器实例。
    ExporterEagleFootprint exporter;
    // component：测试使用的缓存或元器件对象。
    IR::ComponentIR component = makeComponentFixture();
    component.symbol.arcs.first().isFilled = true;
    QVERIFY(!exporter.exportComponentLibrary(
        {component}, QStringLiteral("filled-arc"), temporary.path() + QStringLiteral("/filled-arc.lbr")));
    QVERIFY(exporter.diagnostics().join(QStringLiteral("\n")).contains(QStringLiteral("填充")));
}

/**
 * @brief 验证不同原始组件名称不会清洗为同一个 Eagle DeviceSet 名称。
 */
void TestEagleExporter::rejectsDeviceSetNameCollision() {
    // temporary：测试隔离环境中的临时对象。
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    // exporter：负责生成测试输出的导出器实例。
    ExporterEagleFootprint exporter;
    // first：第一个测试结果。
    IR::ComponentIR first = makeComponentFixture();
    // second：第二个测试结果。
    IR::ComponentIR second = makeComponentFixture();
    first.name = QStringLiteral("A B");
    second.name = QStringLiteral("A/B");
    first.symbol.name = QStringLiteral("A_B_SYMBOL");
    second.symbol.name = QStringLiteral("A_B_SYMBOL_2");
    first.footprint.name = QStringLiteral("A_B_PACKAGE");
    second.footprint.name = QStringLiteral("A_B_PACKAGE_2");
    QVERIFY(!exporter.exportComponentLibrary(
        {first, second}, QStringLiteral("collision"), temporary.path() + QStringLiteral("/collision.lbr")));
    QVERIFY(exporter.diagnostics().join(QStringLiteral("\n")).contains(QStringLiteral("冲突")));
}

/**
 * @brief 验证旋转矩形的 Eagle wire 端点体现了 IR 中的旋转角度。
 */
void TestEagleExporter::writesRotatedRectangle() {
    // temporary：测试隔离环境中的临时对象。
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    // exporter：负责生成测试输出的导出器实例。
    ExporterEagleFootprint exporter;
    // path：测试使用的文件系统路径。
    const QString path = temporary.path() + QStringLiteral("/rotated.lbr");
    QVERIFY(exporter.exportFootprintLibrary(
        {makeFixture(QStringLiteral("ROTATED_PACKAGE"))}, QStringLiteral("rotated"), path));

    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QXmlStreamReader reader(&file);
    // rotatedWireSeen：已观察到的旋转导线。
    bool rotatedWireSeen = false;
    while (!reader.atEnd()) {
        reader.readNext();
        if (!reader.isStartElement() || reader.name() != QStringLiteral("wire") ||
            reader.attributes().value(QStringLiteral("layer")) != QStringLiteral("21"))
            continue;
        // x1：测试使用的数值结果。
        const double x1 = reader.attributes().value(QStringLiteral("x1")).toDouble();
        // y1：测试使用的数值结果。
        const double y1 = reader.attributes().value(QStringLiteral("y1")).toDouble();
        // x2：测试使用的数值结果。
        const double x2 = reader.attributes().value(QStringLiteral("x2")).toDouble();
        // y2：测试使用的数值结果。
        const double y2 = reader.attributes().value(QStringLiteral("y2")).toDouble();
        if (qAbs(x1 - 11.5) < 1e-6 && qAbs(y1 - 9.5) < 1e-6 && qAbs(x2 - 11.5) < 1e-6 && qAbs(y2 - 11.5) < 1e-6) {
            rotatedWireSeen = true;
            break;
        }
    }
    QVERIFY2(!reader.hasError(), qPrintable(reader.errorString()));
    QVERIFY(rotatedWireSeen);
}

/**
 * @brief 验证非圆形通孔焊盘导出失败并给出形状诊断。
 */
void TestEagleExporter::rejectsNonCircularThroughHole() {
    // temporary：测试隔离环境中的临时对象。
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    // exporter：负责生成测试输出的导出器实例。
    ExporterEagleFootprint exporter;
    // footprint：测试用封装数据。
    IR::FootprintComponentIR footprint = makeFixture(QStringLiteral("OVAL_HOLE"));
    footprint.pads.last().size = QSizeF(2.0, 1.0);
    QVERIFY(!exporter.exportFootprintLibrary(
        {footprint}, QStringLiteral("oval-hole"), temporary.path() + QStringLiteral("/oval-hole.lbr")));
    QVERIFY(exporter.diagnostics().join(QStringLiteral("\n")).contains(QStringLiteral("非圆形")));
}

/**
 * @brief 对照 XML 引脚和连接记录，验证重名时仍能唯一解析。
 */
void TestEagleExporter::distinctPhysicalPins() {
    QTemporaryDir root;  ///< 独立 XML 输出。
    QVERIFY(root.isValid());
    auto part = makeComponentFixture();  ///< 两个相同标签的物理端点。
    part.symbol.pins.first().name = "IN";
    auto pin = part.symbol.pins.first();  ///< 另一个实际引脚。
    pin.designator = "2";
    part.symbol.pins.append(pin);
    auto pad = part.footprint.pads.first();  ///< 对应第二个物理连接。
    pad.number = "2";
    pad.position += QPointF(4, 0);
    part.footprint.pads.append(pad);
    QFile file(root.filePath("Pins.lbr"));  ///< 真实设备库。
    ExporterEagleFootprint writer;  ///< 检查门内的名称与连接。
    QVERIFY(writer.exportComponentLibrary({part}, "Pins", file.fileName()));
    QVERIFY(file.open(QIODevice::ReadOnly));
    QXmlStreamReader reader(&file);  ///< 逐个元素收集映射。
    QSet<QString> names;  ///< 已定义的引脚。
    QMap<QString, QString> links;  ///< 引脚键对应的物理焊盘。
    while (!reader.atEnd()) {
        reader.readNext();
        if (!reader.isStartElement())
            continue;
        if (reader.name() == "pin")
            names.insert(reader.attributes().value("name").toString());
        if (reader.name() == "connect")
            links.insert(reader.attributes().value("pin").toString(), reader.attributes().value("pad").toString());
    }
    QVERIFY(!reader.hasError());
    QCOMPARE(names.size(), 2);
    QCOMPARE(links.size(), 2);
    QVERIFY(names.contains(links.key("1")));
    QVERIFY(names.contains(links.key("2")));
}

QTEST_MAIN(TestEagleExporter)
#include "test_eagle_exporter.moc"
