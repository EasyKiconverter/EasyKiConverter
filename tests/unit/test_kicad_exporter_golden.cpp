#include "core/ir/FootprintDataConverter.h"
#include "core/ir/Model3DDataConverter.h"
#include "core/ir/SymbolDataConverter.h"
#include "core/kicad/ExporterFootprint.h"
#include "core/kicad/ExporterSymbol.h"
#include "models/FootprintData.h"
#include "models/Model3DData.h"
#include "models/SymbolData.h"
#include "tests/common/TestPaths.hpp"

#include <QFile>
#include <QTemporaryDir>
#include <QTest>

using namespace EasyKiConverter;
using namespace EasyKiConverter::Test;

class TestKiCadExporterGolden : public QObject {
    Q_OBJECT

private slots:
    /**
     * @brief 关闭三维写入时不得产生模型或引用。
     */
    void localModelExportRespectsDisabled3D();
    /**
     * @brief 独立检查 STEP 与 WRL 文件格式筛选。
     */
    void localModelExportRespectsFormatFlags();
    /**
     * @brief 绝对路径必须指向最终库而非暂存目录。
     */
    void localModelAbsoluteRefResolvesToFinalLibrary();

    /**
     * @brief 不安全或跨平台冲突的封装名必须在写入批次首项前被拒绝。
     */
    void rejectUnsafeLibraryNames() {
        for (const auto& name : QStringList{"../outside",
                                            "a/b",
                                            "a\\b",
                                            "",
                                            "CON",
                                            "aux.txt",
                                            "a.",
                                            "a ",
                                            "a:b",
                                            "first"}) {  // 外部名称及大小写冲突。
            QTemporaryDir root;  ///< 隔离每次导出可能触及的目录。
            QVERIFY(root.isValid());
            const QDir library(root.filePath("Safe.pretty"));  ///< 唯一允许的写入位置。
            QVERIFY(library.mkpath("."));
            IR::FootprintComponentIR valid;  ///< 排在错误条目前的有效封装。
            valid.name = "First";
            IR::FootprintComponentIR invalid;  ///< 来自源库的危险名称。
            invalid.name = name;
            ExporterFootprint writer;  ///< 直接调用底层库写入器。
            QVERIFY2(!writer.exportFootprintLibrary({valid, invalid}, "Safe", library.path()), qPrintable(name));
            QVERIFY(!writer.diagnostics().isEmpty());
            QVERIFY(library.isEmpty());
            QVERIFY(!QFileInfo::exists(root.filePath("outside.kicad_mod")));
        }
    }

#ifdef Q_OS_UNIX
    /**
     * @brief 拒绝已存在和悬空的封装文件链接，禁止影响外部文件。
     */
    void rejectLinkedFootprintOutput() {
        QTemporaryDir root;  ///< 隔离链接与目标文件。
        QVERIFY(root.isValid());
        const QDir library(root.filePath("Safe.pretty"));  ///< 封装库目录。
        QVERIFY(library.mkpath("."));
        QFile target(root.filePath("external"));  ///< 原本不存在的链接目标。
        QVERIFY(QFile::link(target.fileName(), library.filePath("Entry.kicad_mod")));
        IR::FootprintComponentIR fp;  ///< 将要写入链接位置的封装。
        fp.name = "Entry";
        ExporterFootprint writer;  ///< 直接验证写入边界。
        QVERIFY(!writer.exportFootprintLibrary({fp}, "Safe", library.path()));
        QVERIFY(!target.exists());
        QVERIFY(target.open(QIODevice::WriteOnly));
        QCOMPARE(target.write("user"), 4);
        target.close();
        QVERIFY(!writer.exportFootprintLibrary({fp}, "Safe", library.path()));
        QVERIFY(target.open(QIODevice::ReadOnly));
        QCOMPARE(target.readAll(), QByteArray("user"));
    }
#endif

