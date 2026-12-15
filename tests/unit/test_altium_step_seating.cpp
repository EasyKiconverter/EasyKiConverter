/**
 * @file test_altium_step_seating.cpp
 * @brief AltiumStepSeating（孔通行 seating 纯几何算法）的单元测试
 * @details 覆盖：
 * - STEP 顶点解析（含 outlier 过滤、畸形坐标）
 * - 凸包（正常/共线/退化输入）
 * - 孔形状包含判定（圆/槽/方，含旋转）
 * - outline 通过孔（刚体凸包 containment：偏移孔轴的 outline 不通过，含旋转槽孔）
 * - 模型平面投影框架 modelFrame/AltiumModelFrame（绕 Z 象限角、绕 X/Y 180° 反射、
 *   往返一致、槽/方孔方向角逆投影）
 * - computeXYDelta：XY 自动对位（板面之下脚柱独立识别：实心截面 + 稀疏 BREP 两点
 *   直径采样弦（半长 ≤ 最大孔半径；长弦/单顶点不收）；候选平移 {孔−脚}∪
 *   {最近孔向量中位数}∪{0} 全搜索 + 二分匹配（脚轴落孔轴容差 = max(0, 孔半径 −
 *   脚内切半径) + 0.15，过盈脚须轴心重合）：所有脚进孔、所有孔有脚且无过盈才
 *   valid；已对齐 δ=0 不动；对称图案分轴错位经中位数候选对齐；扁平引脚矩形/网格
 *   噪声/两点直径弦算脚，绕孔轴缘弧/漂移弦/长弦/单顶点不成覆盖；覆盖不足
 *   min(脚,孔) 半数或间距不匹配则不动 + warning 逐脚逐孔；超 8mm 的部分覆盖不动，
 *   全部脚进孔的平移不受上限约束（EC11 式 9.7mm authoring 错位照常对齐））
 * - computeSeat：下降首触坐面（凸缘、弯脚肩触板、球头尖端触板、本体底面、
 *   多孔独立通道、槽/方孔凸缘、板面下偏轴细脚/稀疏弦碎片忽略——悬垂细片不阻塞
 *   下降的条件是柱有竖向延伸、或已穿出板下表面、或离任何孔超过卡扣容差 2.5mm
 *   （稀疏本体底角，PJ-316A/SIM-011B 实测 10.6/9.9mm）；单层贴孔边的碎片算卡扣
 *   触板（G5V-2 角部卡扣 1.60mm，沉板修复）、板面下宽凸缘触板、板面上细碎片触板、孔内尖环
 *   通过、稠密宽环整体不通过、空输入、切片量化、XY 无关性：模型与孔同步平移
 *   不改变坐面；脚图案与孔图案错开时板面下细脚忽略、坐面落本体底面；脚宽于
 *   钻孔（无间隙）时触板坐面在脚尖）
 */

#include "core/altium/AltiumStepSeating.h"

#include <QByteArray>
#include <QTest>

#include <cmath>

using namespace EasyKiConverter;

namespace {

/** @brief 跨平台计算使用的圆周率。 */
constexpr double kPi = 3.14159265358979323846;

/**
 * @brief 构造一个圆孔。
 */
AltiumSeatingHole circleHole(double x, double y, double radius) {
    AltiumSeatingHole hole;
    hole.center = QPointF(x, y);
    hole.radius = radius;
    hole.shape = AltiumSeatingHole::Shape::Circle;
    return hole;
}

/**
 * @brief 构造一个槽孔（总长 = 线段长 + 2×半径）。
 */
AltiumSeatingHole slotHole(double x, double y, double radius, double segmentHalfLength, double rotationDeg) {
    AltiumSeatingHole hole;
    hole.center = QPointF(x, y);
    hole.radius = radius;
    hole.shape = AltiumSeatingHole::Shape::Slot;
    hole.segmentHalfLength = segmentHalfLength;
    hole.rotationDeg = rotationDeg;
    return hole;
}

/**
 * @brief 构造一个方孔（边长 = 2×radius）。
 */
AltiumSeatingHole squareHole(double x, double y, double halfSide, double rotationDeg) {
    AltiumSeatingHole hole;
    hole.center = QPointF(x, y);
    hole.radius = halfSide;
    hole.shape = AltiumSeatingHole::Shape::Square;
    hole.rotationDeg = rotationDeg;
    return hole;
}

/**
 * @brief 生成一根竖直脚的切片点：在 z∈[zFrom,zTo] 每 step 一层，
 *        圆周上 samplesPerRing 个半径 r 的点。
 */
void appendLeg(std::vector<AltiumStepPoint>& points,
               double cx,
               double cy,
               double r,
               double zFrom,
               double zTo,
               int samplesPerRing = 8) {
    for (double z = zFrom; z <= zTo + 1e-9; z += 0.1) {
        for (int i = 0; i < samplesPerRing; ++i) {
            const double angle = 2.0 * kPi * i / samplesPerRing;
            points.push_back({cx + r * std::cos(angle), cy + r * std::sin(angle), z});
        }
    }
}

}  // namespace

class TestAltiumStepSeating : public QObject {
    Q_OBJECT

private slots:

    /**
     * @brief 验证解析顶点实体引用的三维坐标。
     */
    void testParseStepVertices_basic() {
        QByteArray step =
            "#1 = CARTESIAN_POINT('', (1.0, 2.0, 3.0));\n"
            "#2 = CARTESIAN_POINT('', (-4.5, 0.25, 12.75));\n"
            "#3 = VERTEX_POINT('', #1);\n"
            "#4 = VERTEX_POINT('', #2);\n";
        const auto vertices = AltiumStepSeating::parseStepVertices(step);
        QCOMPARE(vertices.size(), 2u);
        QCOMPARE(vertices[0].x, 1.0);
        QCOMPARE(vertices[0].y, 2.0);
        QCOMPARE(vertices[0].z, 3.0);
        QCOMPARE(vertices[1].x, -4.5);
        QCOMPARE(vertices[1].z, 12.75);
    }

    /**
     * @brief 验证过滤超出范围的顶点与无效引用。
     */
    void testParseStepVertices_outlierAndMalformed() {
        QByteArray step =
            "#1 = CARTESIAN_POINT('', (1e6, 0, 0));\n"
            "#2 = CARTESIAN_POINT('', (0, 150.5, 0));\n"
            "#3 = CARTESIAN_POINT('', (foo, bar, baz));\n"
            "#4 = CARTESIAN_POINT('', (2.0, 3.0));\n"
            "#5 = VERTEX_POINT('', #1);\n"
            "#6 = VERTEX_POINT('', #2);\n"
            "#7 = VERTEX_POINT('', #3);\n"
            "#8 = VERTEX_POINT('', #4);\n"
            "#9 = VERTEX_POINT('', #99);\n";
        const auto vertices = AltiumStepSeating::parseStepVertices(step);
        // 占位超远点、超 outlier 点、畸形坐标、缺分量、未解析引用全部被忽略。
        QCOMPARE(vertices.size(), 0u);
    }

    /**
     * @brief 验证接受 STEP 空名称标记。
     */
    void testParseStepVertices_dollarNullName() {
        // ISO 10303-21 允许空名 `$`（#5=CARTESIAN_POINT($,(...))）——此前只认引号串,
        // 带 `$` 的整份模型解析为 0 顶点，seating/XY 对位/放置偏移整条链静默跳过。
        QByteArray step =
            "#1 = CARTESIAN_POINT($,(1.0, 2.0, 3.0));\n"
            "#2 = CARTESIAN_POINT('',(-4.5, 0.25, 12.75));\n"
            "#3 = VERTEX_POINT($,#1);\n"
            "#4 = VERTEX_POINT('',#2);\n";
        const auto vertices = AltiumStepSeating::parseStepVertices(step);
        QCOMPARE(vertices.size(), 2u);
        QCOMPARE(vertices[0].x, 1.0);
        QCOMPARE(vertices[1].z, 12.75);
    }

    /**
     * @brief 验证计算含内部点的正方形凸包。
     */
    void testConvexHull_squareWithInterior() {
        std::vector<QPointF> points = {{0, 0}, {10, 0}, {10, 10}, {0, 10}, {5, 5}, {3, 4}, {9, 1}};
        const auto hull = AltiumStepSeating::convexHull(points);
        QCOMPARE(hull.size(), 4u);
        // 逆时针顺序校验：连续边叉积同号。
        for (std::size_t i = 0; i < hull.size(); ++i) {
            const QPointF& a = hull[i];
            const QPointF& b = hull[(i + 1) % hull.size()];
            const QPointF& c = hull[(i + 2) % hull.size()];
            QVERIFY((b.x() - a.x()) * (c.y() - a.y()) - (b.y() - a.y()) * (c.x() - a.x()) >= 0.0);
        }
        // 四个角都在凸包上。
        int corners = 0;
        for (const QPointF& p : hull) {
            if ((p.x() == 0 || p.x() == 10) && (p.y() == 0 || p.y() == 10)) {
                ++corners;
            }
        }
        QCOMPARE(corners, 4);
    }

    /**
     * @brief 验证处理点数不足的退化凸包。
     */
    void testConvexHull_degenerate() {
        QVERIFY(AltiumStepSeating::convexHull({{1, 1}}).size() == 1);
        QVERIFY(AltiumStepSeating::convexHull({{1, 1}, {2, 2}}).size() == 2);
        // 共线三点 → 凸包退化为两端点。
        const auto hull = AltiumStepSeating::convexHull({{0, 0}, {1, 1}, {2, 2}});
        QCOMPARE(hull.size(), 2u);
        QVERIFY(AltiumStepSeating::convexHull({}).empty());
    }

    /**
     * @brief 验证判断点是否落入圆孔。
     */
    void testPointInHole_circle() {
        // 判定按孔半径精确进行（无间隙）：边界外断言取 r 之外。
        const auto hole = circleHole(0, 0, 0.5);
        QVERIFY(AltiumStepSeating::pointInHole(QPointF(0.5, 0), hole));
        QVERIFY(AltiumStepSeating::pointInHole(QPointF(0.35, 0.35), hole));
        QVERIFY(!AltiumStepSeating::pointInHole(QPointF(0.62, 0), hole));
        QVERIFY(!AltiumStepSeating::pointInHole(QPointF(-0.7, 0.2), hole));
    }

    /**
     * @brief 验证判断点是否落入槽孔。
     */
    void testPointInHole_slot() {
        // 水平槽：线段半长 1.0，半径 0.5 → 总长 3.0；判定按孔半径精确。
        const auto hole = slotHole(0, 0, 0.5, 1.0, 0.0);
        QVERIFY(AltiumStepSeating::pointInHole(QPointF(1.4, 0.3), hole));  // 端帽圆弧内
        QVERIFY(AltiumStepSeating::pointInHole(QPointF(1.35, 0.35), hole));  // 端帽 45° 边缘（0.495 ≤ r）
        QVERIFY(!AltiumStepSeating::pointInHole(QPointF(1.62, 0.5), hole));  // 端帽外角（0.80 > r）
        QVERIFY(AltiumStepSeating::pointInHole(QPointF(0.0, 0.5), hole));
        QVERIFY(!AltiumStepSeating::pointInHole(QPointF(0.0, 0.62), hole));
        QVERIFY(!AltiumStepSeating::pointInHole(QPointF(1.72, 0.0), hole));
    }

    /**
     * @brief 验证在孔的局部坐标中判断旋转槽孔。
     */
    void testPointInHole_slotRotated() {
        // 45° 槽：轴沿 (cos45, sin45)。
        const auto hole = slotHole(0, 0, 0.5, 1.0, 45.0);
        QVERIFY(AltiumStepSeating::pointInHole(QPointF(1.0, 1.0), hole));
        QVERIFY(!AltiumStepSeating::pointInHole(QPointF(1.0, -1.0), hole));
    }

    /**
     * @brief 验证判断点是否落入方孔。
     */
    void testPointInHole_square() {
        const auto hole = squareHole(0, 0, 0.5, 0.0);
        QVERIFY(AltiumStepSeating::pointInHole(QPointF(0.5, 0.5), hole));
        QVERIFY(!AltiumStepSeating::pointInHole(QPointF(0.62, 0.4), hole));
        // 旋转 90° 的方孔行为等同（方形对称）。
        const auto rotated = squareHole(0, 0, 0.5, 90.0);
        QVERIFY(AltiumStepSeating::pointInHole(QPointF(0.4, 0.5), rotated));
        // 45° 旋转方孔：对角方向容差更大，轴方向更小。
        const auto diamond = squareHole(0, 0, 0.5, 45.0);
        QVERIFY(AltiumStepSeating::pointInHole(QPointF(0.35, 0.35), diamond));
        QVERIFY(!AltiumStepSeating::pointInHole(QPointF(0.5, 0.5), diamond));
    }

