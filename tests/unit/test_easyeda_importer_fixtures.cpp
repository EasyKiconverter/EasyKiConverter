#include "core/altium/ExporterAltiumFootprint.h"
#include "core/altium/ExporterAltiumSymbol.h"
#include "core/altium/readers/AltiumPcbLibReader.h"
#include "core/altium/readers/AltiumSchLibReader.h"
#include "core/altium/utils/AltiumConstants.h"
#include "core/altium/utils/AltiumCoord.h"
#include "core/easyeda/EasyedaFootprintImporter.h"
#include "core/easyeda/EasyedaSymbolImporter.h"
#include "core/ir/FootprintDataConverter.h"
#include "core/ir/SymbolDataConverter.h"
#include "tests/common/TestPaths.hpp"

#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>

using namespace EasyKiConverter;
using namespace EasyKiConverter::Test;

namespace {

// 为压缩数据恢复 Qt 解压所需的原始长度头。
/**
 * @brief 验证 restoreQtCompressionHeader 测试场景。
 * @param compressed 待处理的压缩数据。
 * @param uncompressedSize 解压后数据的字节数。
 */
QByteArray restoreQtCompressionHeader(const QByteArray& compressed, int uncompressedSize) {
    // withHeader：带文件头的测试数据。
    QByteArray withHeader;
    withHeader.reserve(compressed.size() + 4);
    withHeader.append(static_cast<char>((uncompressedSize >> 24) & 0xFF));
    withHeader.append(static_cast<char>((uncompressedSize >> 16) & 0xFF));
    withHeader.append(static_cast<char>((uncompressedSize >> 8) & 0xFF));
    withHeader.append(static_cast<char>(uncompressedSize & 0xFF));
    withHeader.append(compressed);
    return withHeader;
}

}  // namespace

class TestEasyedaImporterFixtures : public QObject {
    Q_OBJECT

private slots:

    // 验证符号夹具能够导入元数据和几何图元。
    /**
     * @brief 验证 testSymbolFixtureImportsMetadataAndGeometry 测试场景。
     */
    void testSymbolFixtureImportsMetadataAndGeometry() {
        // error：测试期间收集的错误或诊断信息。
        QString error;
        // fixture：测试隔离环境中的临时对象。
        const QJsonObject fixture = loadFixtureObject(QStringLiteral("easyeda/symbol_basic.json"), &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));

        // importer：负责读取测试输入的导入器实例。
        EasyedaSymbolImporter importer;
        // symbol：测试用符号数据。
        const QSharedPointer<SymbolData> symbol = importer.importSymbolData(fixture);

        QVERIFY(symbol);
        QCOMPARE(symbol->info().name, QStringLiteral("FIXTURE_SYMBOL"));
        QCOMPARE(symbol->info().prefix, QStringLiteral("U"));
        QCOMPARE(symbol->info().package, QStringLiteral("FIXTURE_FOOTPRINT"));
        QCOMPARE(symbol->info().manufacturer, QStringLiteral("Fixture Inc"));
        QCOMPARE(symbol->info().lcscId, QStringLiteral("C12345"));
        QCOMPARE(symbol->info().datasheet, QStringLiteral("https://example.test/datasheet.pdf"));
        QCOMPARE(symbol->bbox().width, 120.0);
        QCOMPARE(symbol->bbox().height, 80.0);
        QCOMPARE(symbol->graphicOrder().size(), 6);
        QCOMPARE(symbol->graphicOrder().at(0).type, QStringLiteral("R"));
        QCOMPARE(symbol->graphicOrder().at(0).index, 0);
        QCOMPARE(symbol->graphicOrder().at(1).type, QStringLiteral("PT"));
        QCOMPARE(symbol->graphicOrder().at(1).index, 0);
        QCOMPARE(symbol->graphicOrder().at(2).type, QStringLiteral("A"));
        QCOMPARE(symbol->graphicOrder().at(2).index, 0);
        QCOMPARE(symbol->graphicOrder().at(3).type, QStringLiteral("I"));
        QCOMPARE(symbol->graphicOrder().at(3).index, 0);
        QCOMPARE(symbol->graphicOrder().at(4).type, QStringLiteral("T"));
        QCOMPARE(symbol->graphicOrder().at(4).index, 0);
        QCOMPARE(symbol->graphicOrder().at(5).type, QStringLiteral("P"));
        QCOMPARE(symbol->graphicOrder().at(5).index, 0);

        QCOMPARE(symbol->texts().size(), 1);
        QCOMPARE(symbol->texts().first().text, QStringLiteral("LABEL"));
        QCOMPARE(symbol->texts().first().anchor, QStringLiteral("start"));
        QCOMPARE(symbol->texts().first().font, QStringLiteral("Arial"));
        QCOMPARE(symbol->texts().first().textSize, 7.0);

        QCOMPARE(symbol->rectangles().size(), 1);
        QCOMPARE(symbol->rectangles().first().width, 60.0);
        QCOMPARE(symbol->rectangles().first().height, 40.0);
        QCOMPARE(symbol->rectangles().first().rx, 4.0);
        QCOMPARE(symbol->rectangles().first().ry, 6.0);
        // symbolIr：测试用符号数据。
        const IR::SymbolComponentIR symbolIr = IR::toSymbolIR(*symbol);
        QCOMPARE(symbolIr.rectangles.size(), 1);
        QVERIFY(symbolIr.rectangles.first().cornerRadiusX > 0.0);
        QVERIFY(symbolIr.rectangles.first().cornerRadiusY > 0.0);
        QCOMPARE(symbolIr.rectangles.first().strokeStyle, IR::StrokeStyle::Dashed);
        QCOMPARE(symbol->paths().size(), 1);
        QCOMPARE(
            symbol->paths().first().paths,
            QStringLiteral(
                "M 0 0 C 0 10 10 10 10 0 L 20 0 Q 25 5 30 0 A 5 5 0 0 0 40 0 A 10 5 0 0 0 60 0 A 10 5 30 0 1 70 10"));
        QCOMPARE(symbolIr.paths.size(), 1);
        QCOMPARE(symbolIr.paths.first().segments.size(), 7);
        QCOMPARE(symbolIr.paths.first().segments.first().type, IR::SymbolPathSegmentIR::Type::CubicBezier);
        QCOMPARE(symbolIr.paths.first().segments.at(1).type, IR::SymbolPathSegmentIR::Type::Line);
        QCOMPARE(symbolIr.paths.first().segments.at(2).type, IR::SymbolPathSegmentIR::Type::QuadraticBezier);
        QCOMPARE(symbolIr.paths.first().segments.at(3).type, IR::SymbolPathSegmentIR::Type::CircularArc);
        QCOMPARE(symbolIr.paths.first().segments.at(4).type, IR::SymbolPathSegmentIR::Type::EllipticalArc);
        QCOMPARE(symbolIr.paths.first().segments.first().end, QPointF(2.54, 0.0));
        QCOMPARE(symbolIr.paths.first().segments.at(2).control1, QPointF(6.35, -1.27));
        QCOMPARE(symbolIr.paths.first().segments.at(2).end, QPointF(7.62, 0.0));
        QCOMPARE(symbolIr.paths.first().segments.at(3).end, QPointF(10.16, 0.0));
        QCOMPARE(symbolIr.paths.first().segments.at(4).end, QPointF(15.24, 0.0));
        QCOMPARE(symbolIr.paths.first().segments.at(4).arcCenter, QPointF(12.7, 0.0));
        QCOMPARE(symbolIr.paths.first().segments.at(4).radiusX, 2.54);
        QCOMPARE(symbolIr.paths.first().segments.at(4).radiusY, 1.27);
        QCOMPARE(symbolIr.paths.first().segments.at(5).type, IR::SymbolPathSegmentIR::Type::CubicBezier);
        QCOMPARE(symbolIr.paths.first().segments.at(6).type, IR::SymbolPathSegmentIR::Type::CubicBezier);
        QCOMPARE(symbolIr.paths.first().segments.at(5).start, QPointF(15.24, 0.0));
        QVERIFY(qAbs(symbolIr.paths.first().segments.last().end.x() - 17.78) < 1e-9);
        QVERIFY(qAbs(symbolIr.paths.first().segments.last().end.y() + 2.54) < 1e-9);
        QCOMPARE(symbolIr.arcs.size(), 1);
        QCOMPARE(symbolIr.arcs.first().startPoint, QPointF(0.0, 0.0));
        QCOMPARE(symbolIr.arcs.first().endPoint, QPointF(5.08, 0.0));
        QCOMPARE(symbolIr.images.size(), 1);
        QCOMPARE(symbolIr.images.first().fileName, QStringLiteral("image.png"));
        QVERIFY(!symbolIr.images.first().data.isEmpty());
        // restored：恢复后的测试数据。
        SymbolData restored;
        QVERIFY(restored.fromJson(symbol->toJson()));
        QCOMPARE(restored.images().size(), 1);
        QCOMPARE(restored.images().first().fileName, QStringLiteral("image.png"));
        QCOMPARE(restored.images().first().data, symbol->images().first().data);
        QCOMPARE(symbolIr.graphicOrder.size(), 6);
        QCOMPARE(symbolIr.graphicOrder.at(0).type, QStringLiteral("R"));
        QCOMPARE(symbolIr.graphicOrder.at(1).type, QStringLiteral("PT"));
        QCOMPARE(symbolIr.graphicOrder.at(2).type, QStringLiteral("A"));
        QCOMPARE(symbolIr.graphicOrder.at(3).type, QStringLiteral("I"));
        QCOMPARE(symbolIr.graphicOrder.at(4).type, QStringLiteral("T"));
        QCOMPARE(symbolIr.graphicOrder.at(5).type, QStringLiteral("P"));
        QCOMPARE(symbolIr.texts.size(), 1);
        QCOMPARE(symbolIr.texts.first().text, QStringLiteral("LABEL"));
        QCOMPARE(symbolIr.texts.first().anchor, QStringLiteral("start"));
        QCOMPARE(symbolIr.texts.first().fontFamily, QStringLiteral("Arial"));
        QVERIFY(qAbs(symbolIr.texts.first().fontSizeMm - 7.0 * 25.4 / 72.0) < 1e-5);
        QVERIFY(symbolIr.texts.first().bold);
        QVERIFY(!symbolIr.texts.first().italic);
        QCOMPARE(symbolIr.texts.first().color, QColor(QStringLiteral("#112233")));

