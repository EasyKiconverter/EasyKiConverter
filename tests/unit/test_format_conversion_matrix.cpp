#include "core/ExporterFactory.h"
#include "core/altium/ExporterAltiumSymbol.h"
#include "services/LibraryImportService.h"
#include "tests/common/TestPaths.hpp"
#include "utils/TargetCapabilities.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTest>
#include <QXmlStreamReader>

#include <memory>

using namespace EasyKiConverter;
using namespace EasyKiConverter::Test;

namespace {

/**
 * @brief 返回目标格式符号库文件扩展名。
 * @param target 目标格式。
 * @return 扩展名（含点）。
 */
QString symbolExtension(TargetEdaFormat target) {
    // 各独立符号库由其目标入口识别文件后缀。
    switch (target) {
        case TargetEdaFormat::Altium:
            return QStringLiteral(".SchLib");
        case TargetEdaFormat::Eagle:
            return QStringLiteral(".lbr");
        case TargetEdaFormat::Xpedition:
            return QStringLiteral("_Symbols.zip");
        default:
            return QStringLiteral(".kicad_sym");
    }
}

/**
 * @brief 声明支持的输入→输出能力矩阵。
 * @param hasSymbols 是否产出符号。
 * @param hasFootprints 是否产出封装。
 * @param target 目标格式。
 * @param expectSymbolSuccess 是否期望符号导出必须成功。
 * @param expectFootprintSuccess 是否期望封装导出必须成功。
 * @details 必成：符号/封装 → KiCad 与 Altium。其余目标允许能力缺口，但失败须有诊断。
 */
void capabilityFor(bool hasSymbols,
                   bool hasFootprints,
                   TargetEdaFormat target,
                   bool& expectSymbolSuccess,
                   bool& expectFootprintSuccess) {
    const bool mustBaseline =
        target == TargetEdaFormat::KiCad || target == TargetEdaFormat::Altium;  ///< 通用基线目标。
    expectSymbolSuccess = hasSymbols && mustBaseline;
    expectFootprintSuccess = hasFootprints && mustBaseline;
}

/**
 * @brief 判断路径是否为非空产物。
 * @param path 文件或目录路径。
 * @return 文件非空或目录含条目时返回 true。
 */
bool hasNonEmptyOutput(const QString& path) {
    const QFileInfo info(path);  ///< 路径信息。
    if (!info.exists())
        return false;
    if (info.isDir())
        return !QDir(path).entryList(QDir::Files | QDir::NoDotAndDotDot).isEmpty();
    return info.size() > 0;
}

}  // namespace

class TestFormatConversionMatrix final : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    /**
     * @brief 验证多单元库经 SchLib 再写回 KiCad 的电气和连接语义。
     */
    void multipartConnectionRoundTrip();
    /**
     * @brief 读取 CADSTAR、Eagle 和 LibrePCB 完整器件的实际引用。
     */
    void explicitDeviceReferences();
    void convertsInputToTarget_data();
    void convertsInputToTarget();
    void everyTargetHasSymbolExporter();
    void declaresModel3DCapabilityPerFormat();

private:
    std::unique_ptr<LibraryImportService> m_service;  ///< 导入服务。
};

/**
 * @brief 初始化导入服务。
 */
void TestFormatConversionMatrix::initTestCase() {
    m_service = std::make_unique<LibraryImportService>();
}

/**
 * @brief 在两次独立文件回读后逐项比较原生单位与几何。
 */
