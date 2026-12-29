#include "core/kicad/KicadFootprintParser.h"
#include "tests/common/TestPaths.hpp"

#include <QFile>
#include <QTest>

#include <cmath>

using namespace EasyKiConverter;
using namespace EasyKiConverter::Parser;
using namespace EasyKiConverter::Test;

namespace {

/**
 * @brief 读取黄金样本字节。
 * @param relativePath 相对 golden 目录的路径。
 * @return 文件字节。
 */
QByteArray readGolden(const QString& relativePath) {
    const QString path = TestPaths::goldenPath(relativePath);  ///< 样本绝对路径。
    QFile file(path);  ///< 样本文件。
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

}  // namespace

class TestKicadFootprintParser final : public QObject {
    Q_OBJECT

private slots:

    /**
     * @brief 验证黄金封装样本可解析出焊盘、文本与层信息。
     */
    void parsesGoldenFootprint() {
        // doc：解析结果。
        const KicadFootprintDocument doc =
            KicadFootprintParser::parseBytes(readGolden(QStringLiteral("kicad/golden_footprint.kicad_mod")),
                                             QStringLiteral("golden_footprint.kicad_mod"));

        QVERIFY(doc.recognized);
        QCOMPARE(doc.footprint.name, QStringLiteral("GOLDEN_FOOTPRINT"));
        QCOMPARE(doc.footprint.pads.size(), 1);
        QCOMPARE(doc.footprint.pads.first().number, QStringLiteral("1"));
        QVERIFY(doc.footprint.pads.first().isSmd());
        QVERIFY(std::abs(doc.footprint.pads.first().size.width() - 5.08) < 1e-6);
        QVERIFY(std::abs(doc.footprint.pads.first().size.height() - 2.54) < 1e-6);
        QCOMPARE(doc.footprint.texts.size(), 2);
        QVERIFY(!doc.diagnostics.hasErrors());
    }

    /**
     * @brief 验证复杂封装样本的通孔、自定义焊盘与走线。
     */
    void parsesComplexFootprint() {
        // doc：解析结果。
        const KicadFootprintDocument doc =
            KicadFootprintParser::parseBytes(readGolden(QStringLiteral("kicad/golden_complex_footprint.kicad_mod")),
                                             QStringLiteral("golden_complex_footprint.kicad_mod"));

        QVERIFY(doc.recognized);
        QCOMPARE(doc.footprint.name, QStringLiteral("COMPLEX_FOOTPRINT"));
        QVERIFY(doc.footprint.hasThroughHolePads());
        QCOMPARE(doc.footprint.pads.size(), 2);
        QVERIFY(doc.footprint.pads.first().isThroughHole());
        QVERIFY(std::abs(doc.footprint.pads.first().holeSize - 1.0) < 1e-6);
        QCOMPARE(doc.footprint.tracks.size(), 4);
        QVERIFY(!doc.footprint.description.isEmpty());
        QVERIFY(!doc.diagnostics.hasErrors());
    }

    /**
     * @brief 验证三维模型关联可被解析到 IR。
     */
    void parsesThreeDModelAssociation() {
        // doc：解析结果。
        const KicadFootprintDocument doc =
            KicadFootprintParser::parseBytes(readGolden(QStringLiteral("kicad/golden_footprint_with_3d.kicad_mod")),
                                             QStringLiteral("golden_footprint_with_3d.kicad_mod"));

        QVERIFY(doc.recognized);
        QVERIFY(!doc.footprint.models3d.isEmpty());
    }

    /**
     * @brief 验证 fp_arc、fp_poly 与自定义焊盘图元可解析。
     */
    void parsesArcsPolysAndCustomPads() {
        // content：含弧线、多边形与自定义焊盘的封装文本。
        const QString content = QStringLiteral(
            "(footprint \"PRIM_FOOTPRINT\"\n"
            "  (fp_arc (start 0 0) (mid 1 1) (end 2 0) (stroke (width 0.1) (type default)) (layer F.SilkS))\n"
            "  (fp_poly (pts (xy -1 -1) (xy 1 -1) (xy 1 1)) (layer F.Fab) (width 0.1))\n"
            "  (pad 1 smd custom (at 0 0) (size 0.1 0.1) (layers F.Cu F.Paste F.Mask)\n"
            "    (primitives (gr_poly (pts (xy -0.5 -0.5) (xy 0.5 -0.5) (xy 0.5 0.5)) (width 0.1) (fill yes))))\n"
            ")\n");
        // doc：解析结果。
        const KicadFootprintDocument doc = KicadFootprintParser::parse(content, QStringLiteral("prim.kicad_mod"));

        QVERIFY(doc.recognized);
        QCOMPARE(doc.footprint.arcs.size(), 1);
        QCOMPARE(doc.footprint.regions.size(), 1);
        QCOMPARE(doc.footprint.pads.size(), 1);
        QCOMPARE(doc.footprint.pads.first().customShapePoints.size(), 3);
        QVERIFY(!doc.diagnostics.hasErrors());
    }

    /**
     * @brief 验证未知图层记 Warning 且映射为 Unknown，不静默写入丝印层。
     */
    void unknownLayerEmitsDiagnostic() {
        // content：使用未知图层的封装文本。
        const QString content = QStringLiteral(
            "(footprint \"LAYER_FOOTPRINT\"\n"
            "  (fp_line (start 0 0) (end 1 0) (layer User.9) (width 0.1))\n"
            ")\n");
        // doc：解析结果。
        const KicadFootprintDocument doc = KicadFootprintParser::parse(content, QStringLiteral("layer.kicad_mod"));

        QVERIFY(doc.recognized);
        QCOMPARE(doc.footprint.tracks.size(), 1);
        QCOMPARE(doc.footprint.tracks.first().layer, IR::LayerType::Unknown);
        QVERIFY(doc.diagnostics.hasErrors() || !doc.diagnostics.items().isEmpty());
    }

    /**
     * @brief 验证非法输入产生错误诊断且不崩溃。
     */
    void rejectsInvalidInput() {
        // emptyDoc：空内容。
        const KicadFootprintDocument emptyDoc = KicadFootprintParser::parse(QString());
        QVERIFY(!emptyDoc.recognized);
        QVERIFY(emptyDoc.diagnostics.hasErrors());

        // badDoc：缺少根节点。
        const KicadFootprintDocument badDoc = KicadFootprintParser::parse(QStringLiteral("(not_a_footprint)"));
        QVERIFY(!badDoc.recognized);
        QVERIFY(badDoc.diagnostics.hasErrors());
    }
};

QTEST_GUILESS_MAIN(TestKicadFootprintParser)
#include "test_kicad_footprint_parser.moc"