        QCOMPARE(symbol->pins().size(), 1);
        // pin：测试用引脚数据。
        const SymbolPin pin = symbol->pins().first();
        QCOMPARE(pin.settings.spicePinNumber, QStringLiteral("1"));
        QCOMPARE(pin.settings.posX, 10.0);
        QCOMPARE(pin.settings.posY, 20.0);
        QCOMPARE(pin.settings.rotation, 0);
        QCOMPARE(pin.settings.type, PinType::Input);
        QCOMPARE(pin.name.text, QStringLiteral("VCC"));
        QCOMPARE(pin.pinPath.path, QStringLiteral("M 10 20 h 20"));
    }

    /**
     * @brief 验证未支持的 EasyEDA 图元不会静默丢失诊断信息。
     * @details 未知 designator 以无效顺序引用保留，供模型校验和下游导出报告使用。
     */
    void testUnsupportedShapeIsReportedInGraphicOrder() {
        // error：测试期间收集的错误或诊断信息。
        QString error;
        // fixture：测试隔离环境中的临时对象。
        QJsonObject fixture = loadFixtureObject(QStringLiteral("easyeda/symbol_basic.json"), &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));

        // dataStr：测试使用的文本或数据内容。
        QJsonObject dataStr = fixture.value(QStringLiteral("dataStr")).toObject();
        // shapes：测试用图形集合。
        QJsonArray shapes = dataStr.value(QStringLiteral("shape")).toArray();
        shapes.append(QStringLiteral("UNKNOWN~payload"));
        dataStr[QStringLiteral("shape")] = shapes;
        fixture[QStringLiteral("dataStr")] = dataStr;

        // importer：负责读取测试输入的导入器实例。
        EasyedaSymbolImporter importer;
        // symbol：测试用符号数据。
        const QSharedPointer<SymbolData> symbol = importer.importSymbolData(fixture);
        QVERIFY(symbol);
        QCOMPARE(symbol->graphicOrder().size(), 7);
        QCOMPARE(symbol->graphicOrder().last().type, QStringLiteral("UNKNOWN"));
        QCOMPARE(symbol->graphicOrder().last().index, -1);

        // validationErrors：测试使用的元器件标识或名称。
        const QStringList validationErrors = symbol->validationErrors();
        QVERIFY(validationErrors.join('\n').contains(QStringLiteral("unknown type UNKNOWN")));

        // restored：恢复后的测试数据。
        SymbolData restored;
        QVERIFY(restored.fromJson(symbol->toJson()));
        QCOMPARE(restored.graphicOrder().last().type, QStringLiteral("UNKNOWN"));
        QCOMPARE(restored.graphicOrder().last().index, -1);
        QVERIFY(restored.validationErrors().join('\n').contains(QStringLiteral("unknown type UNKNOWN")));

        // symbolIr：测试用符号数据。
        const IR::SymbolComponentIR symbolIr = IR::toSymbolIR(restored);
        // outputDir：测试使用的文件系统路径。
        QTemporaryDir outputDir;
        QVERIFY(outputDir.isValid());
        // outputPath：测试使用的文件系统路径。
        const QString outputPath = outputDir.filePath(QStringLiteral("unsupported-shape.SchLib"));
        // exporter：负责生成测试输出的导出器实例。
        ExporterAltiumSymbol exporter;
        QVERIFY(exporter.exportSymbolLibrary({symbolIr}, QStringLiteral("unsupported-shape"), outputPath, false));
        // 样式整理会移除边框图元并清空 graphicOrder（源索引已失效），
        // 写入器静默回退到默认图元顺序（图形先写入、引脚位于上方），不再产生该诊断。
        QVERIFY(exporter.diagnostics().isEmpty());

        // reader：负责回读生成内容的 reader 实例。
        AltiumSchLibReader reader;
        QVERIFY2(reader.open(outputPath), qPrintable(reader.errorString()));
        // records：回读得到的记录集合。
        QVector<AltiumSchLibReader::Record> records;
        QVERIFY2(reader.readComponentRecords(0, &records), qPrintable(reader.errorString()));
        QVERIFY(!records.isEmpty());
    }

    /**
     * @brief 验证多部件符号中的未支持图元同样保留诊断引用。
     * @details 覆盖公共 Part 的导入分支，避免单部分修复与多部分逻辑出现行为分歧。
     */
    void testUnsupportedShapeIsReportedInMultipartGraphicOrder() {
        // error：测试期间收集的错误或诊断信息。
        QString error;
        // fixture：测试隔离环境中的临时对象。
        QJsonObject fixture = loadFixtureObject(QStringLiteral("easyeda/symbol_multipart.json"), &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));

        // subparts：测试使用的元器件标识或名称。
        QJsonArray subparts = fixture.value(QStringLiteral("subparts")).toArray();
        QVERIFY(!subparts.isEmpty());
        // commonPart：测试使用的元器件标识或名称。
        QJsonObject commonPart = subparts.first().toObject();
        // dataStr：测试使用的文本或数据内容。
        QJsonObject dataStr = commonPart.value(QStringLiteral("dataStr")).toObject();
        // shapes：测试用图形集合。
        QJsonArray shapes = dataStr.value(QStringLiteral("shape")).toArray();
        shapes.append(QStringLiteral("UNKNOWN~payload"));
        dataStr[QStringLiteral("shape")] = shapes;
        commonPart[QStringLiteral("dataStr")] = dataStr;
        subparts[0] = commonPart;
        fixture[QStringLiteral("subparts")] = subparts;

        // importer：负责读取测试输入的导入器实例。
        EasyedaSymbolImporter importer;
        // symbol：测试用符号数据。
        const QSharedPointer<SymbolData> symbol = importer.importSymbolData(fixture);
        QVERIFY(symbol);
        QVERIFY(symbol->isMultiPart());
        QCOMPARE(symbol->parts().first().graphicOrder.last().type, QStringLiteral("UNKNOWN"));
        QCOMPARE(symbol->parts().first().graphicOrder.last().index, -1);
        QVERIFY(symbol->validationErrors().join('\n').contains(QStringLiteral("unknown type UNKNOWN")));
    }

    /**
     * @brief 验证真实 EasyEDA 源数据能够完整写出为 Altium SchLib
     * @details 覆盖源 JSON、SymbolData、通用 IR 和 SchLib 导出之间的完整链路。
     */
    void testSymbolFixtureExportsThroughCompleteAltiumChain() {
        // error：测试期间收集的错误或诊断信息。
        QString error;
        // fixture：测试隔离环境中的临时对象。
        const QJsonObject fixture = loadFixtureObject(QStringLiteral("easyeda/symbol_basic.json"), &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));

        // importer：负责读取测试输入的导入器实例。
        EasyedaSymbolImporter importer;
        // symbol：测试用符号数据。
        const QSharedPointer<SymbolData> symbol = importer.importSymbolData(fixture);
        QVERIFY(symbol);

        // symbolIr：测试用符号数据。
        const IR::SymbolComponentIR symbolIr = IR::toSymbolIR(*symbol);
        QVERIFY(!symbolIr.name.isEmpty());
        QVERIFY(!symbolIr.rectangles.isEmpty());
        QVERIFY(!symbolIr.paths.isEmpty());
        QVERIFY(!symbolIr.arcs.isEmpty());
        QVERIFY(!symbolIr.images.isEmpty());
        QVERIFY(!symbolIr.pins.isEmpty());
        QCOMPARE(symbolIr.sourceMetadata.value(QStringLiteral("manufacturer")), QStringLiteral("Fixture Inc"));
        QCOMPARE(symbolIr.sourceMetadata.value(QStringLiteral("lcscId")), QStringLiteral("C12345"));
        QCOMPARE(symbolIr.sourceMetadata.value(QStringLiteral("supplier")), QStringLiteral("LCSC"));
        QCOMPARE(symbolIr.sourceMetadata.value(QStringLiteral("manufacturerPart")), QStringLiteral("FIX-123"));
        QCOMPARE(symbolIr.sourceMetadata.value(QStringLiteral("jlcpcbPartClass")), QStringLiteral("Basic"));
        QCOMPARE(symbolIr.texts.size(), 1);
        QCOMPARE(symbolIr.texts.first().text, QStringLiteral("LABEL"));
        QCOMPARE(symbolIr.texts.first().anchor, QStringLiteral("start"));
        QCOMPARE(symbolIr.texts.first().fontFamily, QStringLiteral("Arial"));
        QVERIFY(symbolIr.texts.first().bold);
        QCOMPARE(symbolIr.texts.first().color, QColor(QStringLiteral("#112233")));

        // tempDir：测试使用的文件系统路径。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        // outputPath：测试使用的文件系统路径。
        const QString outputPath = QDir(tempDir.path()).filePath(QStringLiteral("fixture.SchLib"));
        // exporter：负责生成测试输出的导出器实例。
        ExporterAltiumSymbol exporter;
        QVERIFY(exporter.exportSymbolLibrary({symbolIr}, QStringLiteral("fixture"), outputPath, false, false));
        QVERIFY(QFileInfo::exists(outputPath));
        QVERIFY(QFileInfo(outputPath).size() > 0);
        QVERIFY(exporter.diagnostics().isEmpty());

        QFile outputFile(outputPath);
        QVERIFY(outputFile.open(QIODevice::ReadOnly));
        // schLibData：测试使用的文本或数据内容。
        const QByteArray schLibData = outputFile.readAll();
        QVERIFY(schLibData.contains("RECORD=10"));  // 主体矩形由 EasyEDA 源矩形直接映射（带圆角半径的 RECORD=10）
        QVERIFY(schLibData.contains("RECORD=5"));  // 路径中的三次 Bézier
        QVERIFY(schLibData.contains("RECORD=6"));  // 路径中的线段
        QVERIFY(schLibData.contains("RECORD=12"));  // 原生圆弧
        QVERIFY(schLibData.contains("RECORD=11"));  // 路径中的椭圆弧
        QVERIFY(schLibData.contains("RECORD=30"));  // 嵌入图片
        QVERIFY(schLibData.contains("RECORD=4"));  // 普通文本
        QVERIFY(schLibData.contains("Text=LABEL"));
        QVERIFY(schLibData.contains("TextAnchor=start"));
        QVERIFY(schLibData.contains("Arial"));
        QVERIFY(schLibData.contains(QByteArray::fromHex("02000000")));  // 二进制引脚记录类型
        QVERIFY(schLibData.contains("IndexInSheet=1"));
        QVERIFY(schLibData.contains("IndexInSheet=2"));

        // reader：负责回读生成内容的 reader 实例。
        AltiumSchLibReader reader;
        QVERIFY2(reader.open(outputPath), qPrintable(reader.errorString()));
        QCOMPARE(reader.components().size(), 1);
        QCOMPARE(reader.components().first().name, QStringLiteral("FIXTURE_SYMBOL"));
        // imageEntries：测试用图像条目集合。
        QVector<AltiumSchLibReader::ImageStorageEntry> imageEntries;
        QVERIFY2(reader.readImageStorage(&imageEntries), qPrintable(reader.errorString()));
        QCOMPARE(imageEntries.size(), 1);
        QCOMPARE(imageEntries.first().name, QStringLiteral("image.png"));
        QCOMPARE(qUncompress(restoreQtCompressionHeader(imageEntries.first().compressedData,
                                                        symbolIr.images.first().data.size())),
                 symbolIr.images.first().data);
        // fonts：解析得到的字体集合。
        const QVector<AltiumSchLibReader::FontInfo> fonts = reader.fonts();
        // foundArialFont：检测到的 Arial 字体。
        bool foundArialFont = false;
        for (const auto& font : fonts) {
            if (font.name == QStringLiteral("Arial") && font.size == 7 && font.bold) {
                foundArialFont = true;
                break;
            }
        }
        QVERIFY(foundArialFont);
        // records：回读得到的记录集合。
        QVector<AltiumSchLibReader::Record> records;
        QVERIFY(reader.readComponentRecords(QStringLiteral("FIXTURE_SYMBOL"), &records));
        QVERIFY(records.size() >= 7);
        QVERIFY(records.first().hasParameters);
        QCOMPARE(records.first().parameters.value(QStringLiteral("RECORD")), QStringLiteral("1"));
        QCOMPARE(records.first().parameters.value(QStringLiteral("LibReference")), QStringLiteral("FIXTURE_SYMBOL"));
        // foundRectangle：检测到的矩形主体图元。
        bool foundRectangle = false;
        // foundBezier：检测到的贝塞尔曲线。
        bool foundBezier = false;
        // foundLine：检测到的线段图元。
        bool foundLine = false;
        // foundArc：检测到的圆弧图元。
        bool foundArc = false;
        // foundText：测试使用的文本或数据内容。
        bool foundText = false;
        // foundBinaryPin：测试用引脚数据。
        bool foundBinaryPin = false;
        // foundManufacturer：检测到的制造商字段。
        bool foundManufacturer = false;
        // foundLCSCPart：测试使用的元器件标识或名称。
        bool foundLCSCPart = false;
        // foundSupplier：检测到的供应商字段。
        bool foundSupplier = false;
        // foundManufacturerPart：测试使用的元器件标识或名称。
        bool foundManufacturerPart = false;
        // foundJlcpcbPartClass：测试使用的元器件标识或名称。
        bool foundJlcpcbPartClass = false;
        for (const auto& record : records) {
            if (!record.hasParameters) {
                if (record.payload.size() >= 4 &&
                    static_cast<unsigned char>(record.payload.at(0)) == static_cast<unsigned char>(2))
                    foundBinaryPin = true;
                continue;
            }
            // recordType：测试使用的配置值或状态。
            const QString recordType = record.parameters.value(QStringLiteral("RECORD"));
            foundRectangle |= recordType == QStringLiteral("10");  // 主体矩形：由 EasyEDA 源矩形直接映射（圆角）
            foundBezier |= recordType == QStringLiteral("5");
            foundLine |= recordType == QStringLiteral("6");
            foundArc |= recordType == QStringLiteral("12");
            foundText |= recordType == QStringLiteral("4") &&
                         record.parameters.value(QStringLiteral("Text")) == QStringLiteral("LABEL");
            if (recordType == QStringLiteral("4") &&
                record.parameters.value(QStringLiteral("Text")) == QStringLiteral("LABEL")) {
                QVERIFY(record.fontId > 0);
                QCOMPARE(fonts.at(record.fontId - 1).name, QStringLiteral("Arial"));
            }
            if (recordType == QStringLiteral("41")) {
                // name：测试使用的元器件标识或名称。
                const QString name = record.parameters.value(QStringLiteral("NAME"));
                // text：测试使用的文本或数据内容。
                const QString text = record.parameters.value(QStringLiteral("TEXT"));
                foundManufacturer |= name == QStringLiteral("Manufacturer") && text == QStringLiteral("Fixture Inc");
                foundLCSCPart |= name == QStringLiteral("LCSC Part") && text == QStringLiteral("C12345");
                foundSupplier |= name == QStringLiteral("Supplier") && text == QStringLiteral("LCSC");
                foundManufacturerPart |=
                    name == QStringLiteral("Manufacturer Part Number") && text == QStringLiteral("FIX-123");
                foundJlcpcbPartClass |= name == QStringLiteral("JLCPCB Part Class") && text == QStringLiteral("Basic");
            }
        }
        QVERIFY(foundRectangle);
        QVERIFY(foundBezier);
        QVERIFY(foundLine);
        QVERIFY(foundArc);
        QVERIFY(foundText);
        QVERIFY(foundBinaryPin);
        QVERIFY(foundManufacturer);
        QVERIFY(foundLCSCPart);
        QVERIFY(foundSupplier);
        QVERIFY(foundManufacturerPart);
        QVERIFY(foundJlcpcbPartClass);
    }

    /**
     * @brief 验证基础符号的 SchLib 核心记录顺序与归属快照
     * @details Golden 只保留稳定语义字段，不冻结随机 UniqueID 和 OLE 物理布局。
     */
    void testSymbolFixtureMatchesAltiumRecordGolden() {
        // error：测试期间收集的错误或诊断信息。
        QString error;
        // fixture：测试隔离环境中的临时对象。
        const QJsonObject fixture = loadFixtureObject(QStringLiteral("easyeda/symbol_basic.json"), &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));

        // importer：负责读取测试输入的导入器实例。
        EasyedaSymbolImporter importer;
        // symbol：测试用符号数据。
        const QSharedPointer<SymbolData> symbol = importer.importSymbolData(fixture);
        QVERIFY(symbol);

        // tempDir：测试使用的文件系统路径。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        // outputPath：测试使用的文件系统路径。
        const QString outputPath = QDir(tempDir.path()).filePath(QStringLiteral("fixture.SchLib"));
        // exporter：负责生成测试输出的导出器实例。
        ExporterAltiumSymbol exporter;
        QVERIFY(exporter.exportSymbolLibrary(
            {IR::toSymbolIR(*symbol)}, QStringLiteral("fixture"), outputPath, false, false));

        // reader：负责回读生成内容的 reader 实例。
        AltiumSchLibReader reader;
        QVERIFY2(reader.open(outputPath), qPrintable(reader.errorString()));
        // records：回读得到的记录集合。
        QVector<AltiumSchLibReader::Record> records;
        QVERIFY(reader.readComponentRecords(QStringLiteral("FIXTURE_SYMBOL"), &records));
        // weightOk：测试用权重校验结果。
        bool weightOk = false;
        // declaredWeight：声明的测试权重。
        const int declaredWeight = reader.headerParameters().value(QStringLiteral("WEIGHT")).toInt(&weightOk);
        QVERIFY(weightOk);
        QCOMPARE(declaredWeight, records.size());

        // actual：测试得到的实际结果数据。
        QString actual;
        for (const auto& record : records) {
            if (record.recordType != 1 && record.recordType != 2 && record.recordType != 4 && record.recordType != 5 &&
                record.recordType != 6 && record.recordType != 10 && record.recordType != 11 &&
                record.recordType != 12 && record.recordType != 14 && record.recordType != 30) {
                continue;
            }
            actual += QStringLiteral("record=%1|owner=%2|display=%3|index=%4")
                          .arg(record.recordType)
                          .arg(record.ownerPartId)
                          .arg(record.ownerPartDisplayMode)
                          .arg(record.indexInSheet);
            if (record.recordType == 4) {
                actual += QStringLiteral("|text=%1|anchor=%2")
                              .arg(record.parameters.value(QStringLiteral("Text")),
                                   record.parameters.value(QStringLiteral("TextAnchor")));
            } else if (record.recordType == 5 || record.recordType == 6) {
                actual += QStringLiteral("|locations=%1").arg(record.parameters.value(QStringLiteral("LocationCount")));
            }
            actual += QLatin1Char('\n');
        }

        QVERIFY2(TestPaths::compareTextToGolden(actual, QStringLiteral("altium/symbol_basic_records.txt"), &error),
                 qPrintable(error));

        // contentIndexes：测试使用的文本或数据内容。
        QList<int> contentIndexes;
        // hasBinaryPin：测试用引脚数据。
        bool hasBinaryPin = false;
        for (const auto& record : records) {
            if (!record.hasParameters && record.recordType == 2) {
                hasBinaryPin = true;
                continue;
            }
            if (record.indexInSheet >= 0)
                contentIndexes.append(record.indexInSheet);
        }
        QVERIFY(hasBinaryPin);
        QCOMPARE(contentIndexes, QList<int>({1, 2, 3, 4, 5, 6, 7, 8, 10, 11}));
    }

    /**
     * @brief 验证 Issue 227 脱敏样本经过导入、IR 和 SchLib 回读后保留九个引脚及主体图形。
     * @details 样本不访问网络，仅验证与 C477928 相同的九引脚和矩形主体结构。
     */
    void testIssue227SyntheticFixtureExportsNinePins() {
        // error：测试期间收集的 fixture 错误信息。
        QString error;
        // fixture：Issue 227 的本地脱敏符号样本。
        const QJsonObject fixture = loadFixtureObject(QStringLiteral("easyeda/symbol_issue227_9pin.json"), &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));

        // importer：负责将 EasyEDA JSON 转换为符号模型的导入器。
        EasyedaSymbolImporter importer;
        // symbol：导入后的符号模型。
        const QSharedPointer<SymbolData> symbol = importer.importSymbolData(fixture);
        QVERIFY(symbol);
        QCOMPARE(symbol->pins().size(), 9);
        QCOMPARE(symbol->rectangles().size(), 1);

        // symbolIr：由符号模型生成的统一中间表示。
        const IR::SymbolComponentIR symbolIr = IR::toSymbolIR(*symbol);
        QCOMPARE(symbolIr.pins.size(), 9);
        QCOMPARE(symbolIr.rectangles.size(), 1);

        // tempDir：测试输出所在的临时目录。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        // outputPath：生成的 SchLib 文件路径。
        const QString outputPath = QDir(tempDir.path()).filePath(QStringLiteral("issue227.SchLib"));
        // exporter：负责将 IR 写入 Altium SchLib 的导出器。
        ExporterAltiumSymbol exporter;
        QVERIFY(exporter.exportSymbolLibrary({symbolIr}, QStringLiteral("issue227"), outputPath, false, false));

        // reader：负责回读生成的 SchLib 文件。
        AltiumSchLibReader reader;
        QVERIFY2(reader.open(outputPath), qPrintable(reader.errorString()));
        // records：Reader 解析出的记录集合。
        QVector<AltiumSchLibReader::Record> records;
        QVERIFY(reader.readComponentRecords(QStringLiteral("ISSUE227_SAMPLE"), &records));
        // pinCount：回读到的二进制引脚记录数量。
        int pinCount = 0;
        // outlineCount：回读到的主体矩形记录数量。
        int outlineCount = 0;
        for (const AltiumSchLibReader::Record& record : records) {  // record：当前回读的 SchLib 记录。
            if (!record.hasParameters && record.recordType == 2) {
                QCOMPARE(record.ownerPartDisplayMode, 0);
                ++pinCount;
            } else if (record.recordType == 14 || record.recordType == 10) {
                QCOMPARE(record.ownerPartDisplayMode, -1);
                ++outlineCount;
            }
        }
        QCOMPARE(pinCount, 9);
        QCOMPARE(outlineCount, 1);
    }

    /**
     * @brief 验证真实 EasyEDA 多部件符号的公共部件归属能够完整写入 SchLib
     * @details 覆盖公共 Part 0、两个普通部件、图形和引脚的 OWNERPARTID 映射。
     */
    void testMultipartSymbolFixturePreservesPartOwnership() {
        // error：测试期间收集的错误或诊断信息。
        QString error;
        // fixture：测试隔离环境中的临时对象。
        const QJsonObject fixture = loadFixtureObject(QStringLiteral("easyeda/symbol_multipart.json"), &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));

        // importer：负责读取测试输入的导入器实例。
        EasyedaSymbolImporter importer;
        // symbol：测试用符号数据。
        const QSharedPointer<SymbolData> symbol = importer.importSymbolData(fixture);
        QVERIFY(symbol);
        QCOMPARE(symbol->parts().size(), 3);
        QVERIFY(symbol->parts().at(0).commonToAllParts);
        QVERIFY(!symbol->parts().at(1).commonToAllParts);
        QVERIFY(!symbol->parts().at(2).commonToAllParts);

        // restored：恢复后的测试数据。
        SymbolData restored;
        QVERIFY(restored.fromJson(symbol->toJson()));
        QCOMPARE(restored.parts().size(), 3);
        QVERIFY(restored.parts().at(0).commonToAllParts);
        QCOMPARE(restored.parts().at(1).graphicOrder.size(), 3);
        QCOMPARE(restored.parts().at(2).graphicOrder.size(), 2);
        QCOMPARE(restored.parts().at(1).images.size(), 1);
        QCOMPARE(restored.parts().at(1).images.first().fileName, QStringLiteral("image.png"));
        QVERIFY(!restored.parts().at(1).images.first().data.isEmpty());

        // symbolIr：测试用符号数据。
        IR::SymbolComponentIR symbolIr = IR::toSymbolIR(restored);
        QCOMPARE(symbolIr.partCount, 2);
        QCOMPARE(symbolIr.pins.size(), 3);
        QCOMPARE(symbolIr.rectangles.size(), 3);
        QCOMPARE(symbolIr.images.size(), 1);
        QCOMPARE(symbolIr.images.first().partIndex, 0);
        QCOMPARE(symbolIr.images.first().fileName, QStringLiteral("image.png"));

        // partParameter：测试使用的元器件标识或名称。
        IR::SymbolParameterIR partParameter;
        partParameter.name = QStringLiteral("PART_PARAMETER");
        partParameter.value = QStringLiteral("PART_B_VALUE");
        partParameter.visible = true;
        partParameter.position = QPointF(205.0, 205.0);
        partParameter.fontSizeMm = 2.0;
        partParameter.partIndex = 1;
        symbolIr.parameters.append(partParameter);

        // commonPinCount：测试使用的数量或索引值。
        int commonPinCount = 0;
        // partOnePinCount：测试使用的元器件标识或名称。
        int partOnePinCount = 0;
        // partTwoPinCount：测试使用的元器件标识或名称。
        int partTwoPinCount = 0;
        for (const auto& pin : symbolIr.pins) {
            if (pin.partIndex == -1) {
                ++commonPinCount;
            } else if (pin.partIndex == 0) {
                ++partOnePinCount;
            } else if (pin.partIndex == 1) {
                ++partTwoPinCount;
            }
        }
        QCOMPARE(commonPinCount, 1);
        QCOMPARE(partOnePinCount, 1);
        QCOMPARE(partTwoPinCount, 1);

        // tempDir：测试使用的文件系统路径。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        // outputPath：测试使用的文件系统路径。
        const QString outputPath = QDir(tempDir.path()).filePath(QStringLiteral("multipart.SchLib"));
        // exporter：负责生成测试输出的导出器实例。
        ExporterAltiumSymbol exporter;
        QVERIFY(exporter.exportSymbolLibrary({symbolIr}, QStringLiteral("multipart"), outputPath, false, false));
        QVERIFY2(exporter.diagnostics().isEmpty(), qPrintable(exporter.diagnostics().join('\n')));

        // reader：负责回读生成内容的 reader 实例。
        AltiumSchLibReader reader;
        QVERIFY2(reader.open(outputPath), qPrintable(reader.errorString()));
        QCOMPARE(reader.components().size(), 1);
        QCOMPARE(reader.components().first().partCount, 2);
        // imageEntries：测试用图像条目集合。
        QVector<AltiumSchLibReader::ImageStorageEntry> imageEntries;
        QVERIFY2(reader.readImageStorage(&imageEntries), qPrintable(reader.errorString()));
        QCOMPARE(imageEntries.size(), 1);
        QCOMPARE(imageEntries.first().name, QStringLiteral("image.png"));
        QCOMPARE(qUncompress(restoreQtCompressionHeader(imageEntries.first().compressedData,
                                                        symbolIr.images.first().data.size())),
                 symbolIr.images.first().data);

        // records：回读得到的记录集合。
        QVector<AltiumSchLibReader::Record> records;
        QVERIFY(reader.readComponentRecords(QStringLiteral("MULTIPART_SYMBOL"), &records));
        // commonRecordCount：测试使用的数量或索引值。
        int commonRecordCount = 0;
        // partOneRecordCount：测试使用的元器件标识或名称。
        int partOneRecordCount = 0;
        // partTwoRecordCount：测试使用的元器件标识或名称。
        int partTwoRecordCount = 0;
        // binaryPinCount：测试使用的数量或索引值。
        int binaryPinCount = 0;
        // commonParameterCount：测试使用的数量或索引值。
        int commonParameterCount = 0;
        // partOneRectangleCount：测试使用的元器件标识或名称。
        int partOneRectangleCount = 0;
        // partTwoRectangleCount：测试使用的元器件标识或名称。
        int partTwoRectangleCount = 0;
        // partOneImageCount：测试使用的元器件标识或名称。
        int partOneImageCount = 0;
        // partTwoParameterCount：测试使用的元器件标识或名称。
        int partTwoParameterCount = 0;
        // contentIndexes：测试使用的文本或数据内容。
        QList<int> contentIndexes;
        for (const auto& record : records) {
            if (record.indexInSheet >= 0)
                contentIndexes.append(record.indexInSheet);
            if (record.ownerPartId == -1)
                ++commonRecordCount;
            else if (record.ownerPartId == 1)
                ++partOneRecordCount;
            else if (record.ownerPartId == 2)
                ++partTwoRecordCount;
            if (!record.hasParameters && record.payload.size() >= 4 &&
                static_cast<unsigned char>(record.payload.at(0)) == static_cast<unsigned char>(2)) {
                // 二进制引脚记录的显示模式编号为 0（与 Altium 生成的记录一致）。
                QCOMPARE(record.ownerPartDisplayMode, 0);
                ++binaryPinCount;
            }
            if ((record.recordType == 10 || record.recordType == 14) && record.ownerPartId == 1)
                ++partOneRectangleCount;
            if ((record.recordType == 10 || record.recordType == 14) && record.ownerPartId == 2)
                ++partTwoRectangleCount;
            if (record.recordType == 30 && record.ownerPartId == 1)
                ++partOneImageCount;
            if (record.recordType == 34) {
                // 多部件符号的 Designator 只显示在第一个部件上。
                QCOMPARE(record.ownerPartId, 1);
                ++commonParameterCount;
            }
            if (record.recordType == 41 &&
                record.parameters.value(QStringLiteral("NAME")) == QStringLiteral("PART_PARAMETER")) {
                QCOMPARE(record.ownerPartId, 2);
                QCOMPARE(record.ownerPartDisplayMode, -1);
                ++partTwoParameterCount;
            } else if (record.recordType == 41) {
                // 多部件符号的 Comment 只显示在第一个部件上，其他参数仍属于公共部件。
                if (record.parameters.value(QStringLiteral("NAME")) == QStringLiteral("Comment"))
                    QCOMPARE(record.ownerPartId, 1);
                else
                    QCOMPARE(record.ownerPartId, -1);
                ++commonParameterCount;
            }
        }
        QVERIFY(commonRecordCount >= 2);
        QVERIFY(partOneRecordCount >= 3);
        QVERIFY(partTwoRecordCount >= 2);
        QCOMPARE(binaryPinCount, 3);
        QCOMPARE(partOneRectangleCount, 1);
        QCOMPARE(partTwoRectangleCount, 1);
        QCOMPARE(partOneImageCount, 1);
        QVERIFY(commonParameterCount >= 2);
        QCOMPARE(partTwoParameterCount, 1);
        for (int i = 1; i < contentIndexes.size(); ++i)
            QVERIFY(contentIndexes.at(i) > contentIndexes.at(i - 1));
    }

    // 验证封装夹具能够导入元数据和几何图元。
    /**
     * @brief 验证 testFootprintFixtureImportsMetadataAndGeometry 测试场景。
     */
    void testFootprintFixtureImportsMetadataAndGeometry() {
        // error：测试期间收集的错误或诊断信息。
        QString error;
        // fixture：测试隔离环境中的临时对象。
        const QJsonObject fixture = loadFixtureObject(QStringLiteral("easyeda/footprint_basic.json"), &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));

        // importer：负责读取测试输入的导入器实例。
        EasyedaFootprintImporter importer;
        // footprint：测试用封装数据。
        const QSharedPointer<FootprintData> footprint = importer.importFootprintData(fixture);

        QVERIFY(footprint);
        QCOMPARE(footprint->info().name, QStringLiteral("FIXTURE_FOOTPRINT"));
        QCOMPARE(footprint->info().type, QStringLiteral("smd"));
        QCOMPARE(footprint->info().model3DName, QStringLiteral("FIXTURE_MODEL"));
        QCOMPARE(footprint->bbox().width, 100.0);
        QCOMPARE(footprint->bbox().height, 50.0);

        QCOMPARE(footprint->pads().size(), 1);
        // pad：测试用焊盘数据。
        const FootprintPad pad = footprint->pads().first();
        QCOMPARE(pad.shape, QStringLiteral("rect"));
        QCOMPARE(pad.centerX, 10.0);
        QCOMPARE(pad.centerY, 20.0);
        QCOMPARE(pad.width, 30.0);
        QCOMPARE(pad.height, 40.0);
        QCOMPARE(pad.layerId, 1);
        QCOMPARE(pad.number, QStringLiteral("1"));
        QCOMPARE(pad.rotation, 90.0);

        QCOMPARE(footprint->tracks().size(), 1);
        QCOMPARE(footprint->tracks().first().points, QStringLiteral("0 0 100 50"));
        QCOMPARE(footprint->rectangles().size(), 1);
        QCOMPARE(footprint->rectangles().first().strokeWidth, 1.0);
        QCOMPARE(footprint->layers().size(), 2);
        QCOMPARE(footprint->objectVisibilities().size(), 2);
    }

    // 验证不支持的封装图形会产生诊断并保留序列化信息。
    /**
     * @brief 验证 testUnsupportedFootprintShapeIsReportedAndSerialized 测试场景。
     */
    void testUnsupportedFootprintShapeIsReportedAndSerialized() {
        // error：测试期间收集的错误或诊断信息。
        QString error;
        // fixture：测试隔离环境中的临时对象。
        QJsonObject fixture = loadFixtureObject(QStringLiteral("easyeda/footprint_basic.json"), &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));

        // packageDetail：测试用 JSON 对象。
        QJsonObject packageDetail = fixture.value(QStringLiteral("packageDetail")).toObject();
        // dataStr：测试使用的文本或数据内容。
        QJsonObject dataStr = packageDetail.value(QStringLiteral("dataStr")).toObject();
        // shapes：测试用图形集合。
        QJsonArray shapes = dataStr.value(QStringLiteral("shape")).toArray();
        shapes.append(QStringLiteral("UNSUPPORTED_SHAPE~payload"));
        dataStr.insert(QStringLiteral("shape"), shapes);
        packageDetail.insert(QStringLiteral("dataStr"), dataStr);
        fixture.insert(QStringLiteral("packageDetail"), packageDetail);

        // importer：负责读取测试输入的导入器实例。
        EasyedaFootprintImporter importer;
        // footprint：测试用封装数据。
        const QSharedPointer<FootprintData> footprint = importer.importFootprintData(fixture);
        QVERIFY(footprint);
        QVERIFY(footprint->validationErrors().join('\n').contains(QStringLiteral("UNSUPPORTED_SHAPE")));

        // restored：恢复后的测试数据。
        FootprintData restored;
        QVERIFY(restored.fromJson(footprint->toJson()));
        QVERIFY(restored.validationErrors().join('\n').contains(QStringLiteral("UNSUPPORTED_SHAPE")));
    }

    // 验证封装夹具能够通过完整 Altium 导出链路生成结果。
    /**
     * @brief 验证 testFootprintFixtureExportsThroughCompleteAltiumChain 测试场景。
     */
    void testFootprintFixtureExportsThroughCompleteAltiumChain() {
        // error：测试期间收集的错误或诊断信息。
        QString error;
        // fixture：测试隔离环境中的临时对象。
        const QJsonObject fixture = loadFixtureObject(QStringLiteral("easyeda/footprint_basic.json"), &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));

        // importer：负责读取测试输入的导入器实例。
        EasyedaFootprintImporter importer;
        // footprint：测试用封装数据。
        const QSharedPointer<FootprintData> footprint = importer.importFootprintData(fixture);
        QVERIFY(footprint);

        // footprintIr：测试用封装数据。
        const IR::FootprintComponentIR footprintIr = IR::toFootprintIR(*footprint);
        QCOMPARE(footprintIr.name, QStringLiteral("FIXTURE_FOOTPRINT"));
        QCOMPARE(footprintIr.pads.size(), 1);
        QCOMPARE(footprintIr.tracks.size(), 1);
        QCOMPARE(footprintIr.rectangles.size(), 1);

        // outputDir：测试使用的文件系统路径。
        QTemporaryDir outputDir;
        QVERIFY(outputDir.isValid());
        // outputPath：测试使用的文件系统路径。
        const QString outputPath = outputDir.filePath(QStringLiteral("fixture.PcbLib"));
        // exporter：负责生成测试输出的导出器实例。
        ExporterAltiumFootprint exporter;
        QVERIFY(exporter.exportFootprintLibrary({footprintIr}, QStringLiteral("fixture"), outputPath));
        QVERIFY2(exporter.diagnostics().isEmpty(), qPrintable(exporter.diagnostics().join('\n')));

        // reader：负责回读生成内容的 reader 实例。
        AltiumPcbLibReader reader;
        QVERIFY2(reader.open(outputPath), qPrintable(reader.errorString()));
        // objects：测试构造的 JSON 数据对象。
        QVector<AltiumPcbLibReader::PrimitiveRecord> objects;
        QVERIFY2(reader.readFootprintObjects(QStringLiteral("FIXTURE_FOOTPRINT"), &objects),
                 qPrintable(reader.errorString()));

        // foundPad：测试用焊盘数据。
        bool foundPad = false;
        // foundTrack：检测到的导线图元。
        bool foundTrack = false;
        // foundFill：测试发现的填充属性。
        bool foundFill = false;
        for (const auto& object : objects) {
            if (object.objectId == AltiumConstants::PCB_OBJECT_PAD) {
                QVERIFY(object.hasPadFields);
                foundPad = true;
            } else if (object.objectId == AltiumConstants::PCB_OBJECT_TRACK) {
                QVERIFY(object.hasTrackFields);
                foundTrack = true;
            } else if (object.objectId == AltiumConstants::PCB_OBJECT_FILL) {
                QVERIFY(object.hasFillFields);
                foundFill = true;
            }
        }
        QVERIFY(foundPad);
        QVERIFY(foundTrack);
        QVERIFY(foundFill);
    }

    /**
     * @brief 验证嵌入 STEP 时仍保留真实的布线禁止区。
     */
    void testFootprintKeepOutSurvivesComponentBody() {
        // footprint：测试用封装数据。
        IR::FootprintComponentIR footprint;
        footprint.name = QStringLiteral("BODY_OUTLINE_WITH_MODEL");
        // pad：测试用焊盘数据。
        IR::FootprintPadIR pad;
        pad.number = QStringLiteral("1");
        pad.position = QPointF(0.0, 0.0);
        pad.size = QSizeF(1.0, 1.0);
        pad.padType = IR::PadType::Smd;
        footprint.pads.append(pad);
        // body：同时参与边界计算的不对称禁止区。
        IR::FootprintRegionIR body;
        body.layer = IR::LayerType::KeepOut;
        body.isKeepOut = true;
        body.vertices = {QPointF(-3.0, -2.0), QPointF(5.0, -2.0), QPointF(5.0, 2.0), QPointF(-3.0, 2.0)};
        footprint.regions.append(body);
        // paste：锡膏层区域，另一类图元，照常写入。
        IR::FootprintRegionIR paste;
        paste.layer = IR::LayerType::TopPaste;
        paste.vertices = {QPointF(-0.5, -0.5), QPointF(0.5, -0.5), QPointF(0.5, 0.5)};
        footprint.regions.append(paste);
        // model：触发 ComponentBody 输出的 STEP 模型。
        IR::Model3DIR model;
        model.setName(QStringLiteral("body_outline_model.step"));
        model.setStepData(QByteArrayLiteral("ISO-10303-21;\nDATA;\nENDSEC;\nEND-ISO-10303-21;\n"));
        footprint.models3d.append(model);

        // outputDir：测试隔离的临时目录。
        QTemporaryDir outputDir;
        QVERIFY(outputDir.isValid());
        // outputPath：测试使用的文件系统路径。
        const QString outputPath = outputDir.filePath(QStringLiteral("body-outline.PcbLib"));
        // exporter：负责生成测试输出的导出器实例。
        ExporterAltiumFootprint exporter;
        QVERIFY(exporter.exportFootprintLibrary({footprint}, QStringLiteral("body-outline"), outputPath, false, true));
        QVERIFY2(exporter.diagnostics().isEmpty(), qPrintable(exporter.diagnostics().join('\n')));

        // reader：负责回读生成内容的 reader 实例。
        AltiumPcbLibReader reader;
        QVERIFY2(reader.open(outputPath), qPrintable(reader.errorString()));
        // objects：测试构造的 JSON 数据对象。
        QVector<AltiumPcbLibReader::PrimitiveRecord> objects;
        QVERIFY2(reader.readFootprintObjects(QStringLiteral("BODY_OUTLINE_WITH_MODEL"), &objects),
                 qPrintable(reader.errorString()));

        // regionCount：写入封装的锡膏区和禁止区数量。
        int regionCount = 0;
        bool hasBodyRecord = false;
        for (const auto& object : objects) {
            if (object.objectId == AltiumConstants::PCB_OBJECT_COMPONENT_BODY) {
                hasBodyRecord = true;
                continue;
            }
            if (object.objectId == AltiumConstants::PCB_OBJECT_PAD) {
                QVERIFY(object.hasPadFields);
                // 包围盒 X 跨度 [-3, 5] → 中心 +1mm，图元整体平移 −1mm:
                // 禁止区也参与确定封装原点。
                QCOMPARE(object.pad.locationX, AltiumCoord::mmToRaw(-1.0));
                continue;
            }
            if (object.objectId != AltiumConstants::PCB_OBJECT_REGION) {
                continue;
            }
            QVERIFY(object.hasRegionFields);
            ++regionCount;
            QVERIFY2(!object.region.parameters.contains(QStringLiteral("ISBOARDCUTOUT")),
                     qPrintable(object.region.parameters.value(QStringLiteral("V7_LAYER"))));
            if (object.region.vertices.size() == 4) {
                QCOMPARE(object.region.parameters.value(QStringLiteral("V7_LAYER")), QStringLiteral("KEEPOUT"));
                QVERIFY(object.primitiveFlags & AltiumConstants::PCB_FLAG_KEEPOUT);
            }
        }
        QCOMPARE(regionCount, 2);
        QVERIFY(hasBodyRecord);
    }

    /**
     * @brief 验证无模型时保留无法确定来源语义的禁止区并提供诊断。
     */
    void testFootprintReportsAmbiguousKeepOutWithoutModel() {
        // footprint：测试用封装数据（无 models3d）。
        IR::FootprintComponentIR footprint;
        footprint.name = QStringLiteral("BODY_OUTLINE_NO_MODEL");
        IR::FootprintPadIR pad;
        pad.number = QStringLiteral("1");
        pad.position = QPointF(0.0, 0.0);
        pad.size = QSizeF(1.0, 1.0);
        pad.padType = IR::PadType::Smd;
        footprint.pads.append(pad);
        IR::FootprintRegionIR body;
        body.layer = IR::LayerType::KeepOut;
        body.isKeepOut = true;
        body.ambiguousKeepOut = true;
        body.vertices = {QPointF(-3.0, -2.0), QPointF(5.0, -2.0), QPointF(5.0, 2.0), QPointF(-3.0, 2.0)};
        footprint.regions.append(body);
        IR::FootprintRegionIR paste;
        paste.layer = IR::LayerType::TopPaste;
        paste.vertices = {QPointF(-0.5, -0.5), QPointF(0.5, -0.5), QPointF(0.5, 0.5)};
        footprint.regions.append(paste);

        QTemporaryDir outputDir;
        QVERIFY(outputDir.isValid());
        const QString outputPath = outputDir.filePath(QStringLiteral("body-outline-no-model.PcbLib"));
        ExporterAltiumFootprint exporter;
        QVERIFY(exporter.exportFootprintLibrary({footprint}, QStringLiteral("body-outline-no-model"), outputPath));
        QVERIFY(exporter.diagnostics().join('\n').contains(QStringLiteral("99 层区域语义不明确")));

        AltiumPcbLibReader reader;
        QVERIFY2(reader.open(outputPath), qPrintable(reader.errorString()));
        QVector<AltiumPcbLibReader::PrimitiveRecord> objects;
        QVERIFY2(reader.readFootprintObjects(QStringLiteral("BODY_OUTLINE_NO_MODEL"), &objects),
                 qPrintable(reader.errorString()));

        // regionCount：两块都在（锡膏 + 保留的轮廓）。
        int regionCount = 0;
        int keepOutCount = 0;
        bool hasBodyRecord = false;
        for (const auto& object : objects) {
            if (object.objectId == AltiumConstants::PCB_OBJECT_COMPONENT_BODY) {
                hasBodyRecord = true;
                continue;
            }
            if (object.objectId == AltiumConstants::PCB_OBJECT_PAD) {
                QVERIFY(object.hasPadFields);
                QCOMPARE(object.pad.locationX, AltiumCoord::mmToRaw(-1.0));
                continue;
            }
            if (object.objectId != AltiumConstants::PCB_OBJECT_REGION) {
                continue;
            }
            QVERIFY(object.hasRegionFields);
            ++regionCount;
            QVERIFY2(!object.region.parameters.contains(QStringLiteral("ISBOARDCUTOUT")),
                     qPrintable(object.region.parameters.value(QStringLiteral("V7_LAYER"))));
            if (object.region.vertices.size() == 4) {
                QCOMPARE(object.region.parameters.value(QStringLiteral("V7_LAYER")), QStringLiteral("KEEPOUT"));
                QVERIFY(object.primitiveFlags & AltiumConstants::PCB_FLAG_KEEPOUT);
                ++keepOutCount;
            }
        }
        QCOMPARE(regionCount, 2);
        QCOMPARE(keepOutCount, 1);
        QVERIFY2(!hasBodyRecord, "无模型时不应生成 ComponentBody，轮廓须留在输出");
    }

    /**
     * @brief stub 路径的 SVG 逗号分隔（`M 0,20 h -14`）必须与空白分隔解析出同一
     *        方向。旧正则只认空白：`M 0,20` 的 y 被当缺失补 0，起点错位后整段
     *        几何失效回退 rotation——rotation 若与绘制方向相反（本用例 270），
     *        方向就是错的。修复后按几何：尖端在锚点、body 在 (-14,20) → Right。
     */
    void testSymbolStubPathCommaSeparatedParsesLikeSpaces() {
        SymbolData data;
        SymbolPin pin1{};
        pin1.settings.posX = 0;
        pin1.settings.posY = 20;
        pin1.settings.rotation = 270;  // 与绘制方向相反的 authoring，几何必须赢
        pin1.settings.spicePinNumber = QStringLiteral("1");
        pin1.pinPath.path = QStringLiteral("M 0,20 h -14");
        data.addPin(pin1);
        SymbolPin pin2{};
        pin2.settings.posX = 0;
        pin2.settings.posY = -20;
        pin2.settings.rotation = 90;
        pin2.settings.spicePinNumber = QStringLiteral("2");
        pin2.pinPath.path = QStringLiteral("M0,-20h14");  // 无空格紧写法
        data.addPin(pin2);

        const IR::SymbolComponentIR ir = IR::toSymbolIR(data);
        QCOMPARE(ir.pins.size(), 2);
        QCOMPARE(ir.pins.at(0).direction, IR::PinDirection::Right);
        QCOMPARE(ir.pins.at(1).direction, IR::PinDirection::Left);
    }

    /**
     * @brief 验证真实元件的空字号字段采用有效默认值。
     */
    void testPinTextEmptyFontSizeUsesDefault() {
        QString error;  // EasyEDA 元件数据的读取错误。
        const QJsonObject fixture = loadFixtureObject(QStringLiteral("easyeda/C477928_cad_data.json"), &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        EasyedaSymbolImporter importer;  // EasyEDA 符号导入器。
        const auto symbol = importer.importSymbolData(fixture);  // 解析后的真实符号。
        QVERIFY(symbol);
        QCOMPARE(symbol->pins().size(), 9);
        for (const SymbolPin& pin : symbol->pins()) {
            QCOMPARE(pin.name.fontSize, 7.0);
            QCOMPARE(pin.number.fontSize, 7.0);
        }
        QVERIFY(!symbol->validationErrors().join(QLatin1Char(' ')).contains(QStringLiteral("invalid name geometry")));
        QVERIFY(!symbol->validationErrors().join(QLatin1Char(' ')).contains(QStringLiteral("invalid number geometry")));
    }

    /**
     * @brief 验证源引脚、名称和编号显示状态贯穿导入、缓存及 SchLib。
     * @details 合成样本使用独立的可见标志和反相圆点，覆盖隐藏编号及隐藏整个引脚。
     */
    void testPinVisibilityFromSourceToAltium() {
        QString error;  // 基础符号样本的读取错误。
        QJsonObject fixture = loadFixtureObject(QStringLiteral("easyeda/symbol_basic.json"), &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QJsonObject data = fixture.value(QStringLiteral("dataStr")).toObject();  // 符号图元数据。
        QJsonArray shapes;  // 各种显示状态的合成源记录。
        shapes.append(
            QStringLiteral("P~show~0~1~10~10~0~p1~0^^10~10^^M 10 10 h "
                           "10~#000000^^1~20~10~0~N1~start~Arial~7^^0~15~10~0~1~start~Arial~7^^1~19~10^^0~"));
        shapes.append(
            QStringLiteral("P~show~0~2~10~20~0~p2~0^^10~20^^M 10 20 h "
                           "10~#000000^^0~20~20~0~N2~start~Arial~7^^1~15~20~0~2~start~Arial~7^^0~19~20^^0~"));
        shapes.append(
            QStringLiteral("P~~0~3~10~30~0~p3~0^^10~30^^M 10 30 h "
                           "10~#000000^^1~20~30~0~N3~start~Arial~7^^1~15~30~0~3~start~Arial~7^^0~19~30^^0~"));
        data[QStringLiteral("shape")] = shapes;
        fixture[QStringLiteral("dataStr")] = data;
        EasyedaSymbolImporter importer;  // 源符号导入器。
        const QSharedPointer<SymbolData> source = importer.importSymbolData(fixture);  // 解析后的符号。
        QVERIFY(source);
        QCOMPARE(source->pins().size(), 3);
        QVERIFY(source->pins().at(0).settings.isDisplayed);
        QVERIFY(source->pins().at(0).name.isDisplayed);
        QVERIFY(!source->pins().at(0).number.isDisplayed);
        QVERIFY(source->pins().at(0).dot.isDisplayed);
        QVERIFY(!source->pins().at(1).name.isDisplayed);
        QVERIFY(source->pins().at(1).number.isDisplayed);
        QVERIFY(!source->pins().at(2).settings.isDisplayed);
        SymbolData restored;  // 模拟模型缓存序列化后的符号。
        QVERIFY(restored.fromJson(source->toJson()));
        const IR::SymbolComponentIR ir = IR::toSymbolIR(restored);  // 统一符号中间表示。
        QCOMPARE(ir.pins.size(), 3);
        QVERIFY(!ir.pins.at(0).display.showDesignator);
        QVERIFY(ir.pins.at(1).display.showDesignator);
        QVERIFY(!ir.pins.at(1).display.showName);
        QVERIFY(!ir.pins.at(2).display.isVisible);
        QTemporaryDir directory;  // 导出文件隔离目录。
        QVERIFY(directory.isValid());
        const QString path = directory.filePath(QStringLiteral("visibility.SchLib"));  // 符号库路径。
        ExporterAltiumSymbol exporter;  // Altium 符号导出器。
        QVERIFY(exporter.exportSymbolLibrary({ir}, QStringLiteral("visibility"), path, false, false));
        AltiumSchLibReader reader;  // 回读符号库引脚记录。
        QVERIFY(reader.open(path));
        QVector<AltiumSchLibReader::Record> records;  // 原生组件记录。
        QVERIFY(reader.readComponentRecords(0, &records));
        int index = 0;  // 已检查的引脚序号。
        for (const auto& record : records) {
            if (record.recordType != AltiumConstants::SCH_RECORD_PIN)
                continue;
            QVERIFY(index < ir.pins.size());
            QVERIFY(record.payload.size() > 15);
            const quint8 flags = static_cast<quint8>(record.payload.at(15));  // 引脚可见性标志位。
            QCOMPARE(bool(flags & 0x04), !ir.pins.at(index).display.isVisible);
            QCOMPARE(bool(flags & 0x08), ir.pins.at(index).display.showName);
            QCOMPARE(bool(flags & 0x10), ir.pins.at(index).display.showDesignator);
            ++index;
        }
        QCOMPARE(index, 3);
    }

    /**
     * @brief 验证带负数分隔的绝对 SVG 线段保留正确的两端坐标。
     */
    void testSymbolStubPathWithTightSignedCoordinates() {
        SymbolData data;  ///< 含一根引脚的符号。
        SymbolPin pin{};  ///< 连接端位于主体左侧的引脚。
        pin.settings.posX = 20.0;
        pin.settings.posY = -0.5;
        pin.settings.rotation = 0;
        pin.settings.spicePinNumber = QStringLiteral("1");
        pin.pinPath.path = QStringLiteral("M40-0.5H20");
        data.addPin(pin);

        const IR::SymbolComponentIR symbol = IR::toSymbolIR(data);  ///< 转换后的符号。
        QCOMPARE(symbol.pins.size(), 1);
        const IR::SymbolPinIR& stub = symbol.pins.first();  ///< 转换后的引脚图线。
        QCOMPARE(stub.direction, IR::PinDirection::Left);
        QCOMPARE(stub.position, QPointF(5.08, 0.127));
        QCOMPARE(stub.position + QPointF(stub.length, 0), QPointF(10.16, 0.127));
    }

    /**
     * @brief 验证直线和连续多段引脚路径同时保留方向与完整长度。
     */
    void testStubGeometryPreservesLength() {
        for (const QString& path :
             {QStringLiteral("M10 0 L0 0"), QStringLiteral("M10 0 H5 H0"), QStringLiteral("M10 0 h-5 h-5")}) {
            SymbolData data;  // 包含待验证引脚的符号。
            SymbolPin pin{};  // 连接端位于左侧的引脚。
            pin.settings.posX = 0;
            pin.pinPath.path = path;
            data.addPin(pin);
            const IR::SymbolComponentIR symbol = IR::toSymbolIR(data);  // 转换后的符号。
            QCOMPARE(symbol.pins.size(), 1);
            QCOMPARE(symbol.pins.first().direction, IR::PinDirection::Left);
            QVERIFY(qAbs(symbol.pins.first().length - 2.54) < 1e-6);
        }
    }

    /**
     * @brief 验证合成的横纵槽孔经导入和 PcbLib 导出保留旋转参数。
     * @details 该用例只覆盖未提供槽孔定位点的输入，不推断真实器件的孔轴语义。
     */
    void testSyntheticSlotsPreservePadAndHoleRotation() {
        QString error;  // 读取基础封装样本时的诊断。
        QJsonObject fixture = loadFixtureObject(QStringLiteral("easyeda/footprint_basic.json"), &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QJsonObject package = fixture.value(QStringLiteral("packageDetail")).toObject();  // 封装定义。
        QJsonObject data = package.value(QStringLiteral("dataStr")).toObject();  // EasyEDA 图元数据。
        QJsonArray shapes;  // 含不同方向和旋转的合成通孔焊盘。
        for (int vertical = 0; vertical < 2; ++vertical) {
            for (int angle = 0; angle < 360; angle += 90) {
                const int number = vertical * 4 + angle / 90 + 1;  // 当前焊盘编号。
                shapes.append(QStringLiteral("PAD~rect~%1~20~%2~%3~11~~%4~2~~%5~pad%4~12~~Y~0")
                                  .arg(number * 50)
                                  .arg(vertical ? 8 : 20)
                                  .arg(vertical ? 20 : 8)
                                  .arg(number)
                                  .arg(angle));
            }
        }
        data[QStringLiteral("shape")] = shapes;
        package[QStringLiteral("dataStr")] = data;
        fixture[QStringLiteral("packageDetail")] = package;
        EasyedaFootprintImporter importer;  // 源封装导入器。
        const QSharedPointer<FootprintData> footprint = importer.importFootprintData(fixture);  // 解析后的封装。
        QVERIFY(footprint);
        const IR::FootprintComponentIR ir = IR::toFootprintIR(*footprint);  // 源字段转换后的封装。
        QCOMPARE(ir.pads.size(), 8);
        QTemporaryDir directory;  // 目标封装库的隔离目录。
        QVERIFY(directory.isValid());
        const QString path = directory.filePath(QStringLiteral("slots.PcbLib"));  // 目标封装库路径。
        ExporterAltiumFootprint exporter;  // 将封装 IR 转换为 PcbLib。
        QVERIFY(exporter.exportFootprintLibrary({ir}, QStringLiteral("slots"), path));
        AltiumPcbLibReader reader;  // 回读输出的 PcbLib。
        QVERIFY(reader.open(path));
        QVector<AltiumPcbLibReader::PrimitiveRecord> records;  // 输出的封装图元。
        QVERIFY(reader.readFootprintObjects(ir.name, &records));
        int count = 0;  // 已核对的槽孔数量。
        for (const auto& record : records) {
            if (record.objectId != AltiumConstants::PCB_OBJECT_PAD)
                continue;
            QVERIFY(record.hasPadFields);
            const int number = record.designator.toInt();  // 源焊盘编号。
            QVERIFY(number >= 1 && number <= 8);
            QCOMPARE(record.pad.holeType, quint8(2));
            // 封装画布 Y 轴镜像后，焊盘旋转方向随坐标系反转。
            QCOMPARE(record.pad.rotation, -double(((number - 1) % 4) * 90));
            QCOMPARE(record.pad.holeRotation, number > 4 ? 90.0 : 0.0);
            QVERIFY(record.pad.holeSlotLengthRaw <= qMax(record.pad.sizeTopX, record.pad.sizeTopY));
            ++count;
        }
        QCOMPARE(count, 8);
    }

    /**
     * @brief 验证 authoring rotation 与 stub 几何相反的样本按几何推导方向。
     * @details 样本基于真实两引脚器件的图形结构：pin1 的 rotation=0（应为 Right）
     *          但 stub 从锚点向右画入主体（实际朝 Left）；pin2 的 rotation=180
     *          （应为 Left）但 stub 从锚点向左画入主体（实际朝 Right）。
     *          两个引脚的 rotation 都与绘制方向相反，方向必须完全来自 stub 几何。
     */
    void testSymbolStubDirectionFixturePrefersGeometryOverRotation() {
        // error：测试期间收集的 fixture 错误信息。
        QString error;
        // fixture：stub 方向回归的本地脱敏符号样本。
        const QJsonObject fixture =
            loadFixtureObject(QStringLiteral("easyeda/symbol_stub_direction_choke.json"), &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));

        // importer：负责将 EasyEDA JSON 转换为符号模型的导入器。
        EasyedaSymbolImporter importer;
        // symbol：导入后的符号模型。
        const QSharedPointer<SymbolData> symbol = importer.importSymbolData(fixture);
        QVERIFY(symbol);
        QCOMPARE(symbol->pins().size(), 2);

        // symbolIr：由符号模型生成的统一中间表示。
        const IR::SymbolComponentIR symbolIr = IR::toSymbolIR(*symbol);
        QCOMPARE(symbolIr.pins.size(), 2);
        // pin1：锚点在左、stub 向右画入主体的引脚。
        QCOMPARE(symbolIr.pins.at(0).direction, IR::PinDirection::Left);
        // pin2：锚点在右、stub 向左画入主体的引脚。
        QCOMPARE(symbolIr.pins.at(1).direction, IR::PinDirection::Right);

        // tempDir：测试输出所在的临时目录。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        // outputPath：生成的 SchLib 文件路径。
        const QString outputPath = QDir(tempDir.path()).filePath(QStringLiteral("stubdir.SchLib"));
        // exporter：负责将 IR 写入 Altium SchLib 的导出器。
        ExporterAltiumSymbol exporter;
        QVERIFY(exporter.exportSymbolLibrary({symbolIr}, QStringLiteral("stubdir"), outputPath, false, false));

        // reader：负责回读生成的 SchLib 文件。
        AltiumSchLibReader reader;
        QVERIFY2(reader.open(outputPath), qPrintable(reader.errorString()));
        // records：Reader 解析出的记录集合。
        QVector<AltiumSchLibReader::Record> records;
        QVERIFY(reader.readComponentRecords(QStringLiteral("STUBDIR_SAMPLE"), &records));
        // pinCount：回读到的二进制引脚记录数量。
        int pinCount = 0;
        for (const AltiumSchLibReader::Record& record : records) {  // record：当前回读的 SchLib 记录。
            if (!record.hasParameters && record.recordType == 2)
                ++pinCount;
        }
        QCOMPARE(pinCount, 2);
    }

    // 验证几何规范化器接受不同类型的空白分隔符。
    /**
     * @brief 验证 testGeometryNormalizerAcceptsAllWhitespaceSeparators 测试场景。
     */
    void testGeometryNormalizerAcceptsAllWhitespaceSeparators() {
        const QList<QPointF> flatPoints =
            IR::GeometryNormalizer::parseFlatPointString(QStringLiteral(" 0\t0\n10 20\r\n30\t40 "), 1.0);
        QCOMPARE(flatPoints, QList<QPointF>({QPointF(0.0, 0.0), QPointF(10.0, 20.0), QPointF(30.0, 40.0)}));

        const QList<QPointF> commaPoints =
            IR::GeometryNormalizer::parseCommaSeparatedPoints(QStringLiteral("0,0\t10,20\n30,40"), 1.0);
        QCOMPARE(commaPoints, QList<QPointF>({QPointF(0.0, 0.0), QPointF(10.0, 20.0), QPointF(30.0, 40.0)}));
    }

    // 验证包含三维数据的 CAD 夹具能够导入符号和封装。
    /**
     * @brief 验证 testRealCadFixtureWith3DImportsSymbolAndFootprint 测试场景。
     */
    void testRealCadFixtureWith3DImportsSymbolAndFootprint() {
        // error：测试期间收集的错误或诊断信息。
        QString error;
        // fixture：测试隔离环境中的临时对象。
        const QJsonObject fixture = loadFixtureObject(QStringLiteral("easyeda/cad_basic.json"), &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));

        // symbolImporter：负责读取测试输入的导入器实例。
        EasyedaSymbolImporter symbolImporter;
        // symbol：测试用符号数据。
        const QSharedPointer<SymbolData> symbol = symbolImporter.importSymbolData(fixture);

        QVERIFY(symbol);
        QCOMPARE(symbol->info().name, QStringLiteral("0603WAF5101T5E"));
        QCOMPARE(symbol->info().package, QStringLiteral("R0603"));
        QCOMPARE(symbol->info().manufacturer, QStringLiteral("UNI-ROYAL(厚声)"));
        QCOMPARE(symbol->info().lcscId, QStringLiteral("C23186"));
        QVERIFY(symbol->pins().size() >= 2);

        // footprintImporter：负责读取测试输入的导入器实例。
        EasyedaFootprintImporter footprintImporter;
        // footprint：测试用封装数据。
        const QSharedPointer<FootprintData> footprint = footprintImporter.importFootprintData(fixture);

        QVERIFY(footprint);
        QCOMPARE(footprint->info().name, QStringLiteral("R0603"));
        QCOMPARE(footprint->info().model3DName, QStringLiteral("R0603"));
        QCOMPARE(footprint->info().uuid3d, QStringLiteral("e06b23482b894f1ebafac2e1696a59f5"));
        QCOMPARE(footprint->model3D().uuid(), QStringLiteral("6bd5cd867e9542ebae21caaf5d2d4c4d"));
        QCOMPARE(footprint->model3D().name(), QStringLiteral("R0603"));
        QVERIFY(footprint->pads().size() >= 2);
        QVERIFY(footprint->outlines().size() >= 1);

        // footprintIr：测试用封装数据。
        const IR::FootprintComponentIR footprintIr = IR::toFootprintIR(*footprint);
        QVERIFY(!footprintIr.pads.isEmpty());
        // smdPad：测试用焊盘数据。
        const auto smdPad = std::find_if(
            footprintIr.pads.cbegin(), footprintIr.pads.cend(), [](const auto& pad) { return pad.isSmd(); });
        QVERIFY(smdPad != footprintIr.pads.cend());
        QCOMPARE(smdPad->solderMaskExpansionMm, 0.3);
        QCOMPARE(smdPad->pasteMaskContractionMm, 0.0);
    }

    // 验证缺少三维 UUID 时仍能从轮廓数据导入模型信息。
    /**
     * @brief 验证 testRealCadFixtureWithoutUuid3DStillImportsOutlineModel 测试场景。
     */
    void testRealCadFixtureWithoutUuid3DStillImportsOutlineModel() {
        // error：测试期间收集的错误或诊断信息。
        QString error;
        // fixture：测试隔离环境中的临时对象。
        const QJsonObject fixture = loadFixtureObject(QStringLiteral("easyeda/cad_no_3d.json"), &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));

        // packageHead：测试用 JSON 对象。
        const QJsonObject packageHead = fixture.value(QStringLiteral("packageDetail"))
                                            .toObject()
                                            .value(QStringLiteral("dataStr"))
                                            .toObject()
                                            .value(QStringLiteral("head"))
                                            .toObject();
        QVERIFY(!packageHead.contains(QStringLiteral("uuid_3d")));

        // importer：负责读取测试输入的导入器实例。
        EasyedaFootprintImporter importer;
        // footprint：测试用封装数据。
        const QSharedPointer<FootprintData> footprint = importer.importFootprintData(fixture);

        QVERIFY(footprint);
        QCOMPARE(footprint->info().name, QStringLiteral("C0603"));
        QVERIFY(footprint->info().uuid3d.isEmpty());
        QCOMPARE(footprint->model3D().uuid(), QStringLiteral("ac9b32e974bc448eab36b1293f859dcb"));
        QCOMPARE(footprint->model3D().name(), QStringLiteral("C0603_L1.6-W0.8-H0.8"));
        QVERIFY(footprint->pads().size() >= 2);
        QVERIFY(footprint->outlines().size() >= 1);
    }

    // 验证真实三维模型夹具被识别为 OBJ 数据。
    /**
     * @brief 验证 testRealModel3DFixtureIsObjData 测试场景。
     * @param errorMessage 用于接收错误或诊断信息的输出参数。
     */
    void testRealModel3DFixtureIsObjData() {
        // error：测试期间收集的错误或诊断信息。
        QString error;
        const QByteArray modelData =
            TestPaths::readBytes(TestPaths::fixturePath(QStringLiteral("easyeda/model3d_r0603.obj")), &error);

        QVERIFY2(error.isEmpty(), qPrintable(error));
        QVERIFY(modelData.size() > 1024);
        QVERIFY(modelData.contains("v "));
        QVERIFY(modelData.contains("newmtl"));
    }

private:
    // 读取并解析测试夹具中的 JSON 对象。
    /**
     * @brief 验证 loadFixtureObject 测试场景。
     * @param relativePath 待处理的文件系统路径。
     */
    QJsonObject loadFixtureObject(const QString& relativePath, QString* errorMessage) const {
        // bytes：读取到的二进制文件内容。
        const QByteArray bytes = TestPaths::readBytes(TestPaths::fixturePath(relativePath), errorMessage);
        if (errorMessage != nullptr && !errorMessage->isEmpty()) {
            return {};
        }

        // parseError：测试期间收集的错误或诊断信息。
        QJsonParseError parseError;
        // document：测试用文档对象。
        const QJsonDocument document = QJsonDocument::fromJson(bytes, &parseError);
        if (parseError.error != QJsonParseError::NoError) {
            if (errorMessage != nullptr) {
                *errorMessage = parseError.errorString();
            }
            return {};
        }
        if (!document.isObject()) {
            if (errorMessage != nullptr) {
                *errorMessage = QStringLiteral("Fixture root must be a JSON object");
            }
            return {};
        }
        return document.object();
    }
};

QTEST_GUILESS_MAIN(TestEasyedaImporterFixtures)
#include "test_easyeda_importer_fixtures.moc"