void TestFormatConversionMatrix::multipartConnectionRoundTrip() {
    QTemporaryDir root;  ///< 独立的两个库文件。
    QVERIFY(root.isValid());
    const auto source =
        m_service->importFile(TestPaths::goldenPath("kicad/golden_multi_part_symbol.kicad_sym"));  ///< 双单元实测基准。
    QVERIFY(source.ok);
    QCOMPARE(source.symbols.size(), 1);
    const auto& original = source.symbols.first();  ///< 原始连接和图形数据。
    QCOMPARE(original.pins.size(), 4);
    ExporterAltiumSymbol ad;  ///< 明确保留源类型，默认策略由独立测试覆盖。
    ad.setPreserveSourcePinTypes(true);
    const auto sch = root.filePath("Units.SchLib");  ///< 第一个目标。
    QVERIFY(ad.exportSymbolLibrary(source.symbols, "Units", sch, false));
    const auto intermediate = m_service->importFile(sch);  ///< 原生 SchLib 记录回读。
    QVERIFY(intermediate.ok);
    const auto target = root.filePath("Units.kicad_sym");  ///< 最终符号库。
    auto writer = ExporterFactory::createSymbolExporter(TargetEdaFormat::KiCad);  ///< 真实目标后端。
    QVERIFY(writer->exportSymbolLibrary(intermediate.symbols, "Units", target, false));
    const auto finalResult = m_service->importFile(target);  ///< KiCad 结构回读。
    QVERIFY(finalResult.ok);
    for (const auto* output : {&intermediate, &finalResult}) {  // 分别校验两个目标。
        QCOMPARE(output->symbols.size(), 1);
        const auto& symbol = output->symbols.first();  ///< 当前回读符号。
        QCOMPARE(symbol.name, original.name);
        QCOMPARE(symbol.partCount, 2);
        QCOMPARE(symbol.pins.size(), 4);
        QCOMPARE(symbol.polylines.size(), original.polylines.size());
        for (const auto& pin : original.pins) {  // 按物理编号校验，避免依赖图元顺序。
            const auto actual = std::find_if(symbol.pins.cbegin(), symbol.pins.cend(), [&](const auto& p) {
                return p.designator == pin.designator;
            });  ///< 回读端点。
            QVERIFY(actual != symbol.pins.cend());
            QCOMPARE(actual->name, pin.name);
            QCOMPARE(actual->position, pin.position);
            QCOMPARE(actual->length, pin.length);
            QCOMPARE(actual->direction, pin.direction);
            QCOMPARE(actual->partIndex, pin.partIndex);
            QCOMPARE(actual->electricalType, pin.electricalType);
            QCOMPARE(actual->style.inverted, pin.style.inverted);
            QCOMPARE(actual->style.clock, pin.style.clock);
            QCOMPARE(actual->display.isVisible, pin.display.isVisible);
        }
    }
}

/**
 * @brief 使用有明确 Part 的来源验证组合库关系和受限制造几何的诊断。
 */
