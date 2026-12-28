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