    // 验证基本符号库导出结果与黄金文件一致。
    /**
     * @brief 验证 testSymbolLibraryMatchesGolden 测试场景。
     */
    void testSymbolLibraryMatchesGolden() {
        // tempDir：测试使用的文件系统路径。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        // outputPath：测试使用的文件系统路径。
        const QString outputPath = tempDir.filePath(QStringLiteral("GoldenLib.kicad_sym"));

        // exporter：负责生成测试输出的导出器实例。
        ExporterSymbol exporter;
        // irSymbol：测试用符号数据。
        auto irSymbol = IR::toSymbolIR(makeSymbol());
        QVERIFY(exporter.exportSymbolLibrary({irSymbol}, QStringLiteral("GoldenLib"), outputPath, false, false));

        // error：测试期间收集的错误或诊断信息。
        QString error;
        // actual：测试得到的实际结果数据。
        const QString actual = TestPaths::readText(outputPath, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QVERIFY2(
            TestPaths::compareTextToGolden(actual, QStringLiteral("kicad/golden_symbol_library.kicad_sym"), &error),
            qPrintable(error));
    }

    // 验证基本封装导出结果与黄金文件一致。
    /**
     * @brief 验证 testFootprintMatchesGolden 测试场景。
     */
    void testFootprintMatchesGolden() {
        // tempDir：测试使用的文件系统路径。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        // outputPath：测试使用的文件系统路径。
        const QString outputPath = tempDir.filePath(QStringLiteral("GOLDEN_FOOTPRINT.kicad_mod"));

        // exporter：负责生成测试输出的导出器实例。
        ExporterFootprint exporter;
        // irFootprint：测试用封装数据。
        auto irFootprint = IR::toFootprintIR(makeFootprint());
        QVERIFY(exporter.exportFootprint(irFootprint, outputPath));

        // error：测试期间收集的错误或诊断信息。
        QString error;
        // actual：测试得到的实际结果数据。
        const QString actual = TestPaths::readText(outputPath, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QVERIFY2(TestPaths::compareTextToGolden(actual, QStringLiteral("kicad/golden_footprint.kicad_mod"), &error),
                 qPrintable(error));
    }

    // 验证带三维模型引用的封装导出结果。
    /**
     * @brief 验证 testFootprintWith3DMatchesGolden 测试场景。
     */
    void testFootprintWith3DMatchesGolden() {
        // tempDir：测试使用的文件系统路径。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        // outputPath：测试使用的文件系统路径。
        const QString outputPath = tempDir.filePath(QStringLiteral("FOOTPRINT_WITH_3D.kicad_mod"));

        // exporter：负责生成测试输出的导出器实例。
        ExporterFootprint exporter;
        // irFootprint：测试用封装数据。
        auto irFootprint = IR::toFootprintIR(makeFootprintWith3D());
        QVERIFY(exporter.exportFootprint(irFootprint,
                                         outputPath,
                                         QStringLiteral("../GoldenLib.3dmodels/FOOTPRINT_WITH_3D.wrl"),
                                         QStringLiteral("../GoldenLib.3dmodels/FOOTPRINT_WITH_3D.step")));

        // error：测试期间收集的错误或诊断信息。
        QString error;
        // actual：测试得到的实际结果数据。
        const QString actual = TestPaths::readText(outputPath, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QVERIFY2(
            TestPaths::compareTextToGolden(actual, QStringLiteral("kicad/golden_footprint_with_3d.kicad_mod"), &error),
            qPrintable(error));
    }

    // 验证复杂焊盘、文本和区域的封装导出结果。
    /**
     * @brief 验证 testComplexFootprintMatchesGolden 测试场景。
     */
    void testComplexFootprintMatchesGolden() {
        // tempDir：测试使用的文件系统路径。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        // outputPath：测试使用的文件系统路径。
        const QString outputPath = tempDir.filePath(QStringLiteral("COMPLEX_FOOTPRINT.kicad_mod"));

        // exporter：负责生成测试输出的导出器实例。
        ExporterFootprint exporter;
        // irComplexFootprint：测试用封装数据。
        auto irComplexFootprint = IR::toFootprintIR(makeComplexFootprint());
        QVERIFY(exporter.exportFootprint(irComplexFootprint, outputPath));

        // error：测试期间收集的错误或诊断信息。
        QString error;
        // actual：测试得到的实际结果数据。
        const QString actual = TestPaths::readText(outputPath, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QVERIFY2(
            TestPaths::compareTextToGolden(actual, QStringLiteral("kicad/golden_complex_footprint.kicad_mod"), &error),
            qPrintable(error));
    }

    // 验证多个符号合并到同一库文件时的输出结果。
    /**
     * @brief 验证 testMultiComponentLibraryMatchesGolden 测试场景。
     */
    void testMultiComponentLibraryMatchesGolden() {
        // tempDir：测试使用的文件系统路径。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        // outputPath：测试使用的文件系统路径。
        const QString outputPath = tempDir.filePath(QStringLiteral("MultiLib.kicad_sym"));

        // exporter：负责生成测试输出的导出器实例。
        ExporterSymbol exporter;
        // irCap：测试用电容器件 IR 数据。
        auto irCap = IR::toSymbolIR(makeCapacitorSymbol());
        // irInd：测试用电感器件 IR 数据。
        auto irInd = IR::toSymbolIR(makeInductorSymbol());
        QVERIFY(exporter.exportSymbolLibrary({irCap, irInd}, QStringLiteral("MultiLib"), outputPath, false, false));

        // error：测试期间收集的错误或诊断信息。
        QString error;
        // actual：测试得到的实际结果数据。
        const QString actual = TestPaths::readText(outputPath, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QVERIFY2(TestPaths::compareTextToGolden(
                     actual, QStringLiteral("kicad/golden_multi_component_lib.kicad_sym"), &error),
                 qPrintable(error));
    }

    // 验证单部分符号使用来源中心并保留引脚名称元数据。
    /**
     * @brief 验证 testSinglePartSymbolUsesHeadCenterAndPinNameMetadata 测试场景。
     */
    void testSinglePartSymbolUsesHeadCenterAndPinNameMetadata() {
        // symbol：测试用符号数据。
        SymbolData symbol;
        // info：测试用元数据对象。
        SymbolInfo info;
        info.name = QStringLiteral("MT2492");
        symbol.setInfo(info);

        // bbox：测试用几何边界框。
        SymbolBBox bbox;
        bbox.x = 349.0;
        bbox.y = 279.6;
        bbox.width = 102.0;
        bbox.height = 40.4;
        bbox.headX = 400.0;
        bbox.headY = 300.0;
        bbox.hasHeadCenter = true;
        symbol.setBbox(bbox);

        // pin：测试用引脚数据。
        SymbolPin pin;
        pin.settings.posX = 350.0;
        pin.settings.posY = 290.0;
        pin.settings.rotation = 0;
        pin.settings.spicePinNumber = QStringLiteral("1");
        pin.name.posX = 372.0;
        pin.name.posY = 290.0;
        pin.name.isDisplayed = true;
        pin.name.text = QStringLiteral("IN");
        pin.name.textAnchor = QStringLiteral("start");
        symbol.setPins({pin});

        // ir：测试用统一中间表示数据。
        const IR::SymbolComponentIR ir = IR::toSymbolIR(symbol);
        QCOMPARE(ir.pins.size(), 1);
        QVERIFY(qAbs(ir.pins.first().position.x() + 12.7) < 1e-6);
        QVERIFY(qAbs(ir.pins.first().position.y() - 2.54) < 1e-6);
        QVERIFY(qAbs(ir.pins.first().namePosition.x() + 7.112) < 1e-6);
        QVERIFY(qAbs(ir.pins.first().namePosition.y() - 2.54) < 1e-6);
        QCOMPARE(ir.pins.first().nameAnchor, QStringLiteral("start"));
    }

    // 验证 C146335 的实际引脚坐标在最终 KiCad 文件中保持栅格对齐。
    /**
     * @brief 验证 testC146335PreservesLogicalOriginForGridAlignedPins 测试场景。
     */
    void testC146335PreservesLogicalOriginForGridAlignedPins() {
        // symbol：测试用符号数据。
        SymbolData symbol;
        // info：测试用元数据对象。
        SymbolInfo info;
        info.name = QStringLiteral("CUS10S30,H3F");
        info.prefix = QStringLiteral("D");
        symbol.setInfo(info);

        // C146335 的实际 EasyEDA CAD 数据：head=(400,300)，BBox=(379,293,42,15)。
        SymbolBBox bbox;
        bbox.x = 379.0;
        bbox.y = 293.0;
        bbox.width = 42.0;
        bbox.height = 15.0;
        bbox.headX = 400.0;
        bbox.headY = 300.0;
        bbox.hasHeadCenter = true;
        symbol.setBbox(bbox);

        // pinRight：测试用引脚数据。
        SymbolPin pinRight;
        pinRight.settings.posX = 420.0;
        pinRight.settings.posY = 300.0;
        pinRight.settings.rotation = 0;
        pinRight.settings.spicePinNumber = QStringLiteral("2");
        pinRight.pinPath.path = QStringLiteral("M 420 300 h -15");
        symbol.addPin(pinRight);

        // pinLeft：测试用引脚数据。
        SymbolPin pinLeft;
        pinLeft.settings.posX = 380.0;
        pinLeft.settings.posY = 300.0;
        pinLeft.settings.rotation = 180;
        pinLeft.settings.spicePinNumber = QStringLiteral("1");
        pinLeft.pinPath.path = QStringLiteral("M 380 300 h 15");
        symbol.addPin(pinLeft);

        // body：测试用主体数据。
        SymbolPolyline body;
        body.points = QStringLiteral("392 294 392 293 394 293 394 308 396 308 396 307");
        symbol.addPolyline(body);

        // triangle：测试用三角形图元。
        SymbolPath triangle;
        triangle.paths = QStringLiteral("M 405 294 L 395 300 L 405 307 Z");
        symbol.addPath(triangle);

        // ir：测试用统一中间表示数据。
        const IR::SymbolComponentIR ir = IR::toSymbolIR(symbol);
        QVERIFY(ir.preserveLogicalOrigin);
        QCOMPARE(ir.pins.size(), 2);
        QVERIFY(qAbs(ir.pins[0].position.y()) < 1e-9);
        QVERIFY(qAbs(ir.pins[1].position.y()) < 1e-9);

        // tempDir：测试使用的文件系统路径。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        // outputPath：测试使用的文件系统路径。
        const QString outputPath = tempDir.filePath(QStringLiteral("C146335.kicad_sym"));
        // exporter：负责生成测试输出的导出器实例。
        ExporterSymbol exporter;
        QVERIFY(exporter.exportSymbol(ir, outputPath));

        // error：测试期间收集的错误或诊断信息。
        QString error;
        // actual：测试得到的实际结果数据。
        const QString actual = TestPaths::readText(outputPath, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QVERIFY(actual.contains(QStringLiteral("      (at 5.08 0.00 180)")));
        QVERIFY(actual.contains(QStringLiteral("      (at -5.08 0.00 0)")));
    }

    // 验证多部件符号各单元的图形和引脚导出结果。
    /**
     * @brief 验证 testMultiPartSymbolMatchesGolden 测试场景。
     */
    void testMultiPartSymbolMatchesGolden() {
        // tempDir：测试使用的文件系统路径。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        // outputPath：测试使用的文件系统路径。
        const QString outputPath = tempDir.filePath(QStringLiteral("MultiPartLib.kicad_sym"));

        // exporter：负责生成测试输出的导出器实例。
        ExporterSymbol exporter;
        // irMultiPart：测试使用的元器件标识或名称。
        auto irMultiPart = IR::toSymbolIR(makeMultiPartSymbol());
        QVERIFY(exporter.exportSymbolLibrary({irMultiPart}, QStringLiteral("MultiPartLib"), outputPath, false, false));

        // error：测试期间收集的错误或诊断信息。
        QString error;
        // actual：测试得到的实际结果数据。
        const QString actual = TestPaths::readText(outputPath, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QVERIFY2(
            TestPaths::compareTextToGolden(actual, QStringLiteral("kicad/golden_multi_part_symbol.kicad_sym"), &error),
            qPrintable(error));
    }

    // 验证特殊字符属性在符号库中的转义和布局结果。
    /**
     * @brief 验证 testSymbolWithSpecialCharsMatchesGolden 测试场景。
     */
    void testSymbolWithSpecialCharsMatchesGolden() {
        // tempDir：测试使用的文件系统路径。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        // outputPath：测试使用的文件系统路径。
        const QString outputPath = tempDir.filePath(QStringLiteral("SpecialLib.kicad_sym"));

        // exporter：负责生成测试输出的导出器实例。
        ExporterSymbol exporter;
        // irResistor：测试用电阻器件 IR 数据。
        auto irResistor = IR::toSymbolIR(makeResistorSymbol());
        QVERIFY(exporter.exportSymbolLibrary({irResistor}, QStringLiteral("SpecialLib"), outputPath, false, false));

        // error：测试期间收集的错误或诊断信息。
        QString error;
        // actual：测试得到的实际结果数据。
        const QString actual = TestPaths::readText(outputPath, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QVERIFY2(TestPaths::compareTextToGolden(
                     actual, QStringLiteral("kicad/golden_symbol_with_special_chars.kicad_sym"), &error),
                 qPrintable(error));
    }

private:
    // 构造基本符号黄金测试数据。
    /**
     * @brief 验证 makeSymbol 测试场景。
     */
    SymbolData makeSymbol() const {
        // symbol：测试用符号数据。
        SymbolData symbol;

        // info：测试用元数据对象。
        SymbolInfo info;
        info.name = QStringLiteral("GOLDEN_SYMBOL");
        info.prefix = QStringLiteral("U");
        info.package = QStringLiteral("GOLDEN_FOOTPRINT");
        info.lcscId = QStringLiteral("C12345");
        symbol.setInfo(info);
        symbol.setBbox({0, 0, 0, 0});

        return symbol;
    }

    // 构造基本封装黄金测试数据。
    /**
     * @brief 验证 makeFootprint 测试场景。
     */
    FootprintData makeFootprint() const {
        // footprint：测试用封装数据。
        FootprintData footprint;

        // info：测试用元数据对象。
        FootprintInfo info;
        info.name = QStringLiteral("GOLDEN_FOOTPRINT");
        footprint.setInfo(info);
        footprint.setBbox({0, 0, 0, 0});

        FootprintPad pad{};
        pad.shape = QStringLiteral("rect");
        pad.centerX = 0;
        pad.centerY = 0;
        pad.width = 20;
        pad.height = 10;
        pad.layerId = 1;
        pad.number = QStringLiteral("1");
        pad.rotation = 0;
        footprint.addPad(pad);

        return footprint;
    }

    // 构造覆盖复杂图元的封装测试数据。
    /**
     * @brief 验证 makeComplexFootprint 测试场景。
     */
    FootprintData makeComplexFootprint() const {
        // footprint：测试用封装数据。
        FootprintData footprint;

        // info：测试用元数据对象。
        FootprintInfo info;
        info.name = QStringLiteral("COMPLEX_FOOTPRINT");
        info.description = QStringLiteral("Through-hole and custom pad coverage");
        footprint.setInfo(info);
        footprint.setBbox({-20, -15, 40, 30});

        FootprintPad thruHolePad{};
        thruHolePad.shape = QStringLiteral("circle");
        thruHolePad.centerX = -10;
        thruHolePad.centerY = 0;
        thruHolePad.width = 8;
        thruHolePad.height = 8;
        thruHolePad.layerId = 11;
        thruHolePad.number = QStringLiteral("1");
        thruHolePad.holeRadius = 2;
        thruHolePad.isPlated = true;  // 该基准封装的一号电气焊盘为镀铜通孔。
        thruHolePad.rotation = 90;
        footprint.addPad(thruHolePad);

        FootprintPad customPad{};
        customPad.shape = QStringLiteral("polygon");
        customPad.centerX = 10;
        customPad.centerY = 0;
        customPad.width = 4;
        customPad.height = 4;
        customPad.layerId = 1;
        customPad.number = QStringLiteral("2");
        customPad.points = QStringLiteral("8 -2 12 -2 12 2 8 2");
        footprint.addPad(customPad);

        FootprintText text{};
        text.type = QStringLiteral("L");
        text.centerX = 0;
        text.centerY = -10;
        text.strokeWidth = 0.6;
        text.layerId = 3;
        text.fontSize = 5;
        text.text = QStringLiteral("PIN1");
        text.isDisplayed = true;
        footprint.addText(text);

        FootprintSolidRegion fabRegion{};
        fabRegion.path = QStringLiteral("M -15 -5 L 15 -5 L 15 5 L -15 5 Z");
        fabRegion.layerId = 100;
        fabRegion.fillStyle = QStringLiteral("solid");
        footprint.addSolidRegion(fabRegion);

        FootprintSolidRegion courtyard{};
        courtyard.path = QStringLiteral("M -20 -15 L 20 -15 L 20 15 L -20 15 Z");
        courtyard.layerId = 99;
        courtyard.fillStyle = QStringLiteral("solid");
        footprint.addSolidRegion(courtyard);

        return footprint;
    }

    // 构造带三维模型信息的封装测试数据。
    /**
     * @brief 验证 makeFootprintWith3D 测试场景。
     */
    FootprintData makeFootprintWith3D() const {
        // footprint：测试用封装数据。
        FootprintData footprint;

        // info：测试用元数据对象。
        FootprintInfo info;
        info.name = QStringLiteral("FOOTPRINT_WITH_3D");
        info.description = QStringLiteral("Footprint with 3D model references");
        info.type = QStringLiteral("smd");
        footprint.setInfo(info);
        footprint.setBbox({0, 0, 0, 0});

        FootprintPad pad1{};
        pad1.shape = QStringLiteral("rect");
        pad1.centerX = -6;
        pad1.centerY = 0;
        pad1.width = 5;
        pad1.height = 7;
        pad1.layerId = 1;
        pad1.number = QStringLiteral("1");
        pad1.rotation = 0;
        footprint.addPad(pad1);

        FootprintPad pad2{};
        pad2.shape = QStringLiteral("rect");
        pad2.centerX = 6;
        pad2.centerY = 0;
        pad2.width = 5;
        pad2.height = 7;
        pad2.layerId = 1;
        pad2.number = QStringLiteral("2");
        pad2.rotation = 0;
        footprint.addPad(pad2);

        // model3D：测试使用的配置值或状态。
        Model3DData model3D;
        model3D.setName(QStringLiteral("FOOTPRINT_WITH_3D"));
        model3D.setTranslation({0.0, -0.1, 0.0});
        footprint.setModel3D(model3D);

        return footprint;
    }

    // 构造电容符号黄金测试数据。
    /**
     * @brief 验证 makeCapacitorSymbol 测试场景。
     */
    SymbolData makeCapacitorSymbol() const {
        // symbol：测试用符号数据。
        SymbolData symbol;

        // info：测试用元数据对象。
        SymbolInfo info;
        info.name = QStringLiteral("CAPACITOR_0402");
        info.prefix = QStringLiteral("C");
        info.package = QStringLiteral("0402_C");
        info.lcscId = QStringLiteral("C23186");
        symbol.setInfo(info);
        symbol.setBbox({-6, -6, 12, 12});

        // pl1：测试用第一层数据。
        SymbolPolyline pl1;
        pl1.points = QStringLiteral("-6 -6 6 -6");
        pl1.strokeWidth = 0;
        pl1.fillColor = false;
        pl1.isLocked = true;
        symbol.addPolyline(pl1);

        // pl2：测试用第二层数据。
        SymbolPolyline pl2;
        pl2.points = QStringLiteral("-6 6 6 6");
        pl2.strokeWidth = 0;
        pl2.fillColor = false;
        pl2.isLocked = true;
        symbol.addPolyline(pl2);

        SymbolPin pin1{};
        pin1.settings.posX = 0;
        pin1.settings.posY = 20;
        pin1.settings.rotation = 90;
        pin1.settings.spicePinNumber = QStringLiteral("1");
        pin1.settings.type = PinType::Unspecified;
        pin1.pinPath.path = QStringLiteral("M 0 20 v -14");
        pin1.name.text = QStringLiteral("~");
        symbol.addPin(pin1);

        SymbolPin pin2{};
        pin2.settings.posX = 0;
        pin2.settings.posY = -20;
        pin2.settings.rotation = 270;
        pin2.settings.spicePinNumber = QStringLiteral("2");
        pin2.settings.type = PinType::Unspecified;
        pin2.pinPath.path = QStringLiteral("M 0 -20 v 14");
        pin2.name.text = QStringLiteral("~");
        symbol.addPin(pin2);

        return symbol;
    }

    // 构造电感符号黄金测试数据。
    /**
     * @brief 验证 makeInductorSymbol 测试场景。
     */
    SymbolData makeInductorSymbol() const {
        // symbol：测试用符号数据。
        SymbolData symbol;

        // info：测试用元数据对象。
        SymbolInfo info;
        info.name = QStringLiteral("INDUCTOR_0603");
        info.prefix = QStringLiteral("L");
        info.package = QStringLiteral("0603_L");
        info.lcscId = QStringLiteral("C34567");
        symbol.setInfo(info);
        symbol.setBbox({0, -5, 20, 10});

        // arc1：测试用第一条圆弧。
        SymbolArc arc1;
        arc1.path.append(QPointF(0, 0));
        arc1.path.append(QPointF(5, -5));
        arc1.path.append(QPointF(10, 0));
        arc1.strokeWidth = 0;
        arc1.fillColor = false;
        arc1.isLocked = true;
        symbol.addArc(arc1);

        // arc2：测试用第二条圆弧。
        SymbolArc arc2;
        arc2.path.append(QPointF(10, 0));
        arc2.path.append(QPointF(15, -5));
        arc2.path.append(QPointF(20, 0));
        arc2.strokeWidth = 0;
        arc2.fillColor = false;
        arc2.isLocked = true;
        symbol.addArc(arc2);

        SymbolPin pin1{};
        pin1.settings.posX = -10;
        pin1.settings.posY = 0;
        pin1.settings.rotation = 0;
        pin1.settings.spicePinNumber = QStringLiteral("1");
        pin1.settings.type = PinType::Unspecified;
        pin1.pinPath.path = QStringLiteral("M -10 0 h -10");
        pin1.name.text = QStringLiteral("~");
        symbol.addPin(pin1);

        SymbolPin pin2{};
        pin2.settings.posX = 30;
        pin2.settings.posY = 0;
        pin2.settings.rotation = 180;
        pin2.settings.spicePinNumber = QStringLiteral("2");
        pin2.settings.type = PinType::Unspecified;
        pin2.pinPath.path = QStringLiteral("M 30 0 h 10");
        pin2.name.text = QStringLiteral("~");
        symbol.addPin(pin2);

        return symbol;
    }

    // 构造多部件符号黄金测试数据。
    /**
     * @brief 验证 makeMultiPartSymbol 测试场景。
     */
    SymbolData makeMultiPartSymbol() const {
        // symbol：测试用符号数据。
        SymbolData symbol;

        // info：测试用元数据对象。
        SymbolInfo info;
        info.name = QStringLiteral("MULTI_PART_LOGIC");
        info.prefix = QStringLiteral("U");
        info.package = QStringLiteral("SOIC-8");
        info.lcscId = QStringLiteral("C424242");
        symbol.setInfo(info);
        symbol.setBbox({0, 0, 40, 40});

        SymbolPart part1{};
        part1.unitNumber = 0;

        SymbolPolygon polygon{};
        polygon.points = QStringLiteral("0 0 10 0 10 10 0 10");
        polygon.strokeWidth = 0;
        polygon.fillColor = true;
        part1.polygons.append(polygon);

        SymbolText text{};
        text.posX = 5;
        text.posY = 5;
        text.textSize = 5;
        text.text = QStringLiteral("A");
        text.visible = true;
        part1.texts.append(text);

        // invertedPin：测试用引脚数据。
        SymbolPin invertedPin = makePin(-10, 5, 0, QStringLiteral("IN A"), QStringLiteral("1"), PinType::Input);
        invertedPin.dot.isDisplayed = true;
        part1.pins.append(invertedPin);

        // clockPin：测试用引脚数据。
        SymbolPin clockPin = makePin(20, 5, 180, QStringLiteral("CLK"), QStringLiteral("2"), PinType::Input);
        clockPin.clock.isDisplayed = true;
        part1.pins.append(clockPin);

        SymbolPart part2{};
        part2.unitNumber = 1;

        SymbolPath path{};
        path.paths = QStringLiteral("M 0 20 L 10 20 L 10 30 L 0 30 Z");
        path.strokeWidth = 0;
        path.fillColor = false;
        part2.paths.append(path);

        SymbolPin invertedClockPin =
            makePin(-10, 25, 0, QStringLiteral("IN B"), QStringLiteral("3"), PinType::Bidirectional);
        invertedClockPin.dot.isDisplayed = true;
        invertedClockPin.clock.isDisplayed = true;
        part2.pins.append(invertedClockPin);

        // outputPin：测试得到的实际结果数据。
        SymbolPin outputPin = makePin(20, 25, 180, QStringLiteral("OUT"), QStringLiteral("4"), PinType::Output);
        part2.pins.append(outputPin);

        symbol.setParts({part1, part2});
        return symbol;
    }

    // 构造包含特殊字符属性的电阻符号测试数据。
    /**
     * @brief 验证 makeResistorSymbol 测试场景。
     * @param y 测试图元的坐标值。
     * @param rotation 测试图元的旋转角度。
     * @param name 测试使用的标识或名称。
     * @param number 引脚编号。
     * @param type 测试引脚或图元的类型。
     */
    SymbolData makeResistorSymbol() const {
        // symbol：测试用符号数据。
        SymbolData symbol;

        // info：测试用元数据对象。
        SymbolInfo info;
        info.name = QStringLiteral("RESISTOR_0402");
        info.prefix = QStringLiteral("R");
        info.package = QStringLiteral("0603_R");
        info.lcscId = QStringLiteral("C12345");
        info.description = QStringLiteral("10K \"thin film\"\n±1%");
        symbol.setInfo(info);
        symbol.setBbox({-5, -10, 10, 30});

        // pl1：测试用第一层数据。
        SymbolPolyline pl1;
        pl1.points = QStringLiteral("0 20 0 10");
        pl1.strokeWidth = 0;
        pl1.fillColor = false;
        pl1.isLocked = true;
        symbol.addPolyline(pl1);

        // pl2：测试用第二层数据。
        SymbolPolyline pl2;
        pl2.points = QStringLiteral("0 -10 0 -20");
        pl2.strokeWidth = 0;
        pl2.fillColor = false;
        pl2.isLocked = true;
        symbol.addPolyline(pl2);

        // rect：测试用矩形图元。
        SymbolRectangle rect;
        rect.posX = -5;
        rect.posY = 10;
        rect.width = 10;
        rect.height = -20;
        rect.strokeWidth = 0;
        rect.fillColor = QString();
        rect.isLocked = true;
        symbol.addRectangle(rect);

        SymbolPin pin1{};
        pin1.settings.posX = 0;
        pin1.settings.posY = 30;
        pin1.settings.rotation = 90;
        pin1.settings.spicePinNumber = QStringLiteral("1");
        pin1.settings.type = PinType::Unspecified;
        pin1.pinPath.path = QStringLiteral("M 0 30 v -10");
        pin1.name.text = QStringLiteral("~");
        symbol.addPin(pin1);

        SymbolPin pin2{};
        pin2.settings.posX = 0;
        pin2.settings.posY = -30;
        pin2.settings.rotation = 270;
        pin2.settings.spicePinNumber = QStringLiteral("2");
        pin2.settings.type = PinType::Unspecified;
        pin2.pinPath.path = QStringLiteral("M 0 -30 v 10");
        pin2.name.text = QStringLiteral("~");
        symbol.addPin(pin2);

        return symbol;
    }

    /**
     * @brief 验证 makePin 测试场景。
     * @param x 测试图元的坐标值。
     * @param y 测试图元的坐标值。
     * @param rotation 测试图元的旋转角度。
     * @param name 测试使用的标识或名称。
     * @param number 引脚编号。
     * @param type 测试引脚或图元的类型。
     */
    SymbolPin makePin(double x, double y, int rotation, const QString& name, const QString& number, PinType type)
        const {
        SymbolPin pin{};
        pin.settings.posX = x;
        pin.settings.posY = y;
        pin.settings.rotation = rotation;
        pin.settings.spicePinNumber = number;
        pin.settings.type = type;
        // 两侧引脚从连接点沿主体方向延伸 10 个源单位。
        pin.pinPath.path = QStringLiteral("M %1 %2 h %3").arg(x).arg(y).arg(rotation == 0 ? 10 : -10);
        pin.name.text = name;
        return pin;
    }
};

/**
     * @brief 验证关闭 3D 导出时不写本地模型文件与引用。
     */
void TestKiCadExporterGolden::localModelExportRespectsDisabled3D() {
    // tempDir：输出目录。
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    IR::FootprintComponentIR fp;  ///< 含本地模型的封装。
    fp.name = QStringLiteral("LOCAL_FP");
    IR::FootprintPadIR pad;  ///< 最小焊盘。
    pad.number = QStringLiteral("1");
    pad.position = QPointF(0, 0);
    pad.size = QSizeF(1, 1);
    fp.pads.append(pad);
    IR::Model3DIR model;  ///< 本地 STEP 模型。
    model.setName(QStringLiteral("local.step"));
    model.sourceReference = QStringLiteral("local.step");
    model.setStepData(QByteArrayLiteral("ISO-10303-21;\nDATA;\nENDSEC;\nEND-ISO-10303-21;\n"));
    model.scale = {1, 1, 1};
    fp.models3d.append(model);

    ExporterFootprint exporter;
    const QString outDir = tempDir.filePath(QStringLiteral("LibOff.pretty"));  ///< 输出封装目录。
    QVERIFY(exporter.exportFootprintLibrary({fp}, QStringLiteral("LibOff"), outDir, false, false));
    // entries：输出目录条目。
    const QStringList entries = QDir(outDir).entryList(QDir::Files | QDir::NoDotAndDotDot);
    for (const QString& entry : entries) {  // 当前输出文件。
        QVERIFY2(!entry.contains(QStringLiteral("ekc-model")), qPrintable(entry));
        // content：封装文本。
        QFile modelFile(QDir(outDir).filePath(entry));  ///< 当前封装文件。
        if (!modelFile.open(QIODevice::ReadOnly))
            continue;
        const QString content = QString::fromUtf8(modelFile.readAll());
        QVERIFY2(!content.contains(QStringLiteral("(model")), "no model ref when 3D disabled");
    }
}

/**
     * @brief 验证仅 STEP / 仅 WRL / 双格式写出对应模型文件。
     */
void TestKiCadExporterGolden::localModelExportRespectsFormatFlags() {
    // tempDir：输出根目录。
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    IR::FootprintComponentIR fp;  ///< 含 STEP+WRL 的封装。
    fp.name = QStringLiteral("LOCAL_FP");
    IR::FootprintPadIR pad;  ///< 最小焊盘。
    pad.number = QStringLiteral("1");
    pad.position = QPointF(0, 0);
    pad.size = QSizeF(1, 1);
    fp.pads.append(pad);
    IR::Model3DIR stepModel;  ///< STEP 模型。
    stepModel.setName(QStringLiteral("m.step"));
    stepModel.sourceReference = QStringLiteral("m.step");
    stepModel.setStepData(QByteArrayLiteral("ISO-STEP"));
    stepModel.scale = {1, 1, 1};
    IR::Model3DIR wrlModel;  ///< WRL 模型。
    wrlModel.setName(QStringLiteral("m.wrl"));
    wrlModel.sourceReference = QStringLiteral("m.wrl");
    wrlModel.wrlData = QByteArrayLiteral("#VRML V2.0 utf8");
    wrlModel.scale = {1, 1, 1};
    fp.models3d = {stepModel, wrlModel};

    // stepOnly：仅 STEP。
    ExporterFootprint stepExporter;
    const QString stepDir = tempDir.filePath(QStringLiteral("LibStep.pretty"));  ///< STEP 输出目录。
    QVERIFY(stepExporter.exportFootprintLibrary({fp}, QStringLiteral("LibStep"), stepDir, false, true));
    const QStringList stepEntries = QDir(stepDir).entryList(QDir::Files | QDir::NoDotAndDotDot);
    bool hasStep = false;  ///< 是否写出 STEP。
    bool hasWrl = false;  ///< 是否写出 WRL。
    for (const QString& entry : stepEntries) {  // 当前文件。
        if (entry.endsWith(QStringLiteral(".step")))
            hasStep = true;
        if (entry.endsWith(QStringLiteral(".wrl")))
            hasWrl = true;
    }
    QVERIFY(hasStep);
    QVERIFY(!hasWrl);

    // wrlOnly：仅 WRL。
    ExporterFootprint wrlExporter;
    const QString wrlDir = tempDir.filePath(QStringLiteral("LibWrl.pretty"));  ///< WRL 输出目录。
    QVERIFY(wrlExporter.exportFootprintLibrary({fp}, QStringLiteral("LibWrl"), wrlDir, true, false));
    const QStringList wrlEntries = QDir(wrlDir).entryList(QDir::Files | QDir::NoDotAndDotDot);
    hasStep = false;
    hasWrl = false;
    for (const QString& entry : wrlEntries) {  // 当前文件。
        if (entry.endsWith(QStringLiteral(".step")))
            hasStep = true;
        if (entry.endsWith(QStringLiteral(".wrl")))
            hasWrl = true;
    }
    QVERIFY(!hasStep);
    QVERIFY(hasWrl);
}

/**
     * @brief 验证绝对模型引用指向最终库目录且文件真实存在。
     */
void TestKiCadExporterGolden::localModelAbsoluteRefResolvesToFinalLibrary() {
    // root：独立测试根（可位于任意路径，不限 /tmp）。
    QTemporaryDir root;
    QVERIFY(root.isValid());
    // staging：事务暂存目录。
    const QString staging = root.filePath(QStringLiteral("staging"));
    QVERIFY(QDir().mkpath(staging));
    // finalRoot：最终输出根目录。
    const QString finalRoot = root.filePath(QStringLiteral("final"));
    QVERIFY(QDir().mkpath(finalRoot));

    IR::FootprintComponentIR fp;  ///< 含本地 STEP 的封装。
    fp.name = QStringLiteral("ABS_FP");
    IR::FootprintPadIR pad;  ///< 最小焊盘。
    pad.number = QStringLiteral("1");
    pad.position = QPointF(0, 0);
    pad.size = QSizeF(1, 1);
    fp.pads.append(pad);
    IR::Model3DIR model;  ///< 本地模型。
    model.setName(QStringLiteral("m.step"));
    model.sourceReference = QStringLiteral("m.step");
    model.setStepData(QByteArrayLiteral("ISO-10303-21;\nDATA;\nENDSEC;\nEND-ISO-10303-21;\n"));
    model.scale = {1, 1, 1};
    fp.models3d.append(model);

    // 暂存写入：库名 LibAbs，模型资产落在暂存 .pretty 内。
    ExporterFootprint exporter;
    const QString stagedLib = QDir(staging).filePath(QStringLiteral("LibAbs.pretty"));  ///< 暂存库目录。
    QVERIFY(exporter.exportFootprintLibrary(
        {fp}, QStringLiteral("LibAbs"), stagedLib, false, true, false, false, QString(), QString(), true, finalRoot));

    // 事务提交：暂存目录移动到最终库目录。
    const QString finalLib = QDir(finalRoot).filePath(QStringLiteral("LibAbs.pretty"));  ///< 最终库目录。
    QVERIFY(QDir().rename(stagedLib, finalLib));

    // modPath：最终封装文件。
    const QString modPath = QDir(finalLib).filePath(QStringLiteral("ABS_FP.kicad_mod"));
    QVERIFY(QFileInfo::exists(modPath));
    QFile mod(modPath);
    QVERIFY(mod.open(QIODevice::ReadOnly | QIODevice::Text));
    // content：封装文本。
    const QString content = QString::fromUtf8(mod.readAll());
    // 解析 model 引用并验证指向真实存在的最终模型文件。
    int refCount = 0;  ///< 模型引用数量。
    const QStringList lines = content.split(QLatin1Char('\n'));  ///< 封装文本行。
    for (const QString& line : lines) {  // 当前行。
        const int modelIdx = line.indexOf(QStringLiteral("(model \""));  ///< 模型引用起点。
        if (modelIdx < 0)
            continue;
        const int startQuote = modelIdx + 8;  ///< 路径起始引号后。
        const int endQuote = line.indexOf(QLatin1Char('"'), startQuote);  ///< 路径结束引号。
        QVERIFY(endQuote > startQuote);
        const QString refPath = line.mid(startQuote, endQuote - startQuote);  ///< 模型引用路径。
        ++refCount;
        // 绝对引用必须指向最终库目录下的资产，且文件真实存在。
        const QFileInfo modelFile(refPath);  ///< 导出文件中实际写入的模型引用。
        QVERIFY2(modelFile.isAbsolute(), qPrintable(refPath));
        QVERIFY2(modelFile.isFile(), qPrintable(QStringLiteral("model ref missing: %1").arg(refPath)));
        // macOS 临时目录可能经过 /var 别名。两端都解析链接，并严格比较父目录。
        const QString resolved = modelFile.canonicalFilePath();  ///< 模型文件的真实路径。
        QVERIFY2(!resolved.isEmpty(), qPrintable(refPath));
        QCOMPARE(QFileInfo(resolved).absolutePath(), QDir(finalLib).canonicalPath());
    }
    QCOMPARE(refCount, 1);
}

QTEST_GUILESS_MAIN(TestKiCadExporterGolden)
#include "test_kicad_exporter_golden.moc"