void TestFormatConversionMatrix::explicitDeviceReferences() {
    QTemporaryDir root;  ///< 每个输出目录由测试独占。
    QVERIFY(root.isValid());
    const auto path = TestPaths::fixturePath("cadstar/Sample.lib");  ///< 带长圆槽的原始样本。
    const auto original = m_service->importFile(path);  ///< 保留原始受限场景。
    QCOMPARE(original.components.size(), 1);
    auto bytes = TestPaths::readBytes(path);  ///< 仅在隔离副本中替换目标不能表达的几何以测试关联。
    QVERIFY(bytes.contains("SHAPE OBLONG") && bytes.contains("HOLE SLOT 0.6 1.2"));
    bytes.replace("SHAPE OBLONG", "SHAPE RECTANGLE").replace("HOLE SLOT 0.6 1.2", "");
    QFile input(root.filePath("Simple.lib"));  ///< 保留原始 Part、Component、Package 及引脚编号。
    QVERIFY(input.open(QIODevice::WriteOnly));
    QCOMPARE(input.write(bytes), bytes.size());
    input.close();
    const auto simple = m_service->importFile(input.fileName());  ///< 可表达的矩形焊盘变体。
    QVERIFY(simple.ok);
    QCOMPARE(simple.components.size(), 1);
    for (const auto target :
         {TargetEdaFormat::Eagle, TargetEdaFormat::LibrePcb, TargetEdaFormat::Cadstar}) {  // 三种组合输出。
        auto writer = ExporterFactory::createFootprintExporter(target);  ///< 实际后端。
        QVERIFY(writer);
        const auto ext = writer->libraryFileExtension();  ///< 使用真实扩展名。
        const auto destination = root.filePath("Devices" + ext);  ///< 正常库路径。
        if (target != TargetEdaFormat::Cadstar) {
            QVERIFY(
                !writer->exportComponentLibrary(original.components, "Restricted", root.filePath("Restricted" + ext)));
            const auto reason = writer->diagnostics().join(' ');  ///< 核实失败确实来自源几何。
            QVERIFY2(reason.contains(target == TargetEdaFormat::Eagle ? "槽孔" : "长圆"), qPrintable(reason));
        }
        QVERIFY2(writer->exportComponentLibrary(simple.components, "Devices", destination),
                 qPrintable(writer->diagnostics().join(' ')));
        if (target == TargetEdaFormat::Cadstar) {
            const auto back = m_service->importFile(destination);  ///< 回读实际 Part 的双向引用。
            QCOMPARE(back.components.size(), 1);
            QCOMPARE(back.components.first().name, QString("PART_TEST"));
            QCOMPARE(back.components.first().symbol.name, QString("SYM_TEST"));
            QCOMPARE(back.components.first().footprint.name, QString("PKG_TEST"));
            QCOMPARE(back.components.first().symbol.pins.size(), 2);
            QCOMPARE(back.components.first().symbol.pins.at(1).designator, QString("2"));
        } else if (target == TargetEdaFormat::Eagle) {
            QXmlStreamReader xml(TestPaths::readBytes(destination));  ///< 交叉核对门、引脚和焊盘。
            QSet<QString> pins;  ///< 实际符号引脚键。
            QSet<QString> pads;  ///< 实际连接引用的焊盘。
            while (!xml.atEnd()) {
                xml.readNext();
                if (!xml.isStartElement())
                    continue;
                if (xml.name() == "gate")
                    QCOMPARE(xml.attributes().value("symbol").toString(), QString("SYM_TEST"));
                if (xml.name() == "device")
                    QCOMPARE(xml.attributes().value("package").toString(), QString("PKG_TEST"));
                if (xml.name() == "pin")
                    pins.insert(xml.attributes().value("name").toString());
                if (xml.name() == "connect") {
                    QVERIFY(pins.contains(xml.attributes().value("pin").toString()));
                    pads.insert(xml.attributes().value("pad").toString());
                }
            }
            QVERIFY(!xml.hasError());
            QCOMPARE(pins.size(), 2);
            QCOMPARE(pads, QSet<QString>({"1", "2"}));
        } else {
            const auto componentFile = [&](const QString& kind, const QString& file) {
                const QDir dir(destination + "/" + kind);  ///< 元素目录。
                const auto ids = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);  ///< 当前样本只能有一个同类元素。
                return ids.size() == 1 ? TestPaths::readBytes(dir.filePath(ids.first() + "/" + file + ".lp"))
                                       : QByteArray();
            };  ///< 从实际文件提取 UUID 及引用。
            const auto dev = componentFile("dev", "device");  ///< 设备到组件和封装的映射。
            const auto cmp = componentFile("cmp", "component");  ///< 信号与符号。
            const auto pkg = componentFile("pkg", "package");  ///< 封装焊盘。
            const auto sym = componentFile("sym", "symbol");  ///< 物理引脚。
            QVERIFY(dev.contains("PART_TEST") && pkg.contains("PKG_TEST") && sym.contains("SYM_TEST"));
            QVERIFY(pkg.contains(" ") && cmp.contains(" ") && sym.contains(" "));
            QVERIFY(dev.contains("(package " + pkg.split(' ').at(1)));
            QVERIFY(dev.contains("(component " + cmp.split(' ').at(1)));
            QVERIFY(cmp.contains("(symbol " + sym.split(' ').at(1)));
            const QRegularExpression refs(R"(\((pad|signal) ([0-9a-f-]{36}))");  ///< 查找设备里实际连接的编号。
            auto matches = refs.globalMatch(QString::fromUtf8(dev));  ///< 逐项校验引用完整性。
            QSet<QString> ids;  ///< 引脚关联必须是两个不同的信号和两个不同的焊盘。
            while (matches.hasNext()) {
                const auto match = matches.next();  ///< 当前物理或逻辑关联。
                ids.insert(match.captured(2));
                QVERIFY((match.captured(1) == "pad" ? pkg : cmp).contains(match.captured(0).toUtf8()));
            }
            QCOMPARE(ids.size(), 4);
            for (const auto& data : {sym, cmp}) {  // 引脚和器件信号共用同一套无冲突名称。
                QCOMPARE(data.count(R"((name "INPUT" )"), 1);
                QCOMPARE(data.count(R"((name "INPUT_2" )"), 1);
            }
            QVERIFY(writer->diagnostics().join(' ').contains("INPUT_2"));
            QVERIFY(sym.contains(R"((name "INPUT" ) (position 0.0 0.0 ))"));
            QVERIFY(sym.contains(R"((name "INPUT_2" ) (position 0.0 2.54 ))"));
            QVERIFY(writer->diagnostics().join(' ').contains("重叠"));
            auto nearby = simple.components;  ///< 不同来源坐标仅因栅格取整重合，不得当作同一位置展开。
            nearby.first().symbol.pins[1].position.ry() += 0.1;
            QVERIFY(!writer->exportComponentLibrary(nearby, "Near", root.filePath("Near.lplib")));
            QVERIFY(writer->diagnostics().join(' ').contains("栅格冲突"));
        }
    }
}

/**
 * @brief 为每个声明支持的输入→目标组合生成独立数据行。
 */
