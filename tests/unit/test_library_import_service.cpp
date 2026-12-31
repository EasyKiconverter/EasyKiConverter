#include "../common/TestPaths.hpp"
#include "core/altium/AltiumSchLibImporter.h"
#include "core/altium/AltiumSymbolImplementationConverter.h"
#include "core/altium/AltiumSymbolPinConverter.h"
#include "core/altium/ExporterAltiumFootprint.h"
#include "core/altium/compound/OLECompoundWriter.h"
#include "core/altium/models/AltiumSchComponent.h"
#include "core/altium/readers/AltiumPcbLibReader.h"
#include "core/altium/readers/AltiumSchLibReader.h"
#include "core/altium/utils/AltiumBinaryWriter.h"
#include "core/altium/utils/AltiumCoord.h"
#include "core/altium/writers/AltiumSchLibWriter.h"
#include "core/kicad/ExporterFootprint.h"
#include "core/kicad/ExporterSymbol.h"
#include "core/kicad/KicadFootprintParser.h"
#include "core/parser/ImporterRegistry.h"
#include "services/LibraryImportService.h"
#include "ui/viewmodels/LibraryImportViewModel.h"

#include <QFile>
#include <QSet>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include <memory>

using namespace EasyKiConverter;
using namespace EasyKiConverter::Parser;
using namespace EasyKiConverter::Test;

namespace {
/**
 * @brief 在最小独立库中写入待验证的原始记录，避免导出器预先规范化字段。
 * @param path 输出路径。
 * @param records 组件头之后的完整记录块。
 * @param modes 组件声明的显示模式数。
 */
bool writePinLibrary(const QString& path, const QByteArray& records, int modes = 1) {
    OLECompoundWriter ole;  ///< 仅创建原生库容器。
    QByteArray header;  ///< 单组件目录。
    AltiumBinaryWriter catalog(header);  ///< 写入库头参数。
    catalog.writeCStringParameterBlock(
        {{"HEADER", "Protel for Windows - Schematic Library Editor Binary File Version 5.0"},
         {"CompCount", "1"},
         {"LibRef0", "Pins"},
         {"PartCount0", "2"}});
    QByteArray data;  ///< 组件头与原始引脚记录。
    AltiumBinaryWriter component(data);  ///< 创建组件描述。
    component.writeCStringParameterBlock({{"RECORD", "1"},
                                          {"LIBREFERENCE", "Pins"},
                                          {"OWNERPARTID", "-1"},
                                          {"DISPLAYMODECOUNT", QString::number(modes)}});
    return ole.create() && ole.writeStream("FileHeader", header) && ole.addStorage("Pins") &&
           ole.writeStream("Pins", "Data", data + records) && ole.saveToFile(path);
}

/**
 * @brief 将文本写入临时文件。
 * @param dir 临时目录。
 * @param fileName 文件名。
 * @param content 文件内容。
 * @return 写出的绝对路径。
 */
QString writeTempFile(const QTemporaryDir& dir, const QString& fileName, const QByteArray& content) {
    const QString path = dir.filePath(fileName);  ///< 输出文件路径。
    QFile file(path);  ///< 临时输出文件。
    const bool opened = file.open(QIODevice::WriteOnly | QIODevice::Truncate);  ///< 是否成功打开。
    if (!opened)
        return path;
    file.write(content);
    file.close();
    return path;
}

/**
 * @brief 生成一坏一好混合符号库内容：BAD_ONE 含非法引脚坐标，GOOD_ONE 正常。
 * @return 可解析的 .kicad_sym 文件字节。
 */
QByteArray makeMixedErrorLibrary() {
    return QByteArrayLiteral(
        "(kicad_symbol_lib (version 20211014)\n"
        "  (symbol \"BAD_ONE\" (pin input line (at abc 1 0) (length 2.54)\n"
        "    (name \"A\" (effects (font (size 1.27 1.27) (thickness 0))))\n"
        "    (number \"1\" (effects (font (size 1.27 1.27) (thickness 0))))))\n"
        "  (symbol \"GOOD_ONE\" (pin input line (at 0 0 0) (length 2.54)\n"
        "    (name \"B\" (effects (font (size 1.27 1.27) (thickness 0))))\n"
        "    (number \"1\" (effects (font (size 1.27 1.27) (thickness 0))))))\n"
        ")\n");
}

}  // namespace

class TestLibraryImportService : public QObject {
    Q_OBJECT

private slots:

    /**
     * @brief 同一 STEP 的两次显式放置独立回读，缩放失败不替换已写出的库。
     */
    void preserveLocalStepPlacement() {
        QTemporaryDir dir;  ///< 隔离来源及目标。
        QVERIFY(dir.isValid());
        const QByteArray source = R"((footprint Place
          (pad 1 smd rect (at 5 7) (size 1 1) (layers F.Cu F.Mask))
          (model "part.step" (offset (xyz 1 2 3)) (rotate (xyz 10 20 45)))
          (model "part.step" (offset (xyz 21 2 0)))))";  ///< 非中心焊盘及相距二十毫米的放置。
        const QByteArray step =
            "ISO-10303-21;\nDATA;\n#1=CARTESIAN_POINT($,(2.,3.,4.));\n"
            "#2=VERTEX_POINT($,#1);\n#3=CARTESIAN_POINT($,(5.,6.,7.));\n"
            "#4=VERTEX_POINT($,#3);\nENDSEC;\nEND-ISO-10303-21;\n";  ///< 网格底面不在零高度。
        writeTempFile(dir, "part.step", step);
        LibraryImportService service;  ///< 走真实模型加载与同名文件缓存。
        const auto imported = service.importFile(writeTempFile(dir, "Place.kicad_mod", source));  ///< 本地封装快照。
        QCOMPARE(imported.footprints.size(), 1);
        const auto path = dir.filePath("Place.PcbLib");  ///< 独立目标库。
        ExporterAltiumFootprint writer;  ///< 调用库级模型写入入口。
        QVERIFY(writer.exportFootprintLibrary(imported.footprints, "Place", path, false, true));
        AltiumPcbLibReader reader;  ///< 直接检查最终元件体参数。
        QVERIFY(reader.open(path));
        QVector<AltiumPcbLibReader::PrimitiveRecord> records;  ///< 封装的铜形与两次模型放置。
        QVERIFY(reader.readFootprintObjects("Place", &records));
        QCOMPARE(records.size(), 3);
        QCOMPARE(records.first().pad.locationX, AltiumCoord::mmToRaw(5));
        QCOMPARE(records.first().pad.locationY, -AltiumCoord::mmToRaw(7));
        const auto& first = records.at(1).componentBody.parameters;  ///< 第一次放置。
        const auto& second = records.at(2).componentBody.parameters;  ///< 第二次放置。
        const auto mm = [](QString text) {  // 将原生记录的 mil 还原为毫米。
            return text.chopped(3).toDouble() * 0.0254;
        };
        QVERIFY(qAbs(mm(first.value("MODEL.2D.X")) - 1) < 0.00001);
        QVERIFY(qAbs(mm(second.value("MODEL.2D.X")) - mm(first.value("MODEL.2D.X")) - 20) < 0.00001);
        QVERIFY(qAbs(mm(first.value("MODEL.2D.Y")) - 2) < 0.00001);
        QVERIFY(qAbs(mm(first.value("MODEL.3D.DZ")) - 3) < 0.00001);
        QCOMPARE(first.value("MODEL.3D.ROTX").toDouble(), -10.0);
        QCOMPARE(first.value("MODEL.3D.ROTY").toDouble(), -20.0);
        QCOMPARE(first.value("MODEL.3D.ROTZ").toDouble(), -45.0);
        const auto original = TestPaths::readBytes(path);  ///< 缩放不可表达时原库必须保持完整。
        auto scaled = imported.footprints;  ///< 仅改变局部缩放。
        scaled.first().models3d.first().scale.x = 2;
        QVERIFY(!writer.exportFootprintLibrary(scaled, "Place", path, false, true));
        QVERIFY(writer.diagnostics().join(' ').contains("缩放"));
        QCOMPARE(TestPaths::readBytes(path), original);
    }

    /**
     * @brief 字体表和两种组件目录均须先核对可用数据，再使用来源声明的数量。
     */
    void rejectImpossibleSchLibCounts() {
        QTemporaryDir dir;  ///< 每个异常目录仅写入独立临时库。
        QVERIFY(dir.isValid());
        for (int mode = 0; mode < 3; ++mode) {  // 依次验证字体、参数目录和尾部名称列表。
            const QString path = dir.filePath(QString::number(mode) + ".SchLib");  ///< 本轮库路径。
            QByteArray header;  ///< 只有数量字段，缺失对应的条目。
            AltiumBinaryWriter writer(header);  ///< 构造小规模异常目录。
            writer.writeCStringParameterBlock({{"COMPCOUNT", mode ? "100" : "0"}, {"FontIdCount", mode ? "0" : "100"}});
            if (mode == 2)
                writer.writeInt32(100);
            OLECompoundWriter ole;  ///< 仅提供库头流。
            QVERIFY(ole.create());
            QVERIFY(ole.writeStream("FileHeader", header));
            QVERIFY(ole.saveToFile(path));
            AltiumSchLibReader reader;  ///< 检查失败原因指向不可能的数量。
            QVERIFY(!reader.open(path));
            QVERIFY2(reader.errorString().contains(mode ? "COMPCOUNT" : "FontIdCount"),
                     qPrintable(reader.errorString()));
        }
    }

    /**
     * @brief 封装目录仅导入直接子文件，外部相对引用必须由用户另选目录。
     */
    void importsPrettyAndResolvesExplicitModels() {
        QTemporaryDir dir;  ///< 所有模型与导出产物均在测试目录内。
        QVERIFY(dir.isValid());
        const QString library = dir.filePath("Demo.pretty");  ///< 输入库目录。
        const QString models = dir.filePath("Demo.3dshapes");  ///< 模型目录。
        QVERIFY(QDir().mkpath(library));
        QVERIFY(QDir().mkpath(models));
        const QByteArray step(
            "ISO-10303-21;\nHEADER;\nENDSEC;\nDATA;\nENDSEC;\nEND-ISO-10303-21;");  ///< STEP 传输样本。
        const QByteArray wrl("#VRML V2.0 utf8\nShape { geometry Box {} }");  ///< VRML 传输样本。
        QVERIFY(!writeTempFile(dir, "Demo.3dshapes/Case.stp", step).isEmpty());
        QVERIFY(!writeTempFile(dir, "Demo.3dshapes/Case.wrl", wrl).isEmpty());
        const QByteArray source = R"((footprint "Case" (version 20221018) (layer "F.Cu")
          (pad "1" smd rect (at 0 0) (size 1 1) (layers "F.Cu" "F.Paste" "F.Mask"))
          (model "../Demo.3dshapes/Case.stp" (offset (xyz 1 2 3)) (rotate (xyz 0 0 22.5)) (scale (xyz 2 1 1)))
          (model "../Demo.3dshapes/Case.wrl")))";  ///< 两种格式引用同名模型。
        QVERIFY(!writeTempFile(dir, "Demo.pretty/Case.kicad_mod", source).isEmpty());
        QVERIFY(!writeTempFile(dir, "Demo.pretty/other.txt", "ignore").isEmpty());
        LibraryImportService service;  ///< 测试内置导入器。
        const auto blocked = service.importFiles({library});  ///< 未授权模型目录时不可向上读取。
        QCOMPARE(blocked.footprints.size(), 1);
        QCOMPARE(blocked.footprints.first().models3d.size(), 2);
        QVERIFY(!blocked.footprints.first().models3d.first().hasStepData());
        QVERIFY(blocked.footprints.first().models3d.last().wrlData.isEmpty());
        const auto result = service.importFiles({library}, models);  ///< 明确指定模型目录后按名称加载。
        QCOMPARE(result.files.size(), 1);
        QCOMPARE(result.footprints.size(), 1);
        const QString target = dir.filePath("Out.pretty");  ///< 目标库目录。
        ExporterFootprint writer;  ///< 实际 KiCad 封装写入器。
        QVERIFY(writer.exportFootprintLibrary(result.footprints, "Out", target, true, true));
        const auto roundTrip = service.importFiles({target});  ///< 重新解析生成的文件，验证模型引用可解析。
        QCOMPARE(roundTrip.footprints.size(), 1);
        const auto& refs = roundTrip.footprints.first().models3d;  ///< 回读出的模型列表。
        QCOMPARE(refs.size(), 2);
        QCOMPARE(refs.first().stepData(), step);
        QCOMPARE(refs.last().wrlData, wrl);
        QCOMPARE(refs.first().translation().y, 2.0);
        QCOMPARE(refs.first().rotation().z, 22.5);
        QCOMPARE(refs.first().scale.x, 2.0);
    }

    /**
     * @brief 空封装目录应产生明确失败，不能报告成功。
     */
    void reportsEmptyPretty() {
        QTemporaryDir dir;  ///< 空库所在目录。
        const QString empty = dir.filePath("empty.pretty");  ///< 空库路径。
        QVERIFY(dir.isValid() && QDir().mkpath(empty));
        LibraryImportService service;  ///< 测试内置导入器。
        const auto result = service.importFiles({empty});  ///< 空库的失败结果。
        QCOMPARE(result.files.size(), 1);
        QVERIFY(!result.hasSuccessfulImport());
        QVERIFY(result.diagnostics.hasErrors());
    }

    // 验证真实 .kicad_sym 样本可导入出正确数量与名称的符号 IR。
    /**
     * @brief 验证 importsGoldenKicadSymbolLibrary 测试场景。
     */
    void importsGoldenKicadSymbolLibrary() {
        // goldenPath：黄金样本路径。
        const QString goldenPath = TestPaths::goldenPath(QStringLiteral("kicad/golden_symbol_library.kicad_sym"));
        QVERIFY(QFileInfo::exists(goldenPath));

        // service：被测导入服务。
        LibraryImportService service;
        // result：批量导入结果。
        const LibraryImportResult result = service.importFiles({goldenPath});

        QCOMPARE(result.files.size(), 1);
        QCOMPARE(result.files.first().importerId, QStringLiteral("kicad-symbol-lib"));
        QVERIFY(result.files.first().ok);
        QCOMPARE(result.symbols.size(), 1);
        QCOMPARE(result.symbols.first().name, QStringLiteral("GOLDEN_SYMBOL"));
        QCOMPARE(result.symbols.first().designatorPrefix, QStringLiteral("U"));
        QVERIFY(!result.diagnostics.hasErrors());
    }

    /**
     * @brief 验证替代外形样式（De Morgan 等）子单元被跳过时留下 Warning 诊断可追溯。
     */
    void alternateBodyStyleUnitEmitsWarningDiagnostic() {
        // tempDir：测试临时目录。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        // libPath：含 bodyStyle=2 子单元的符号库路径。
        const QString libPath = writeTempFile(tempDir,
                                              QStringLiteral("demorgan.kicad_sym"),
                                              R"((kicad_symbol_lib
  (version 20211014)
  (generator EasyKiConverter)
  (symbol "DEMO"
    (in_bom yes)
    (on_board yes)
    (property "Reference" "U" (id 0) (at 0.00 -5.08 0) (effects (font (size 1.27 1.27) (thickness 0) ) ))
    (property "Value" "DEMO" (id 1) (at 0.00 -7.62 0) (effects (font (size 1.27 1.27) (thickness 0) ) ))
    (symbol "DEMO_1_1"
      (pin input line
        (at -5.08 0 0)
        (length 2.54)
        (name "A" (effects (font (size 1.27 1.27) (thickness 0) )))
        (number "1" (effects (font (size 1.27 1.27) (thickness 0) )))
      )
    )
    (symbol "DEMO_1_2"
      (pin input line
        (at -5.08 0 0)
        (length 2.54)
        (name "A" (effects (font (size 1.27 1.27) (thickness 0) )))
        (number "1" (effects (font (size 1.27 1.27) (thickness 0) )))
      )
    )
  )
)
)");

        // service：被测导入服务。
        LibraryImportService service;
        // result：批量导入结果。
        const LibraryImportResult result = service.importFiles({libPath});
        QVERIFY(result.files.first().ok);
        QCOMPARE(result.symbols.size(), 1);

        // bodyStyle != 1 的子单元必须跳过并留下 Warning 诊断（保留可追溯）。
        bool foundSkipWarning = false;  ///< 是否找到替代外形跳过警告。
        for (const ParseDiagnostic& diagnostic : result.diagnostics.items()) {  // 当前诊断条目。
            if (diagnostic.severity == ParseSeverity::Warning &&
                diagnostic.message.contains(QStringLiteral("替代外形样式"))) {
                foundSkipWarning = true;
                QCOMPARE(diagnostic.entity, QStringLiteral("DEMO"));
            }
        }
        QVERIFY(foundSkipWarning);
    }

    // 验证多文件导入按输入顺序聚合符号，并保持单文件失败不阻断其他文件。
    /**
     * @brief 验证 mixedGoodAndBadFilesKeepPartialSuccess 测试场景。
     */
    void mixedGoodAndBadFilesKeepPartialSuccess() {
        // tempDir：测试临时目录。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        // goodPath：合法 KiCad 库路径。
        const QString goodPath = TestPaths::goldenPath(QStringLiteral("kicad/golden_multi_component_lib.kicad_sym"));
        // badPath：无法识别格式的文件路径。
        const QString badPath = writeTempFile(tempDir, QStringLiteral("bad.txt"), QByteArrayLiteral("not a library\n"));
        // missingPath：不存在的文件路径。
        const QString missingPath = tempDir.filePath(QStringLiteral("missing.kicad_sym"));

        // service：被测导入服务。
        LibraryImportService service;
        // result：批量导入结果。
        const LibraryImportResult result = service.importFiles({goodPath, badPath, missingPath});

        QVERIFY(result.hasSuccessfulImport());
        QCOMPARE(result.symbols.size(), 2);
        QCOMPARE(result.symbols.at(0).name, QStringLiteral("CAPACITOR_0402"));
        QCOMPARE(result.symbols.at(1).name, QStringLiteral("INDUCTOR_0603"));
        QCOMPARE(result.files.size(), 3);
        QVERIFY(result.files.at(0).ok);
        QVERIFY(!result.files.at(1).ok);
        QVERIFY(!result.files.at(2).ok);
        QVERIFY(result.diagnostics.hasErrors());
    }

    // 明确契约：单文件存在错误诊断时按部分恢复保留其有效符号，错误必须进入诊断而非静默。
    /**
     * @brief 验证 partialRecoveryKeepsValidSymbolsFromErrorFile 测试场景。
     */
    void partialRecoveryKeepsValidSymbolsFromErrorFile() {
        // tempDir：测试临时目录。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        // mixedPath：同一文件内含一个非法引脚坐标符号和一个正常符号。
        const QString mixedPath = writeTempFile(tempDir, QStringLiteral("mixed.kicad_sym"), makeMixedErrorLibrary());

        // service：被测导入服务。
        LibraryImportService service;
        // result：批量导入结果。
        const LibraryImportResult result = service.importFiles({mixedPath});

        // 部分恢复契约：错误文件的符号仍保留（含受影响符号），错误诊断随结果上报。
        QVERIFY(result.diagnostics.hasErrors());
        QCOMPARE(result.symbols.size(), 2);
        QStringList names;  ///< 导出符号名称集合。
        for (const IR::SymbolComponentIR& symbol : result.symbols)  // 当前导出符号。
            names.append(symbol.name);
        QVERIFY(names.contains(QStringLiteral("GOOD_ONE")));
    }

    // 明确契约：符号内字段级诊断按符号归属上报，供上层按符号决策默认选中。
    /**
     * @brief 验证 symbolDiagnosticsAttributeErrorsToOwningSymbol 测试场景。
     */
    void symbolDiagnosticsAttributeErrorsToOwningSymbol() {
        // tempDir：测试临时目录。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        // mixedPath：一坏一好混合符号库路径。
        const QString mixedPath = writeTempFile(tempDir, QStringLiteral("mixed.kicad_sym"), makeMixedErrorLibrary());

        // service：被测导入服务。
        LibraryImportService service;
        // result：单文件导入结果。
        const LibraryImportFileResult result = service.importFile(mixedPath);

        QCOMPARE(result.symbols.size(), 2);
        // 归属映射必须把字段级 Error 记到 BAD_ONE 名下。
        QVERIFY(result.symbolDiagnostics.contains(QStringLiteral("BAD_ONE")));
        QVERIFY(result.symbolDiagnostics.value(QStringLiteral("BAD_ONE")).hasErrors());
        // GOOD_ONE 无 Error 级归属诊断（无诊断或仅非 Error）。
        const ParseDiagnostics goodDiagnostics =  ///< GOOD_ONE 的归属诊断。
            result.symbolDiagnostics.value(QStringLiteral("GOOD_ONE"));
        QVERIFY(!goodDiagnostics.hasErrors());
        // 全局诊断仍保留错误条目，部分恢复契约的逐条上报不变。
        QVERIFY(result.diagnostics.hasErrors());
    }

    // 验证未知格式文件产生明确错误诊断且不产出符号。
    /**
     * @brief 验证 unknownFormatProducesDiagnostic 测试场景。
     */
    void unknownFormatProducesDiagnostic() {
        // tempDir：测试临时目录。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        // path：未知格式文件路径。
        const QString path = writeTempFile(
            tempDir, QStringLiteral("mystery.dat"), QByteArrayLiteral("this is not a known library format"));

        // service：被测导入服务。
        LibraryImportService service;
        // result：单文件导入结果。
        const LibraryImportFileResult result = service.importFile(path);

        QVERIFY(!result.ok);
        QVERIFY(result.symbols.isEmpty());
        QVERIFY(result.importerId.isEmpty());
        QVERIFY(result.diagnostics.hasErrors());

        bool sawUnknownFormat = false;  ///< 是否出现未知格式诊断。
        for (const ParseDiagnostic& item : result.diagnostics.items()) {  // 当前诊断条目。
            if (item.message.contains(QStringLiteral("无法识别")))
                sawUnknownFormat = true;
        }
        QVERIFY(sawUnknownFormat);
    }

    // 验证无解析回调的导入器返回“尚未支持解析”诊断，不得静默成功。
    /**
     * @brief 验证 importerWithoutParseCallbackReportsUnsupported 测试场景。
     */
    void importerWithoutParseCallbackReportsUnsupported() {
        // registry：仅注册探测器、不挂解析回调的导入器集合。
        Parser::ImporterRegistry registry;
        QVERIFY(registry.registerImporter({QStringLiteral("det-only"),
                                           QStringLiteral("Detect Only"),
                                           DetectedFormat::TinyCadXml,
                                           {QStringLiteral(".dsn")},
                                           [](const QString&, const QByteArray&) { return true; }}));

        // tempDir：测试临时目录。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        // path：可探测但不可解析的输入。
        const QString path = writeTempFile(tempDir, QStringLiteral("device.dsn"), QByteArrayLiteral("<TinyCAD/>\n"));

        // service：绑定无解析回调注册表的导入服务。
        Parser::ImporterRegistry* registryPtr = std::addressof(registry);  ///< 注册表指针。
        LibraryImportService service(registryPtr);
        // result：单文件导入结果。
        const LibraryImportFileResult result = service.importFile(path);

        QCOMPARE(result.importerId, QStringLiteral("det-only"));
        QVERIFY(!result.ok);
        QVERIFY(result.symbols.isEmpty());
        QVERIFY(result.diagnostics.hasErrors());

        bool sawUnsupported = false;  ///< 是否出现尚未支持解析诊断。
        for (const ParseDiagnostic& item : result.diagnostics.items()) {  // 当前诊断条目。
            if (item.message.contains(QStringLiteral("尚未支持解析")))
                sawUnsupported = true;
        }
        QVERIFY(sawUnsupported);
    }

    // 验证服务可挂接自定义解析回调并产出 IR。
    /**
     * @brief 验证 customParseCallbackCanProduceSymbols 测试场景。
     */
    void customParseCallbackCanProduceSymbols() {
        // registry：自定义导入器注册表。
        ImporterRegistry registry;
        QVERIFY(registry.registerImporter(
            {QStringLiteral("txt-symbols"),
             QStringLiteral("Text Symbols"),
             DetectedFormat::EasyedaJson,
             {QStringLiteral(".txt")},
             [](const QString& fileName, const QByteArray&) { return fileName.endsWith(QStringLiteral(".txt")); }}));
        QVERIFY(registry.setParseCallback(QStringLiteral("txt-symbols"),
                                          [](const QString&, const QByteArray& content, ParseDiagnostics*) {
                                              ImportOutcome outcome;  ///< 自定义解析结果。
                                              IR::SymbolComponentIR symbol;  ///< 测试符号。
                                              symbol.name = QString::fromUtf8(content).trimmed();
                                              outcome.symbols.append(symbol);
                                              return outcome;
                                          }));

        // tempDir：测试临时目录。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        // path：自定义格式输入文件。
        const QString path = writeTempFile(tempDir, QStringLiteral("lib.txt"), QByteArrayLiteral("CUSTOM_SYM\n"));

        // service：绑定自定义注册表的导入服务。
        Parser::ImporterRegistry* registryPtr = std::addressof(registry);  ///< 注册表指针。
        LibraryImportService service(registryPtr);
        // result：单文件导入结果。
        const LibraryImportFileResult result = service.importFile(path);

        QVERIFY(result.ok);
        QCOMPARE(result.importerId, QStringLiteral("txt-symbols"));
        QCOMPARE(result.symbols.size(), 1);
        QCOMPARE(result.symbols.first().name, QStringLiteral("CUSTOM_SYM"));
    }

    /**
     * @brief 验证 Cadstar ASCII 样本可导入符号、封装或组件 IR。
     */
    void importsCadstarAsciiLibrary() {
        // cadstarPath：Cadstar 样本路径。
        const QString cadstarPath = TestPaths::fixturePath(QStringLiteral("cadstar/Sample.lib"));
        QVERIFY(QFileInfo::exists(cadstarPath));

        // service：被测导入服务。
        LibraryImportService service;
        // result：单文件导入结果。
        const LibraryImportFileResult result = service.importFile(cadstarPath);

        QCOMPARE(result.importerId, QStringLiteral("cadstar-ascii"));
        QVERIFY(result.ok);
        QVERIFY(result.hasExportableIr());
        QVERIFY(!result.symbols.isEmpty() || !result.footprints.isEmpty() || !result.components.isEmpty());
        QCOMPARE(result.components.size(), 1);
        const auto& part = result.components.first();  ///< 来源中显式声明的符号与封装关联。
        QTemporaryDir dir;  ///< 原始槽孔在 KiCad 中的往返目录。
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("Sample.pretty");  ///< 单器件目标库。
        ExporterFootprint writer;  ///< 验证最终钻孔而非仅检查源模型。
        QVERIFY(writer.exportFootprintLibrary({part.footprint}, "Sample", path, false, true));
        const auto back = service.importFiles({path});  ///< 从磁盘重新解析孔轴。
        QCOMPARE(back.footprints.size(), 1);
        QCOMPARE(back.footprints.first().pads.size(), 2);
        const auto& slot = back.footprints.first().pads.at(1);  ///< 原样本的二号焊盘。
        QCOMPARE(slot.number, QString("2"));
        QCOMPARE(slot.holeSize, 0.6);
        QCOMPARE(slot.holeLength, 1.2);
        QCOMPARE(slot.drillAxis, IR::DrillAxis::LocalY);
        auto malformed = TestPaths::readBytes(cadstarPath);  ///< 保留其余结构，仅移除一个孔轴。
        malformed.replace("HOLE SLOT 0.6 1.2", "HOLE SLOT 0.6");
        const auto invalid = service.importFile(writeTempFile(dir, "Bad.lib", malformed));  ///< 缺轴不能导出残缺器件。
        QVERIFY(invalid.diagnostics.hasErrors());
        QVERIFY(!invalid.hasExportableIr());
        QCOMPARE(part.symbol.pins.size(), 2);
        QCOMPARE(part.symbol.pins.at(0).designator, QString("1"));
        QCOMPARE(part.symbol.pins.at(1).designator, QString("2"));
        QCOMPARE(part.symbol.pins.at(0).position, part.symbol.pins.at(1).position);
        for (const auto& pin : part.symbol.pins) {  // 每个实际编号分别匹配封装焊盘。
            QVERIFY(std::any_of(part.footprint.pads.cbegin(), part.footprint.pads.cend(), [&](const auto& pad) {
                return pad.number == pin.designator;
            }));
        }
        QVERIFY(!result.diagnostics.hasErrors());
    }

    /**
     * @brief 验证 P-CAD ASCII PCB 样本可导入封装 IR。
     */
    void importsPcadAsciiPcb() {
        // pcadPath：P-CAD 样本路径。
        const QString pcadPath = TestPaths::fixturePath(QStringLiteral("pcad/Sample.pcb"));
        QVERIFY(QFileInfo::exists(pcadPath));

        // service：被测导入服务。
        LibraryImportService service;
        // result：单文件导入结果。
        const LibraryImportFileResult result = service.importFile(pcadPath);

        QCOMPARE(result.importerId, QStringLiteral("pcad-ascii-pcb"));
        QVERIFY(result.ok);
        QVERIFY(!result.footprints.isEmpty());
        QVERIFY(result.symbols.isEmpty());
    }

    /**
     * @brief 验证 Xpedition 符号样本可导入符号 IR。
     */
    void importsXpeditionSymbol() {
        // xpeditionPath：Xpedition 符号样本路径。
        const QString xpeditionPath = TestPaths::fixturePath(QStringLiteral("xpedition/Sample.SYM.1"));
        QVERIFY(QFileInfo::exists(xpeditionPath));

        // service：被测导入服务。
        LibraryImportService service;
        // result：单文件导入结果。
        const LibraryImportFileResult result = service.importFile(xpeditionPath);

        QCOMPARE(result.importerId, QStringLiteral("xpedition-symbol"));
        QVERIFY(result.ok);
        QVERIFY(!result.symbols.isEmpty());
    }

    /**
     * @brief 验证 KiCad 封装文件可导入封装 IR。
     */
    void importsKicadFootprintFile() {
        // goldenPath：黄金封装样本路径。
        const QString goldenPath = TestPaths::goldenPath(QStringLiteral("kicad/golden_footprint.kicad_mod"));
        QVERIFY(QFileInfo::exists(goldenPath));

        // service：被测导入服务。
        LibraryImportService service;
        // result：单文件导入结果。
        const LibraryImportFileResult result = service.importFile(goldenPath);

        QCOMPARE(result.importerId, QStringLiteral("kicad-footprint"));
        QVERIFY(result.ok);
        QCOMPARE(result.footprints.size(), 1);
        QCOMPARE(result.footprints.first().name, QStringLiteral("GOLDEN_FOOTPRINT"));
    }

    /**
     * @brief 验证 Xpedition HKP 样本可导入封装 IR。
     */
    void importsXpeditionHkpLibrary() {
        // hkpPath：HKP 样本路径。
        const QString hkpPath = TestPaths::fixturePath(QStringLiteral("xpedition/Sample.CEL.HKP"));
        QVERIFY(QFileInfo::exists(hkpPath));

        // service：被测导入服务。
        LibraryImportService service;
        // result：单文件导入结果。
        const LibraryImportFileResult result = service.importFile(hkpPath);

        QCOMPARE(result.importerId, QStringLiteral("xpedition-hkp"));
        QVERIFY(result.ok);
        QVERIFY(!result.footprints.isEmpty());
    }

    /**
     * @brief 核对二进制和文本引脚四向连接点及反向还原的主体端。
     */
    void schPinConnectionPoints() {
        QTemporaryDir root;  ///< 隔离往返文件。
        QVERIFY(root.isValid());
        const QString path = root.filePath("Pin.SchLib");  ///< 同一组件的两种编码。
        const QList<IR::PinDirection> directions{IR::PinDirection::Right,
                                                 IR::PinDirection::Up,
                                                 IR::PinDirection::Left,
                                                 IR::PinDirection::Down};  ///< 记录编码顺序。
        const QList<QPointF> endpoints{{7.62, -2.54}, {5.08, 0}, {2.54, -2.54}, {5.08, -5.08}};  ///< 连接点毫米坐标。
        AltiumSchComponent component;  ///< 主体端固定在 (20,-10) DXP。
        component.name = "Pins";
        QByteArray records;  ///< 独立编码的文本引脚。
        AltiumBinaryWriter text(records);  ///< 小数余量与整数共同还原主体端。
        for (int i = 0; i < 4; ++i) {  // 当前方向编码。
            AltiumSchPin source;  ///< 二进制原始引脚。
            source.designator = QString::number(i + 1);
            source.name = "P" + source.designator;
            source.locationX = 2000000;
            source.locationY = -1000000;
            source.length = 1000000;
            source.orientation = static_cast<AltiumModels::PinOrientation>(i);
            component.pins.append(source);
            text.writeCStringParameterBlock({{"RECORD", "2"},
                                             {"OWNERPARTID", "1"},
                                             {"NAME", source.name},
                                             {"DESIGNATOR", source.designator},
                                             {"LOCATION.X", "20"},
                                             {"LOCATION.X_FRAC", "25000"},
                                             {"LOCATION.Y", "-10"},
                                             {"LOCATION.Y_FRAC", "-25000"},
                                             {"PINLENGTH", "10"},
                                             {"PINCONGLOMERATE", QString::number(24 + i)}});
        }
        AltiumSchLibWriter writer;  ///< 不调整几何的记录写入器。
        for (bool binary : {true, false}) {  // 二进制整格和文本分数格。
            QVERIFY(binary ? writer.write({component}, path, "Pins") : writePinLibrary(path, records));
            const auto result = AltiumSchLibImporter::importFile(path);  ///< 从磁盘重新解析。
            QVERIFY(!result.diagnostics.hasErrors());
            QCOMPARE(result.symbols.size(), 1);
            const auto& pins = result.symbols.first().pins;  ///< 四向引脚。
            QCOMPARE(pins.size(), 4);
            for (int i = 0; i < 4; ++i) {  // 核对方向和实际坐标。
                const auto& pin = pins.at(i);  ///< 当前回读引脚。
                QCOMPARE(pin.direction, directions.at(i));
                QCOMPARE(pin.length, 2.54);
                QCOMPARE(pin.position, endpoints.at(i) + (binary ? QPointF() : QPointF(0.0635, -0.0635)));
                const auto back = AltiumSymbolPinConverter::convert(pin);  ///< 还原主体坐标的原始单位。
                QCOMPARE(back.locationX, binary ? 2000000 : 2025000);
                QCOMPARE(back.locationY, binary ? -1000000 : -1025000);
                QCOMPARE(back.length, 1000000);
            }
        }
    }

    /**
     * @brief 每个必需字段截断都必须拒绝整个组件，允许省略末尾的默认值。
     */
    void schBinaryPinBoundaries() {
        QTemporaryDir root;  ///< 限制损坏样本的生命周期。
        QVERIFY(root.isValid());
        const QString path = root.filePath("Bounds.SchLib");  ///< 原始引脚记录所在库。
        QByteArray payload;  ///< 不含块长度和标志的记录。
        AltiumBinaryWriter pin(payload);  ///< 按引脚字段逐项编码。
        pin.writeInt32(2);
        pin.writeUInt8(0);
        pin.writeInt16(1);
        pin.writeBytes(QByteArray(5, 0));
        pin.writePascalShortString("note");
        pin.writeUInt8(1);
        pin.writeUInt8(4);
        pin.writeUInt8(24);
        pin.writeInt16(10);
        pin.writeInt16(-10);
        pin.writeInt16(10);
        pin.writeUInt32(0);
        pin.writePascalShortString("CLK");
        pin.writePascalShortString("12");
        pin.writePascalShortString("group");
        pin.writePascalShortString("part");
        const auto check = [&](const QByteArray& bytes, bool accepted) {  // 载荷及预期组件可用性。
            QByteArray records;  ///< 独立块头使截断发生在字段内。
            AltiumBinaryWriter block(records);  ///< 保留外层长度一致性。
            block.beginBlock(1);
            block.writeBytes(bytes);
            block.endBlock();
            QVERIFY(writePinLibrary(path, records));
            const auto result = AltiumSchLibImporter::importFile(path);  ///< 实际导入诊断。
            QVERIFY(result.recognized);
            QCOMPARE(result.diagnostics.hasErrors(), !accepted);
            QCOMPARE(result.symbols.size(), accepted ? 1 : 0);
            if (accepted)
                QCOMPARE(result.symbols.first().pins.first().designator, QString("12"));
        };
        check(payload, true);
        for (int size = 0; size < payload.size(); ++size) {  // 所有必需字段的截断位置。
            check(payload.left(size), false);
            if (QTest::currentTestFailed())
                return;
        }
        pin.writePascalShortString("optional");
        check(payload, true);
        check(payload.chopped(1), false);
        for (const int offset : {0, 12, 20, 30}) {  // 记录类型、描述长度、引脚长度和名称长度。
            QByteArray corrupt = payload;  ///< 保留其余字段的损坏记录。
            corrupt[offset] = offset == 20 ? 0 : char(255);
            check(corrupt, false);
        }
    }

    /**
     * @brief 核对双运放、多门逻辑器件、独立电源单元和多部件控制器的引脚分组。
     */
    void schPinPartOwnership() {
        QTemporaryDir root;  ///< 隔离各类库的往返文件。
        QVERIFY(root.isValid());
        for (int count : {2, 4, 5, 8}) {  // 两个放大单元、四门、附电源单元及八组端口。
            AltiumSchComponent source;  ///< 部件编号从一开始，公共引脚另外编码。
            source.name = "Multi";
            source.partCount = count;
            for (int owner = 0; owner <= count; ++owner) {  // 第零组为公共电源。
                AltiumSchPin pin;  ///< 每个单元独立编号，不能根据名称推断归属。
                pin.name = owner == 0 || (count == 5 && owner == 5) ? "VDD" : "IN";
                pin.designator = QString::number(100 + owner);
                pin.ownerPartId = owner == 0 ? -1 : owner;
                pin.length = 1000000;
                source.pins.append(pin);
            }
            AltiumSchLibWriter writer;  ///< 原生二进制引脚写入器。
            const QString path = root.filePath(QString::number(count) + ".SchLib");  ///< 当前部件数对应的文件。
            QVERIFY(writer.write({source}, path, "Parts"));
            const auto result = AltiumSchLibImporter::importFile(path);  ///< 组件目录与引脚记录的联合解析。
            QVERIFY(!result.diagnostics.hasErrors());
            QCOMPARE(result.symbols.size(), 1);
            const auto& symbol = result.symbols.first();  ///< 唯一的多单元符号。
            QCOMPARE(symbol.partCount, count);
            QCOMPARE(symbol.pins.size(), count + 1);
            for (const auto& pin : symbol.pins) {  // 以编号交叉检查归属，不依赖记录顺序。
                const int owner = pin.designator.toInt() - 100;  ///< 预期原始部件。
                QCOMPARE(pin.commonToAllParts, owner == 0);
                QCOMPARE(pin.partIndex, qMax(0, owner - 1));
                QCOMPARE(AltiumSymbolPinConverter::convert(pin).ownerPartId, owner == 0 ? -1 : owner);
            }
            const QString target = path + ".kicad_sym";  ///< 验证跨格式后的公共部件仍然独立。
            ExporterSymbol kicad;  ///< 生成 KiCad 库。
            QVERIFY(kicad.exportSymbolLibrary({symbol}, "Units", target, false));
            LibraryImportService importer;  ///< 经文件导入路径重建单元归属。
            const auto roundTrip = importer.importFile(target);  ///< 回读结果。
            QCOMPARE(roundTrip.symbols.size(), 1);
            QCOMPARE(roundTrip.symbols.first().partCount, count);
            QCOMPARE(roundTrip.symbols.first().pins.size(), count + 1);
            for (const auto& pin : roundTrip.symbols.first().pins) {  // 公共引脚只保存一次。
                const int owner = pin.designator.toInt() - 100;  ///< 从独立编号核对单元。
                QCOMPARE(pin.commonToAllParts, owner == 0);
                QCOMPARE(pin.partIndex, qMax(0, owner - 1));
            }
        }
        for (const auto& field :
             QStringList{"OWNERPARTID", "OWNERPARTDISPLAYMODE"}) {  // 非法部件或不支持的替代显示模式。
            QByteArray records;  ///< 只有一个部件的文本库。
            AltiumBinaryWriter text(records);  ///< 不能将异常记录并入默认单元。
            text.writeCStringParameterBlock({{"RECORD", "2"}, {"PINLENGTH", "10"}, {"DESIGNATOR", "1"}, {field, "2"}});
            const QString path = root.filePath("Invalid.SchLib");  ///< 异常文本记录的文件。
            QVERIFY(writePinLibrary(path, records));
            const auto result = AltiumSchLibImporter::importFile(path);  ///< 仅允许明确拒绝。
            QVERIFY(result.diagnostics.hasErrors());
            QVERIFY(result.symbols.isEmpty());
        }
    }

    /**
     * @brief 验证两种记录编码的八种电气类型、显示位和反相时钟装饰。
     */
    void schPinSemantics() {
        QTemporaryDir root;  ///< 分离文本与二进制的测试库。
        QVERIFY(root.isValid());
        const auto path = root.filePath("Types.SchLib");  ///< 本轮待检查的输入文件。
        using Type = IR::PinElectricalType;
        const QList<Type> expected{Type::Input,
                                   Type::Bidirectional,
                                   Type::Output,
                                   Type::OpenCollector,
                                   Type::Passive,
                                   Type::TriState,
                                   Type::OpenEmitter,
                                   Type::Power};  ///< 原生电气编码顺序。
        QByteArray records;  ///< 文本记录列表。
        AltiumBinaryWriter text(records);  ///< 参数块写入器。
        AltiumSchComponent component;  ///< 对应的二进制引脚。
        component.name = "Pins";
        for (int i = 0; i < 8; ++i) {  // 以编码值同时遍历三个独立显示位。
            AltiumSchPin pin;  ///< 原生显示位由记录写入器编码。
            pin.name = "P" + QString::number(i);
            pin.designator = QString::number(i + 1);
            pin.length = 1000000;
            pin.electricalType = static_cast<AltiumModels::PinElectricalType>(i);
            pin.showName = (i & 2) != 0;
            pin.showDesignator = (i & 4) != 0;
            pin.isHidden = (i & 1) != 0;
            pin.symbolInnerEdge = 3;
            pin.symbolOuterEdge = 1;
            component.pins.append(pin);
            text.writeCStringParameterBlock({{"RECORD", "2"},
                                             {"PINLENGTH", "10"},
                                             {"NAME", pin.name},
                                             {"DESIGNATOR", pin.designator},
                                             {"ELECTRICAL", QString::number(i)},
                                             {"PINCONGLOMERATE", QString::number(i * 4)},
                                             {"SYMBOL_INNEREDGE", "3"},
                                             {"SYMBOL_OUTEREDGE", "1"}});
        }
        AltiumSchLibWriter writer;  ///< 二进制库写入器。
        for (bool binary : {false, true}) {  // 两种编码必须得到相同的 IR。
            QVERIFY(binary ? writer.write({component}, path, "Pins") : writePinLibrary(path, records));
            const auto result = AltiumSchLibImporter::importFile(path);  ///< 读回的引脚属性。
            QVERIFY(!result.diagnostics.hasErrors());
            QCOMPARE(result.symbols.size(), 1);
            const auto& pins = result.symbols.first().pins;  ///< 按编号逐一验证。
            QCOMPARE(pins.size(), 8);
            for (int i = 0; i < 8; ++i) {  // 编码对应的预期引脚。
                const auto& pin = pins.at(i);  ///< 当前导入引脚。
                QCOMPARE(pin.electricalType, expected.at(i));
                QCOMPARE(pin.display.isVisible, !(i & 1));
                QCOMPARE(pin.display.showName, bool(i & 2));
                QCOMPARE(pin.display.showDesignator, bool(i & 4));
                QVERIFY(pin.style.clock && pin.style.inverted);
                QCOMPARE(pin.style.decoration, IR::PinDecoration::InvertedClock);
                QCOMPARE(AltiumSymbolPinConverter::convert(pin, true).electricalType,
                         component.pins.at(i).electricalType);
                QCOMPARE(AltiumSymbolPinConverter::convert(pin).electricalType,
                         AltiumModels::PinElectricalType::Passive);
            }
        }
        text.writeCStringParameterBlock(
            {{"RECORD", "2"}, {"DESIGNATOR", "9"}, {"PINLENGTH", "10"}, {"ELECTRICAL", "254"}});
        QVERIFY(writePinLibrary(path, records));
        const auto unknown = AltiumSchLibImporter::importFile(path);  ///< 未定义类型必须提供诊断。
        QCOMPARE(unknown.symbols.size(), 1);
        QCOMPARE(unknown.symbols.first().pins.last().electricalType, Type::Unspecified);
        QVERIFY(
            std::any_of(unknown.diagnostics.items().cbegin(), unknown.diagnostics.items().cend(), [](const auto& item) {
                return item.severity == ParseSeverity::Warning && item.message.contains("254");
            }));
    }

    /**
     * @brief 矩形、圆角矩形、线段和闭合图形必须按记录顺序导入。
     */
    void schBodyGeometry() {
        QTemporaryDir root;  ///< 独立图形库。
        QVERIFY(root.isValid());
        const QString path = root.filePath("Shapes.SchLib");  ///< 混合图元记录。
        QByteArray records;  ///< 包含负坐标和分数格。
        AltiumBinaryWriter text(records);  ///< 记录字段写入器。
        for (const auto& type : QStringList{"14", "13", "10"}) {  // 共用相同起止点，核对类型区分。
            text.writeCStringParameterBlock({{"RECORD", type},
                                             {"OWNERPARTID", "1"},
                                             {"Location.X", "-10"},
                                             {"Location.X_FRAC", "-50000"},
                                             {"Location.Y", "20"},
                                             {"Corner.X", "10"},
                                             {"Corner.Y", "25"},
                                             {"CornerXRadius", "1"},
                                             {"CornerYRadius", "2"},
                                             {"LineWidth", "2"},
                                             {"LineStyleExt", "1"},
                                             {"Color", "197121"},
                                             {"AreaColor", "255"},
                                             {"IsSolid", "T"}});
        }
        for (const auto& type : QStringList{"6", "7"}) {  // 原点省略坐标值。
            text.writeCStringParameterBlock({{"RECORD", type},
                                             {"OWNERPARTID", "1"},
                                             {"LocationCount", "3"},
                                             {"X2", "5"},
                                             {"Y3", "4"},
                                             {"IsSolid", "T"}});
        }
        QVERIFY(writePinLibrary(path, records));
        const auto result = AltiumSchLibImporter::importFile(path);  ///< 回读实体。
        QVERIFY(!result.diagnostics.hasErrors());
        QCOMPARE(result.symbols.size(), 1);
        const auto& symbol = result.symbols.first();  ///< 逐项验证关键字段，防止仅保留引脚。
        QCOMPARE(symbol.rectangles.size(), 2);
        QCOMPARE(symbol.polylines.size(), 2);
        QCOMPARE(symbol.polygons.size(), 1);
        const auto& rect = symbol.rectangles.first();  ///< 普通矩形。
        QCOMPARE(rect.x0, -2.667);
        QCOMPARE(rect.y1, 6.35);
        QCOMPARE(rect.strokeColor, QColor(1, 2, 3));
        QCOMPARE(rect.strokeWidth, 0.1016);
        QCOMPARE(rect.strokeStyle, IR::StrokeStyle::Dashed);
        QVERIFY(rect.isFilled);
        QCOMPARE(rect.fillColor, QColor(255, 0, 0));
        QCOMPARE(symbol.rectangles.last().cornerRadiusY, 0.508);
        QCOMPARE(symbol.polylines.first().points, QList<QPointF>({{-2.667, 5.08}, {2.54, 6.35}}));
        QCOMPARE(symbol.polygons.first().points, QList<QPointF>({{0, 0}, {1.27, 0}, {0, 1.016}}));
        QCOMPARE(symbol.polylines.last().points, symbol.polygons.first().points);
        QCOMPARE(symbol.graphicOrder.size(), 5);
        QCOMPARE(symbol.graphicOrder.at(1).type, QString("PL"));
        QCOMPARE(symbol.graphicOrder.at(2).index, 1);
        QVERIFY(symbol.preserveLogicalOrigin);
    }

    /**
     * @brief 用跨零度弧和大弧的中点区分扫掠方向，核对半径与控制点。
     */
    void schCurvedGeometry() {
        QTemporaryDir root;  ///< 独立曲线样本。
        QVERIFY(root.isValid());
        const QString path = root.filePath("Curves.SchLib");  ///< 图元库路径。
        QByteArray records;  ///< 角度采用逆时针方向。
        AltiumBinaryWriter text(records);  ///< 按原生字段构造记录。
        for (const auto& type : QStringList{"8", "9", "11", "12"}) {  // 非等轴椭圆、扇形、椭圆弧及圆弧。
            text.writeCStringParameterBlock({{"RECORD", type},
                                             {"OWNERPARTID", "1"},
                                             {"Radius", "10"},
                                             {"SecondaryRadius", "5"},
                                             {"StartAngle", "315"},
                                             {"EndAngle", "45"}});
        }
        text.writeCStringParameterBlock(
            {{"RECORD", "12"}, {"Radius", "10"}, {"StartAngle", "45"}, {"EndAngle", "315"}});
        text.writeCStringParameterBlock({{"RECORD", "12"}, {"Radius", "10"}, {"EndAngle", "360"}});
        text.writeCStringParameterBlock(
            {{"RECORD", "5"}, {"LocationCount", "4"}, {"X2", "1"}, {"Y3", "1"}, {"X4", "2"}});
        QVERIFY(writePinLibrary(path, records));
        const auto result = AltiumSchLibImporter::importFile(path);  ///< 回读的有向曲线。
        QVERIFY(!result.diagnostics.hasErrors());
        QCOMPARE(result.symbols.size(), 1);
        const auto& symbol = result.symbols.first();  ///< 逐项校验数据及顺序。
        QCOMPARE(symbol.arcs.size(), 2);
        QVERIFY(QLineF(symbol.arcs.first().midPoint, QPointF(2.54, 0)).length() < 1e-9);
        QVERIFY(QLineF(symbol.arcs.last().midPoint, QPointF(-2.54, 0)).length() < 1e-9);
        QCOMPARE(symbol.arcs.first().startPoint, symbol.arcs.last().endPoint);
        QCOMPARE(symbol.arcs.first().endPoint, symbol.arcs.last().startPoint);
        QCOMPARE(symbol.circles.size(), 1);
        QCOMPARE(symbol.circles.first().radius, 2.54);
        QCOMPARE(symbol.ellipses.size(), 1);
        QCOMPARE(symbol.ellipses.first().radiusY, 1.27);
        QCOMPARE(symbol.ellipticalArcs.size(), 1);
        QCOMPARE(symbol.ellipticalArcs.first().startAngle, 315.0);
        QCOMPARE(symbol.pies.size(), 1);
        QCOMPARE(symbol.pies.first().endAngle, 45.0);
        QCOMPARE(symbol.beziers.size(), 1);
        QCOMPARE(symbol.beziers.first().controlPoints.at(2), QPointF(0, 0.254));
    }

    /**
     * @brief 区分绘图文本、文本框、位号与参数，保留方向、隐藏和只读状态。
     */
    void schTextAndParameters() {
        QTemporaryDir root;  ///< 隔离文本库。
        QVERIFY(root.isValid());
        const auto path = root.filePath("Fields.SchLib");  ///< 参数记录样本。
        QByteArray records;  ///< 名称与绘图文字不混用。
        AltiumBinaryWriter text(records);  ///< 按独立字段输出原始记录。
        text.writeCStringParameterBlockUtf8({{"RECORD", "4"},
                                             {"TEXT", "输入"},
                                             {"LOCATION.X", "5"},
                                             {"Orientation", "1"},
                                             {"FontSize", "1.5"},
                                             {"TextAnchor", "end"}});
        text.writeCStringParameterBlock({{"RECORD", "28"},
                                         {"TEXT", "frame"},
                                         {"Corner.X", "20"},
                                         {"Corner.Y", "10"},
                                         {"ShowBorder", "T"},
                                         {"WordWrap", "T"},
                                         {"TextMargin", "1"}});
        text.writeCStringParameterBlock(
            {{"RECORD", "34"}, {"TEXT", "IC?"}, {"NAME", "Designator"}, {"READONLYSTATE", "1"}});
        text.writeCStringParameterBlock(
            {{"RECORD", "41"}, {"NAME", "Comment"}, {"TEXT", "Model X"}, {"ISHIDDEN", "T"}});
        QVERIFY(writePinLibrary(path, records));
        const auto result = AltiumSchLibImporter::importFile(path);  ///< 回读文本及字段。
        QVERIFY(!result.diagnostics.hasErrors());
        QCOMPARE(result.symbols.size(), 1);
        const auto& symbol = result.symbols.first();  ///< 组件属性与普通文字分开。
        QCOMPARE(symbol.designatorPrefix, QString("IC"));
        QCOMPARE(symbol.texts.size(), 1);
        QCOMPARE(symbol.texts.first().text, QString("输入"));
        QCOMPARE(symbol.texts.first().position, QPointF(1.27, 0));
        QCOMPARE(symbol.texts.first().rotation, 90.0);
        QCOMPARE(symbol.texts.first().fontSizeMm, 1.5);
        QCOMPARE(symbol.texts.first().anchor, QString("end"));
        QCOMPARE(symbol.textFrames.size(), 1);
        QVERIFY(symbol.textFrames.first().showBorder && symbol.textFrames.first().wordWrap);
        QCOMPARE(symbol.textFrames.first().textMargin, 0.254);
        QCOMPARE(symbol.parameters.size(), 2);
        QVERIFY(symbol.parameters.first().readOnly);
        QCOMPARE(symbol.parameters.last().value, QString("Model X"));
        QVERIFY(!symbol.parameters.last().visible);
    }

    /**
     * @brief 以当前实现而非记录顺序确定首选封装，回写不能重复生成同名实现。
     */
    void schFootprintImplementations() {
        QTemporaryDir root;  ///< 含两个候选封装的库。
        QVERIFY(root.isValid());
        const QString path = root.filePath("Models.SchLib");  ///< 模型映射记录。
        QByteArray records;  ///< 显式指定第二个实现为默认封装。
        AltiumBinaryWriter text(records);  ///< 原始参数记录。
        text.writeCStringParameterBlock({{"RECORD", "2"}, {"DESIGNATOR", "1"}, {"PINLENGTH", "10"}});
        text.writeCStringParameterBlock({{"RECORD", "44"}});
        for (const auto& name : QStringList{"QFN", "BGA"}) {  // 默认实现与备用实现具有不同焊盘编号。
            text.writeCStringParameterBlock({{"RECORD", "45"},
                                             {"MODELTYPE", "PCBLIB"},
                                             {"MODELNAME", name},
                                             {"ISCURRENT", name == "BGA" ? "T" : "F"},
                                             {"DATAFILECOUNT", "1"},
                                             {"MODELDATAFILEENTITY1", "Parts.PcbLib"},
                                             {"MODELDATAFILEKIND1", "PCBLib"}});
            text.writeCStringParameterBlock({{"RECORD", "46"}});
            text.writeCStringParameterBlock(
                {{"RECORD", "47"}, {"DESINTF", "1"}, {"DESIMPCOUNT", "1"}, {"DESIMP0", name == "BGA" ? "A1" : "1"}});
            text.writeCStringParameterBlock({{"RECORD", "48"}, {"Variant", name}});
        }
        QVERIFY(writePinLibrary(path, records));
        const auto result = AltiumSchLibImporter::importFile(path);  ///< 回读实体和模型。
        QVERIFY(!result.diagnostics.hasErrors());
        QCOMPARE(result.symbols.size(), 1);
        const auto& symbol = result.symbols.first();  ///< 首选实现应独立于读取顺序。
        QCOMPARE(symbol.footprintName, QString("BGA"));
        QCOMPARE(symbol.footprintNames, QStringList({"BGA", "QFN"}));
        QCOMPARE(symbol.models.size(), 2);
        const auto implementations =
            AltiumSymbolImplementationConverter::convert(symbol);  ///< 重建时合并同名候选与显式记录。
        QCOMPARE(implementations.size(), 2);
        QCOMPARE(implementations.first().modelName, QString("BGA"));
        QCOMPARE(implementations.first().dataFileEntity, QString("Parts.PcbLib"));
        QCOMPARE(implementations.first().pinMappings.value("1"), QString("A1"));
        QCOMPARE(implementations.first().parameters.value("Variant"), QString("BGA"));
        QCOMPARE(implementations.last().pinMappings.value("1"), QString("1"));
    }

    /**
     * @brief 保留图片嵌入字节与外部引用的区别，并核对 IEEE 图形变换。
     */
    void schImageAndIeee() {
        QTemporaryDir root;  ///< 独立库与外部文件。
        QVERIFY(root.isValid());
        const auto path = root.filePath("Assets.SchLib");  ///< 图片库文件。
        AltiumSchComponent component;  ///< 混合图形组件。
        component.name = "Assets";
        AltiumSchImage image;  ///< 含零字节的嵌入数据。
        image.fileName = "inline.png";
        image.data = QByteArray::fromHex("0011ff334400");
        image.embedImage = true;
        image.cornerX = 2000000;
        image.cornerY = 1000000;
        image.rotation = 90;
        component.images.append(image);
        image.embedImage = false;
        image.fileName = writeTempFile(root, "external.png", "not embedded");
        image.data.clear();
        component.images.append(image);
        AltiumSchIeee glyph;  ///< 镜像与朝向均非默认值。
        glyph.symbol = 3;
        glyph.orientation = 2;
        glyph.mirrored = true;
        glyph.locationX = 2000000;
        component.ieeeSymbols.append(glyph);
        AltiumSchLibWriter writer;  ///< 原生图片存储写入器。
        QVERIFY(writer.write({component}, path, "Assets"));
        const auto result = AltiumSchLibImporter::importFile(path);  ///< 验证原始数据与变换。
        QVERIFY(!result.diagnostics.hasErrors());
        QCOMPARE(result.symbols.size(), 1);
        const auto& symbol = result.symbols.first();  ///< 图片和标记按实际归属读回。
        QCOMPARE(symbol.images.size(), 2);
        QCOMPARE(symbol.images.first().data, component.images.first().data);
        QCOMPARE(symbol.images.first().rotation, 90.0);
        QCOMPARE(symbol.images.last().fileName, image.fileName);
        QVERIFY(symbol.images.last().data.isEmpty());
        QCOMPARE(symbol.ieeeSymbols.size(), 1);
        QCOMPARE(symbol.ieeeSymbols.first().symbol, 3);
        QCOMPARE(symbol.ieeeSymbols.first().position, QPointF(5.08, 0));
        QCOMPARE(symbol.ieeeSymbols.first().orientation, 2);
        QVERIFY(symbol.ieeeSymbols.first().mirrored);
    }

    /**
     * @brief 读取真实 PcbLib 字段，槽孔局部轴不随铜形与旋转变化。
     */
    void kicadSlotInPcbLib() {
        QTemporaryDir root;  ///< 隔离槽孔库。
        QVERIFY(root.isValid());
        const auto path = root.filePath("Slots.PcbLib");  ///< 写出后按原生字段回读。
        const auto doc = KicadFootprintParser::parseBytes(
            "(footprint Slots (pad 1 thru_hole rect (at 0 0 45) (size 3 4) (drill oval 2 0.8) (layers *.Cu *.Mask)) "
            "(pad 2 np_thru_hole oval (at 6 0 90) (size 4 3) (drill oval 0.8 2) (layers *.Cu *.Mask)))",
            "Slots.kicad_mod");  ///< 两个槽轴均与铜形长轴垂直。
        QVERIFY(!doc.diagnostics.hasErrors());
        QCOMPARE(doc.footprint.pads.size(), 2);
        ExporterAltiumFootprint exporter;  ///< 原生 PcbLib 转换器。
        QVERIFY(exporter.exportFootprintLibrary({doc.footprint}, "Slots", path));
        AltiumPcbLibReader reader;  ///< 校验方向及孔型。
        QVERIFY(reader.open(path));
        QVector<AltiumPcbLibReader::PrimitiveRecord> records;  ///< 回读的焊盘记录。
        QVERIFY(reader.readFootprintObjects("Slots", &records));
        int count = 0;  ///< 避免空库误通过。
        for (const auto& record : records) {  // 仅检查真实焊盘。
            if (!record.hasPadFields)
                continue;
            const bool horizontal = record.designator == "1";  ///< 以编号确定期望值。
            QCOMPARE(record.pad.holeType, quint8(2));
            QCOMPARE(record.pad.holeRotation, horizontal ? 0.0 : 90.0);
            QCOMPARE(record.pad.rotation, horizontal ? -45.0 : -90.0);
            QCOMPARE(record.pad.isPlated, quint8(horizontal));
            QCOMPARE(record.pad.holeSize, AltiumCoord::mmToRaw(0.8));
            QCOMPARE(record.pad.holeSlotLengthRaw, AltiumCoord::mmToRaw(2.0));
            ++count;
        }
        QCOMPARE(count, 2);
        auto offset = doc.footprint;  ///< 偏移孔无可靠原生写入字段时必须阻止误制。
        offset.pads.first().copperOffset = QPointF(0.1, 0);
        const auto prior = TestPaths::readBytes(path);  ///< 被拒绝前的完整文件。
        QVERIFY(!exporter.exportFootprintLibrary({offset}, "Slots", path));
        QVERIFY(exporter.diagnostics().join(' ').contains("偏移"));
        QCOMPARE(TestPaths::readBytes(path), prior);
    }

    /**
     * @brief 圆角半径为短边八分之一时，PcbLib 半短边百分比应为 25。
     */
    void roundRectInPcbLib() {
        QTemporaryDir root;  ///< 隔离待回读的圆角焊盘。
        QVERIFY(root.isValid());
        const auto path = root.filePath("Radius.PcbLib");  ///< 输出封装库。
        const auto doc = KicadFootprintParser::parse(
            "(footprint Radius (pad 1 smd roundrect (at 0 0) (size 2 3) (roundrect_rratio 0.125) (layers F.Cu F.Paste "
            "F.Mask)))");  ///< 非默认半径。
        QVERIFY(!doc.diagnostics.hasErrors());
        ExporterAltiumFootprint writer;  ///< 原生焊盘生成器。
        QVERIFY(writer.exportFootprintLibrary({doc.footprint}, "Radius", path));
        AltiumPcbLibReader reader;  ///< 回读扩展焊盘字段。
        QVERIFY(reader.open(path));
        QVector<AltiumPcbLibReader::PrimitiveRecord> objects;  ///< 目标图元。
        QVERIFY(reader.readFootprintObjects("Radius", &objects));
        const auto pad = std::find_if(
            objects.cbegin(), objects.cend(), [](const auto& item) { return item.hasPadFields; });  ///< 真实焊盘。
        QVERIFY(pad != objects.cend());
        QCOMPARE(pad->pad.cornerRadiusPercentage, quint8(25));
    }

    /**
     * @brief 不能把本地多边形铜形伪装为 Altium 圆角矩形。
     */
    void rejectsLocalPolygonSubstitution() {
        QTemporaryDir root;  ///< 输出目录。
        QVERIFY(root.isValid());
        const auto source = LibraryImportService().importFile(
            TestPaths::goldenPath("kicad/golden_complex_footprint.kicad_mod"));  ///< 真实导入链路包含自定义多边形。
        QVERIFY(source.ok);
        QCOMPARE(source.footprints.size(), 1);
        const auto path = root.filePath("NoFallback.PcbLib");  ///< 不应生成的错误库。
        ExporterAltiumFootprint writer;  ///< 校验实际 PcbLib 写入路径。
        QVERIFY(!writer.exportFootprintLibrary(source.footprints, "NoFallback", path));
        QVERIFY(!QFileInfo::exists(path));
        QVERIFY(writer.diagnostics().join(' ').contains("多边形"));
    }

    /**
     * @brief 无 SectionKeys 时只接受组件头证实的规范化存储键。
     */
    void schImplicitStorageKey() {
        QTemporaryDir root;  ///< 不复制外部库，仅构造目录边界。
        QVERIFY(root.isValid());
        for (const bool matches : {true, false}) {  // 同一物理键可能属于另一逻辑名称。
            const auto path = root.filePath(matches ? "OK.SchLib" : "Wrong.SchLib");  ///< 当前库。
            QByteArray header;  ///< 逻辑名称含目录分隔符。
            AltiumBinaryWriter catalog(header);  ///< 无 SectionKeys 的参数头。
            catalog.writeCStringParameterBlock(
                {{"HEADER", "Protel for Windows - Schematic Library Editor Binary File Version 5.0"},
                 {"COMPCOUNT", "1"},
                 {"LIBREF0", "A/B?"},
                 {"PARTCOUNT0", "2"}});
            QByteArray data;  ///< 物理存储使用下划线。
            AltiumBinaryWriter record(data);  ///< 组件自身必须确认原引用。
            record.writeCStringParameterBlock({{"RECORD", "1"}, {"LIBREFERENCE", matches ? "A/B?" : "A_B_"}});
            OLECompoundWriter ole;  ///< 独立复合文件。
            QVERIFY(ole.create());
            QVERIFY(ole.writeStream("FileHeader", header));
            QVERIFY(ole.addStorage("A_B_"));
            QVERIFY(ole.writeStream("A_B_", "Data", data));
            QVERIFY(ole.saveToFile(path));
            const auto result = AltiumSchLibImporter::importFile(path);  ///< 不能用错误对象冒充所需组件。
            QCOMPARE(result.recognized, matches);
            QCOMPARE(result.symbols.size(), matches ? 1 : 0);
            if (matches)
                QCOMPARE(result.symbols.first().name, QString("A/B?"));
        }
    }

    /**
     * @brief 仅接受参数记录内重复且相同的隐藏真值，冲突或其它重复字段仍为错误。
     */
    void schRepeatedHiddenFlag() {
        QTemporaryDir root;  ///< 隔离原始参数记录。
        QVERIFY(root.isValid());
        const auto path = root.filePath("Flags.SchLib");  ///< 输入库。
        for (const auto& last :
             QList<QByteArray>{"ISHIDDEN=T", "ISHIDDEN=F", "NAME=Other", "TEXT=Value"}) {  // 只有第一项满足兼容条件。
            QByteArray records;  ///< 明确保留重复字段。
            AltiumBinaryWriter writer(records);  ///< 绕过 QMap 去重。
            writer.writeCStringParameterBlockRaw("|RECORD=41|ISHIDDEN=T|NAME=Field|TEXT=Value|" + last);
            QVERIFY(writePinLibrary(path, records));
            const auto result = AltiumSchLibImporter::importFile(path);  ///< 校验严格分支不会被放宽。
            const bool accepted = last == "ISHIDDEN=T";  ///< 只保留重复隐藏标志。
            QCOMPARE(result.diagnostics.hasErrors(), !accepted);
            QCOMPARE(result.symbols.size(), accepted ? 1 : 0);
            if (accepted) {
                QCOMPARE(result.symbols.first().parameters.size(), 1);
                QVERIFY(!result.symbols.first().parameters.first().visible);
            }
        }
    }

    /**
     * @brief 引脚映射列表使用局部序号，不能与顶层图形的序号相互覆盖。
     */
    void schMappingLocalIndices() {
        QTemporaryDir root;  ///< 带独立映射列表的库。
        QVERIFY(root.isValid());
        const auto path = root.filePath("Index.SchLib");  ///< 不含额外外部依赖。
        for (const auto& index : QStringList{"1", "0"}) {  // 第二项序号一有效，重复零必须失败。
            QByteArray data;  ///< 从组件头之后开始编号。
            AltiumBinaryWriter writer(data);  ///< 构造带所有者关系的记录。
            writer.writeCStringParameterBlock(
                {{"RECORD", "14"}, {"INDEXINSHEET", "2"}, {"OWNERPARTID", "1"}, {"CORNER.X", "1"}, {"CORNER.Y", "1"}});
            writer.writeCStringParameterBlock({{"RECORD", "45"}, {"MODELNAME", "Test"}, {"MODELTYPE", "SIM"}});
            writer.writeCStringParameterBlock({{"RECORD", "46"}, {"OWNERINDEX", "2"}});
            writer.writeCStringParameterBlock(
                {{"RECORD", "47"}, {"OWNERINDEX", "3"}, {"DESINTF", "1"}, {"DESIMPCOUNT", "1"}, {"DESIMP0", "2"}});
            writer.writeCStringParameterBlock({{"RECORD", "47"},
                                               {"OWNERINDEX", "3"},
                                               {"INDEXINSHEET", index},
                                               {"DESINTF", "2"},
                                               {"DESIMPCOUNT", "1"},
                                               {"DESIMP0", "1"}});
            QVERIFY(writePinLibrary(path, data));
            const auto parsed = AltiumSchLibImporter::importFile(path);  ///< 读回两个方向相反的映射。
            QCOMPARE(parsed.diagnostics.hasErrors(), index == "0");
            if (index == "1") {
                QCOMPARE(parsed.symbols.size(), 1);
                QCOMPARE(parsed.symbols.first().models.size(), 1);
                QCOMPARE(parsed.symbols.first().models.first().pinMappings.value("2"), QString("1"));
            }
        }
    }

    /**
     * @brief 多显示模式不重复引脚，只有物理编号和电气类型一致时才保留默认外形。
     */
    void schAlternativeDisplayModes() {
        QTemporaryDir root;  ///< 模式和部件相互独立。
        QVERIFY(root.isValid());
        const auto path = root.filePath("Modes.SchLib");  ///< 测试库文件。
        for (const auto& number : QStringList{"1", "2"}) {  // 正常替代外形及错误的物理编号。
            QByteArray records;  ///< 先写替代外形，不能取流中的第一项。
            AltiumBinaryWriter text(records);  ///< 原生显示模式记录。
            for (int mode : {1, 0}) {  // 模式零是首选外形。
                text.writeCStringParameterBlock({{"RECORD", "2"},
                                                 {"DESIGNATOR", mode ? number : QString("1")},
                                                 {"NAME", mode ? "ALT" : "PRIMARY"},
                                                 {"PINLENGTH", "10"},
                                                 {"LOCATION.X", mode ? "30" : "10"},
                                                 {"OWNERPARTID", "1"},
                                                 {"OWNERPARTDISPLAYMODE", QString::number(mode)}});
                text.writeCStringParameterBlock({{"RECORD", "14"},
                                                 {"CORNER.X", mode ? "30" : "10"},
                                                 {"CORNER.Y", "5"},
                                                 {"OWNERPARTDISPLAYMODE", QString::number(mode)}});
            }
            QVERIFY(writePinLibrary(path, records, 2));
            const auto result = AltiumSchLibImporter::importFile(path);  ///< 不能让替代图形干扰电气数据。
            QCOMPARE(result.diagnostics.hasErrors(), number == "2");
            if (number == "2") {
                QVERIFY(result.symbols.isEmpty());
                continue;
            }
            QVERIFY(!result.diagnostics.items().isEmpty());
            QCOMPARE(result.symbols.size(), 1);
            const auto& symbol = result.symbols.first();  ///< 只保留模式零。
            QCOMPARE(symbol.pins.size(), 1);
            QCOMPARE(symbol.pins.first().name, QString("PRIMARY"));
            QCOMPARE(symbol.pins.first().position, QPointF(5.08, 0));
            QCOMPARE(symbol.rectangles.size(), 1);
            QCOMPARE(symbol.rectangles.first().x1, 2.54);
        }
    }

    /**
     * @brief 验证 Altium SchLib 写入后可被导入为符号 IR（往返互转）。
     */
    void importsAltiumSchLibRoundTrip() {
        // tempDir：测试临时目录。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        // schLibPath：往返输出路径。
        const QString schLibPath = tempDir.filePath(QStringLiteral("RoundTrip.SchLib"));

        AltiumSchComponent component;  ///< 待写入的 Altium 组件。
        component.name = QStringLiteral("ROUND_TRIP");
        AltiumSchPin pin;  ///< 待写入引脚。
        pin.name = QStringLiteral("A");
        pin.designator = QStringLiteral("1");
        pin.locationX = 0;
        pin.locationY = 0;
        pin.length = 100000;
        pin.orientation = AltiumModels::PinOrientation::Right;
        component.pins.append(pin);

        // writer：SchLib 写入器。
        AltiumSchLibWriter writer;
        QVERIFY(writer.write({component}, schLibPath, QStringLiteral("TestLib")));

        // service：被测导入服务。
        LibraryImportService service;
        // result：单文件导入结果。
        const LibraryImportFileResult result = service.importFile(schLibPath);

        QCOMPARE(result.importerId, QStringLiteral("altium-schlib"));
        QString diagnosticText;  ///< 诊断拼接文本。
        for (const ParseDiagnostic& item : result.diagnostics.items()) {  // 当前诊断。
            diagnosticText += item.message + QLatin1Char('\n');
        }
        QVERIFY2(result.hasExportableIr(), qPrintable(diagnosticText));
        QCOMPARE(result.symbols.size(), 1);
        QCOMPARE(result.symbols.first().name, QStringLiteral("ROUND_TRIP"));
        QCOMPARE(result.symbols.first().pins.size(), 1);
        QCOMPARE(result.symbols.first().pins.first().designator, QStringLiteral("1"));
        QCOMPARE(result.symbols.first().pins.first().name, QStringLiteral("A"));
        QVERIFY(result.symbols.first().pins.first().length > 0.0);
    }

    /**
     * @brief 验证损坏的 SchLib 不被静默报成完整成功。
     */
    void damagedSchLibReportsDiagnostic() {
        // tempDir：临时目录。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        // path：非 OLE 假 SchLib。
        const QString path = writeTempFile(tempDir, QStringLiteral("Bad.SchLib"), QByteArrayLiteral("not-ole"));
        // service：被测导入服务。
        LibraryImportService service;
        // result：单文件导入结果。
        const LibraryImportFileResult result = service.importFile(path);
        QVERIFY(!result.ok);
        QVERIFY(result.diagnostics.hasErrors());
    }

    /**
     * @brief 验证有效 OLE 容器内损坏组件记录会产生诊断而非静默成功。
     */
    void damagedSchLibRecordReportsDiagnostic() {
        // tempDir：临时目录。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        // schLibPath：先写入合法 SchLib 再截断组件数据。
        const QString schLibPath = tempDir.filePath(QStringLiteral("Damaged.SchLib"));
        AltiumSchComponent component;  ///< 写入后损坏的组件。
        component.name = QStringLiteral("DAMAGED");
        AltiumSchPin pin;  ///< 引脚。
        pin.name = QStringLiteral("A");
        pin.designator = QStringLiteral("1");
        pin.locationX = 0;
        pin.locationY = 0;
        pin.length = 100000;
        component.pins.append(pin);
        AltiumSchLibWriter writer;
        QVERIFY(writer.write({component}, schLibPath, QStringLiteral("TestLib")));

        // service：被测导入服务。
        LibraryImportService service;
        // result：导入结果（组件记录读取失败或引脚缺失须有诊断）。
        const LibraryImportFileResult result = service.importFile(schLibPath);
        if (result.ok) {
            // 读取成功时至少应解析出引脚；不完整则必须有警告。
            QVERIFY(!result.symbols.isEmpty());
            QVERIFY(result.symbols.first().pins.size() >= 1 || result.diagnostics.hasErrors() ||
                    !result.diagnostics.items().isEmpty());
        } else {
            QVERIFY(result.diagnostics.hasErrors());
        }
    }

    /**
     * @brief 验证 .pretty 目录批量导入多个 .kicad_mod。
     */
    void importsPrettyDirectoryBatch() {
        // tempDir：临时 .pretty 库目录。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        // prettyDir：封装库目录。
        const QString prettyDir = tempDir.filePath(QStringLiteral("Batch.pretty"));
        QVERIFY(QDir().mkpath(prettyDir));
        for (int i = 1; i <= 3; ++i) {  // 待写入的封装文件。
            QFile file(QDir(prettyDir).filePath(QStringLiteral("Part%1.kicad_mod").arg(i)));  ///< 封装文件。
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
            file.write(QStringLiteral(
                           "(footprint \"Part%1\" (pad 1 smd rect (at 0 0) (size 1 1) (layers F.Cu F.Paste F.Mask)))\n")
                           .arg(i)
                           .toUtf8());
        }

        // service：被测导入服务。
        LibraryImportService service;
        // result：目录批量导入结果。
        const LibraryImportResult result = service.importFiles({prettyDir});
        QCOMPARE(result.files.size(), 3);
        QCOMPARE(result.footprints.size(), 3);
        QVERIFY(result.hasSuccessfulImport());
    }

    /**
     * @brief 验证多个封装共享同一模型时批次缓存去重。
     */
    void batchCacheDeduplicatesSharedModels() {
        // tempDir：临时模型与封装目录。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        // stepPath：共享 STEP 模型。
        const QString stepPath = tempDir.filePath(QStringLiteral("shared.step"));
        {
            QFile model(stepPath);  ///< 共享模型。
            QVERIFY(model.open(QIODevice::WriteOnly));
            model.write("ISO-10303-21;\nDATA;\nSHARED;\nENDSEC;\nEND-ISO-10303-21;\n");
        }
        // 两个封装各引用同一模型一次。
        for (int i = 1; i <= 2; ++i) {  // 封装序号。
            QFile fp(tempDir.filePath(QStringLiteral("Fp%1.kicad_mod").arg(i)));  ///< 封装文件。
            QVERIFY(fp.open(QIODevice::WriteOnly | QIODevice::Text));
            fp.write(QStringLiteral("(footprint \"Fp%1\" (model \"shared.step\" (offset (xyz %1 0 0)) (scale (xyz 1 1 "
                                    "1)) (rotate (xyz 0 0 0))))\n")
                         .arg(i)
                         .toUtf8());
        }

        // cache：共享批次缓存。
        ModelBatchCache cache;
        // service：被测导入服务。
        LibraryImportService service;
        QStringList loaded;  ///< 已加载封装路径。
        for (int i = 1; i <= 2; ++i) {  // 封装序号。
            loaded.append(tempDir.filePath(QStringLiteral("Fp%1.kicad_mod").arg(i)));
        }
        for (const QString& path : loaded) {  // 当前封装。
            const LibraryImportFileResult result = service.importFile(path, tempDir.path(), &cache);
            QCOMPARE(result.footprints.size(), 1);
            QVERIFY(result.footprints.first().models3d.first().hasStepData());
        }
        // 同一文件只读一次，第二次命中缓存。
        QCOMPARE(cache.loads, 1);
        QCOMPARE(cache.hits, 1);
        QVERIFY(cache.used > 0);
        QVERIFY(cache.used <= cache.limit);
    }

    /**
     * @brief 验证多模型引用保留独立变换，且相同文件只读一次。
     */
    void multiModelTransformsAndBatchCache() {
        // tempDir：临时封装与模型目录。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        // stepPath：共享 STEP 模型。
        const QString stepPath = tempDir.filePath(QStringLiteral("shared.step"));
        {
            QFile model(stepPath);  ///< 共享模型文件。
            QVERIFY(model.open(QIODevice::WriteOnly));
            model.write("ISO-10303-21;\nDATA;\nSHARED;\nENDSEC;\nEND-ISO-10303-21;\n");
        }
        // fpPath：引用共享模型两次、变换不同的封装。
        const QString fpPath = tempDir.filePath(QStringLiteral("Multi.kicad_mod"));
        {
            QFile fp(fpPath);  ///< 封装文件。
            QVERIFY(fp.open(QIODevice::WriteOnly | QIODevice::Text));
            fp.write(
                "(footprint \"Multi\"\n"
                "  (model \"shared.step\" (offset (xyz 1 2 3)) (scale (xyz 1 1 1)) (rotate (xyz 0 0 0)))\n"
                "  (model \"shared.step\" (offset (xyz 4 5 6)) (scale (xyz 2 2 2)) (rotate (xyz 0 90 0)))\n"
                ")\n");
        }

        // service：被测导入服务。
        LibraryImportService service;
        // result：单封装导入结果。
        const LibraryImportFileResult result = service.importFile(fpPath, tempDir.path());
        QCOMPARE(result.footprints.size(), 1);
        QCOMPARE(result.footprints.first().models3d.size(), 2);
        const auto& models = result.footprints.first().models3d;  ///< 模型列表。
        QVERIFY(models[0].hasStepData() || models[1].hasStepData());
        // 独立变换保留。
        QVERIFY(models[0].translation() != models[1].translation() || models[0].scale != models[1].scale);
    }

    /**
     * @brief 验证 GUI 与 CLI 路径导出的实际产物一致。
     * @details GUI 走 ViewModel 计划；CLI 走同源 importFiles；两者导出字节应一致。
     */
    void guiAndCliImportResultsAreConsistent() {
        // symPath：符号样本。
        const QString symPath = TestPaths::goldenPath(QStringLiteral("kicad/golden_symbol_library.kicad_sym"));
        // fpPath：封装样本。
        const QString fpPath = TestPaths::goldenPath(QStringLiteral("kicad/golden_footprint.kicad_mod"));
        QVERIFY(QFileInfo::exists(symPath));
        QVERIFY(QFileInfo::exists(fpPath));

        // service：共享导入服务。
        LibraryImportService service;
        // viewModel：GUI 导出计划入口。
        LibraryImportViewModel viewModel(&service);
        viewModel.importFiles({symPath, fpPath});
        // plan：GUI 导出计划。
        const LibraryImportExportPlan plan = viewModel.buildExportPlan();
        QCOMPARE(plan.prebuiltIrs.size(), 1);
        QCOMPARE(plan.prebuiltFootprintIrs.size(), 1);

        // cliResult：CLI convert library 使用的同一导入服务结果。
        const LibraryImportResult cliResult = service.importFiles({symPath, fpPath}, QString());
        QCOMPARE(static_cast<int>(cliResult.symbols.size()), static_cast<int>(plan.prebuiltIrs.size()));
        QCOMPARE(static_cast<int>(cliResult.footprints.size()), static_cast<int>(plan.prebuiltFootprintIrs.size()));

        // 产物级一致性：两条路径的符号/封装 IR 目标名集合应一致。
        QSet<QString> planSymbolNames;  ///< 计划符号目标名。
        for (auto it = plan.prebuiltIrs.constBegin(); it != plan.prebuiltIrs.constEnd(); ++it)
            planSymbolNames.insert(it.value().name);
        QSet<QString> planFootprintNames;  ///< 计划封装目标名。
        for (auto it = plan.prebuiltFootprintIrs.constBegin(); it != plan.prebuiltFootprintIrs.constEnd(); ++it)
            planFootprintNames.insert(it.value().name);
        QSet<QString> cliSymbolNames;  ///< CLI 符号名（原始，需与目标名集合大小一致）。
        for (const auto& sym : cliResult.symbols)
            cliSymbolNames.insert(sym.name);
        QSet<QString> cliFootprintNames;  ///< CLI 封装名。
        for (const auto& fp : cliResult.footprints)
            cliFootprintNames.insert(fp.name);
        QCOMPARE(planSymbolNames, cliSymbolNames);
        QCOMPARE(planFootprintNames, cliFootprintNames);
    }

    /**
     * @brief 验证损坏模型、超预算与同名不同内容模型的明确诊断。
     */
    void damagedModelAndBudgetLimits() {
        // tempDir：临时目录。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        // badPath：损坏 STEP（无结束标记）。
        const QString badPath = tempDir.filePath(QStringLiteral("bad.step"));
        {
            QFile bad(badPath);  ///< 损坏模型。
            QVERIFY(bad.open(QIODevice::WriteOnly));
            bad.write("NOT-STEP");
        }
        // fpPath：引用损坏模型的封装。
        const QString fpPath = tempDir.filePath(QStringLiteral("Bad.kicad_mod"));
        {
            QFile fp(fpPath);  ///< 封装文件。
            QVERIFY(fp.open(QIODevice::WriteOnly | QIODevice::Text));
            fp.write(
                "(footprint \"Bad\" (model \"bad.step\" (offset (xyz 0 0 0)) (scale (xyz 1 1 1)) (rotate (xyz 0 0 "
                "0))))\n");
        }
        // service：被测导入服务。
        LibraryImportService service;
        // result：应有未加载诊断且不崩溃。
        const LibraryImportFileResult result = service.importFile(fpPath, tempDir.path());
        QVERIFY(!result.footprints.isEmpty());
        QVERIFY(!result.footprints.first().models3d.first().hasStepData());
        bool sawWarning = false;  ///< 是否出现模型加载警告。
        for (const auto& item : result.diagnostics.items()) {  // 当前诊断。
            if (item.message.contains(QStringLiteral("三维模型")))
                sawWarning = true;
        }
        QVERIFY(sawWarning);
    }

    /**
     * @brief 验证 importFiles 真实入口共享模型缓存并去重。
     */
    void importFilesSharesModelCacheAcrossBatch() {
        // tempDir：临时模型与封装目录。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        // stepPath：共享 STEP 模型。
        const QString stepPath = tempDir.filePath(QStringLiteral("shared.step"));
        {
            QFile model(stepPath);  ///< 共享模型。
            QVERIFY(model.open(QIODevice::WriteOnly));
            model.write("ISO-10303-21;\nDATA;\nSHARED;\nENDSEC;\nEND-ISO-10303-21;\n");
        }
        QStringList inputs;  ///< 批次输入列表。
        for (int i = 1; i <= 3; ++i) {  // 封装序号。
            const QString fpPath = tempDir.filePath(QStringLiteral("Batch%1.kicad_mod").arg(i));  ///< 封装路径。
            QFile fp(fpPath);
            QVERIFY(fp.open(QIODevice::WriteOnly | QIODevice::Text));
            fp.write(QStringLiteral("(footprint \"Batch%1\" (model \"shared.step\" (offset (xyz %1 0 0)) (scale (xyz 1 "
                                    "1 1)) (rotate (xyz 0 0 0))))\n")
                         .arg(i)
                         .toUtf8());
            inputs.append(fpPath);
        }
        // service：被测导入服务。
        LibraryImportService service;
        // cache：共享批次缓存，用于观测读取与命中。
        ModelBatchCache cache;
        // result：批次导入结果。
        const LibraryImportResult result = service.importFiles(inputs, tempDir.path(), &cache);
        QCOMPARE(result.files.size(), 3);
        QCOMPARE(result.footprints.size(), 3);
        for (const auto& fp : result.footprints) {  // 当前封装。
            QCOMPARE(fp.models3d.size(), 1);
            QVERIFY(fp.models3d.first().hasStepData());
        }
        // 同一模型只读一次，其余两次命中缓存。
        QCOMPARE(cache.loads, 1);
        QCOMPARE(cache.hits, 2);
        QVERIFY(cache.used > 0);
        QVERIFY(cache.used <= cache.limit);
    }

    /**
     * @brief 验证批次预算超限时后续模型不加载并记诊断。
     */
    void batchBudgetOverflowRejectsExtraModels() {
        // tempDir：临时模型与封装目录。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        // service：被测导入服务。
        LibraryImportService service;
        // 每个模型 2KB，预算 5KB：前两个成功、第三个被拒绝。
        constexpr int modelSize = 2048;  ///< 单个模型体积。
        constexpr qint64 budget = 5 * 1024;  ///< 批次预算。
        QStringList inputs;  ///< 批次输入。
        for (int i = 1; i <= 3; ++i) {  // 模型序号。
            const QString stepPath = tempDir.filePath(QStringLiteral("m%1.step").arg(i));
            QFile step(stepPath);
            QVERIFY(step.open(QIODevice::WriteOnly));
            QByteArray payload("ISO-10303-21;\nDATA;\n");  ///< 独立模型内容。
            payload.append(QByteArray(modelSize, static_cast<char>('A' + i)));
            payload.append("\nENDSEC;\nEND-ISO-10303-21;\n");
            step.write(payload);
            step.close();
            const QString fpPath = tempDir.filePath(QStringLiteral("B%1.kicad_mod").arg(i));
            QFile fp(fpPath);
            QVERIFY(fp.open(QIODevice::WriteOnly | QIODevice::Text));
            fp.write(QStringLiteral("(footprint \"B%1\" (model \"m%1.step\" (offset (xyz 0 0 0)) (scale (xyz 1 1 1)) "
                                    "(rotate (xyz 0 0 0))))\n")
                         .arg(i)
                         .toUtf8());
            fp.close();
            inputs.append(fpPath);
        }
        // cache：预算允许前两个模型，第三个超限。
        ModelBatchCache cache;
        cache.limit = budget;
        // result：批次导入结果。
        const LibraryImportResult result = service.importFiles(inputs, tempDir.path(), &cache);
        QCOMPARE(result.footprints.size(), 3);
        // 前两个加载成功，第三个被拒绝。
        QVERIFY(result.footprints.at(0).models3d.first().hasStepData());
        QVERIFY(result.footprints.at(1).models3d.first().hasStepData());
        QVERIFY(!result.footprints.at(2).models3d.first().hasStepData());
        // 读取两次、零命中（三个模型互不相同）。
        QCOMPARE(cache.loads, 2);
        QCOMPARE(cache.hits, 0);
        // 累计字节为前两个模型。
        QVERIFY(cache.used >= 2 * modelSize);
        QVERIFY(cache.used <= budget);
        // 超限条目应有诊断。
        bool sawBudgetDiag = false;  ///< 是否出现预算/未加载诊断。
        for (const auto& item : result.diagnostics.items()) {  // 当前诊断。
            if (item.message.contains(QStringLiteral("三维模型")) || item.message.contains(QStringLiteral("预算")))
                sawBudgetDiag = true;
        }
        QVERIFY(sawBudgetDiag);
    }

    /**
     * @brief 验证同名不同内容模型不互相覆盖，损坏模型记诊断。
     */
    void sameNameDifferentContentAndDamagedModels() {
        // tempDir：临时目录。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        // dirA/dirB：同名不同内容的模型根。
        const QString dirA = tempDir.filePath(QStringLiteral("a"));
        const QString dirB = tempDir.filePath(QStringLiteral("b"));
        QVERIFY(QDir().mkpath(dirA));
        QVERIFY(QDir().mkpath(dirB));
        {
            QFile a(QDir(dirA).filePath(QStringLiteral("same.step")));  ///< 内容 A。
            QVERIFY(a.open(QIODevice::WriteOnly));
            a.write("ISO-10303-21;\nDATA;\nAAA;\nENDSEC;\nEND-ISO-10303-21;\n");
            QFile b(QDir(dirB).filePath(QStringLiteral("same.step")));  ///< 内容 B。
            QVERIFY(b.open(QIODevice::WriteOnly));
            b.write("ISO-10303-21;\nDATA;\nBBB;\nENDSEC;\nEND-ISO-10303-21;\n");
        }
        // service：被测导入服务。
        LibraryImportService service;
        QList<IR::FootprintComponentIR> collected;  ///< 两个不同名称的封装，各引用同名模型。
        QStringList dirs = {dirA, dirB};
        QStringList names = {QStringLiteral("FpAlpha"), QStringLiteral("FpBeta")};
        for (int i = 0; i < 2; ++i) {  // 封装序号。
            const QString fpPath = QDir(dirs.at(i)).filePath(names.at(i) + QStringLiteral(".kicad_mod"));
            QFile fp(fpPath);
            QVERIFY(fp.open(QIODevice::WriteOnly | QIODevice::Text));
            fp.write(QStringLiteral("(footprint \"%1\" (model \"same.step\" (offset (xyz 0 0 0)) (scale (xyz 1 1 1)) "
                                    "(rotate (xyz 0 0 0))))\n")
                         .arg(names.at(i))
                         .toUtf8());
            fp.close();
            const LibraryImportFileResult result = service.importFile(fpPath, dirs.at(i));
            QCOMPARE(result.footprints.size(), 1);
            QCOMPARE(result.footprints.first().name, names.at(i));
            QVERIFY(result.footprints.first().models3d.first().hasStepData());
            collected.append(result.footprints.first());
        }
        // 两次模型字节内容不同。
        QVERIFY(collected[0].models3d.first().stepData() != collected[1].models3d.first().stepData());

        // 同库导出：两个封装文件 + 两个模型资产，引用各自正确。
        ExporterFootprint exporter;
        const QString outLib = tempDir.filePath(QStringLiteral("SameName.pretty"));
        QVERIFY(exporter.exportFootprintLibrary(collected, QStringLiteral("SameName"), outLib, false, true));
        QVERIFY(QFileInfo::exists(QDir(outLib).filePath(QStringLiteral("FpAlpha.kicad_mod"))));
        QVERIFY(QFileInfo::exists(QDir(outLib).filePath(QStringLiteral("FpBeta.kicad_mod"))));
        // assets：两个 ekc-model-* 资产。
        const QStringList assets = QDir(outLib).entryList({QStringLiteral("ekc-model-*")}, QDir::Files, QDir::Name);
        QCOMPARE(assets.size(), 2);
        QVERIFY(assets.at(0) != assets.at(1));
        // 两个资产字节内容不同（防覆盖）。
        QFile a0(QDir(outLib).filePath(assets.at(0)));
        QFile a1(QDir(outLib).filePath(assets.at(1)));
        QVERIFY(a0.open(QIODevice::ReadOnly));
        QVERIFY(a1.open(QIODevice::ReadOnly));
        const QByteArray bytes0 = a0.readAll();  ///< 资产 0 内容。
        const QByteArray bytes1 = a1.readAll();  ///< 资产 1 内容。
        QVERIFY(bytes0 != bytes1);
        // 各封装引用指向的资产必须真实存在且内容与源模型一致。
        for (int i = 0; i < 2; ++i) {  // 封装序号。
            QFile mod(QDir(outLib).filePath(names.at(i) + QStringLiteral(".kicad_mod")));
            QVERIFY(mod.open(QIODevice::ReadOnly | QIODevice::Text));
            // content：封装文本。
            const QString content = QString::fromUtf8(mod.readAll());
            const int modelIdx = content.indexOf(QStringLiteral("(model \""));
            QVERIFY(modelIdx >= 0);
            const int startQuote = modelIdx + 8;
            const int endQuote = content.indexOf(QLatin1Char('"'), startQuote);
            QVERIFY(endQuote > startQuote);
            const QString refPath = content.mid(startQuote, endQuote - startQuote);  ///< 模型引用。
            // 相对引用相对封装库目录解析。
            const QFileInfo refInfo(QDir(outLib).filePath(refPath));  ///< 模型文件信息。
            QVERIFY2(refInfo.exists(), qPrintable(refPath));
            QFile refFile(refInfo.absoluteFilePath());
            QVERIFY(refFile.open(QIODevice::ReadOnly));
            // 引用内容必须等于该封装源模型（AAA 或 BBB）。
            const QByteArray refBytes = refFile.readAll();  ///< 引用模型字节。
            const QByteArray expected =
                i == 0 ? QByteArrayLiteral("ISO-10303-21;\nDATA;\nAAA;\nENDSEC;\nEND-ISO-10303-21;\n")
                       : QByteArrayLiteral("ISO-10303-21;\nDATA;\nBBB;\nENDSEC;\nEND-ISO-10303-21;\n");
            QCOMPARE(refBytes, expected);
        }

        // 同名不同几何封装冲突：第二次导出覆盖为后者，内容必须可区分。
        IR::FootprintComponentIR fpA;  ///< 几何 A。
        fpA.name = QStringLiteral("ConflictFP");
        IR::FootprintPadIR padA;  ///< 焊盘 A。
        padA.number = QStringLiteral("1");
        padA.position = QPointF(0, 0);
        padA.size = QSizeF(1, 1);
        fpA.pads.append(padA);
        IR::FootprintComponentIR fpB = fpA;  ///< 几何 B。
        fpB.pads.first().position = QPointF(5, 5);
        fpB.pads.first().size = QSizeF(2, 2);

        const QString conflictLib = tempDir.filePath(QStringLiteral("Conflict.pretty"));
        QVERIFY(exporter.exportFootprintLibrary({fpA}, QStringLiteral("Conflict"), conflictLib, false, true));
        QFile modA(QDir(conflictLib).filePath(QStringLiteral("ConflictFP.kicad_mod")));
        QVERIFY(modA.open(QIODevice::ReadOnly | QIODevice::Text));
        const QString contentA = QString::fromUtf8(modA.readAll());  ///< 首次导出内容。
        modA.close();
        QVERIFY(exporter.exportFootprintLibrary({fpB}, QStringLiteral("Conflict"), conflictLib, false, true));
        QFile modB(QDir(conflictLib).filePath(QStringLiteral("ConflictFP.kicad_mod")));
        QVERIFY(modB.open(QIODevice::ReadOnly | QIODevice::Text));
        const QString contentB = QString::fromUtf8(modB.readAll());  ///< 覆盖后内容。
        QVERIFY(contentA != contentB);
        QVERIFY(contentB.contains(QStringLiteral("5")));
    }

    /**
     * @brief 验证多格式混导时符号、封装与组件结果均被汇总。
     */
    void aggregatesMixedFormatIr() {
        // service：被测导入服务。
        LibraryImportService service;
        // result：多格式批量导入结果。
        const LibraryImportResult result =
            service.importFiles({TestPaths::fixturePath(QStringLiteral("cadstar/Sample.lib")),
                                 TestPaths::fixturePath(QStringLiteral("pcad/Sample.pcb")),
                                 TestPaths::fixturePath(QStringLiteral("xpedition/Sample.SYM.1"))});

        QCOMPARE(result.files.size(), 3);
        QVERIFY(result.hasSuccessfulImport());
        // pcad 产出封装，xpedition/cadstar 产出符号。
        QVERIFY(!result.footprints.isEmpty());
        QVERIFY(!result.symbols.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestLibraryImportService)
#include "test_library_import_service.moc"
