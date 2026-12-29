#include "core/kicad/ExporterFootprint.h"
#include "core/kicad/FootprintGraphicsGenerator.h"
#include "core/kicad/KicadFootprintParser.h"
#include "tests/common/TestPaths.hpp"

#include <QFile>
#include <QTemporaryDir>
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
     * @brief 封装名和文本中的空格、引号及百分号不得改变目标字段数量。
     */
    void escapedFootprintStrings() {
        QTemporaryDir dir;  ///< 文件名也包含空格。
        QVERIFY(dir.isValid());
        const auto source = KicadFootprintParser::parse(
            "(footprint \"Foo Bar\" (descr \"A \\\"quoted\\\" part\") "
            "(fp_text user \"Mark %2 \\\\ X\" (at 0 0) (layer F.SilkS)))");  ///< 含多个需引用的原子。
        QVERIFY(!source.diagnostics.hasErrors());
        const auto path = dir.filePath("Foo Bar.kicad_mod");  ///< 供独立回读的文件。
        ExporterFootprint writer;  ///< 完整封装写入器。
        QVERIFY(writer.exportFootprint(source.footprint, path));
        const auto back = KicadFootprintParser::parseBytes(TestPaths::readBytes(path), path);  ///< 回读的原始文本。
        QVERIFY(!back.diagnostics.hasErrors());
        QCOMPARE(back.footprint.name, QString("Foo Bar"));
        QCOMPARE(back.footprint.description, QString("A \"quoted\" part"));
        QStringList labels;  ///< 核对值字段和用户文本各自的字符边界。
        for (const auto& text : back.footprint.texts)
            labels.append(text.text);
        QVERIFY(labels.contains("Foo Bar"));
        QVERIFY(labels.contains("Mark %2 \\ X"));
    }

    /**
     * @brief 本地编号中的分隔符、独立括号、引号和占位符都必须完整回读。
     */
    void literalPadNames() {
        const auto source = KicadFootprintParser::parse(
            "(footprint Literal"
            "(pad \"A(1)\" smd rect (at 0 0) (size 1 1) (layers F.Cu))"
            "(pad \"1\" smd rect (at 2 0) (size 1 1) (layers F.Cu))"
            "(pad \"B 2\" smd rect (at 4 0) (size 1 1) (layers F.Cu))"
            "(pad \"(\" smd rect (at 6 0) (size 1 1) (layers F.Cu))"
            "(pad \"D\\\"%2\\\\X\" smd rect (at 8 0) (size 1 1) (layers F.Cu)))");  ///< 相邻编号不能混为同一焊盘。
        QVERIFY(!source.diagnostics.hasErrors());
        QTemporaryDir dir;  ///< 隔离导出目录。
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("Literal.kicad_mod");  ///< 回读路径。
        ExporterFootprint writer;  ///< 验证实际封装序列化。
        QVERIFY(writer.exportFootprint(source.footprint, path));
        const auto back = KicadFootprintParser::parseBytes(TestPaths::readBytes(path), path);  ///< 重新解析目标文件。
        QVERIFY(!back.diagnostics.hasErrors());
        QStringList numbers;  ///< 逐一核对原始字符。
        for (const auto& pad : back.footprint.pads)
            numbers.append(pad.number);
        QCOMPARE(numbers, QStringList({"A(1)", "1", "B 2", "(", "D\"%2\\X"}));
    }

    /**
     * @brief 回读封装默认开窗、局部覆盖、显式零和旧版继承。
     */
    void apertureOverrides() {
        QTemporaryDir dir;  ///< 隔离导出目录。
        QVERIFY(dir.isValid());
        const QString source = R"((footprint Masks (version 20241229)
          (solder_mask_margin 0.05) (solder_paste_margin -0.03) (solder_paste_margin_ratio -0.12)
          (pad 1 smd rect (at 0 0) (size 1 1) (layers F.Cu F.Mask F.Paste)
            (solder_mask_margin 0.15) (solder_paste_margin -0.1) (solder_paste_margin_ratio -0.2))
          (pad 2 smd rect (at 2 0) (size 1 1) (layers F.Cu F.Mask F.Paste) (solder_mask_margin 0))))";  ///< 第二个焊盘只覆盖阻焊。
        const auto parsed = KicadFootprintParser::parse(source);  ///< 新版显式零值。
        QVERIFY(!parsed.diagnostics.hasErrors());
        ExporterFootprint writer;  ///< 实际封装导出器。
        const auto path = dir.filePath("Masks.kicad_mod");  ///< 回读目标。
        QVERIFY(writer.exportFootprint(parsed.footprint, path));
        const auto back = KicadFootprintParser::parseBytes(TestPaths::readBytes(path), path);  ///< 磁盘开窗数据。
        QVERIFY(!back.diagnostics.hasErrors());
        QCOMPARE(back.footprint.margins.maskMm.value_or(1), 0.05);
        QCOMPARE(back.footprint.margins.pasteMm.value_or(1), -0.03);
        QCOMPARE(back.footprint.margins.pasteRatio.value_or(1), -0.12);
        QCOMPARE(back.footprint.pads.size(), 2);
        const auto& local = back.footprint.pads.first().margins;  ///< 三项覆盖值。
        QCOMPARE(local.maskMm.value_or(1), 0.15);
        QCOMPARE(local.pasteMm.value_or(1), -0.1);
        QCOMPARE(local.pasteRatio.value_or(1), -0.2);
        QCOMPARE(back.footprint.pads.last().margins.maskMm.value_or(1), 0.0);
        QVERIFY(!back.footprint.pads.last().margins.pasteMm);
        const auto old =
            KicadFootprintParser::parse(QString(source).replace("20241229", "20221018"));  ///< 旧版零值继承。
        QCOMPARE(old.footprint.pads.size(), 2);
        QVERIFY(!old.footprint.pads.last().margins.specified());
    }

    /**
     * @brief 原生矩形、空心多边形和圆形往返后保留各自的铜面与描边。
     */
    void closedCopperStyles() {
        QTemporaryDir dir;  ///< 隔离回读目录。
        QVERIFY(dir.isValid());
        const auto parsed = KicadFootprintParser::parse(R"((footprint Copper
            (fp_rect (start 1 2) (end 3 4) (stroke (width 0.125) (type solid)) (fill solid) (layer F.Cu))
            (fp_poly (pts (xy 0 0) (xy 1.125 0) (xy 0 1)) (width 0.075) (fill none) (layer F.Cu))
            (fp_circle (center 5 5) (end 6 5) (width 0) (fill solid) (layer B.Cu))))");  ///< 同一封装的不同铜形。
        QVERIFY(!parsed.diagnostics.hasErrors());
        ExporterFootprint writer;  ///< 实际文件写入器。
        const auto path = dir.filePath("Copper.kicad_mod");  ///< 回读对象。
        QVERIFY(writer.exportFootprint(parsed.footprint, path));
        const auto back = KicadFootprintParser::parseBytes(TestPaths::readBytes(path), path);  ///< 重新解析输出图元。
        QVERIFY(!back.diagnostics.hasErrors());
        QCOMPARE(back.footprint.rectangles.size(), 1);
        QCOMPARE(back.footprint.regions.size(), 1);
        QCOMPARE(back.footprint.circles.size(), 1);
        QVERIFY(back.footprint.rectangles.first().filled.value_or(false));
        QCOMPARE(back.footprint.rectangles.first().strokeWidth, 0.125);
        QVERIFY(!back.footprint.regions.first().filled.value_or(true));
        QCOMPARE(back.footprint.regions.first().strokeWidth, 0.075);
        QCOMPARE(back.footprint.regions.first().vertices.at(1), QPointF(1.125, 0));
        QVERIFY(back.footprint.circles.first().filled.value_or(false));
        QCOMPARE(back.footprint.circles.first().layer, IR::LayerType::BottomCopper);
        QVERIFY(
            KicadFootprintParser::parse("(footprint X (fp_rect (fill hatch) (layer F.Cu)))").diagnostics.hasErrors());
    }

    /**
     * @brief 区分缺省、零开窗和显式空心，复用封装对象时不残留来源数据。
     */
    void optionalManufacturingFields() {
        IR::FootprintComponentIR fp;  ///< 含有上级默认开窗的封装。
        QVERIFY(!fp.margins.specified());
        fp.margins.maskMm = 0.1;
        IR::FootprintPadIR pad;  ///< 零值覆盖封装默认参数。
        pad.margins.maskMm = 0;
        fp.pads.append(pad);
        IR::FootprintRegionIR outline;  ///< 只包含边界的多边形。
        QVERIFY(!outline.filled.has_value());
        outline.filled = false;
        outline.strokeWidth = 0.125;
        fp.regions.append(outline);
        const auto copy = fp;  ///< 验证快照独立保存制造属性。
        fp.clear();
        QVERIFY(!fp.margins.specified());
        QVERIFY(copy.pads.first().margins.specified());
        QCOMPARE(copy.pads.first().margins.maskMm.value_or(-1), 0.0);
        QCOMPARE(copy.margins.maskMm.value_or(-1), 0.1);
        QVERIFY(!copy.regions.first().filled.value_or(true));
        QCOMPARE(copy.regions.first().strokeWidth, 0.125);
    }

    /**
     * @brief 非对称多边形保留局部顶点、锚点与旋转，不能静默丢弃第二图元。
     */
    void rotatedCustomPad() {
        const QString polygon =
            "(gr_poly (pts (xy -0.125 -1) (xy 2 0) (xy -0.125 1)) (width 0.015) (fill yes))";  ///< 含负坐标的非对称轮廓。
        const auto parse = [](const QString& primitives) {  // 从局部原点旋转的圆形锚点。
            return KicadFootprintParser::parse(
                QString("(footprint Local (pad A1 smd custom (at 2 3 45) (size 0.15 0.15) (layers F.Cu) (options "
                        "(clearance outline) (anchor circle)) (primitives %1)))")
                    .arg(primitives));
        };
        const auto doc = parse(polygon);  ///< 单一闭合轮廓。
        QVERIFY(!doc.diagnostics.hasErrors());
        QCOMPARE(doc.footprint.pads.size(), 1);
        const auto& pad = doc.footprint.pads.first();  ///< 局部顶点无需预旋转。
        const QString output = FootprintGraphicsGenerator().generatePad(pad, 0, 0);  ///< 保留原生几何。
        QVERIFY2(output.contains("(at 2 3 45)"), qPrintable(output));
        QVERIFY(output.contains("(anchor circle)"));
        QVERIFY(output.contains("(width 0.015)"));
        const auto back =
            KicadFootprintParser::parse("(footprint Local " + output + ")");  ///< 从实际输出回读锚点和铜形。
        QVERIFY(!back.diagnostics.hasErrors());
        QCOMPARE(back.footprint.pads.size(), 1);
        QCOMPARE(back.footprint.pads.first().size, pad.size);
        QCOMPARE(back.footprint.pads.first().customShapePoints, pad.customShapePoints);
        for (const auto& invalid : QStringList{"",
                                               polygon + polygon,
                                               polygon + " (gr_arc)",
                                               "(gr_poly (pts (xy 1 1)))"}) {  // 不能表示的多图元与退化输入。
            const auto rejected = parse(invalid);  ///< 不提供残缺的铜形。
            QVERIFY(rejected.diagnostics.hasErrors());
            QVERIFY(rejected.footprint.pads.isEmpty());
        }
    }

    /**
     * @brief 保留圆角半径占短边的比例，不能静默忽略倒角和非法值。
     */
    void roundRectRatio() {
        const auto parse = [](const QString& fields) {  // 圆角矩形的独立形状参数。
            return KicadFootprintParser::parse(
                QString("(footprint R (pad 1 smd roundrect (at 0 0) (size 1 2) (layers F.Cu) %1))").arg(fields));
        };
        const auto doc = parse("(roundrect_rratio 0.125)");  ///< 非默认的八分之一短边。
        QVERIFY(!doc.diagnostics.hasErrors());
        QCOMPARE(doc.footprint.pads.size(), 1);
        const auto output =
            FootprintGraphicsGenerator().generatePad(doc.footprint.pads.first(), 0, 0);  ///< 必须显式回写比例。
        QVERIFY(output.contains("(roundrect_rratio 0.125)"));
        for (const auto& bad :
             QStringList{"(roundrect_rratio -0.1)",
                         "(roundrect_rratio 0.6)",
                         "(roundrect_rratio nan)",
                         "(chamfer_ratio 0.2) (chamfer top_left)"}) {  // 超过物理半径或含无法表达的倒角。
            QVERIFY2(parse(bad).diagnostics.hasErrors(), qPrintable(bad));
        }
    }

    /**
     * @brief 铜层不必位于首项，阻焊与钢网分别保留，冲突层组合不能继续导出。
     */
    void padLayerSets() {
        const auto parse = [](const QString& layers) {  // 同一贴片焊盘使用不同的层列表。
            return KicadFootprintParser::parse(
                QString("(footprint Layers (pad 1 smd rect (at 0 0) (size 1 1) (layers %1)))").arg(layers));
        };
        for (const auto& layers :
             QStringList{"B.Mask B.Cu", "B.Paste B.Cu", "B.Cu", "B.Mask B.Paste B.Cu"}) {  // 背面铜及开窗组合。
            const auto doc = parse(layers);  ///< 解析待验证的层。
            QVERIFY(!doc.diagnostics.hasErrors());
            QCOMPARE(doc.footprint.pads.size(), 1);
            const auto& pad = doc.footprint.pads.first();  ///< 主铜层与独立开窗。
            QCOMPARE(pad.layer, IR::LayerType::BottomCopper);
            const QString output = FootprintGraphicsGenerator().generatePad(pad, 0, 0);  ///< 目标层集合。
            QVERIFY(output.contains("B.Cu") && !output.contains("F.Cu"));
            QCOMPARE(output.contains("B.Mask"), layers.contains("B.Mask"));
            QCOMPARE(output.contains("B.Paste"), layers.contains("B.Paste"));
        }
        for (const auto& invalid : QStringList{
                 "F.Mask", "F.Cu B.Cu", "F.Cu B.Mask", "F.Cu In1.Cu", "*.Cu"}) {  // 不能折算成单面贴片的层组合。
            const auto bad = parse(invalid);  ///< 不允许隐式回退到顶层。
            QVERIFY2(bad.diagnostics.hasErrors(), qPrintable(invalid));
            QVERIFY(bad.footprint.pads.isEmpty());
        }
    }

    /**
     * @brief 保存本地封装的逻辑原点及微米级焊盘几何，不能按包围盒重新居中。
     */
    void localPadPrecision() {
        QTemporaryDir root;  ///< 独立的封装回读文件。
        QVERIFY(root.isValid());
        const auto source = KicadFootprintParser::parse(
            "(footprint Precision (pad 1 smd rect (at -0.125 7.625 12.345) (size 4.1 0.255) (layers F.Cu F.Paste "
            "F.Mask)))");  ///< 4.1 的二进制浮点近似不能导致 4.09。
        QVERIFY(!source.diagnostics.hasErrors());
        ExporterFootprint writer;  ///< 通过完整写入路径执行原点计算。
        const auto path = root.filePath("Precision.kicad_mod");  ///< 实际回读文件。
        QVERIFY(writer.exportFootprint(source.footprint, path));
        const auto back = KicadFootprintParser::parseBytes(TestPaths::readBytes(path), path);  ///< 核对写出精度。
        QVERIFY(!back.diagnostics.hasErrors());
        QCOMPARE(back.footprint.pads.size(), 1);
        const auto& pad = back.footprint.pads.first();  ///< 坐标、旋转与铜形尺寸。
        QCOMPARE(pad.size, QSizeF(4.1, 0.255));
        QCOMPARE(pad.position, QPointF(-0.125, 7.625));
        QCOMPARE(pad.rotation, 12.345);
        auto reused = back.footprint;  ///< 复用对象时不能将本地原点策略带入下一次导入。
        reused.clear();
        QVERIFY(!reused.preserveLogicalOrigin);
    }

    /**
     * @brief 未知焊盘、缺孔和不支持的铜形不得变为普通贴片矩形。
     */
    void rejectsUnknownPadSemantics() {
        for (const auto& fields : QStringList{"other rect",
                                              "smd mystery",
                                              "smd trapezoid",
                                              "connect rect",
                                              "thru_hole oval",
                                              "smd circle",
                                              "smd rect (drill 0.5)"}) {  // 不支持或自相矛盾的焊盘类型。
            const auto source = QString("(footprint Unsafe (pad A1 %1 (at 0 0) (size 1 2) (layers F.Cu)))")
                                    .arg(fields);  ///< 每条记录只有一个异常焊盘。
            const auto doc = KicadFootprintParser::parse(source, "Unsafe.kicad_mod");  ///< 无效记录只用于诊断。
            QVERIFY2(doc.diagnostics.hasErrors(), qPrintable(fields));
            QVERIFY(doc.footprint.pads.isEmpty());
            QVERIFY(doc.diagnostics.items().first().message.contains("A1"));
        }
    }

    /**
     * @brief 空编号是有效标量，镀铜属性不能根据编号有无推断。
     */
    void platedAndMechanicalHoles() {
        FootprintGraphicsGenerator writer;  ///< 将两种孔按相同的几何写出。
        for (const auto& type : QStringList{"np_thru_hole", "thru_hole"}) {  // 无编号安装脚也可能镀铜。
            const QString source = QString(
                                       "(footprint Test (pad \"\" %1 oval (at 0 0 90) (size 1 3) (drill oval 0.8 2) "
                                       "(layers *.Cu *.Mask)))")
                                       .arg(type);  ///< 垂直槽安装脚。
            const auto input = KicadFootprintParser::parseBytes(source.toUtf8(), "Test.kicad_mod");  ///< 原始镀铜标志。
            QCOMPARE(input.footprint.pads.size(), 1);
            const auto& pad = input.footprint.pads.first();  ///< 空编号仍需作为独立字段保留。
            QCOMPARE(pad.isPlated, type == "thru_hole");
            const QString output = writer.generatePad(pad, 0, 0);  ///< 目标原生孔型。
            QVERIFY2(output.contains("(pad \"\" " + type + " oval"), qPrintable(output));
            const auto back = KicadFootprintParser::parseBytes(("(footprint Test " + output + ")").toUtf8(),
                                                               "Test.kicad_mod");  ///< 再解析的机械孔。
            QVERIFY(!back.diagnostics.hasErrors());
            QCOMPARE(back.footprint.pads.size(), 1);
            const auto& restored = back.footprint.pads.first();  ///< 机械属性与开窗。
            QVERIFY(restored.number.isEmpty());
            QCOMPARE(restored.isPlated, pad.isPlated);
            QCOMPARE(restored.layer, pad.layer);
            QVERIFY(restored.solderMaskEnabled && !restored.pasteMaskEnabled);
            QCOMPARE(restored.holeSize, 0.8);
            QCOMPARE(restored.holeLength, 2.0);
            QCOMPARE(restored.drillAxis, IR::DrillAxis::LocalY);
        }
    }

    /**
     * @brief 保留局部槽轴和铜形相对孔中心的偏移，焊盘旋转不改变局部钻孔尺寸。
     */
    void localDrillGeometry() {
        FootprintGraphicsGenerator generator;  ///< 直接核对钻孔语句与重新解析的孔径。
        for (const int angle : {0, 45, 90, 180, 270}) {  // 模拟不同安装角度。
            for (const auto& drill : QStringList{"oval 2 0.8", "oval 0.8 2", "0.815"}) {  // 两种槽向与精细圆孔。
                const QString source = QString(
                                           "(footprint Test (pad 1 thru_hole oval (at 1 2 %1) (size 3 4) (drill %2 "
                                           "(offset 0.125 -0.25)) (layers *.Cu *.Mask)))")
                                           .arg(angle)
                                           .arg(drill);  ///< 故意让焊盘与横槽的长轴不一致。
                const auto doc = KicadFootprintParser::parseBytes(source.toUtf8(), "Test.kicad_mod");  ///< 原始孔径。
                QVERIFY(!doc.diagnostics.hasErrors());
                QCOMPARE(doc.footprint.pads.size(), 1);
                const auto& pad = doc.footprint.pads.first();  ///< 槽孔短轴必须是刀具直径。
                QCOMPARE(pad.holeSize, drill.startsWith("oval") ? 0.8 : 0.815);
                QCOMPARE(pad.holeLength, drill.startsWith("oval") ? 2.0 : 0.0);
                const QString output = generator.generatePad(pad, 0, 0);  ///< 输出局部坐标。
                QVERIFY2(output.contains("(drill " + drill + " (offset 0.125 -0.25))"), qPrintable(output));
                const auto roundTrip = KicadFootprintParser::parseBytes(("(footprint Test " + output + ")").toUtf8(),
                                                                        "Test.kicad_mod");  ///< 闭环检查。
                QVERIFY(!roundTrip.diagnostics.hasErrors());
                QCOMPARE(roundTrip.footprint.pads.size(), 1);
                const auto& back = roundTrip.footprint.pads.first();  ///< 旋转可归一化至负角度。
                QCOMPARE(std::fmod(back.rotation + 360, 360), double(angle));
                QCOMPARE(back.holeSize, pad.holeSize);
                QCOMPARE(back.holeLength, pad.holeLength);
            }
        }
    }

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