void TestFormatConversionMatrix::convertsInputToTarget_data() {
    QTest::addColumn<QString>("sourceName");
    QTest::addColumn<QString>("sourcePath");
    QTest::addColumn<int>("targetRaw");
    QTest::addColumn<bool>("expectSymbols");
    QTest::addColumn<bool>("expectFootprints");

    struct Sample {
        const char* name;
        QString path;
        bool symbols;
        bool footprints;
    };

    // fixtures：声明支持的输入样本（含 Altium SchLib）。
    const QList<Sample> fixtures = {
        {"kicad-symbol", TestPaths::goldenPath(QStringLiteral("kicad/golden_symbol_library.kicad_sym")), true, false},
        {"kicad-footprint", TestPaths::goldenPath(QStringLiteral("kicad/golden_footprint.kicad_mod")), false, true},
        {"cadstar", TestPaths::fixturePath(QStringLiteral("cadstar/Sample.lib")), true, true},
        {"pcad", TestPaths::fixturePath(QStringLiteral("pcad/Sample.pcb")), false, true},
        {"xpedition-symbol", TestPaths::fixturePath(QStringLiteral("xpedition/Sample.SYM.1")), true, false},
        {"xpedition-hkp", TestPaths::fixturePath(QStringLiteral("xpedition/Sample.CEL.HKP")), false, true},
    };
    // targets：互转目标格式。
    const QList<TargetEdaFormat> targets = {
        TargetEdaFormat::KiCad,
        TargetEdaFormat::Altium,
        TargetEdaFormat::Eagle,
        TargetEdaFormat::Pcad,
        TargetEdaFormat::Xpedition,
    };
    for (const Sample& sample : fixtures) {  // 当前输入样本。
        for (const TargetEdaFormat target : targets) {  // 当前目标格式。
            // rowName：数据行名称。
            const QByteArray rowName = QByteArray(sample.name) + "->" + QByteArray::number(static_cast<int>(target));
            QTest::newRow(rowName.constData()) << QString::fromLatin1(sample.name) << sample.path
                                               << static_cast<int>(target) << sample.symbols << sample.footprints;
        }
    }
}

/**
 * @brief 单个转换组合：符号与封装分别断言导出产物。
 */
void TestFormatConversionMatrix::convertsInputToTarget() {
    QFETCH(QString, sourceName);
    QFETCH(QString, sourcePath);
    QFETCH(int, targetRaw);
    QFETCH(bool, expectSymbols);
    QFETCH(bool, expectFootprints);

    QVERIFY2(QFileInfo::exists(sourcePath), qPrintable(sourceName + " fixture missing"));
    // result：导入结果。
    const LibraryImportFileResult result = m_service->importFile(sourcePath);
    QVERIFY2(result.hasExportableIr(), qPrintable(sourceName + " produced no IR"));
    QVERIFY2(!result.symbols.isEmpty() == expectSymbols, qPrintable(sourceName + " symbol presence mismatch"));
    QVERIFY2(!result.footprints.isEmpty() == expectFootprints, qPrintable(sourceName + " footprint presence mismatch"));

    const auto target = static_cast<TargetEdaFormat>(targetRaw);  ///< 当前目标格式。
    bool expectSymbolSuccess = false;  ///< 是否期望符号导出成功。
    bool expectFootprintSuccess = false;  ///< 是否期望封装导出成功。
    capabilityFor(expectSymbols, expectFootprints, target, expectSymbolSuccess, expectFootprintSuccess);

    // tempDir：本组合输出目录。
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    bool symbolExported = false;  ///< 符号导出是否成功且产物非空。
    bool footprintExported = false;  ///< 封装导出是否成功且产物非空。
    QString failureHint;  ///< 失败提示。
    QStringList symbolDiags;  ///< 符号导出器诊断。
    QStringList footprintDiags;  ///< 封装导出器诊断。

    if (expectSymbols) {
        auto symbolExporter = ExporterFactory::createSymbolExporter(target);  ///< 符号导出器。
        if (!symbolExporter) {
            failureHint = QStringLiteral("no symbol exporter");
        } else {
            const QString symbolPath =
                tempDir.filePath(QStringLiteral("MatrixLib") + symbolExtension(target));  ///< 符号输出路径。
            if (symbolExporter->exportSymbolLibrary(
                    result.symbols, QStringLiteral("MatrixLib"), symbolPath, false, false)) {
                symbolExported = hasNonEmptyOutput(symbolPath);
                if (!symbolExported)
                    failureHint = QStringLiteral("symbol output empty");
            } else {
                failureHint = QStringLiteral("symbol export failed");
            }
            symbolDiags = symbolExporter->diagnostics();
        }
    }
    if (expectFootprints) {
        auto footprintExporter = ExporterFactory::createFootprintExporter(target);  ///< 封装导出器。
        if (!footprintExporter) {
            if (failureHint.isEmpty())
                failureHint = QStringLiteral("no footprint exporter");
        } else {
            const QString footprintPath = tempDir.filePath(QStringLiteral("MatrixLib"));  ///< 封装输出路径。
            if (footprintExporter->exportFootprintLibrary(
                    result.footprints, QStringLiteral("MatrixLib"), footprintPath)) {
                footprintExported = hasNonEmptyOutput(footprintPath);
                if (!footprintExported && failureHint.isEmpty())
                    failureHint = QStringLiteral("footprint output empty");
            } else if (failureHint.isEmpty()) {
                failureHint = QStringLiteral("footprint export failed: ") +
                              footprintExporter->diagnostics().join(QLatin1Char(';'));
            }
            footprintDiags = footprintExporter->diagnostics();
        }
    }

    // 符号与封装分别断言，不得互相掩盖。
    if (expectSymbolSuccess) {
        QVERIFY2(symbolExported,
                 qPrintable(sourceName + "->" + QString::number(targetRaw) + " symbol failed: " + failureHint));
    }
    if (expectFootprintSuccess) {
        QVERIFY2(footprintExported,
                 qPrintable(sourceName + "->" + QString::number(targetRaw) + " footprint failed: " + failureHint));
    }
    // 非基线目标允许能力缺口，但失败必须留下诊断。
    if (expectSymbols && !expectSymbolSuccess && !symbolExported) {
        QVERIFY2(!symbolDiags.isEmpty(),
                 qPrintable(sourceName + "->" + QString::number(targetRaw) + " symbol failed without diagnostics"));
    }
    if (expectFootprints && !expectFootprintSuccess && !footprintExported) {
        QVERIFY2(!footprintDiags.isEmpty(),
                 qPrintable(sourceName + "->" + QString::number(targetRaw) + " footprint failed without diagnostics"));
    }
}