    /**
     * @brief 验证按截面凸包判断能否通孔。
     */
    void testOutlineFitsHole() {
        // 小方块在圆孔内。
        const auto circle = circleHole(0, 0, 1.0);
        QVERIFY(AltiumStepSeating::outlineFitsHole({{0.4, 0.4}, {-0.4, 0.4}, {-0.4, -0.4}, {0.4, -0.4}}, circle));
        // 宽方块不在圆孔内（凸包顶点超出：0.9√2 > 1.0）。
        QVERIFY(!AltiumStepSeating::outlineFitsHole({{0.9, 0.9}, {-0.9, 0.9}, {-0.9, -0.9}, {0.9, -0.9}}, circle));
        // 远处点进入凸包 → 判定不通过（凸包决定，内部点不影响小 outline）。
        QVERIFY(
            !AltiumStepSeating::outlineFitsHole({{0.4, 0.4}, {-0.4, 0.4}, {-0.4, -0.4}, {0.4, -0.4}, {5, 0}}, circle));
        // 刚体判定：偏离孔轴的 outline 不通过（不重定位——不在孔轴上的轮廓
        // 即使装得进孔形状也不算通行）。
        QVERIFY(!AltiumStepSeating::outlineFitsHole({{5.4, 0.4}, {4.6, 0.4}, {4.6, -0.4}, {5.4, -0.4}}, circle));
        // 空 outline 不通过；零半径孔不通过。
        QVERIFY(!AltiumStepSeating::outlineFitsHole({}, circle));
        QVERIFY(!AltiumStepSeating::outlineFitsHole({{0, 0}}, circleHole(0, 0, 0)));
    }

    /**
     * @brief 验证以固定姿态判定截面能否通过槽孔。
     */
    void testOutlineFitsHole_slotNoRotationSearch() {
        // 水平细长 outline：在水平槽内通过，在竖直槽内不通过（不搜索旋转）。
        const std::vector<QPointF> horizontal = {{1.2, 0.2}, {-1.2, 0.2}, {-1.2, -0.2}, {1.2, -0.2}};
        QVERIFY(AltiumStepSeating::outlineFitsHole(horizontal, slotHole(0, 0, 0.5, 1.0, 0.0)));
        QVERIFY(!AltiumStepSeating::outlineFitsHole(horizontal, slotHole(0, 0, 0.5, 1.0, 90.0)));
        // 同样 outline 在半径 0.5 圆孔中不通过（长度超出）。
        QVERIFY(!AltiumStepSeating::outlineFitsHole(horizontal, circleHole(0, 0, 0.5)));
        // 段不够长则不通过（端帽判定）。
        QVERIFY(!AltiumStepSeating::outlineFitsHole(horizontal, slotHole(0, 0, 0.5, 0.5, 0.0)));
        // 偏心细长 outline：刚体判定不通过（不在槽轴上）。
        const std::vector<QPointF> offsetBar = {{7.2, 0.2}, {4.8, 0.2}, {4.8, -0.2}, {7.2, -0.2}};
        QVERIFY(!AltiumStepSeating::outlineFitsHole(offsetBar, slotHole(0, 0, 0.5, 1.0, 0.0)));
    }