/**
 * @brief 验证全部注册目标格式均可创建符号导出入口（OrCAD 仅符号）。
 */
void TestFormatConversionMatrix::everyTargetHasSymbolExporter() {
    // formats：全部目标格式。
    const QList<TargetEdaFormat> formats = {
        TargetEdaFormat::KiCad,
        TargetEdaFormat::Altium,
        TargetEdaFormat::Xpedition,
        TargetEdaFormat::Allegro,
        TargetEdaFormat::Pads,
        TargetEdaFormat::Eagle,
        TargetEdaFormat::Pcad,
        TargetEdaFormat::Cadstar,
        TargetEdaFormat::Orcad,
        TargetEdaFormat::LibrePcb,
        TargetEdaFormat::Horizon,
    };
    for (const TargetEdaFormat format : formats) {  // 当前目标格式。
        QVERIFY2(ExporterFactory::createSymbolExporter(format) != nullptr,
                 qPrintable(QStringLiteral("missing symbol exporter for %1").arg(static_cast<int>(format))));
        if (format != TargetEdaFormat::Orcad) {
            QVERIFY2(ExporterFactory::createFootprintExporter(format) != nullptr,
                     qPrintable(QStringLiteral("missing footprint exporter for %1").arg(static_cast<int>(format))));
        }
    }
}

/**
 * @brief 验证三维能力按格式声明，且嵌入式目标只接受 STEP。
 */
void TestFormatConversionMatrix::declaresModel3DCapabilityPerFormat() {
    for (const auto& cap : targetCapabilities()) {  // 当前目标能力。
        QVERIFY2(cap.model3D || cap.id == QStringLiteral("orcad"), qPrintable(cap.id + " should declare model3D"));
        if (cap.embeddedModel) {
            QVERIFY2(cap.modelFormats.contains(QStringLiteral("step")),
                     qPrintable(cap.id + " embedded model requires step"));
            QVERIFY2(!cap.modelFormats.contains(QStringLiteral("wrl")),
                     qPrintable(cap.id + " embedded model must not advertise wrl"));
        } else if (cap.model3D) {
            QVERIFY2(!cap.modelFormats.isEmpty(), qPrintable(cap.id + " standalone model needs formats"));
        }
    }
}

QTEST_GUILESS_MAIN(TestFormatConversionMatrix)
#include "test_format_conversion_matrix.moc"