    /**
     * @brief 验证以双列直插器件的肩部作为坐面。
     */
    void testComputeSeat_dipShoulder() {
        // DIP 模型：两个孔（±2.54, 0）半径 0.5；竖直脚 r=0.2 从 z=-4 到 z=-0.6；
        // 凸缘 r=0.8 在 z=-0.73..-0.5；本体 z=0..3（宽 6）。
        std::vector<AltiumStepPoint> points;
        for (double cx : {-2.54, 2.54}) {
            appendLeg(points, cx, 0.0, 0.2, -4.0, -0.6);
            appendLeg(points, cx, 0.0, 0.8, -0.73, -0.5);
        }
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0);  // 本体切片（大圆轮廓）
        const auto holes = std::vector<AltiumSeatingHole>{circleHole(-2.54, 0.0, 0.5), circleHole(2.54, 0.0, 0.5)};
        const auto result = AltiumStepSeating::computeSeat(points, holes);
        QVERIFY(result.valid);
        QVERIFY(qAbs(result.seat - (-0.73)) < 1e-6);
    }

    /**
     * @brief 验证直脚通过钻孔时由本体底面支撑。
     */
    void testComputeSeat_straightLegFallbackToBodyBottom() {
        // 直脚全部穿孔（刚体判定：脚凸包落在孔空腔内）：最低不可通过切片即
        // 本体底面 z=0（稠密底缘环凸包超出孔）→ 坐面贴板。
        std::vector<AltiumStepPoint> points;
        appendLeg(points, -2.54, 0.0, 0.2, -4.0, -0.6);
        appendLeg(points, 2.54, 0.0, 0.2, -4.0, -0.6);
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0, 32);
        const auto holes = std::vector<AltiumSeatingHole>{circleHole(-2.54, 0.0, 0.5), circleHole(2.54, 0.0, 0.5)};
        const auto result = AltiumStepSeating::computeSeat(points, holes);
        QVERIFY(result.valid);
        QVERIFY(qAbs(result.seat - 0.0) < 1e-6);
    }

    /**
     * @brief 验证弯脚肩部接触板面时停止下降。
     */
    void testComputeSeat_bentLegShoulderContactsPlate() {
        // 弯脚：孔旁的弯曲段（不通过孔）是真实触板接触——坐面在其平面 z=-1.9，
        // 元件坐在弯脚肩上；孔轴上的直段穿孔不受影响。
        std::vector<AltiumStepPoint> points;
        appendLeg(points, 0.0, 0.0, 0.2, -4.0, -2.0);  // 孔轴上的直段（通过）
        appendLeg(points, 1.5, 0.0, 0.9, -1.9, -1.0);  // 弯曲段（不通过 → 触板）
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0);  // 本体（更高）
        const auto holes = std::vector<AltiumSeatingHole>{circleHole(0.0, 0.0, 0.5)};
        const auto result = AltiumStepSeating::computeSeat(points, holes);
        QVERIFY(result.valid);
        QVERIFY(qAbs(result.seat - (-1.9)) < 1e-6);
    }

    /**
     * @brief 验证球形脚尖无法穿孔时停在板面。
     */
    void testComputeSeat_ballTipRestsOnPlate() {
        // 球头脚：尖端切片不通过孔 → 尖端本身最先触板，坐面=尖端平面 z=-4.0。
        std::vector<AltiumStepPoint> points;
        appendLeg(points, 0.0, 0.0, 0.7, -4.0, -3.6);  // 球头尖端（不通过）
        appendLeg(points, 0.0, 0.0, 0.2, -3.5, -0.5);  // 细脚杆（通过）
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0);  // 本体
        const auto holes = std::vector<AltiumSeatingHole>{circleHole(0.0, 0.0, 0.5)};
        const auto result = AltiumStepSeating::computeSeat(points, holes);
        QVERIFY(result.valid);
        QVERIFY(qAbs(result.seat - (-4.0)) < 1e-6);
    }

    /**
     * @brief 验证下降时采用最低的阻挡切片。
     */
    void testComputeSeat_firstContactLowestBlockedSlice() {
        // 两个孔：孔 A 凸缘 -1.5，孔 B 球头尖端 -4.0 → 下降中最深的阻塞切片
        // （球头）最先触板，坐面取 -4.0，元件坐在球头上。
        std::vector<AltiumStepPoint> points;
        appendLeg(points, -2.0, 0.0, 0.2, -4.0, -1.8);
        appendLeg(points, -2.0, 0.0, 0.8, -1.5, -1.2);  // 凸缘
        appendLeg(points, 2.0, 0.0, 0.7, -4.0, -3.5);  // 球头脚（更低 → 先触板）
        appendLeg(points, 2.0, 0.0, 0.2, -3.4, -0.5);
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0);
        const auto holes = std::vector<AltiumSeatingHole>{circleHole(-2.0, 0.0, 0.5), circleHole(2.0, 0.0, 0.5)};
        const auto result = AltiumStepSeating::computeSeat(points, holes);
        QVERIFY(result.valid);
        QVERIFY(qAbs(result.seat - (-4.0)) < 1e-6);
    }

    /**
     * @brief 验证在多个阻挡切片中选择首次接触。
     */
    void testComputeSeat_deepestBlockingWins() {
        // 两层凸缘：最先触板的是最深的（更低）阻塞切片 → 坐面 -2.0。
        std::vector<AltiumStepPoint> points;
        appendLeg(points, 0.0, 0.0, 0.2, -4.0, -2.5);
        appendLeg(points, 0.0, 0.0, 0.8, -2.0, -1.7);
        appendLeg(points, 0.0, 0.0, 0.8, -1.2, -0.9);
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0);
        const auto holes = std::vector<AltiumSeatingHole>{circleHole(0.0, 0.0, 0.5)};
        const auto result = AltiumStepSeating::computeSeat(points, holes);
        QVERIFY(result.valid);
        QVERIFY(qAbs(result.seat - (-2.0)) < 1e-6);
    }

    /**
     * @brief 验证平移模型与钻孔不改变坐面高度。
     */
    void testComputeSeat_xyIndependence() {
        // 模型整体 XY 平移不改变坐面：与 dipShoulder 相同的几何加 (13.7,7.2)
        // 偏移（孔同步平移）→ 坐面仍是凸缘平面 z=-0.73。
        std::vector<AltiumStepPoint> points;
        for (double cx : {-2.54, 2.54}) {
            appendLeg(points, cx + 13.7, 7.2, 0.2, -4.0, -0.6);
            appendLeg(points, cx + 13.7, 7.2, 0.8, -0.73, -0.5);
        }
        appendLeg(points, 13.7, 7.2, 5.0, 0.0, 3.0);
        const auto holes =
            std::vector<AltiumSeatingHole>{circleHole(-2.54 + 13.7, 7.2, 0.5), circleHole(2.54 + 13.7, 7.2, 0.5)};
        const auto result = AltiumStepSeating::computeSeat(points, holes);
        QVERIFY(result.valid);
        QVERIFY(qAbs(result.seat - (-0.73)) < 1e-6);
    }

    /**
     * @brief 验证脚柱偏离孔轴时判断是否撞孔壁。
     */
    void testComputeSeat_legOffsetFromHoleAxis() {
        // 脚整体偏离孔轴（源数据 XY 错位，超出任何平移可补偿的量级）：Ø0.4 实心柱
        // 延伸 3.4mm、离孔 3mm 级——它不是网格噪声残片（那是非实心的点/弦，仍悬垂），
        // 而是一根实实在在对不上孔的脚，在自己最低切片触板停住（RK09 支撑耳同一
        // 判据：坐面 −4.0，元件坐在脚尖上而不是本体沉到板下）。
        std::vector<AltiumStepPoint> points;
        appendLeg(points, 3.0, 4.0, 0.2, -4.0, -0.6);  // 偏离孔轴的实心脚 → 触板
        appendLeg(points, 3.0, 4.0, 5.0, 0.0, 3.0, 32);  // 本体底面 z=0
        const auto holes = std::vector<AltiumSeatingHole>{circleHole(0.0, 0.0, 0.5)};
        const auto result = AltiumStepSeating::computeSeat(points, holes);
        QVERIFY(result.valid);
        QVERIFY(qAbs(result.seat - (-4.0)) < 1e-6);
    }

    /**
     * @brief 验证板面下的宽法兰也会阻止下降。
     */
    void testComputeSeat_wideFlangeBelowPlaneBlocks() {
        // 脚 extension 凸缘（宽于孔、不在孔轴上）位于板面之下仍触板——宽轮廓
        // 不是悬垂细片：坐面在其平面 z=-1.5（RK09 坐在脚 extension 凸缘上）。
        std::vector<AltiumStepPoint> points;
        appendLeg(points, 0.1, 0.0, 0.2, -4.0, -0.6);  // 细脚杆（通过）
        appendLeg(points, 3.0, 4.0, 0.9, -1.5, -1.5, 16);  // 偏轴宽凸缘 → 触板
        appendLeg(points, 3.0, 4.0, 5.0, 0.0, 3.0, 32);  // 本体
        const auto holes = std::vector<AltiumSeatingHole>{circleHole(0.0, 0.0, 0.5)};
        const auto result = AltiumStepSeating::computeSeat(points, holes);
        QVERIFY(result.valid);
        QVERIFY(qAbs(result.seat - (-1.5)) < 1e-6);
    }

    /**
     * @brief 验证板面上薄片仍可成为首个阻挡截面。
     */
    void testComputeSeat_thinFragmentAbovePlaneBlocks() {
        // 偏轴细碎片位于板面之上（Z≥0，本体侧）仍触板——忽略只适用于板面之下
        // 的悬垂细片；坐面在其平面 z=0.5。
        std::vector<AltiumStepPoint> points;
        appendLeg(points, 0.1, 0.0, 0.2, -4.0, -0.6);  // 细脚杆（通过）
        points.push_back({3.0, 4.0, 0.5});  // 偏轴细点（板面之上）→ 触板
        appendLeg(points, 0.0, 0.0, 5.0, 1.0, 3.0, 32);  // 本体底面 z=1
        const auto holes = std::vector<AltiumSeatingHole>{circleHole(0.0, 0.0, 0.5)};
        const auto result = AltiumStepSeating::computeSeat(points, holes);
        QVERIFY(result.valid);
        QVERIFY(qAbs(result.seat - 0.5) < 1e-6);
    }

    /**
     * @brief 验证孔位图案不匹配时由干涉部位支撑。
     */
    void testComputeSeat_holePatternMismatch() {
        // 孔位图案与脚位错开：错开的那根是 Ø0.4 实心柱（延伸 3.4mm、离任何孔
        // ≥2.5mm）——对不上孔的实心脚在自己最低切片触板（−4.0），不是悬垂；
        // 对齐的孔由另一根脚穿过。网格噪声残片（非实心点/弦）的悬垂豁免不受影响。
        std::vector<AltiumStepPoint> points;
        appendLeg(points, -2.54, 0.0, 0.2, -4.0, -0.6);  // 错开孔位的实心脚 → 触板
        appendLeg(points, 2.54, 0.0, 0.2, -4.0, -0.6);  // 对齐孔 0 → 通过
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0, 32);
        const auto holes = std::vector<AltiumSeatingHole>{circleHole(-5.08, 0.0, 0.5), circleHole(0.0, 0.0, 0.5)};
        const auto result = AltiumStepSeating::computeSeat(points, holes);
        QVERIFY(result.valid);
        QVERIFY(qAbs(result.seat - (-4.0)) < 1e-6);
    }

    /**
     * @brief 验证脚柱宽于钻孔时以脚尖作为坐面。
     */
    void testComputeSeat_legWiderThanHoleSeatsAtTip() {
        // 引脚直径大于钻孔（判定按孔半径精确、无间隙）：脚凸包超出孔空腔 →
        // 脚尖端触板，坐面 z=-4，元件不被陷入板面。
        std::vector<AltiumStepPoint> points;
        appendLeg(points, -2.54, 0.0, 0.55, -4.0, -0.6);
        appendLeg(points, 2.54, 0.0, 0.55, -4.0, -0.6);
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0, 32);
        const auto holes = std::vector<AltiumSeatingHole>{circleHole(-2.54, 0.0, 0.5), circleHole(2.54, 0.0, 0.5)};
        const auto result = AltiumStepSeating::computeSeat(points, holes);
        QVERIFY(result.valid);
        QVERIFY(qAbs(result.seat - (-4.0)) < 1e-6);
    }

    /**
     * @brief 验证脚距不一致时在偏离钻孔的实心脚处停止。
     */
    void testComputeSeat_spacingMismatchStopsAtMisalignedSolidLeg() {
        // 脚间距与孔间距不一致：偏轴的 Ø0.4 实心柱（延伸 3.4mm、离孔 2.54mm）
        // 在自己最低切片触板——错距的图案对不上孔，实心脚不是悬垂残片；
        // 对齐孔的那根照常穿过。坐面 −4.0（脚尖），不是本体底面。
        std::vector<AltiumStepPoint> points;
        appendLeg(points, -2.54, 0.0, 0.2, -4.0, -0.6);  // 偏轴实心脚 → 触板
        appendLeg(points, 2.54, 0.0, 0.2, -4.0, -0.6);  // 对齐孔 2.54 → 通过
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0, 32);
        const auto holes = std::vector<AltiumSeatingHole>{circleHole(-5.08, 0.0, 0.5), circleHole(2.54, 0.0, 0.5)};
        const auto result = AltiumStepSeating::computeSeat(points, holes);
        QVERIFY(result.valid);
        QVERIFY(qAbs(result.seat - (-4.0)) < 1e-6);
    }

    /**
     * @brief 验证零旋转保持坐标与方向。
     */
    void testModelFrame_identity() {
        const AltiumModelFrame frame = AltiumStepSeating::modelFrame(0.0, 0.0, 0.0);
        QVERIFY(!frame.mirrored);
        const QPointF p = frame.toRender(QPointF(1.5, -2.5));
        QVERIFY(qAbs(p.x() - 1.5) < 1e-9);
        QVERIFY(qAbs(p.y() - (-2.5)) < 1e-9);
        const QPointF q = frame.toStep(QPointF(1.5, -2.5));
        QVERIFY(qAbs(q.x() - 1.5) < 1e-9);
        QVERIFY(qAbs(q.y() - (-2.5)) < 1e-9);
    }

    /**
     * @brief 验证验证绕 Z 轴直角旋转的正反投影。
     */
    void testModelFrame_rotZQuarters() {
        // 绕 Z 90°：渲染平面里 +x 轴变成 +y 轴（右手系逆时针）；270° 反之。
        const AltiumModelFrame z90 = AltiumStepSeating::modelFrame(0.0, 0.0, 90.0);
        QVERIFY(!z90.mirrored);
        QVERIFY(qAbs(z90.toRender(QPointF(1.0, 0.0)).y() - 1.0) < 1e-9);
        QVERIFY(qAbs(z90.toRender(QPointF(1.0, 0.0)).x()) < 1e-9);
        QVERIFY(qAbs(z90.toStep(QPointF(0.0, 1.0)).x() - 1.0) < 1e-9);
        const AltiumModelFrame z270 = AltiumStepSeating::modelFrame(0.0, 0.0, 270.0);
        QVERIFY(!z270.mirrored);
        // LED-ARRAY 实测：脚 (±1.27, 1.83) 在 270° 下渲染为 (1.83, ∓1.27)。
        const QPointF leg = z270.toRender(QPointF(1.27, 1.83));
        QVERIFY(qAbs(leg.x() - 1.83) < 1e-9);
        QVERIFY(qAbs(leg.y() - (-1.27)) < 1e-9);
        // 往返一致。
        for (const QPointF& p : {QPointF(1.27, 1.83), QPointF(-3.0, 4.5), QPointF(0.0, 0.0)}) {
            const QPointF round = z270.toStep(z270.toRender(p));
            QVERIFY(qAbs(round.x() - p.x()) < 1e-9);
            QVERIFY(qAbs(round.y() - p.y()) < 1e-9);
        }
    }

    /**
     * @brief 验证单轴翻转时标记投影反射。
     */
    void testModelFrame_flipsAreMirrored() {
        // 绕 X 180° → Y 轴反向（手性反转）；绕 Y 180° → X 轴反向。
        const AltiumModelFrame fx = AltiumStepSeating::modelFrame(180.0, 0.0, 0.0);
        QVERIFY(fx.mirrored);
        QVERIFY(qAbs(fx.toRender(QPointF(2.0, 3.0)).x() - 2.0) < 1e-9);
        QVERIFY(qAbs(fx.toRender(QPointF(2.0, 3.0)).y() - (-3.0)) < 1e-9);
        const AltiumModelFrame fy = AltiumStepSeating::modelFrame(0.0, 180.0, 0.0);
        QVERIFY(fy.mirrored);
        QVERIFY(qAbs(fy.toRender(QPointF(2.0, 3.0)).x() - (-2.0)) < 1e-9);
        QVERIFY(qAbs(fy.toRender(QPointF(2.0, 3.0)).y() - 3.0) < 1e-9);
        // 两个翻转合成 180° 绕 Z（手性恢复）。
        const AltiumModelFrame both = AltiumStepSeating::modelFrame(180.0, 180.0, 0.0);
        QVERIFY(!both.mirrored);
        QVERIFY(qAbs(both.toRender(QPointF(2.0, 3.0)).x() - (-2.0)) < 1e-9);
        QVERIFY(qAbs(both.toRender(QPointF(2.0, 3.0)).y() - (-3.0)) < 1e-9);
    }

    /**
     * @brief 验证将渲染方向角逆投影到 STEP 平面。
     */
    void testModelFrame_angleToStep() {
        // 槽孔方向角随框架逆投影：rotZ=90 时渲染 0° 对应 STEP −90°。
        const AltiumModelFrame z90 = AltiumStepSeating::modelFrame(0.0, 0.0, 90.0);
        QVERIFY(qAbs(z90.angleToStep(0.0) - (-90.0)) < 1e-6);
        QVERIFY(qAbs(z90.angleToStep(90.0)) < 1e-6);
        // 反射框架里角度按镜像折算（X 轴反射：θ → 180−θ）。
        const AltiumModelFrame fy = AltiumStepSeating::modelFrame(0.0, 180.0, 0.0);
        QVERIFY(qAbs(fy.angleToStep(30.0) - 150.0) < 1e-6);
        const AltiumModelFrame ident = AltiumStepSeating::modelFrame(0.0, 0.0, 0.0);
        QVERIFY(qAbs(ident.angleToStep(37.0) - 37.0) < 1e-6);
    }

    /**
     * @brief 验证区分平面旋转与含高度耦合的旋转。
     */
    void testModelFrame_exactFlag() {
        // exact ⟺ rotX/rotY 都是 180° 的整数倍（任意 rotZ）。
        QVERIFY(AltiumStepSeating::modelFrame(0.0, 0.0, 0.0).exact);
        QVERIFY(AltiumStepSeating::modelFrame(0.0, 0.0, 270.0).exact);
        QVERIFY(AltiumStepSeating::modelFrame(180.0, 0.0, 90.0).exact);
        QVERIFY(AltiumStepSeating::modelFrame(-180.0, 180.0, 45.0).exact);
        // ±90° 绕 X/Y：2×2 块秩亏（det = cosX·cosY = 0）——平面判定不适用。
        const AltiumModelFrame x90 = AltiumStepSeating::modelFrame(90.0, 0.0, 0.0);
        QVERIFY(!x90.exact);
        QVERIFY(!x90.mirrored);  //秩亏不是反射：旧代码只盯 mirrored 会放它过关
        // 秩亏时 toStep 退化为原样返回（防御路径），这正是必须查 exact 的原因。
        const QPointF degenerate = x90.toStep(QPointF(3.0, 4.0));
        QVERIFY(qAbs(degenerate.x() - 3.0) < 1e-9 && qAbs(degenerate.y() - 4.0) < 1e-9);
        const AltiumModelFrame y270 = AltiumStepSeating::modelFrame(0.0, 270.0, 90.0);
        QVERIFY(!y270.exact);
        // 倾斜：被 2×2 块丢弃的 z 项给孔坐标带来 高度×sin(倾角) 的误差。
        QVERIFY(!AltiumStepSeating::modelFrame(30.0, 0.0, 0.0).exact);
        QVERIFY(!AltiumStepSeating::modelFrame(0.0, 1.0, 0.0).exact);  // 1° 也不放行
        QVERIFY(AltiumStepSeating::modelFrame(1e-8, 0.0, 0.0).exact);  // 舍入噪声放行
    }

    /**
     * @brief 验证以逆投影后的孔位对齐已旋转的模型。
     */
    void testComputeXYDelta_rotatedModelNeedsHoleBackProjection() {
        // LED-ARRAY 实测场景：模型绕 Z 转 270°（EasyEDA authoring），脚在 STEP
        // 坐标系里是 (±1.27, 1.83/4.37)，孔在渲染坐标系里是 (1.83/4.37, ±1.27)。
        // 逆投影后两者在同一平面里逐一对齐（δ=0、4/4 全覆盖）；不做逆投影时同一
        // 组孔与脚正交——方形图案下“看起来对齐”纯属巧合。
        const AltiumModelFrame frame = AltiumStepSeating::modelFrame(0.0, 0.0, 270.0);
        std::vector<AltiumStepPoint> points;
        for (const double legX : {-1.27, 1.27}) {
            for (const double legY : {1.83, 4.37}) {
                appendLeg(points, legX, legY, 0.2, -4.0, -0.6);
            }
        }
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0, 32);
        const std::vector<QPointF> padsRender = {{1.83, -1.27}, {1.83, 1.27}, {4.37, -1.27}, {4.37, 1.27}};
        std::vector<AltiumSeatingHole> holes;
        for (const QPointF& pad : padsRender) {
            holes.push_back(circleHole(frame.toStep(pad).x(), frame.toStep(pad).y(), 0.55));
        }
        const AltiumXYAlign align = AltiumStepSeating::computeXYDelta(points, holes);
        QVERIFY(align.valid);
        QVERIFY(align.legsTotal == 4);
        QVERIFY(align.legsPlaced == 4);
        QVERIFY(align.holesFilled == 4);
        QVERIFY(qAbs(align.delta.x()) < 1e-6);
        QVERIFY(qAbs(align.delta.y()) < 1e-6);
        // 同一批孔不逆投影（旧行为）：方形脚图案绕心旋转后与自身重合，于是
        // “自信满满”地报全覆盖并给出 3.1mm 平移——正是肉眼看到的歪。
        std::vector<AltiumSeatingHole> naive;
        for (const QPointF& pad : padsRender) {
            naive.push_back(circleHole(pad.x(), pad.y(), 0.55));
        }
        const AltiumXYAlign unrotated = AltiumStepSeating::computeXYDelta(points, naive);
        QVERIFY(unrotated.legsPlaced == 4);
        QVERIFY(qAbs(unrotated.delta.x() - 3.1) < 1e-6);
        QVERIFY(qAbs(unrotated.delta.y() - (-3.1)) < 1e-6);
    }

    /**
     * @brief 验证求出脚柱与孔位之间的平移。
     */
    void testComputeXYDelta_offsetLegsAlignToHoles() {
        // 脚完全偏出孔（库 authoring 错位）：候选位移把脚质心对齐孔中心，使所有
        // 脚刚体落进最近孔空腔——delta = 孔 − 脚质心（两根脚共用同一错位）。
        std::vector<AltiumStepPoint> points;
        appendLeg(points, -2.54, 1.0, 0.2, -4.0, -0.6);
        appendLeg(points, 2.54, 1.0, 0.2, -4.0, -0.6);
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0, 32);
        const auto holes = std::vector<AltiumSeatingHole>{circleHole(-2.54, 0.0, 0.5), circleHole(2.54, 0.0, 0.5)};
        const auto align = AltiumStepSeating::computeXYDelta(points, holes);
        QVERIFY(align.valid);
        QVERIFY(qAbs(align.delta.x() - 0.0) < 1e-6);
        QVERIFY(qAbs(align.delta.y() - (-1.0)) < 1e-6);
    }

    /**
     * @brief 验证已落入钻孔的脚柱保持位置。
     */
    void testComputeXYDelta_legsAlreadyInHolesNoMove() {
        // 脚已在孔空腔内（均匀库/恰偏轴但部分在孔内）：delta=0，不动已验证对位。
        std::vector<AltiumStepPoint> points;
        appendLeg(points, -2.54, 0.0, 0.2, -4.0, -0.6);
        appendLeg(points, 2.54, 0.05, 0.2, -4.0, -0.6);  // 部分在孔内（min dist 0.4 ≤ 0.5）
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0, 32);
        const auto holes = std::vector<AltiumSeatingHole>{circleHole(-2.54, 0.0, 0.5), circleHole(2.54, 0.0, 0.5)};
        const auto align = AltiumStepSeating::computeXYDelta(points, holes);
        QVERIFY(align.valid);
        QVERIFY(qAbs(align.delta.x()) < 1e-6);
        QVERIFY(qAbs(align.delta.y()) < 1e-6);
    }

    /**
     * @brief 验证对称脚位已经配合时保持位置。
     */
    void testComputeXYDelta_symmetricLegsNoShift() {
        // 对称脚图案（两脚偏轴方向相反，都进不了孔）：不存在同时把两脚落进孔的
        // 平移（要求至少覆盖 2 脚才移动）——不动放置，warning 逐脚逐孔说明。
        std::vector<AltiumStepPoint> points;
        appendLeg(points, -2.54, 0.6, 0.2, -4.0, -0.6);
        appendLeg(points, 2.54, -0.6, 0.2, -4.0, -0.6);
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0, 32);
        const auto holes = std::vector<AltiumSeatingHole>{circleHole(-2.54, 0.0, 0.5), circleHole(2.54, 0.0, 0.5)};
        const auto align = AltiumStepSeating::computeXYDelta(points, holes);
        QVERIFY(!align.valid);
        QVERIFY(qAbs(align.delta.x()) < 1e-6);
        QVERIFY(qAbs(align.delta.y()) < 1e-6);
        QVERIFY(align.legsTotal == 2);
        QVERIFY(align.legsPlaced == 0);
        QVERIFY(!align.warning.isEmpty());
    }

    /**
     * @brief 验证脚距不一致时选择覆盖最多的对齐。
     */
    void testComputeXYDelta_pitchMismatchBestFit() {
        // 脚间距 5.08 ≠ 孔间距 2.54：任何平移最多把一脚落进孔（另一脚必偏出
        // 2.54mm）——无完全对齐方案；单脚覆盖不足以移动多脚元件，不动+warning。
        std::vector<AltiumStepPoint> points;
        appendLeg(points, -2.54, 0.0, 0.2, -4.0, -0.6);
        appendLeg(points, 2.54, 0.0, 0.2, -4.0, -0.6);
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0, 32);
        const auto holes = std::vector<AltiumSeatingHole>{circleHole(-1.27, 0.0, 0.3), circleHole(1.27, 0.0, 0.3)};
        const auto align = AltiumStepSeating::computeXYDelta(points, holes);
        QVERIFY(!align.valid);
        QVERIFY(qAbs(align.delta.x()) < 1e-6);
        QVERIFY(qAbs(align.delta.y()) < 1e-6);
        QVERIFY(align.legsTotal == 2);
        QVERIFY(!align.warning.isEmpty());
    }

    /**
     * @brief 验证等分方案下孔的输入顺序不改变结果。
     */
    void testComputeXYDelta_mirrorTieIndependentOfHoleOrder() {
        // 2 脚 (0.5,1.5)/(3.5,1.5) 对 4 孔方图案 (0,0)/(3,0)/(0,3)/(3,3)：
        // δ=(−0.5,−1.5) 与 (−0.5,+1.5) 在 tight/残差/归一化/|δ| 上逐位相同——
        // 镜像等长的真并列。择优必须给出与孔书写顺序无关的确定结果（字典序
        // 取 y 小的那个），而不是跟随库中 pad 的排列翻转。
        std::vector<AltiumStepPoint> points;
        appendLeg(points, 0.5, 1.5, 0.2, -4.0, -0.6);
        appendLeg(points, 3.5, 1.5, 0.2, -4.0, -0.6);
        const std::vector<AltiumSeatingHole> orderA{
            circleHole(0.0, 0.0, 0.5), circleHole(3.0, 0.0, 0.5), circleHole(0.0, 3.0, 0.5), circleHole(3.0, 3.0, 0.5)};
        const std::vector<AltiumSeatingHole> orderB{
            circleHole(0.0, 3.0, 0.5), circleHole(3.0, 3.0, 0.5), circleHole(0.0, 0.0, 0.5), circleHole(3.0, 0.0, 0.5)};
        const auto a = AltiumStepSeating::computeXYDelta(points, orderA);
        const auto b = AltiumStepSeating::computeXYDelta(points, orderB);
        QVERIFY(qAbs(a.delta.x() - (-0.5)) < 1e-6);
        QVERIFY(qAbs(a.delta.y() - (-1.5)) < 1e-6);
        QVERIFY(qAbs(b.delta.x() - a.delta.x()) < 1e-9);
        QVERIFY(qAbs(b.delta.y() - a.delta.y()) < 1e-9);
        QVERIFY(a.legsPlaced == 2 && b.legsPlaced == 2);
    }

    /**
     * @brief 验证对称图案可选择轴偏移的中位数方案。
     */
    void testComputeXYDelta_symmetricPatternAxisOffsetMedianCandidate() {
        // PJ-313 式错位：脚 x 统一偏 −0.35（孔 x 图案不对称）、y 绕中心对称偏
        // ±0.27——{孔 − 脚} 候选里没有只对齐 x 分轴的平移；最近孔向量的分量
        // 中位数给出 (−0.35, 0)，把全部脚落进孔（y 偏 0.27 在孔半径−脚内切半径
        // +抖动容差之内）。
        std::vector<AltiumStepPoint> points;
        for (const double legX : {2.75, -3.95, -0.75}) {
            for (const double legY : {2.88, -2.88}) {
                appendLeg(points, legX, legY, 0.2, -4.0, -0.6);
            }
        }
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0, 32);
        const auto holes = std::vector<AltiumSeatingHole>{circleHole(2.40, 3.15, 0.4),
                                                          circleHole(2.40, -3.15, 0.4),
                                                          circleHole(-4.30, 3.15, 0.4),
                                                          circleHole(-4.30, -3.15, 0.4),
                                                          circleHole(-1.10, 3.15, 0.4),
                                                          circleHole(-1.10, -3.15, 0.4)};
        const auto align = AltiumStepSeating::computeXYDelta(points, holes);
        QVERIFY(align.valid);
        QVERIFY(qAbs(align.delta.x() - (-0.35)) < 1e-6);
        QVERIFY(qAbs(align.delta.y()) < 1e-6);
        QVERIFY(align.legsPlaced == 6);
        QVERIFY(align.holesFilled == 6);
    }

    /**
     * @brief 验证薄壳壁不计入独立脚柱。
     */
    void testComputeXYDelta_thinWallsNotLegs() {
        // 板面之下只有薄壁条（壳体壁：切片退化为线）——凸包面积 ≈0，实心截面
        // 判定不通过——无脚碎片，invalid，不调整。
        std::vector<AltiumStepPoint> points;
        for (double z = -3.0; z <= -0.5 + 1e-9; z += 0.5) {
            points.push_back({-0.6, 0.0, z});
            points.push_back({0.6, 0.0, z});
        }
        const auto holes = std::vector<AltiumSeatingHole>{circleHole(0.0, 1.0, 0.9)};
        const auto align = AltiumStepSeating::computeXYDelta(points, holes);
        QVERIFY(!align.valid);
        QVERIFY(!align.warning.isEmpty());
    }

    /**
     * @brief 验证随高度漂移的弦段不计入脚柱。
     */
    void testComputeXYDelta_driftingChordsNotLegs() {
        // 沿切片漂移的实心碎片（flange/耳片边缘逐层移动，绕孔轴质心漂移 > 0.45mm
        // ——不算脚柱）：无孔位脚组，invalid + warning，不调整。
        std::vector<AltiumStepPoint> points;
        for (int i = 0; i < 5; ++i) {
            appendLeg(points, 0.6 * i, 0.0, 0.2, -1.0 - 0.1 * i, -1.0 - 0.1 * i);
        }
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0, 32);
        const auto holes = std::vector<AltiumSeatingHole>{circleHole(0.0, 0.0, 0.5)};
        const auto align = AltiumStepSeating::computeXYDelta(points, holes);
        QVERIFY(!align.valid);
        QVERIFY(!align.warning.isEmpty());
    }

    /**
     * @brief 验证所有脚柱对齐时允许超出部分匹配的位移上限。
     */
    void testComputeXYDelta_fullLegsBeyondCapMoves() {
        // EC11 式 authoring 错位：3 根脚整体偏离孔图案 9.85mm（>8mm 上限）——
        // 全部脚落进孔是确凿图案重合，平移照常应用；2 个无脚孔如实告警。
        std::vector<AltiumStepPoint> points;
        for (const double legX : {-11.54, -9.00, -6.46}) {
            appendLeg(points, legX, -4.0, 0.2, -4.0, -0.6);
        }
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0, 32);
        const auto holes = std::vector<AltiumSeatingHole>{circleHole(-2.54, 0.0, 0.5),
                                                          circleHole(0.0, 0.0, 0.5),
                                                          circleHole(2.54, 0.0, 0.5),
                                                          circleHole(10.0, 10.0, 0.5),
                                                          circleHole(12.0, 10.0, 0.5)};
        const auto align = AltiumStepSeating::computeXYDelta(points, holes);
        QVERIFY(!align.valid);  // 2 个孔无脚——如实告警。
        QVERIFY(qAbs(align.delta.x() - 9.0) < 1e-6);
        QVERIFY(qAbs(align.delta.y() - 4.0) < 1e-6);
        QVERIFY(align.legsTotal == 3);
        QVERIFY(align.legsPlaced == 3);
        QVERIFY(align.holesFilled == 3);
        QVERIFY(!align.warning.isEmpty());
    }

    /**
     * @brief 验证部分脚柱配合且位移过大时保留原位置。
     */
    void testComputeXYDelta_partialBeyondCapStays() {
        // 超 8mm 的部分覆盖：脚间距 ≠ 孔间距，最佳平移只落进 1 脚且 |δ|>8mm——
        // 视为数据异常/巧合，不动+warning。
        std::vector<AltiumStepPoint> points;
        appendLeg(points, -9.5, 0.0, 0.2, -4.0, -0.6);
        appendLeg(points, -9.5, 8.0, 0.2, -4.0, -0.6);
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0, 32);
        const auto holes = std::vector<AltiumSeatingHole>{
            circleHole(0.0, 0.0, 0.5), circleHole(2.54, 0.0, 0.5), circleHole(5.08, 0.0, 0.5)};
        const auto align = AltiumStepSeating::computeXYDelta(points, holes);
        QVERIFY(!align.valid);
        QVERIFY(qAbs(align.delta.x()) < 1e-6);
        QVERIFY(qAbs(align.delta.y()) < 1e-6);
        QVERIFY(!align.warning.isEmpty());
    }

    /**
     * @brief 验证扁平引脚截面按孔位对齐。
     */
    void testComputeXYDelta_flatPinCrossSectionAligns() {
        // 扁平引脚矩形截面（开关/插座脚：0.62×0.15，凸包面积比 ≈0.29）——实心
        // 判定 0.2×外接圆通过——两根脚按孔图案整体平移对齐孔中心（旧 0.3 阈值
        // 会误杀；单根脚不足以移动放置，两根才成图案）。
        std::vector<AltiumStepPoint> points;
        for (double z = -3.0; z <= -0.6 + 1e-9; z += 0.3) {
            for (const double pinX : {-2.54, 2.54}) {
                points.push_back({pinX + 0.3, 0.925, z});
                points.push_back({pinX + 0.3, 0.775, z});
                points.push_back({pinX - 0.3, 0.775, z});
                points.push_back({pinX - 0.3, 0.925, z});
            }
        }
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0, 32);
        const auto holes = std::vector<AltiumSeatingHole>{circleHole(-2.54, 0.0, 0.5), circleHole(2.54, 0.0, 0.5)};
        const auto align = AltiumStepSeating::computeXYDelta(points, holes);
        QVERIFY(align.valid);
        QVERIFY(qAbs(align.delta.x() - 0.0) < 1e-6);
        QVERIFY(qAbs(align.delta.y() - (-0.85)) < 1e-6);
    }

    /**
     * @brief 验证少量网格噪声不妨碍识别实心脚柱。
     */
    void testComputeXYDelta_meshNoiseStillLegs() {
        // 网格三角化噪声：脚碎片质心绕真实脚轴线抖动 ±0.3mm（稀疏变形网格，
        // PJ-313 实测）——质心取碎片中位数、漂移容差 0.45mm 仍成脚柱，两根脚的
        // 错位补偿照常算出。
        std::vector<AltiumStepPoint> points;
        const double wobble[4][2] = {{0.3, 0.3}, {-0.3, 0.3}, {0.3, -0.3}, {-0.3, -0.3}};
        for (int i = 0; i < 4; ++i) {
            const double z = -3.0 + 0.5 * i;
            for (const double legX : {-0.75, 2.75}) {
                const double cx = legX + wobble[i][0];
                const double cy = -2.88 + wobble[i][1];
                points.push_back({cx + 0.15, cy + 0.15, z});
                points.push_back({cx + 0.15, cy - 0.15, z});
                points.push_back({cx - 0.15, cy - 0.15, z});
                points.push_back({cx - 0.15, cy + 0.15, z});
            }
        }
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0, 32);
        const auto holes = std::vector<AltiumSeatingHole>{circleHole(4.01, -3.15, 0.4), circleHole(0.51, -3.15, 0.4)};
        const auto align = AltiumStepSeating::computeXYDelta(points, holes);
        QVERIFY(align.valid);
        QVERIFY(qAbs(align.delta.x() - 1.26) < 1e-6);
        QVERIFY(qAbs(align.delta.y() - (-0.27)) < 1e-6);
    }

    /**
     * @brief 验证孔周短弧属于本体边缘。
     */
    void testComputeXYDelta_rimArcAroundHoleNotLeg() {
        // 绕孔轴宽盘缘弧（mount 盘缘、脚盘 rim）：碎片实心且居中装进孔，但
        // 绕孔心漂移为盘半径（>0.45mm）——不是垂直脚柱，invalid + warning。
        std::vector<AltiumStepPoint> points;
        for (int i = 0; i < 6; ++i) {
            const double angle = kPi / 3.0 * i;
            const double cx = std::cos(angle) * 1.1;
            const double cy = std::sin(angle) * 1.1;
            points.push_back({cx + 0.2, cy, -2.0});
            points.push_back({cx - 0.2, cy, -2.0});
            points.push_back({cx, cy + 0.2, -2.0});
        }
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0, 32);
        const auto holes = std::vector<AltiumSeatingHole>{circleHole(0.0, 0.0, 0.6)};
        const auto align = AltiumStepSeating::computeXYDelta(points, holes);
        QVERIFY(!align.valid);
        QVERIFY(!align.warning.isEmpty());
    }

    /**
     * @brief 验证无板下可通过截面时不给出对齐。
     */
    void testComputeXYDelta_noPassableBelowPlaneInvalid() {
        // 板面之下只有装不进孔的宽凸缘（leg extension）——无脚碎片，invalid，
        // 且 warning 说明孔图案存在但识别不出脚。
        std::vector<AltiumStepPoint> points;
        appendLeg(points, 0.0, 0.0, 0.9, -2.0, -1.0, 16);
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0, 32);
        const auto holes = std::vector<AltiumSeatingHole>{circleHole(0.0, 0.0, 0.5)};
        const auto align = AltiumStepSeating::computeXYDelta(points, holes);
        QVERIFY(!align.valid);
        QVERIFY(!align.warning.isEmpty());
        QVERIFY(!AltiumStepSeating::computeXYDelta({}, {circleHole(0, 0, 0.5)}).valid);
        QVERIFY(!AltiumStepSeating::computeXYDelta({{0, 0, -1}}, {}).valid);
    }

    /**
     * @brief 验证空模型或无孔时不给出坐面。
     */
    void testComputeSeat_emptyInputs() {
        QVERIFY(!AltiumStepSeating::computeSeat({}, {circleHole(0, 0, 0.5)}).valid);
        QVERIFY(!AltiumStepSeating::computeSeat({{0, 0, 0}}, {}).valid);
    }

    /**
     * @brief 验证以阻挡槽孔的法兰确定坐面。
     */
    void testComputeSeat_slotHoleFlange() {
        // 槽孔（水平，半径 0.4，线段半长 0.6）：脚杆方形 outline 通过，
        // 竖直方向宽凸缘不通过 → 坐面在凸缘。
        std::vector<AltiumStepPoint> points;
        for (double z = -4.0; z <= -1.0; z += 0.1) {
            points.push_back({0.3, 0.2, z});
            points.push_back({-0.3, 0.2, z});
            points.push_back({-0.3, -0.2, z});
            points.push_back({0.3, -0.2, z});
        }
        for (double z = -1.5; z <= -1.2; z += 0.1) {
            points.push_back({0.5, 0.6, z});
            points.push_back({-0.5, 0.6, z});
            points.push_back({-0.5, -0.6, z});
            points.push_back({0.5, -0.6, z});
        }
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0);
        const auto holes = std::vector<AltiumSeatingHole>{slotHole(0.0, 0.0, 0.4, 0.6, 0.0)};
        const auto result = AltiumStepSeating::computeSeat(points, holes);
        QVERIFY(result.valid);
        QVERIFY(qAbs(result.seat - (-1.5)) < 1e-6);
    }

    /**
     * @brief 验证以阻挡方孔的法兰确定坐面。
     */
    void testComputeSeat_squareHoleFlange() {
        // 方孔（半边 0.4）：脚杆方形 outline（半边 0.3）通过；宽方凸缘不通过。
        std::vector<AltiumStepPoint> points;
        for (double z = -4.0; z <= -1.0; z += 0.1) {
            points.push_back({0.3, 0.3, z});
            points.push_back({-0.3, 0.3, z});
            points.push_back({-0.3, -0.3, z});
            points.push_back({0.3, -0.3, z});
        }
        for (double z = -1.4; z <= -1.1; z += 0.1) {
            points.push_back({0.62, 0.62, z});
            points.push_back({-0.62, 0.62, z});
            points.push_back({-0.62, -0.62, z});
            points.push_back({0.62, -0.62, z});
        }
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0);
        const auto holes = std::vector<AltiumSeatingHole>{squareHole(0.0, 0.0, 0.4, 0.0)};
        const auto result = AltiumStepSeating::computeSeat(points, holes);
        QVERIFY(result.valid);
        QVERIFY(qAbs(result.seat - (-1.4)) < 1e-6);
    }

    /**
     * @brief 验证仅出现一次的碎片属于本体边缘。
     */
    void testComputeSeat_singleSliceFragmentIsBodyEdgeNotLeg() {
        // 同上几何，但稀疏弦碎片只有一层切片（z=-1.0 一个平面）：柱没有竖向延伸，
        // 它不是脚而是本体的一条水平棱边/台阶——本体的一部分，在其平面触板停住。
        // G5V-2 实测：角部卡扣只有 z=-0.40 一层，旧规则把它当悬垂细片放行，本体
        // 因此沉入板下。
        std::vector<AltiumStepPoint> points;
        for (double z = -4.0; z <= -2.0; z += 0.1) {
            points.push_back({0.1, 0.0, z});  // 细脚杆（通过）
        }
        points.push_back({0.9, 0.0, -1.0});  // 单层碎片 → 本体棱边 → 碰撞
        points.push_back({-0.9, 0.0, -1.0});
        for (double z = -0.5; z <= -0.4; z += 0.1) {
            appendLeg(points, 0.0, 0.0, 0.8, z, z, 16);  // 稠密凸缘环（更浅）
        }
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0, 32);
        const auto holes = std::vector<AltiumSeatingHole>{circleHole(0.0, 0.0, 0.5)};
        const auto result = AltiumStepSeating::computeSeat(points, holes);
        QVERIFY(result.valid);
        QVERIFY(qAbs(result.seat - (-1.0)) < 1e-6);
    }

    /**
     * @brief 验证亚微米噪声不会生成脚柱。
     */
    void testComputeSeat_subMicronJitterDoesNotCreateColumn() {
        // 同一棱边碎片，但两个顶点在 z 上差 1µm（三角化的标称平面常有这种散布）。
        // 切片键量化到 1µm：maxZ > minZ 成立而延伸只有 0.001mm——若按“有任何延伸”
        // 算柱子，它就被放行悬垂，坐面落到更浅的凸缘环，单层搭爪沉板。延伸门槛
        // 取 microDeltaMm 档，本碎片必须仍按单层处理：坐面 −1.0（最低一层）。
        std::vector<AltiumStepPoint> points;
        for (double z = -4.0; z <= -2.0; z += 0.1) {
            points.push_back({0.1, 0.0, z});  // 细脚杆（通过）
        }
        points.push_back({0.9, 0.0, -1.0});  // “单层”碎片 +1µm 抖动
        points.push_back({0.9, 0.0, -0.999});
        for (double z = -0.5; z <= -0.4; z += 0.1) {
            appendLeg(points, 0.0, 0.0, 0.8, z, z, 16);  // 稠密凸缘环（更浅）
        }
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0, 32);
        const auto holes = std::vector<AltiumSeatingHole>{circleHole(0.0, 0.0, 0.5)};
        const auto result = AltiumStepSeating::computeSeat(points, holes);
        QVERIFY(result.valid);
        QVERIFY(qAbs(result.seat - (-1.0)) < 1e-6);
        // 对照：真柱状碎片（延伸 0.17mm ≥ 门槛）语义不变——仍按悬垂放行，
        // 坐面落更浅的凸缘环（sparseChordFragments 测试同族）。
        std::vector<AltiumStepPoint> deep;
        for (double z = -4.0; z <= -2.0; z += 0.1) {
            deep.push_back({0.1, 0.0, z});
        }
        deep.push_back({0.9, 0.0, -1.5});  // 同一 XY，跨 0.17mm 两层 → 柱
        deep.push_back({0.9, 0.0, -1.33});
        for (double z = -0.5; z <= -0.4; z += 0.1) {
            appendLeg(deep, 0.0, 0.0, 0.8, z, z, 16);
        }
        appendLeg(deep, 0.0, 0.0, 5.0, 0.0, 3.0, 32);
        const auto grown = AltiumStepSeating::computeSeat(deep, holes);
        QVERIFY(grown.valid);
        QVERIFY(qAbs(grown.seat - (-0.5)) < 1e-6);
    }

    /**
     * @brief 验证忽略板下稀疏的噪声弦段。
     */
    void testComputeSeat_sparseChordFragmentsBelowPlaneIgnored() {
        // 稀疏 BREP：凸缘弦的孤立碎片（间距 > 分组阈值）偏出孔空腔，但单点
        // 凸包居中即装进孔空腔——其垂直柱跨多个切片（有竖向延伸），是一根柱状的
        // 爪/脚，脚图案错位时整根悬在板背面侧，不阻塞下降（EC11 安装爪的语义）。
        // 真正阻塞的是稠密宽凸缘环（弦距 ≤ 阈值成连通分量，凸包超出孔）→ 坐面在
        // 其平面 z=-1.0。
        std::vector<AltiumStepPoint> points;
        for (double z = -4.0; z <= -2.0; z += 0.1) {
            points.push_back({0.1, 0.0, z});  // 细脚杆（通过）
        }
        points.push_back({0.9, 0.0, -2.0});  // 稀疏弦碎片柱（两层 → 柱状脚）→ 忽略
        points.push_back({-0.9, 0.0, -2.0});
        points.push_back({0.9, 0.0, -1.7});
        points.push_back({-0.9, 0.0, -1.7});
        for (double z = -1.0; z <= -0.9; z += 0.1) {
            appendLeg(points, 0.0, 0.0, 0.8, z, z, 16);  // 稠密凸缘环（弦距 ≤ 阈值，整体超出孔 → 触板）
        }
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0, 32);
        const auto holes = std::vector<AltiumSeatingHole>{circleHole(0.0, 0.0, 0.5)};
        const auto result = AltiumStepSeating::computeSeat(points, holes);
        QVERIFY(result.valid);
        QVERIFY(qAbs(result.seat - (-1.0)) < 1e-6);
    }

    /**
     * @brief 验证服从孔腔几何的稀疏脚尖环可以通过。
     */
    void testComputeSeat_sparseTipRingsPassInCavity() {
        // 稀疏 BREP：两根细脚各自的尖端稀疏弦——窄弦（宽 0.6 < 孔径）落在各自
        // 孔空腔内刚体通过；坐面落到本体底面 z=0（稠密环）。
        std::vector<AltiumStepPoint> points;
        appendLeg(points, -2.54, 0.0, 0.2, -4.0, -0.6);
        appendLeg(points, 2.54, 0.0, 0.2, -4.0, -0.6);
        points.push_back({-2.84, 0.0, -4.0});  // 左脚尖端稀疏弦（宽 0.6 < 孔径）
        points.push_back({-2.24, 0.0, -4.0});
        points.push_back({2.24, 0.0, -4.0});  // 右脚尖端稀疏弦
        points.push_back({2.84, 0.0, -4.0});
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0, 32);
        const auto holes = std::vector<AltiumSeatingHole>{circleHole(-2.54, 0.0, 0.5), circleHole(2.54, 0.0, 0.5)};
        const auto result = AltiumStepSeating::computeSeat(points, holes);
        QVERIFY(result.valid);
        QVERIFY(qAbs(result.seat - 0.0) < 1e-6);
    }

    /**
     * @brief 验证密集本体环形成阻挡切片。
     */
    void testComputeSeat_denseBodyRingBlocksSlice() {
        // 稠密采样：本体底缘环沿 Ø7.8 环排布（弦距 ≤ 分组阈值 → 整个环一个
        // 连通分量），凸包远超 tiny 孔 → 切片 z=0 触板（“除了脚还有别的东西”
        // 即碰撞，再往下坐没有意义）。坐面恰在环平面 z=0，本体不陷入板面。
        std::vector<AltiumStepPoint> points;
        appendLeg(points, -3.5, 0.0, 0.2, -4.0, -0.1);  // 细脚（通过孔）
        appendLeg(points, 3.5, 0.0, 0.2, -4.0, -0.1);
        appendLeg(points, 0.0, 0.0, 3.9, 0.0, 2.0, 48);  // 稠密底缘环（弦距 0.51 ≤ 阈值 0.6）
        const auto holes = std::vector<AltiumSeatingHole>{circleHole(-3.5, 0.0, 0.3), circleHole(3.5, 0.0, 0.3)};
        const auto result = AltiumStepSeating::computeSeat(points, holes);
        QVERIFY(result.valid);
        QVERIFY(qAbs(result.seat - 0.0) < 1e-6);
    }

    /**
     * @brief 验证脚轴对齐但孔径不足时保留干涉诊断。
     */
    void testComputeXYDelta_oversizeLegAxisAlignedMovesWithWarning() {
        // XKB 式刀形脚：截面 1.0mm 宽穿 Ø0.5 孔（过盈）。旧容差 孔半径−内切半径
        // 为负，任何平移都算不出覆盖，元件永远留在错位上。现在轴心重合即算落进
        // 孔（错位得以补偿），但如实告警过盈、valid=false。
        std::vector<AltiumStepPoint> points;
        for (const double legY : {-1.9, 1.1}) {
            appendLeg(points, -2.4, legY, 0.5, -4.0, -0.6);  // 1.0mm 宽刀形脚
        }
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0, 32);
        const auto holes = std::vector<AltiumSeatingHole>{circleHole(-3.6, 0.7, 0.25), circleHole(-3.6, 3.7, 0.25)};
        const auto align = AltiumStepSeating::computeXYDelta(points, holes);
        QVERIFY(!align.valid);  // 过盈——如实告警，不算“完美对齐”。
        QVERIFY(qAbs(align.delta.x() - (-1.2)) < 1e-6);
        QVERIFY(qAbs(align.delta.y() - 2.6) < 1e-6);
        QVERIFY(align.legsPlaced == 2);
        QVERIFY(align.holesFilled == 2);
        QVERIFY(align.warning.contains("interference fit"));
        QVERIFY(align.warning.contains("cross-section"));
    }

    /**
     * @brief 验证脚较多时允许覆盖过半孔位的匹配。
     */
    void testComputeXYDelta_manyLegsFewHolesMovesOnHoleMajority() {
        // RK09 式：脚图案比孔图案大（电位器 3 信号脚 + 2 安装耳片，孔只有 3 个
        // 信号孔 + 2 安装孔，这里取 3 孔 5 脚）。旧门槛按“多数脚”⌈5/2⌉=3 之外
        // 还要求 ≥⌈legs/2⌉，脚多时永远不够；现在按 min(脚, 孔) 取多数——3 对
        // 已填满全部 3 孔，平移照给，多余的耳片如实告警。
        std::vector<AltiumStepPoint> points;
        for (const double legX : {-2.54, 0.0, 2.54}) {
            appendLeg(points, legX - 0.9, 0.0, 0.2, -4.0, -0.6);  // 3 信号脚，整体偏 −0.9
        }
        appendLeg(points, -6.2, 0.0, 0.3, -2.0, -0.6);  // 2 安装耳片（无对应孔，远离信号脚不成同柱）
        appendLeg(points, 4.4, 0.0, 0.3, -2.0, -0.6);
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0, 32);
        const auto holes = std::vector<AltiumSeatingHole>{
            circleHole(-2.54, 0.0, 0.5), circleHole(0.0, 0.0, 0.5), circleHole(2.54, 0.0, 0.5)};
        const auto align = AltiumStepSeating::computeXYDelta(points, holes);
        QVERIFY(!align.valid);  // 2 个耳片无孔。
        QVERIFY(qAbs(align.delta.x() - 0.9) < 1e-6);
        QVERIFY(qAbs(align.delta.y()) < 1e-6);
        QVERIFY(align.legsTotal == 5);
        QVERIFY(align.legsPlaced == 3);
        QVERIFY(align.holesFilled == 3);
        QVERIFY(!align.warning.isEmpty());
    }

    /**
     * @brief 验证覆盖量持平时仍执行平移门槛。
     */
    void testComputeXYDelta_equalCoverageMovementStillGated() {
        // 1 脚 2 孔：脚已经在其中一个孔轴上（残差 0.05），平移到另一个孔能把残差
        // 降到 0——覆盖没涨（还是 1 对），只是“更贴合”。这样的平移必须过图案门：
        // 单脚填不满两孔图案，动它就是把元件从正确位置挪走（MICRO-USB 实测被
        // 挪了 3.5mm、KF301-2P 5.0mm、DIP-6 2.54mm）。
        std::vector<AltiumStepPoint> points;
        appendLeg(points, 0.05, 0.0, 0.2, -4.0, -0.6);
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0, 32);
        const auto holes = std::vector<AltiumSeatingHole>{circleHole(0.0, 0.0, 0.5), circleHole(3.5, 0.0, 0.5)};
        const auto align = AltiumStepSeating::computeXYDelta(points, holes);
        QVERIFY(!align.valid);
        QVERIFY(qAbs(align.delta.x()) < 1e-6);
        QVERIFY(qAbs(align.delta.y()) < 1e-6);
        QVERIFY(!align.warning.isEmpty());
    }

    /**
     * @brief 验证两个脚匹配十个孔时拒绝移动。
     */
    void testComputeXYDelta_twoLegsTenHolesNeedsHoleMajority() {
        // 2 脚 10 孔（屏蔽罩/稀疏模型）：孔过半（≥⌈10/2⌉=5）不可能由 2 脚满足——
        // 模型只采到图案的一小部分，任何平移都只是把两根脚凑到某两个孔上，不足以
        // 认定脚↔孔图案整体错位。不动 + warning（R-RJ45R08P 误对齐同一机理）。
        std::vector<AltiumStepPoint> points;
        appendLeg(points, -0.4, 0.0, 0.2, -4.0, -0.6);
        appendLeg(points, 2.14, 0.0, 0.2, -4.0, -0.6);
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0, 32);
        std::vector<AltiumSeatingHole> holes;
        for (int i = 0; i < 10; ++i) {
            holes.push_back(circleHole(-11.4 + 2.54 * i, 0.0, 0.5));
        }
        const auto align = AltiumStepSeating::computeXYDelta(points, holes);
        QVERIFY(!align.valid);
        QVERIFY(qAbs(align.delta.x()) < 1e-6);
        QVERIFY(qAbs(align.delta.y()) < 1e-6);
        QVERIFY(!align.warning.isEmpty());
    }

    /**
     * @brief 验证远离孔边的本体角点不视作卡扣。
     */
    void testComputeSeat_bodyCornerFarFromHoleIsNotLatch() {
        // 稀疏 BREP 本体底角的单顶点采样（PJ-316A 实测：z=−0.40 两个单点，离任何
        // 孔 10.6/12.35mm）：既不是脚也没有宽度，联合凸包面积为 0 → 放行，坐面落到
        // 本体真正的支承面（浅处稠密凸缘环）。把它们当碰撞会让元件悬空不贴板。
        std::vector<AltiumStepPoint> points;
        for (double z = -4.0; z <= -2.0; z += 0.1) {
            points.push_back({0.1, 0.0, z});  // 细脚杆（通过）
        }
        points.push_back({9.4, 0.0, -1.0});  // 远离任何孔的单顶点本体角 → 忽略
        points.push_back({9.6, 0.2, -1.2});
        for (double z = -0.5; z <= -0.4; z += 0.1) {
            appendLeg(points, 0.0, 0.0, 0.8, z, z, 16);  // 本体支承环（更浅）
        }
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0, 32);
        const auto holes = std::vector<AltiumSeatingHole>{circleHole(0.0, 0.0, 0.5)};
        const auto result = AltiumStepSeating::computeSeat(points, holes);
        QVERIFY(result.valid);
        QVERIFY(qAbs(result.seat - (-0.5)) < 1e-6);
    }

    /**
     * @brief 验证用稀疏网格的直径弦识别脚柱。
     */
    void testComputeXYDelta_sparseMeshChordPinsAlign() {
        // DC 座实测（DC-005-20A-1）：Ø0.9 孔里的 Ø0.4 脚在稀疏网格里塌成两点弦
        // （脚 (−0.25,0.50)/(−0.25,6.50)/(4.40,3.50)，孔 (−1.02,0.50)/(−1.02,6.50)/
        // (3.62,3.50)，整体偏 x +0.78）。旧判据 hull.size()<3 直接丢弃，legs=0/0，
        // 放置全靠基准规则；现在两点是直径采样——轴心=中点、半径=半长，0.78mm
        // 错位照常算出。
        std::vector<AltiumStepPoint> points;
        for (double z = -4.1; z <= -2.3 + 1e-9; z += 0.6) {
            for (const double pinY : {0.35, 0.65}) {  // 脚一（弦长 0.30）
                points.push_back({-0.25, pinY, z});
            }
            for (const double pinY : {6.3, 6.7}) {  // 脚二（弦长 0.40）
                points.push_back({-0.25, pinY, z});
            }
            for (const double pinX : {4.2, 4.6}) {  // 脚三（弦长 0.40）
                points.push_back({pinX, 3.5, z});
            }
        }
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0, 32);
        const auto holes = std::vector<AltiumSeatingHole>{
            circleHole(-1.02, 0.5, 0.45), circleHole(-1.02, 6.5, 0.45), circleHole(3.62, 3.5, 0.45)};
        const auto align = AltiumStepSeating::computeXYDelta(points, holes);
        QVERIFY(align.valid);
        QVERIFY(align.legsTotal == 3);
        QVERIFY(align.legsPlaced == 3);
        QVERIFY(qAbs(align.delta.x() - (-0.77)) < 1e-6);
        QVERIFY(qAbs(align.delta.y()) < 1e-6);
    }

    /**
     * @brief 验证长弦属于壳边而非脚柱。
     */
    void testComputeXYDelta_longChordIsBodyRimNotLeg() {
        // 长弦（半长 > 最大孔半径）是本体棱边/凸缘弦，不是退化脚截面：2.0mm 长的
        // 弦在 Ø0.5 孔里绝不可能是脚——不收为脚柱，legs=0 并如实告警。单顶点分量
        // 同样不收（既不知轴也不知宽）。
        std::vector<AltiumStepPoint> points;
        for (double z = -3.0; z <= -0.6 + 1e-9; z += 0.4) {
            points.push_back({-1.0, 0.0, z});  // 弦长 2.0 > 2×孔半径 1.0
            points.push_back({1.0, 0.0, z});
            points.push_back({0.0, 3.0, z});  // 单顶点
        }
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0, 32);
        const auto holes = std::vector<AltiumSeatingHole>{circleHole(-1.0, 0.0, 0.5), circleHole(1.0, 0.0, 0.5)};
        const auto align = AltiumStepSeating::computeXYDelta(points, holes);
        QVERIFY(!align.valid);
        QVERIFY(align.legsTotal == 0);
        QVERIFY(qAbs(align.delta.x()) < 1e-6);
        QVERIFY(qAbs(align.delta.y()) < 1e-6);
        QVERIFY(align.warning.contains("no leg cross-section"));
    }

    /**
     * @brief 验证孔内短弦脚柱也能用于对齐。
     */
    void testComputeXYDelta_shortChordLegsAlignAcrossHoles() {
        // DC-050-T25 实测：座身两端各塌成 0.8mm 弦（半长 0.40），偏 y 2.25mm 落在
        // 两个保留孔（Ø1.6、Ø2.0）上方。弦半长 0.40 ≤ 最大孔半径 1.0 → 收为脚；
        // 容差 孔半径−0.40+0.15 让平移 (0,−2.25) 把两端分别送进各自的孔。
        std::vector<AltiumStepPoint> points;
        for (double z = -1.2; z <= -0.9 + 1e-9; z += 0.3) {
            points.push_back({-0.4, 2.10, z});
            points.push_back({0.4, 2.10, z});  // 上端弦（半长 0.40）
            points.push_back({-0.4, -2.40, z});
            points.push_back({0.4, -2.40, z});  // 下端弦
        }
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0, 32);
        const auto holes = std::vector<AltiumSeatingHole>{circleHole(0.0, -4.65, 0.80), circleHole(0.0, -0.15, 1.00)};
        const auto align = AltiumStepSeating::computeXYDelta(points, holes);
        QVERIFY(align.valid);
        QVERIFY(align.legsTotal == 2);
        QVERIFY(align.legsPlaced == 2);
        QVERIFY(qAbs(align.delta.x()) < 1e-6);
        QVERIFY(qAbs(align.delta.y() - (-2.25)) < 1e-6);
    }

    /**
     * @brief 验证重合点对不构成有效脚柱。
     */
    void testComputeXYDelta_degenerateCoincidentPairNotLeg() {
        // 重合两点（半长 0）没有宽度信息：容差会退化成整个孔空腔，本体上任意孤立
        // 顶点都能冒充脚——不收。单顶点分量同理不收。
        std::vector<AltiumStepPoint> points;
        for (double z = -1.2; z <= -0.6 + 1e-9; z += 0.3) {
            points.push_back({0.0, 2.10, z});
            points.push_back({0.0, 2.10, z});  // 重合点对
            points.push_back({0.0, -3.00, z});  // 单顶点
        }
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0, 32);
        const auto holes = std::vector<AltiumSeatingHole>{circleHole(0.0, -0.15, 1.00), circleHole(0.0, -4.65, 0.80)};
        const auto align = AltiumStepSeating::computeXYDelta(points, holes);
        QVERIFY(!align.valid);
        QVERIFY(align.legsTotal == 0);
        QVERIFY(qAbs(align.delta.x()) < 1e-6);
        QVERIFY(qAbs(align.delta.y()) < 1e-6);
        QVERIFY(align.warning.contains("no leg cross-section"));
    }

    /**
     * @brief 验证短弦候选不替换完整的实心脚匹配。
     */
    void testComputeXYDelta_chordsDoNotOverturnCompleteSolidAlign() {
        // 实心轮 2/2 脚全进（确凿对齐）。弦轮多认出两根“脚”（本体凸缘弦）：一根正好
        // 压在空孔的轴上，一根远离任何孔——弦轮 3 对 > 实心轮 2 对，但它并不完整
        // （4 根脚只落了 3 根）。按“自证完整优先”必须选实心轮，否则已成立的放置
        // 会被本体特征的偶然重合推翻（R-RJ45R08P 实测就是这个机制）。
        std::vector<AltiumStepPoint> points;
        for (double z = -3.0; z <= -0.6 + 1e-9; z += 0.4) {
            for (const double pinX : {-2.54, 2.54}) {
                points.push_back({pinX + 0.3, 0.3, z});
                points.push_back({pinX + 0.3, -0.3, z});
                points.push_back({pinX - 0.3, -0.3, z});
                points.push_back({pinX - 0.3, 0.3, z});
            }
            points.push_back({-0.5, 0.0, z});  // 凸缘弦一：半长 0.5 ≤ 最大孔半径
            points.push_back({0.5, 0.0, z});
            points.push_back({-0.5, 9.0, z});  // 凸缘弦二：离任何孔都远
            points.push_back({0.5, 9.0, z});
        }
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0, 32);
        const auto holes = std::vector<AltiumSeatingHole>{circleHole(-2.54, 0.0, 0.5),
                                                          circleHole(2.54, 0.0, 0.5),
                                                          circleHole(0.0, 0.0, 0.5),
                                                          circleHole(0.0, 7.0, 0.5)};
        const auto align = AltiumStepSeating::computeXYDelta(points, holes);
        QVERIFY(align.legsTotal == 2);  // 实心轮，不是弦轮的 4 根。
        QVERIFY(align.legsPlaced == 2);
        QVERIFY(qAbs(align.delta.x()) < 1e-6);
        QVERIFY(qAbs(align.delta.y()) < 1e-6);
        QVERIFY(!align.warning.isEmpty());  // 两个孔没有脚——如实告警。
    }

    /**
     * @brief 验证聚合后跨出孔腔的本体边角会发生碰撞。
     */
    void testComputeSeat_bodyCornerAggregateCoveringBoardCollides() {
        // 同一层上若干非脚窄碎片合起来铺满本体底缘（XKB 实测：z=−2.50 六个角点铺开
        // 6×14mm，离任何孔 3mm 以上）：单个碎片“居中装得进孔”是稀疏采样的假象，
        // 联合足迹超过任何孔的空腔 → 本体底缘触板，坐面停在这一层。
        std::vector<AltiumStepPoint> points;
        appendLeg(points, 0.0, 0.0, 0.2, -4.0, -0.6);  // 细脚（穿过孔）
        for (const double y : {-7.0, 0.0, 7.0}) {  // 本体底缘角点（同一层）
            points.push_back({-4.0, y, -2.5});
            points.push_back({4.0, y, -2.5});
        }
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0, 32);
        const auto holes = std::vector<AltiumSeatingHole>{circleHole(0.0, 0.0, 0.5)};
        const auto result = AltiumStepSeating::computeSeat(points, holes);
        QVERIFY(result.valid);
        QVERIFY(qAbs(result.seat - (-2.5)) < 1e-6);
    }

    /**
     * @brief 验证聚合本体截面使用槽孔的实际容量。
     */
    void testComputeSeat_aggregateCavityUsesSlotArea() {
        // 联合判据的空腔基准按孔的真实形状算：Ø0.9×2.6 的槽（胶囊 2.17mm²）不是
        // 它内切圆的 πr²=0.64mm²。三片稀疏本体角悬在槽轮廓外（各自“居中装得进槽”、
        // 跨两层有竖向延伸、离最近脚柱——含本体环那根——1.9mm 的张脚圈之外），
        // 同层联合足迹 ≈4.8mm²：
        //  · 按圆面积 3×0.64=1.91 < 4.8 → 误判本体底缘，坐面停在 −1.2，元件悬空；
        //  · 按胶囊面积 3×2.17=6.5 > 4.8 → 放行，坐面落更浅的稠密本体环 −0.5。
        std::vector<AltiumStepPoint> points;
        appendLeg(points, 0.0, 0.0, 0.3, -3.0, -0.6);  // 穿槽细脚（通过）
        for (const double z : {-1.2, -0.9}) {  // 两层 → 柱有竖向延伸
            points.push_back({1.92, 0.0, z});  // 槽轴向外的本体角（薄三角，非实心）
            points.push_back({2.28, 0.0, z});
            points.push_back({2.1, 0.06, z});
            points.push_back({-1.92, 0.0, z});
            points.push_back({-2.28, 0.0, z});
            points.push_back({-2.1, 0.06, z});
            points.push_back({-0.17, 2.0, z});  // 槽侧向的本体角
            points.push_back({0.17, 2.0, z});
            points.push_back({0.0, 2.1, z});
        }
        for (double z = -0.5; z <= -0.4; z += 0.1) {
            appendLeg(points, 0.0, 0.0, 0.8, z, z, 16);  // 稠密本体环（更浅的真碰撞）
        }
        const auto holes = std::vector<AltiumSeatingHole>{slotHole(0.0, 0.0, 0.45, 0.85, 0.0)};
        const auto result = AltiumStepSeating::computeSeat(points, holes);
        QVERIFY(result.valid);
        QVERIFY(qAbs(result.seat - (-0.5)) < 1e-6);
    }

    /**
     * @brief 验证槽孔长轴允许脚位存在偏差。
     */
    void testComputeXYDelta_slotAxisIsFreeDirection() {
        // 槽孔（水平轴，Ø0.6×2.6）：脚贴在槽内任何位置都算对中——沿槽轴的偏移
        // 残差为 0（不触发平移、也不算错位），垂直槽轴的偏移才是错位。
        auto slot = [](double x, double y) {
            AltiumSeatingHole h;
            h.center = QPointF(x, y);
            h.radius = 0.3;
            h.shape = AltiumSeatingHole::Shape::Slot;
            h.segmentHalfLength = 1.0;
            h.rotationDeg = 0.0;
            return h;
        };
        const auto holes = std::vector<AltiumSeatingHole>{slot(-2.54, 0.0), slot(2.54, 0.0)};
        std::vector<AltiumStepPoint> mixed;
        appendLeg(mixed, 3.44, 0.0, 0.2, -4.0, -0.6);  // 沿槽轴偏 0.9mm：轴上，算对中
        appendLeg(mixed, -2.54, 0.6, 0.2, -4.0, -0.6);  // 垂直槽轴偏 0.6mm > 余量：错位
        appendLeg(mixed, 0.0, 0.0, 5.0, 0.0, 3.0, 32);
        const auto offAxis = AltiumStepSeating::computeXYDelta(mixed, holes);
        QVERIFY(!offAxis.valid);
        QVERIFY(offAxis.legsPlaced == 1);  // 只有轴上那根算落进孔
        QVERIFY(qAbs(offAxis.delta.x()) < 1e-6);  // 沿轴的自由度不催生平移
        QVERIFY(qAbs(offAxis.delta.y()) < 1e-6);  // 单脚改善不足以移动放置

        std::vector<AltiumStepPoint> needsShift;
        appendLeg(needsShift, -2.54, 0.6, 0.2, -4.0, -0.6);
        appendLeg(needsShift, 2.54, 0.6, 0.2, -4.0, -0.6);
        appendLeg(needsShift, 0.0, 0.0, 5.0, 0.0, 3.0, 32);
        const auto align = AltiumStepSeating::computeXYDelta(needsShift, holes);
        QVERIFY(align.valid);
        QVERIFY(qAbs(align.delta.x()) < 1e-6);
        QVERIFY(qAbs(align.delta.y() - (-0.6)) < 1e-6);  // 只补垂直槽轴的分量
    }

    /**
     * @brief 验证槽孔匹配同分时优先选择居中的位置。
     */
    void testComputeXYDelta_slotFreedomPrefersCenteredPlacement() {
        // 脚已经在槽轴上（残差 0），沿槽滑 0.65mm 的平移同样满足“在轴上”。两者
        // 覆盖相同、轴向残差相同时必须取**居中**的那个：模型按孔中心 authored，
        // 沿轴滑移会把本体特征（安装柱、外壳）从各自的孔上拽偏（RJ-064 实测滑
        // 0.65mm 后元件吊起 1.756mm——“槽的自由度”属于 seating，不属于放置）。
        auto slot = [](double x, double y) {
            AltiumSeatingHole h;
            h.center = QPointF(x, y);
            h.radius = 0.35;
            h.shape = AltiumSeatingHole::Shape::Slot;
            h.segmentHalfLength = 0.65;  // 竖直槽（rot=90）。
            h.rotationDeg = 90.0;
            return h;
        };
        std::vector<AltiumStepPoint> points;
        appendLeg(points, -7.05, -2.63, 0.12, -4.0, -0.6);
        appendLeg(points, 7.05, -2.63, 0.12, -4.0, -0.6);
        appendLeg(points, 0.0, 0.0, 5.0, 0.0, 3.0, 32);
        const auto holes = std::vector<AltiumSeatingHole>{slot(-7.05, -2.63), slot(7.05, -2.63)};
        const auto align = AltiumStepSeating::computeXYDelta(points, holes);
        QVERIFY(align.valid);
        QVERIFY(qAbs(align.delta.x()) < 1e-6);
        QVERIFY(qAbs(align.delta.y()) < 1e-6);  // 脚已在孔心：任何滑移都不取。
    }

    /**
     * @brief 验证远离钻孔的本体筋阻止模型继续下降。
     */
    void testComputeSeat_bodyRibFarFromHolesStopsDescent() {
        // HDR-TH_8P 实测：壳体塑料支脚 (±10.41,0.25)，两顶点弦、延伸 4.20mm（≥2×
        // 板厚）、离最近针轴 1.83mm（3.3× 最大孔半径 Ø1.1）。它不是“没对准孔的脚”
        // ——脚错位量级在一个孔的尺度内——而是壳体自带支撑：必须停住下降，否则
        // 元件坐到位时支脚插进板里。坐面 −4.25mm＝167.3mil（用户目视 167mil）。
        std::vector<AltiumStepPoint> points;
        for (double z = -7.25; z <= -1.95 + 1e-9; z += 0.65) {  // 8 根针穿过孔
            for (const double pinX : {-8.89, -6.35, -3.81, -1.27, 1.27, 3.81, 6.35, 8.89}) {
                points.push_back({pinX - 0.25, 1.02, z});
                points.push_back({pinX + 0.25, 1.02, z});
                points.push_back({pinX + 0.25, 1.52, z});
                points.push_back({pinX - 0.25, 1.52, z});
            }
        }
        for (double z = -4.25; z <= -0.05 + 1e-9; z += 0.35) {  // 支脚（两顶点弦）
            for (const double footX : {-10.41, 10.41}) {
                points.push_back({footX - 0.30, 0.25, z});
                points.push_back({footX + 0.30, 0.25, z});
            }
        }
        appendLeg(points, 0.0, 1.27, 4.0, 0.0, 2.0, 24);  // 本体（板面之上）
        std::vector<AltiumSeatingHole> holes;
        for (const double pinX : {-8.89, -6.35, -3.81, -1.27, 1.27, 3.81, 6.35, 8.89}) {
            holes.push_back(circleHole(pinX, 1.27, 0.55));
        }
        const auto result = AltiumStepSeating::computeSeat(points, holes);
        QVERIFY(result.valid);
        QVERIFY(qAbs(result.seat - (-4.25)) < 1e-6);  // 坐面在支脚下缘。
    }

    /**
     * @brief 验证用密集点云验证坐面稳定性。
     */
    void testComputeSeat_denseCloud() {
        // 性能与稳定性：3 孔 × 300 切片 × 120 顶点 ≈ 10.8 万点。
        std::vector<AltiumStepPoint> points;
        for (double cx : {-2.54, 0.0, 2.54}) {
            appendLeg(points, cx, 0.0, 0.25, -10.0, -0.1, 120);
        }
        appendLeg(points, 0.0, 0.0, 6.0, 0.0, 5.0, 120);
        const auto holes = std::vector<AltiumSeatingHole>{
            circleHole(-2.54, 0.0, 0.5), circleHole(0.0, 0.0, 0.5), circleHole(2.54, 0.0, 0.5)};
        const auto result = AltiumStepSeating::computeSeat(points, holes);
        QVERIFY(result.valid);
        QVERIFY(qAbs(result.seat - 0.0) < 1e-6);  // 无凸缘 → 本体底面回退
    }

    /**
     * @brief 验证正确朝向下的端子接触全部焊盘。
     */
    void testCheckSmdTerminals_healthyPatternTouchesAllPads() {
        // 正常封装：接触带落在两块焊盘上（一方一圆）→ 全部触及，无替代朝向；
        // 带外顶点（本体高处）不参与判定。
        std::vector<AltiumStepPoint> points;
        for (double x : {-4.5, -4.0, -3.6}) {
            points.push_back({x, 0.0, 0.0});
            points.push_back({x, 0.0, 0.3});
        }
        for (double x : {3.6, 4.0, 4.5}) {
            points.push_back({x, 0.0, 0.0});
            points.push_back({x, 0.0, 0.3});
        }
        points.push_back({0.0, 0.0, 1.0});
        const std::vector<AltiumSmdPadRect> pads = {{{-4.0, 0.0}, 1.0, 2.1, 0.0, false},
                                                    {{4.0, 0.0}, 1.0, 1.0, 0.0, true}};
        const auto check = AltiumStepSeating::checkSmdTerminals(
            points, AltiumStepSeating::modelFrame(0, 0, 0), QPointF(0.0, 0.0), pads);
        QVERIFY(!check.skipped);
        QCOMPARE(check.padsTotal, 2u);
        QCOMPARE(check.padsTouched, 2u);
        QCOMPARE(check.altDeg, 0);
    }

    /**
     * @brief 验证无任何全焊盘接触朝向时不报告替代姿态。
     */
    void testCheckSmdTerminals_indLikeNoOrientationMatches() {
        // 端子落在棱线上的封装（IND-SMD_4P-L12.2 的坏图案同类）：0/90/180/270 四种
        // 轴向朝向都没有端子进盘 → altDeg=0，调用方据此保持沉默（区分不了
        // “壳体塑料缘”与“错位的端子”，见 checkSmdTerminals 文档）。
        std::vector<AltiumStepPoint> points;
        const double ts[4] = {-2.5, -0.8, 0.8, 2.5};
        for (double t : ts) {
            points.push_back({t, 6.1, 0.0});
            points.push_back({t, -6.1, 0.0});
            points.push_back({6.1, t, 0.0});
            points.push_back({-6.1, t, 0.0});
        }
        const std::vector<AltiumSmdPadRect> pads = {{{4.5, 1.65}, 1.0, 2.1, 0.0, false},
                                                    {{4.5, -1.65}, 1.0, 2.1, 0.0, false},
                                                    {{-4.5, -1.65}, 1.0, 2.1, 0.0, false},
                                                    {{-4.5, 1.65}, 1.0, 2.1, 0.0, false}};
        const auto check = AltiumStepSeating::checkSmdTerminals(
            points, AltiumStepSeating::modelFrame(0, 0, 0), QPointF(0.0, 0.0), pads);
        QVERIFY(!check.skipped);
        QCOMPARE(check.padsTotal, 4u);
        QCOMPARE(check.padsTouched, 0u);
        QCOMPARE(check.altDeg, 0);
    }

    /**
     * @brief 验证旋转半周才能对齐时报告替代姿态。
     */
    void testCheckSmdTerminals_storedOrientationSwapped180() {
        // 存储朝向反置的封装（TO-252 类）：端子图案要 ΔROTZ=180 才落进焊盘。
        // 当前朝向只有大铜盘被蹭到（错位碰巧压盘），替代朝向全部触及 ——
        // 告警文案的「ROTZ+180 会触及 n/n」增量提示由此而来。
        std::vector<AltiumStepPoint> points;
        points.push_back({3.84, 2.29, 0.0});
        points.push_back({4.20, 2.29, 0.0});
        points.push_back({3.84, -2.29, 0.0});
        points.push_back({4.20, -2.29, 0.0});
        points.push_back({-3.40, 0.0, 0.0});
        points.push_back({-2.60, 0.0, 0.0});
        const std::vector<AltiumSmdPadRect> pads = {{{-3.84, 2.29}, 1.205, 0.49, 0.0, false},
                                                    {{-3.84, -2.29}, 1.205, 0.49, 0.0, false},
                                                    {{3.0, 0.0}, 2.855, 2.775, 0.0, false}};
        const auto check = AltiumStepSeating::checkSmdTerminals(
            points, AltiumStepSeating::modelFrame(0, 0, 0), QPointF(0.0, 0.0), pads);
        QVERIFY(!check.skipped);
        QCOMPARE(check.padsTotal, 3u);
        QCOMPARE(check.padsTouched, 1u);
        QCOMPARE(check.altDeg, 180);
        QCOMPARE(check.altTouched, 3u);
    }

    /**
     * @brief 验证有多种同等朝向时报告歧义。
     */
    void testCheckSmdTerminals_tieVariantsReportedAmbiguous() {
        // 方形对称封装（IND 类 12.2×12.2）：90° 与 270° 同样好——触及数相等，
        // altVariants=2，告警必须说「неоднозначно」而不是推荐某一个朝向。
        std::vector<AltiumStepPoint> points;
        for (double t : {-2.5, 2.5}) {
            points.push_back({t, 4.5, 0.0});  // 端子在上下棱边 → 90/270 都落到 x=±4.5
            points.push_back({t, -4.5, 0.0});
        }
        const std::vector<AltiumSmdPadRect> pads = {{{4.5, 1.65}, 1.0, 2.1, 0.0, false},
                                                    {{4.5, -1.65}, 1.0, 2.1, 0.0, false},
                                                    {{-4.5, -1.65}, 1.0, 2.1, 0.0, false},
                                                    {{-4.5, 1.65}, 1.0, 2.1, 0.0, false}};
        const auto check = AltiumStepSeating::checkSmdTerminals(
            points, AltiumStepSeating::modelFrame(0, 0, 0), QPointF(0.0, 0.0), pads);
        QVERIFY(!check.skipped);
        QCOMPARE(check.padsTouched, 0u);
        QCOMPARE(check.altDeg, 90);
        QCOMPARE(check.altTouched, 4u);
        QCOMPARE(check.altVariants, 2);
    }

    /**
     * @brief 验证接触带顶点过少时跳过端子检查。
     */
    void testCheckSmdTerminals_sparseBandSkipped() {
        // 球栅/切点采样：接触带只有 2 个顶点（< max(4, 焊盘数)），不可信 ——
        // 跳过，不产生告警。
        std::vector<AltiumStepPoint> points = {{-1.0, -1.0, 0.0}, {1.0, 1.0, 0.0}, {0.0, 0.0, 2.0}, {0.5, 0.5, 1.5}};
        const std::vector<AltiumSmdPadRect> pads = {{{-1.0, -1.0}, 0.3, 0.3, 0.0, false},
                                                    {{1.0, -1.0}, 0.3, 0.3, 0.0, false},
                                                    {{-1.0, 1.0}, 0.3, 0.3, 0.0, false},
                                                    {{1.0, 1.0}, 0.3, 0.3, 0.0, false}};
        const auto check = AltiumStepSeating::checkSmdTerminals(
            points, AltiumStepSeating::modelFrame(0, 0, 0), QPointF(0.0, 0.0), pads);
        QVERIFY(check.skipped);
    }

    /**
     * @brief 验证重复点不会重复出现在凸包中。
     */
    void testConvexHull_duplicatePoints() {
        std::vector<QPointF> points = {{0, 0}, {0, 0}, {10, 0}, {10, 0}, {10, 10}, {0, 10}};
        const auto hull = AltiumStepSeating::convexHull(points);
        QCOMPARE(hull.size(), 4u);
    }
};

QTEST_GUILESS_MAIN(TestAltiumStepSeating)
#include "test_altium_step_seating.moc"
