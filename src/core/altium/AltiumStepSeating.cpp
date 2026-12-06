#include "AltiumStepSeating.h"

#include <QDebug>
#include <QRegularExpression>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <limits>
#include <map>

namespace EasyKiConverter {

/** @brief 跨平台计算使用的圆周率。 */
constexpr double kPi = 3.14159265358979323846;

/**
 * @brief 读取当前进程的 STEP 放置调试开关。
 * @return 是否启用放置诊断日志。
 */
bool AltiumStepSeating::debugEnabled() {
    static const bool enabled = std::getenv("EKC_SEAT_DEBUG") != nullptr;
    return enabled;
}

/**
 * @brief 将 STEP 平面点正向投影到渲染平面。
 * @param point STEP 平面坐标。
 * @return 不含平移的渲染坐标。
 */
QPointF AltiumModelFrame::toRender(const QPointF& point) const {
    return QPointF(a * point.x() + b * point.y(), c * point.x() + d * point.y());
}

/**
 * @brief 将渲染平面点逆投影到 STEP 平面。
 * @param point 已去除平移的渲染坐标。
 * @return STEP 平面坐标，秩亏时保留输入。
 */
QPointF AltiumModelFrame::toStep(const QPointF& point) const {
    const double det = a * d - b * c;
    if (std::abs(det) < 1e-12) {
        return point;  // 秩亏（绕 X 或 Y 转 ±90°）：反向映射不存在。这里只做防御，
            // 返回的是渲染坐标；调用方必须先查 exact 再走平面判定。
    }
    return QPointF((d * point.x() - b * point.y()) / det, (-c * point.x() + a * point.y()) / det);
}

/**
 * @brief 将渲染方向角转换到 STEP 平面。
 * @param renderDeg 渲染方向角，单位为度。
 * @return STEP 方向角，单位为度。
 */
double AltiumModelFrame::angleToStep(double renderDeg) const {
    const double rad = renderDeg * kPi / 180.0;
    const QPointF direction = toStep(QPointF(std::cos(rad), std::sin(rad)));
    return std::atan2(direction.y(), direction.x()) * 180.0 / kPi;
}

/**
 * @brief 构造 STEP 模型旋转后的平面投影和高度分量。
 * @param rotXDeg 绕 X 轴的角度。
 * @param rotYDeg 绕 Y 轴的角度。
 * @param rotZDeg 绕 Z 轴的角度。
 * @return 按 X、Y、Z 顺序旋转的模型坐标系。
 */
AltiumModelFrame AltiumStepSeating::modelFrame(double rotXDeg, double rotYDeg, double rotZDeg) {
    const double radX = rotXDeg * kPi / 180.0;
    const double radY = rotYDeg * kPi / 180.0;
    const double radZ = rotZDeg * kPi / 180.0;
    const double sinX = std::sin(radX);
    const double cosX = std::cos(radX);
    const double sinY = std::sin(radY);
    const double cosY = std::cos(radY);
    const double sinZ = std::sin(radZ);
    const double cosZ = std::cos(radZ);
    // R = Rz·Ry·Rx 的 2×2 左上块（Altium 依次绕 X、Y、Z 施加旋转）。
    AltiumModelFrame frame;
    frame.a = cosZ * cosY;
    frame.b = cosZ * sinY * sinX - sinZ * cosX;
    frame.c = sinZ * cosY;
    frame.d = sinZ * sinY * sinX + cosZ * cosX;
    frame.zx = -sinY;
    frame.zy = cosY * sinX;
    frame.zz = cosY * cosX;
    frame.mirrored = frame.a * frame.d - frame.b * frame.c < 0.0;
    // 完整投影是 M·(x,y) + z·(R02,R12)，其中 R02 = cosZ·sinY·cosX + sinZ·sinX、
    // R12 = sinZ·sinY·cosX − cosZ·sinX。两项同时为零 ⟺ sinX = sinY = 0，即
    // rotX/rotY 都是 180° 的整数倍；此时 det = cosX·cosY = ±1，块非奇异，2×2
    // 单独就是精确投影。容差按角度舍入取 1e-6（≈0.00006°），真实倾斜（哪怕 1°）
    // 都会落进 exact=false。
    constexpr double tiltEpsilon = 1e-6;
    frame.exact = std::abs(sinX) <= tiltEpsilon && std::abs(sinY) <= tiltEpsilon;
    return frame;
}

namespace {

/**
 * @brief 坐标 outlier 上限（毫米）；超出视为导出器占位“无限远”点，忽略。
 */
constexpr double outlierLimit = 100.0;

/**
 * @brief 切片 Z 键的量化精度（毫米）。
 */
constexpr double zKeyPrecision = 1000.0;

/**
 * @brief 中位数（对副本排序；偶数个取中间两个的平均）。
 */
double medianValue(std::vector<double> values) {
    std::sort(values.begin(), values.end());
    const std::size_t n = values.size();
    return (values[n / 2] + values[(n - 1) / 2]) / 2.0;
}

/**
 * @brief 两点距离（毫米）。
 */
double distance(const QPointF& a, const QPointF& b) {
    return std::hypot(a.x() - b.x(), a.y() - b.y());
}

/**
 * @brief 点到线段的最短距离。
 */
double distanceToSegment(const QPointF& p, const QPointF& a, const QPointF& b) {
    const double dx = b.x() - a.x();
    const double dy = b.y() - a.y();
    const double lengthSquared = dx * dx + dy * dy;
    if (lengthSquared <= 0.0) {
        return distance(p, a);
    }
    double t = ((p.x() - a.x()) * dx + (p.y() - a.y()) * dy) / lengthSquared;
    t = std::clamp(t, 0.0, 1.0);
    return std::hypot(p.x() - (a.x() + t * dx), p.y() - (a.y() + t * dy));
}

/**
 * @brief 把点旋转到孔局部坐标系（绕孔中心反向旋转 rotationDeg）。
 */
QPointF toHoleFrame(const QPointF& p, const AltiumSeatingHole& hole) {
    const double angleRad = hole.rotationDeg * kPi / 180.0;
    const double dx = p.x() - hole.center.x();
    const double dy = p.y() - hole.center.y();
    return QPointF(dx * std::cos(angleRad) + dy * std::sin(angleRad),
                   -dx * std::sin(angleRad) + dy * std::cos(angleRad));
}

}  // namespace

/**
 * @brief 读取 STEP 中由 VERTEX_POINT 引用的有效坐标。
 * @param stepData STEP 原始文件内容。
 * @return 可用于几何计算的三维顶点。
 */
std::vector<AltiumStepPoint> AltiumStepSeating::parseStepVertices(const QByteArray& stepData) {
    // 实体引用两侧的空格可有可无：OCCT/SolidWorks 导出写成 `#1 = CARTESIAN_POINT (...)`，
    // 紧凑 AP214 导出写成 `#26=CARTESIAN_POINT('',(-5.315E0,...))`。放宽到 \s*=\s* 是
    // 严格超集——带空格的写法照常命中，不带空格的（此前整份模型解析为 0 顶点、
    // seating 与 XY 对位全被跳过、元件按 DZ=0 乱坐）现在也能解析。名称位置同样
    // 接受 ISO 10303-21 的空名 `$`（`#5=CARTESIAN_POINT($,(...))`），与导出器侧
    // stepVertexBounds 保持同一张网——两个解析器必须认同一份文件。
    static const QRegularExpression cpRe(
        QStringLiteral("#(\\d+)\\s*=\\s*CARTESIAN_POINT\\s*\\(\\s*(?:'[^']*'|\\$)\\s*,\\s*\\(([^)]*)\\)"));
    static const QRegularExpression vpRe(
        QStringLiteral("#\\d+\\s*=\\s*VERTEX_POINT\\s*\\(\\s*(?:'[^']*'|\\$)\\s*,\\s*#(\\d+)"));

    struct StepPoint3 {
        double x;
        double y;
        double z;
    };

    std::map<int, StepPoint3> points;  // 实体编号 → 坐标。
    auto cpIt = cpRe.globalMatch(QString::fromLatin1(stepData));
    while (cpIt.hasNext()) {
        const auto match = cpIt.next();
        const QStringList parts = match.captured(2).split(QStringLiteral(","));
        if (parts.size() < 3) {
            continue;
        }
        bool okX = false;
        bool okY = false;
        bool okZ = false;
        const double x = parts.at(0).trimmed().toDouble(&okX);
        const double y = parts.at(1).trimmed().toDouble(&okY);
        const double z = parts.at(2).trimmed().toDouble(&okZ);
        if (!okX || !okY || !okZ) {
            continue;
        }
        points.emplace(match.captured(1).toInt(), StepPoint3{x, y, z});
    }

    std::vector<AltiumStepPoint> vertices;
    auto vpIt = vpRe.globalMatch(QString::fromLatin1(stepData));
    while (vpIt.hasNext()) {
        const auto match = vpIt.next();
        const auto it = points.find(match.captured(1).toInt());
        if (it == points.end()) {
            continue;
        }
        if (std::abs(it->second.x) > outlierLimit || std::abs(it->second.y) > outlierLimit ||
            std::abs(it->second.z) > outlierLimit) {
            continue;
        }
        vertices.push_back({it->second.x, it->second.y, it->second.z});
    }
    return vertices;
}

/**
 * @brief 计算平面截面的凸包顶点。
 * @param points 截面采样点。
 * @return 按轮廓顺序排列的凸包。
 */
std::vector<QPointF> AltiumStepSeating::convexHull(const std::vector<QPointF>& points) {
    if (points.size() < 3) {
        return points;
    }
    std::vector<QPointF> sorted = points;
    std::sort(sorted.begin(), sorted.end(), [](const QPointF& a, const QPointF& b) {
        return a.x() < b.x() || (a.x() == b.x() && a.y() < b.y());
    });
    // 单调链：下链与上链拼接为逆时针凸包（共线点被剔除）。
    std::vector<QPointF> hull;
    for (const QPointF& p : sorted) {
        while (hull.size() >= 2) {
            const QPointF& a = hull[hull.size() - 2];
            const QPointF& b = hull[hull.size() - 1];
            const double cross = (b.x() - a.x()) * (p.y() - a.y()) - (b.y() - a.y()) * (p.x() - a.x());
            if (cross <= 0.0) {
                hull.pop_back();
            } else {
                break;
            }
        }
        hull.push_back(p);
    }
    const std::size_t lowerSize = hull.size();
    for (auto it = sorted.rbegin(); it != sorted.rend(); ++it) {
        while (hull.size() > lowerSize) {
            const QPointF& a = hull[hull.size() - 2];
            const QPointF& b = hull[hull.size() - 1];
            const double cross = (b.x() - a.x()) * (it->y() - a.y()) - (b.y() - a.y()) * (it->x() - a.x());
            if (cross <= 0.0) {
                hull.pop_back();
            } else {
                break;
            }
        }
        hull.push_back(*it);
    }
    if (hull.size() > 1) {
        hull.pop_back();  // 首尾重复点。
    }
    return hull;
}

/**
 * @brief 板的标称厚度（毫米）。
 * @details 板占据 z ∈ [−厚度, 0]。下降首触的“悬垂薄片不限制坐面”例外里，一根
 *          没有竖向延伸的单层碎片只有在它确实穿出板背（minZ < −厚度）时才成立：
 *          留在板厚之内的单层碎片是本体的一条水平棱边/台阶，必然被板上表面拦住
 *          （实测这类角部卡扣只有 z=−0.40 一层，旧规则放行它，本体沉入板下）。
 *          Altium 封装库不携带板厚，取行业标称 1.6mm。
 */
constexpr double boardThicknessMm = 1.6;

/**
 * @brief 卡扣判定容差（毫米）：单层、留在板厚以内的非实心碎片，离最近孔轴不超过
 *        这个距离才算咬在孔周板面上的搭爪（触板停住），更远则是稀疏 BREP 本体
 *        底面的角点（悬垂、交给整层联合判据）。
 * @details 实测两端：咬在孔周板面上的搭爪离孔轴 1.60mm（必须停住，否则本体沉板）；
 *          稀疏 BREP 的本体底角离轴 9.9–10.6mm（必须放行，否则元件悬空不贴板）。
 */
constexpr double latchAxisTolerance = 2.5;

/**
 * @brief 退化弦截面的最小半长（毫米）。
 * @details 两点弦作为圆截面的直径采样，同时给出轴心（中点）与宽度（半长）。半长
 *          趋零时宽度信息消失——容差退化成整个孔空腔，本体上任意一个孤立顶点都能
 *          冒充脚。真实引脚最细也有 Ø0.2（半长 0.1），实测稀疏网格的弦半长在
 *          0.15…0.60mm；0.05 只排除重合顶点的退化对，不切断任何真脚。
 */
constexpr double chordMinHalfLength = 0.05;

/**
 * @brief 脚轴↔孔轴的质心中位数网格抖动容差（毫米）。
 * @details 脚柱质心取各切片碎片质心的中位数，稀疏网格下仍有 ±0.15mm 的抖动；
 *          “脚落进孔”（XY 对位）与“柱贴上已落进孔的脚”（下降首触）共用这一个
 *          容差，两处判定不打架。
 */
constexpr double legAxisNoiseTolerance = 0.15;

/**
 * @brief 碎片归属脚柱的张脚容差（毫米）：碎片质心到脚轴距离不超过脚半径 + 此值
 *        时把它算成那根脚的一部分。
 * @details 判断“这块碎片是不是某根脚的组成部分”时要留出脚张开的量。两端由实测
 *          钉死：安装爪尾端偏自己爪轴 1.31mm（爪半径 0.71），容差须 ≥0.60；
 *          电位器张开的开关脚尖离脚轴 1.45mm（脚半径 0.54），须 ≥0.91；
 *          排针的塑料支脚离最近针轴 1.83mm（针半径 0.49），须 <1.34 才不会被
 *          误认成针的一部分——支脚宽出任何孔，必须停住下降，否则元件坐到位时
 *          支脚插进板里（此类支脚的最低切片可在 −4.25mm 量级，恰在板下方）。
 *          1.1 让三个端点各留 ≥0.19mm 余量。
 */
constexpr double legSplayTolerance = 1.1;

/**
 * @brief 最小有意义的几何差量（毫米）：对位平移与柱竖向延伸共用的噪声档。
 * @details 择优到“平均残差更小”一级时，会出现 0.001…0.03mm 的平移——它们只是
 *          网格噪声在中位数上的残留（Altium 的坐标栅格是 10mil=0.254mm，肉眼
 *          不可分辨），却会让每个均匀库的放置都被记一次“移动”。低于此值的
 *          候选根本不进入择优，δ=0 自然胜出。同一量级也用于竖向延伸判定：
 *          切片键量化到 1µm，名义平面经三角化有 1-2µm 的 z 散布，不足以构成
 *          一根柱子。
 */
constexpr double microDeltaMm = 0.05;

/**
 * @brief 点到孔轴（槽孔=中心线段，圆/方孔=中心点）的距离。
 * @details 脚“落进孔”的残差按孔轴量，不按孔心量：槽孔沿长轴是自由度——脚贴在
 *          槽内任何位置都算对中（窄边贴合），只有垂直于长轴的偏移才是错位。
 *          圆/方孔轴退化为点，距离即偏心，与旧行为一致。
 */
double holeAxisDistance(const QPointF& point, const AltiumSeatingHole& hole) {
    if (hole.shape != AltiumSeatingHole::Shape::Slot) {
        return distance(point, hole.center);
    }
    const double angleRad = hole.rotationDeg * kPi / 180.0;
    const QPointF axisUnit(std::cos(angleRad), std::sin(angleRad));
    const QPointF a =
        hole.center - QPointF(axisUnit.x() * hole.segmentHalfLength, axisUnit.y() * hole.segmentHalfLength);
    const QPointF b =
        hole.center + QPointF(axisUnit.x() * hole.segmentHalfLength, axisUnit.y() * hole.segmentHalfLength);
    return distanceToSegment(point, a, b);
}

/**
 * @brief 孔轴上离 point 最近的点（候选平移取最小 |δ| 时用：脚贴到槽轴，
 *        沿槽方向的多余位移为零）。圆/方孔即孔心。
 */
QPointF holeAxisProjection(const QPointF& point, const AltiumSeatingHole& hole) {
    if (hole.shape != AltiumSeatingHole::Shape::Slot) {
        return hole.center;
    }
    const double angleRad = hole.rotationDeg * kPi / 180.0;
    const QPointF axisUnit(std::cos(angleRad), std::sin(angleRad));
    const QPointF a =
        hole.center - QPointF(axisUnit.x() * hole.segmentHalfLength, axisUnit.y() * hole.segmentHalfLength);
    const QPointF rel = point - a;
    const double along = std::clamp(rel.x() * axisUnit.x() + rel.y() * axisUnit.y(), 0.0, 2.0 * hole.segmentHalfLength);
    return a + QPointF(axisUnit.x() * along, axisUnit.y() * along);
}

/**
 * @brief 判定凸包平移到孔轴（质心投影到槽轴/孔心）后能否装进孔形状——“若脚图案
 *          与孔图案对齐则本碎片可穿孔”的测试，仅用于板面之下薄片的忽略判定。
 *          槽孔沿长轴取最近位置（脚贴在槽内任何一处都算），圆孔退化为孔心。
 */
bool fitsHoleWhenCentered(const std::vector<QPointF>& hull, const AltiumSeatingHole& hole) {
    if (hull.empty() || hole.radius <= 0.0) {
        return false;
    }
    double sumX = 0.0;
    double sumY = 0.0;
    for (const QPointF& vertex : hull) {
        sumX += vertex.x();
        sumY += vertex.y();
    }
    const QPointF centroid(sumX / static_cast<double>(hull.size()), sumY / static_cast<double>(hull.size()));
    const QPointF offset = holeAxisProjection(centroid, hole) - centroid;
    for (const QPointF& vertex : hull) {
        if (!AltiumStepSeating::pointInHole(vertex + offset, hole)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief 判断平面点是否位于钻孔空腔内。
 * @param point 待测试的点。
 * @param hole 钻孔中心、形状及尺寸。
 * @return 点是否在该孔空腔内。
 */
bool AltiumStepSeating::pointInHole(const QPointF& point, const AltiumSeatingHole& hole) {
    // 各孔型按自身的局部几何约束判断可通行范围。
    switch (hole.shape) {
        case AltiumSeatingHole::Shape::Slot: {
            const double angleRad = hole.rotationDeg * kPi / 180.0;
            const QPointF axisUnit(std::cos(angleRad), std::sin(angleRad));
            const QPointF a =
                hole.center - QPointF(axisUnit.x() * hole.segmentHalfLength, axisUnit.y() * hole.segmentHalfLength);
            const QPointF b =
                hole.center + QPointF(axisUnit.x() * hole.segmentHalfLength, axisUnit.y() * hole.segmentHalfLength);
            return distanceToSegment(point, a, b) <= hole.radius;
        }
        case AltiumSeatingHole::Shape::Square: {
            const QPointF local = toHoleFrame(point, hole);
            return std::abs(local.x()) <= hole.radius && std::abs(local.y()) <= hole.radius;
        }
        case AltiumSeatingHole::Shape::Circle:
            return distance(point, hole.center) <= hole.radius;
    }
    return false;
}

namespace {

/**
 * @brief 孔空腔面积（平方毫米）：圆 πr²；方 (2r)²；槽（胶囊）πr² + 4rL。
 * @details 联合判据拿本体底缘碎片的足迹与它比较——按圆面积近似槽/方孔会把
 *          真实空腔低估最多数倍（Ø0.9×2.6 的槽：πr²=0.64 vs 胶囊 2.17mm²，
 *          3.4×），于是“其实装得进孔”的稀疏碎片被判成本体底缘，元件悬空
 *          不贴板。判定穿不穿得过的其它环节（pointInHole/holeAxisDistance）
 *          本来就按胶囊/方形容许，这里补齐面积口径。
 */
double holeCavityArea(const AltiumSeatingHole& hole) {
    // 各孔型按自身的局部几何约束判断可通行范围。
    switch (hole.shape) {
        case AltiumSeatingHole::Shape::Slot:
            return kPi * hole.radius * hole.radius + 4.0 * hole.radius * hole.segmentHalfLength;
        case AltiumSeatingHole::Shape::Square:
            return 4.0 * hole.radius * hole.radius;
        case AltiumSeatingHole::Shape::Circle:
            return kPi * hole.radius * hole.radius;
    }
    return kPi * hole.radius * hole.radius;
}

}  // namespace

/**
 * @brief 判定切片 outline 能否按原始坐标通过孔（刚体孔通行判定，不重定位）。
 * @details 脚与孔按同一 origin authored（XY 放置把网格中心对齐封装原点，脚轴
 *          线落在孔轴上），故 outline 顶点按原始坐标直接落在孔空腔内才算通过。
 *          不做质心重定位——本体底缘环、凸缘、安装耳片即使能装进孔形状也不算
 *          通行（它们不在孔轴上，下探即与板面碰撞）；脚弯折只要弯后轮廓仍在孔
 *          空腔内仍通过。
 */
bool AltiumStepSeating::outlineFitsHole(const std::vector<QPointF>& outline, const AltiumSeatingHole& hole) {
    if (outline.empty() || hole.radius <= 0.0) {
        return false;
    }
    const std::vector<QPointF> hull = convexHull(outline);
    if (hull.empty()) {
        return false;
    }
    for (const QPointF& vertex : hull) {
        if (!pointInHole(vertex, hole)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief 通道连接阈值：不超过孔间最小间距的一半（相邻孔通道必然分离）；单孔
 *          回退按最小孔径分通道；零孔径回退按最小网格粒度。
 */
double channelThreshold(const std::vector<AltiumSeatingHole>& holes) {
    if (holes.empty()) {
        return 0.1;  // 无孔时按最小网格粒度分通道（调用方本不该传空表）。
    }
    double minRadius = holes.front().radius;
    double minHoleSpacing = std::numeric_limits<double>::max();
    for (std::size_t i = 0; i < holes.size(); ++i) {
        minRadius = std::min(minRadius, holes[i].radius);
        for (std::size_t j = i + 1; j < holes.size(); ++j) {
            minHoleSpacing = std::min(minHoleSpacing, distance(holes[i].center, holes[j].center));
        }
    }
    double threshold = minHoleSpacing * 0.5;
    if (threshold <= 0.0 || minHoleSpacing == std::numeric_limits<double>::max()) {
        threshold = 2.0 * minRadius;  // 单孔回退：按最小孔径分通道。
    }
    if (threshold <= 0.0) {
        threshold = 0.1;  // 零孔径回退：按最小网格粒度分通道。
    }
    return threshold;
}

/**
 * @brief 切片按 Z 量化分组，切片内按 XY 连通分量（桶散列 + 并查集）分组：
 *          每根脚/每个耳片一段。
 */
std::map<double, std::map<std::size_t, std::vector<QPointF>>> sliceComponents(
    const std::vector<AltiumStepPoint>& points,
    double threshold) {
    std::map<double, std::vector<QPointF>> slicePoints;
    for (const AltiumStepPoint& point : points) {
        const double zKey = std::round(point.z * zKeyPrecision) / zKeyPrecision;
        slicePoints[zKey].push_back(QPointF(point.x, point.y));
    }
    std::map<double, std::map<std::size_t, std::vector<QPointF>>> slices;
    for (const auto& slice : slicePoints) {
        const std::vector<QPointF>& pts = slice.second;
        std::map<std::pair<int, int>, std::vector<std::size_t>> buckets;
        for (std::size_t i = 0; i < pts.size(); ++i) {
            buckets[std::make_pair(std::floor(pts[i].x() / threshold), std::floor(pts[i].y() / threshold))].push_back(
                i);
        }
        std::vector<std::size_t> parent(pts.size());
        for (std::size_t i = 0; i < pts.size(); ++i) {
            parent[i] = i;
        }
        auto findRoot = [&](std::size_t index) {
            while (parent[index] != index) {
                parent[index] = parent[parent[index]];
                index = parent[index];
            }
            return index;
        };
        for (const auto& entry : buckets) {
            for (int dx = -1; dx <= 1; ++dx) {
                for (int dy = -1; dy <= 1; ++dy) {
                    const auto neighbor = buckets.find(std::make_pair(entry.first.first + dx, entry.first.second + dy));
                    if (neighbor == buckets.end()) {
                        continue;
                    }
                    for (const std::size_t a : entry.second) {
                        for (const std::size_t b : neighbor->second) {
                            if (a == b) {
                                continue;
                            }
                            const double dxv = pts[a].x() - pts[b].x();
                            const double dyv = pts[a].y() - pts[b].y();
                            if (dxv * dxv + dyv * dyv < threshold * threshold) {
                                const std::size_t rootA = findRoot(a);
                                const std::size_t rootB = findRoot(b);
                                if (rootA != rootB) {
                                    parent[rootA] = rootB;
                                }
                            }
                        }
                    }
                }
            }
        }
        std::map<std::size_t, std::vector<QPointF>> components;
        for (std::size_t i = 0; i < pts.size(); ++i) {
            components[findRoot(i)].push_back(pts[i]);
        }
        slices[slice.first] = std::move(components);
    }
    return slices;
}

/**
 * @brief 判定点是否落在凸多边形内（含边界）。凸包按逆时针给出，逐边叉积同号即可。
 */
bool pointInConvexPolygon(const QPointF& point, const std::vector<QPointF>& polygon) {
    const std::size_t n = polygon.size();
    if (n < 3) {
        return false;
    }
    for (std::size_t i = 0; i < n; ++i) {
        const QPointF& a = polygon[i];
        const QPointF& b = polygon[(i + 1) % n];
        const double cross = (b.x() - a.x()) * (point.y() - a.y()) - (b.y() - a.y()) * (point.x() - a.x());
        if (cross < -1e-9) {
            return false;
        }
    }
    return true;
}

/**
 * @brief outline 凸包的质心（退化 outline 的质心即其唯一点）。
 */
QPointF hullCentroid(const std::vector<QPointF>& hull) {
    double sumX = 0.0;
    double sumY = 0.0;
    for (const QPointF& vertex : hull) {
        sumX += vertex.x();
        sumY += vertex.y();
    }
    return QPointF(sumX / static_cast<double>(hull.size()), sumY / static_cast<double>(hull.size()));
}

/**
 * @brief 一根识别出的脚柱（板面之下实心截面的垂直柱），坐标在模型 STEP 系。
 */
struct Leg {
    QPointF centroid;  ///< 各切片碎片质心的中位数（脚轴位置）。
    double inradius = 0.0;  ///< 代表截面（最靠板面切片）的内切圆半径。
    double hullRadius = 0.0;  ///< 代表截面的外接圆半径（告警“脚比孔宽”与聚组容差用）。
};

/**
 * @brief 识别板面之下（Z<0）的脚柱。
 * @details 实心截面判定：凸包面积 ≥ 0.2×外接圆面积——圆/扁方脚截面（≥0.28）通过，
 *          薄条弦、耳壁、本体棱边（≈0）不通过。稀疏 BREP 的退化截面：只有 2 个
 *          顶点的切片分量是圆截面的直径采样（刀形脚、细针脚在导出网格里常塌成
 *          两点弦，实测脚径 0.3–0.4mm）——两点定出
 *          轴心（中点）与半径（半长），内切半径与外接半径同为半长；半长超过本元件
 *          最大孔半径的长弦是本体棱边/凸缘弦，不收。单顶点分量无信息（既不知轴
 *          也不知宽），不收。聚组：同一根垂直脚的各切片截面在 XY 上重叠（质心距 ≤
 *          两柱半径和 + 0.35mm 容差）即合并，网格三角化噪声 ±0.3mm 仍同柱；沿柱
 *          漂移 >0.45mm 的是绕孔轴盘缘弧/耳缘，不算垂直脚柱。代表截面取最靠板面的
 *          切片——脚穿过板面时的截面。
 *
 *          判定不看孔位置（除上面的半长上限）：孔图案可能整体错位，绑定最近孔会把
 *          真脚误杀——脚柱独立识别，对齐由候选平移搜索决定。
 * @param slices        水平切片连通分量（见 sliceComponents）。
 * @param maxHoleRadius 本元件最大孔半径（毫米），退化截面的宽度上限。
 * @param debug         打印 [frag]/[leg] 明细。
 */
std::vector<Leg> collectLegs(const std::map<double, std::map<std::size_t, std::vector<QPointF>>>& slices,
                             double maxHoleRadius,
                             bool allowChords,
                             bool debug) {
    struct legFragment {
        QPointF centroid;
        double hullRadius = 0.0;  // 外接圆半径（截面比孔宽时的告警用）。
        double inradius = 0.0;  // 内切圆半径（质心到最近凸包边）——扁平引脚按
        double z = 0.0;  // 宽度穿圆孔，穿孔判定用这个而非外接半径。
    };

    std::vector<legFragment> fragments;
    for (const auto& slice : slices) {
        if (slice.first >= 0.0) {
            continue;
        }
        for (const auto& component : slice.second) {
            const std::vector<QPointF> hull = AltiumStepSeating::convexHull(component.second);
            if (hull.size() == 2) {
                // 退化截面：两点是圆截面的直径采样（见函数头说明）。
                if (!allowChords) {
                    continue;
                }
                const double halfLength = distance(hull[0], hull[1]) / 2.0;
                if (halfLength < chordMinHalfLength || halfLength > maxHoleRadius) {
                    continue;  // 太短（重合两点，无宽度信息）或是本体长弦。
                }
                const QPointF centroid = hullCentroid(hull);
                fragments.push_back({centroid, halfLength, halfLength, slice.first});
                if (debug) {
                    qWarning().noquote() << QString::asprintf("[frag] c=(%.2f,%.2f) r=%.2f in=%.2f area=%.2f (chord)",
                                                              centroid.x(),
                                                              centroid.y(),
                                                              halfLength,
                                                              halfLength,
                                                              0.0);
                }
                continue;
            }
            if (hull.size() < 3) {
                continue;  // 单顶点：无轴、无宽，不作脚。
            }
            double hullArea = 0.0;
            for (std::size_t i = 0; i < hull.size(); ++i) {
                hullArea +=
                    hull[i].x() * hull[(i + 1) % hull.size()].y() - hull[i].y() * hull[(i + 1) % hull.size()].x();
            }
            hullArea = std::abs(hullArea) / 2.0;
            const QPointF centroid = hullCentroid(hull);
            double hullRadius = 0.0;
            double inradius = std::numeric_limits<double>::max();
            for (std::size_t i = 0; i < hull.size(); ++i) {
                const QPointF& a = hull[i];
                const QPointF& b = hull[(i + 1) % hull.size()];
                hullRadius = std::max(hullRadius, distance(a, centroid));
                const double edgeLength = std::hypot(b.x() - a.x(), b.y() - a.y());
                if (edgeLength > 0.0) {
                    inradius = std::min(
                        inradius,
                        std::abs((b.x() - a.x()) * (centroid.y() - a.y()) - (b.y() - a.y()) * (centroid.x() - a.x())) /
                            edgeLength);
                }
            }
            if (hullRadius <= 0.0 || hullArea < 0.2 * kPi * hullRadius * hullRadius) {
                continue;  // 非实心截面（薄弦/耳壁/棱边）。
            }
            fragments.push_back({centroid, hullRadius, inradius, slice.first});
            if (debug) {
                qWarning().noquote() << QString::asprintf("[frag] c=(%.2f,%.2f) r=%.2f in=%.2f area=%.2f",
                                                          centroid.x(),
                                                          centroid.y(),
                                                          hullRadius,
                                                          inradius,
                                                          hullArea);
            }
        }
    }

    struct legColumn {
        std::vector<QPointF> centroids;
        std::vector<double> hullRadii;  // 各切片外接半径（聚组容差用）。
        double repZ = 0.0;  // 代表切片 = 最靠板面（z 最大）的切片。
        double repInradius = 0.0;
        double repHullRadius = 0.0;
        double sumX = 0.0;
        double sumY = 0.0;
    };

    std::vector<legColumn> columns;
    for (const legFragment& fragment : fragments) {
        legColumn* match = nullptr;
        for (legColumn& column : columns) {
            const QPointF columnCentroid(column.sumX / column.centroids.size(), column.sumY / column.centroids.size());
            double columnRadius = 0.0;
            for (double radius : column.hullRadii) {
                columnRadius = std::max(columnRadius, radius);
            }
            if (distance(fragment.centroid, columnCentroid) <= fragment.hullRadius + columnRadius + 0.35) {
                match = &column;
                break;
            }
        }
        if (match == nullptr) {
            columns.push_back({{fragment.centroid},
                               {fragment.hullRadius},
                               fragment.z,
                               fragment.inradius,
                               fragment.hullRadius,
                               fragment.centroid.x(),
                               fragment.centroid.y()});
        } else {
            match->centroids.push_back(fragment.centroid);
            match->hullRadii.push_back(fragment.hullRadius);
            match->sumX += fragment.centroid.x();
            match->sumY += fragment.centroid.y();
            if (fragment.z > match->repZ) {
                match->repZ = fragment.z;
                match->repInradius = fragment.inradius;
                match->repHullRadius = fragment.hullRadius;
            }
        }
    }

    std::vector<Leg> legs;
    for (const legColumn& column : columns) {
        std::vector<double> xs;
        std::vector<double> ys;
        for (const QPointF& centroid : column.centroids) {
            xs.push_back(centroid.x());
            ys.push_back(centroid.y());
        }
        const QPointF centroid(medianValue(std::move(xs)), medianValue(std::move(ys)));
        double spread = 0.0;
        for (const QPointF& fragmentCentroid : column.centroids) {
            spread = std::max(spread, distance(fragmentCentroid, centroid));
        }
        if (debug) {
            qWarning().noquote() << QString::asprintf("[leg] c=(%.2f,%.2f) n=%zu spread=%.2f r=%.2f in=%.2f z=%.2f",
                                                      centroid.x(),
                                                      centroid.y(),
                                                      column.centroids.size(),
                                                      spread,
                                                      column.repHullRadius,
                                                      column.repInradius,
                                                      column.repZ);
        }
        if (spread > 0.45) {
            continue;  // 沿切片漂移的弦/耳缘不算垂直脚柱。
        }
        legs.push_back({centroid, column.repInradius, column.repHullRadius});
    }
    return legs;
}

/**
 * @brief 沿板法向下降并确定模型的首次接触高度。
 * @param points STEP 模型顶点。
 * @param holes STEP 坐标系中的孔腔。
 * @return 首次接触的切片高度及有效性。
 */
AltiumSeatingResult AltiumStepSeating::computeSeat(const std::vector<AltiumStepPoint>& points,
                                                   const std::vector<AltiumSeatingHole>& holes) {
    AltiumSeatingResult result;
    if (points.empty() || holes.empty()) {
        return result;
    }
    const bool passabilityDebug = debugEnabled();

    // 通道连接阈值（见 channelThreshold）。不设孔径上限——宽轮廓（本体底缘环、
    // 矩形本体）的网格弦需保持连通，其凸包才能超出孔空腔判为触板；稀疏孤立
    // 碎片（耳片角点、脚尖点）单独判定。切片内按 XY 连通分量分组。
    const auto slices = sliceComponents(points, channelThreshold(holes));

    // 脚柱识别（与 XY 自动对位同一判据，含稀疏网格的直径采样弦）：板面之下的碎片
    // 只有贴上某根脚（±张脚容差）才可能是“悬在板下的脚”，不参与整层联合判据。
    double maxHoleRadius = 0.0;
    double largestHoleCavityArea = 0.0;
    for (const AltiumSeatingHole& hole : holes) {
        maxHoleRadius = std::max(maxHoleRadius, hole.radius);
        // 空腔面积按真实形状（槽=胶囊、方=(2r)²），见 holeCavityArea。
        largestHoleCavityArea = std::max(largestHoleCavityArea, holeCavityArea(hole));
    }
    const std::vector<Leg> legs = collectLegs(slices, maxHoleRadius, true, false);

    // 板面之下“居中可穿孔”窄碎片的垂直柱（与 collectLegs 同一聚组容差：质心距 ≤
    // 两半径和 + 0.35mm）。柱有竖向延伸（maxZ − minZ ≥ microDeltaMm，跨多个切片）
    // 说明它是一根柱状脚/爪——脚图案与孔图案错位时它整根悬在板背面侧，不限制坐面
    // （安装爪 −2.77…−1.10）。柱只有一个切片且没穿出板背（minZ ≥ −板厚）说明它是
    // 咬在孔周板面上的搭爪/本体水平台阶，在其平面触板停住（角部卡扣只有 z=−0.40
    // 一层，放行就让本体沉进板下）。
    struct narrowColumn {
        QPointF centroid;
        double radius = 0.0;
        double minZ = 0.0;
        double maxZ = 0.0;
        double axisDist = 0.0;  ///< 柱轴到最近孔轴的距离（聚柱完成后算）。
        bool solid = false;  ///< 柱内是否存在实心截面（凸包面积 ≥ 0.2×外接圆）。
        bool overlapsHole = false;  ///< 柱轴与其半径的圆是否与某孔空腔相交（截面冲着孔口）。
        bool onLeg = false;  ///< 柱是否贴上某根识别出的脚（含张脚容差）。
        bool atHole = false;  ///< 柱轴是否落在某个孔的空腔内（离轴 ≤ 孔半径+噪声）。
    };

    std::vector<narrowColumn> narrowColumns;
    for (const auto& slice : slices) {
        if (slice.first >= 0.0) {
            continue;
        }
        for (const auto& component : slice.second) {
            const std::vector<QPointF> hull = convexHull(component.second);
            const QPointF centroid = hullCentroid(hull);
            double radius = 0.0;
            for (const QPointF& vertex : hull) {
                radius = std::max(radius, distance(vertex, centroid));
            }
            double hullArea = 0.0;
            for (std::size_t i = 0; i < hull.size(); ++i) {
                hullArea +=
                    hull[i].x() * hull[(i + 1) % hull.size()].y() - hull[i].y() * hull[(i + 1) % hull.size()].x();
            }
            hullArea = std::abs(hullArea) / 2.0;
            const bool fragmentSolid = radius > 0.0 && hullArea >= 0.2 * kPi * radius * radius;
            narrowColumn* match = nullptr;
            for (narrowColumn& column : narrowColumns) {
                if (distance(centroid, column.centroid) <= radius + column.radius + 0.35) {
                    match = &column;
                    break;
                }
            }
            if (match == nullptr) {
                narrowColumns.push_back(
                    {centroid, radius, slice.first, slice.first, 0.0, fragmentSolid, false, false, false});
            } else {
                match->minZ = std::min(match->minZ, slice.first);
                match->maxZ = std::max(match->maxZ, slice.first);
                match->solid = match->solid || fragmentSolid;
            }
        }
    }
    for (narrowColumn& column : narrowColumns) {
        double axisDist = std::numeric_limits<double>::max();
        for (const AltiumSeatingHole& hole : holes) {
            axisDist = std::min(axisDist, holeAxisDistance(column.centroid, hole));
        }
        column.axisDist = axisDist;
        for (const AltiumSeatingHole& hole : holes) {
            if (holeAxisDistance(column.centroid, hole) <= hole.radius + legAxisNoiseTolerance + 1e-6) {
                column.atHole = true;
                break;
            }
        }
        for (const AltiumSeatingHole& hole : holes) {
            if (holeAxisDistance(column.centroid, hole) <= hole.radius + column.radius + legAxisNoiseTolerance + 1e-6) {
                column.overlapsHole = true;
                break;
            }
        }
        for (const Leg& leg : legs) {
            // 归属只看柱轴到脚轴的距离与脚自身半径：把柱的碎片半径也算进去会让
            // 塑料支脚（离针轴 1.83mm，自身弦半径 1.0）被吸到相邻针上，从而
            // 免掉碰撞、支脚插进板里。
            if (distance(column.centroid, leg.centroid) <= leg.hullRadius + legSplayTolerance) {
                column.onLeg = true;
                break;
            }
        }
    }
    // 下降首触（刚体孔通行判定）：元件沿 Z 下降到板面，切片能通过当且仅当
    // 其每个 XY 连通分量的凸包按原始坐标落在某个孔的空腔内——脚与孔按同一
    // origin authored（XY 放置把网格中心对齐封装原点），脚轴线落在孔轴上；
    // 不在孔空腔内的分量（本体底缘环、宽凸缘、偏轴耳片、跨孔长条）与板面
    // 碰撞——该切片触板，坐面即其 Z，再往下坐没有意义。
    //
    // 板面之下（Z<0）窄碎片的两类例外：
    //  · 属于某根脚（柱轴在张脚容差内）的碎片：柱有竖向延伸，或其最低切片已穿出
    //    板的下表面（Z < −板厚）时整根悬在板背面侧，不限制下降（安装爪
    //    −2.77…−1.10、张开的开关脚尖 −7.30）。单层又留在板厚以内的不是柱子，
    //    是咬在孔周的搭爪（角部卡扣只有 z=−0.40 一层）——触板停住，否则
    //    本体沉入板下。
    //  · 不属于任何脚的碎片：稀疏 BREP 的本体底面被切成一串“居中也能装进孔”的
    //    小弦，逐个放行就等于让整块底板穿过去。把它们在同一切片内合起来看：联合
    //    凸包面积超过最大孔的空腔面积时，这一层根本没有孔能装下它——本体底缘触板
    //    （实测：壳体角在 z=−2.50 铺开 6×14mm、连接器底缘在 −3.94 铺开 10×8.5mm、
    //    卡扣四点铺开 20×9.8mm）。只有零星一两点的采样（本体角的两个单点、
    //    一条两点弦，联合面积为 0）继续放行——本体真正的支承面
    //    由更浅处的稠密切片给出，把它们当碰撞会让元件悬空不贴板。
    for (const auto& slice : slices) {
        const std::map<std::size_t, std::vector<QPointF>>& components = slice.second;

        bool passes = true;
        std::vector<QPointF> bodySliverVertices;  // 本切片内不属于任何脚的窄碎片。
        const std::vector<QPointF>* blocker = nullptr;  // 触发本切片碰撞的那块碎片。
        for (const auto& component : components) {
            bool fits = false;
            for (const AltiumSeatingHole& hole : holes) {
                if (outlineFitsHole(component.second, hole)) {
                    fits = true;
                    break;
                }
            }

            const std::vector<QPointF> hull = convexHull(component.second);
            bool centerPasses = false;
            for (const AltiumSeatingHole& hole : holes) {
                if (fitsHoleWhenCentered(hull, hole)) {
                    centerPasses = true;
                    break;
                }
            }
            const double centroidRadius = [&]() {
                const QPointF c = hullCentroid(hull);
                double r = 0.0;
                for (const QPointF& vertex : hull) {
                    r = std::max(r, distance(vertex, c));
                }
                return r;
            }();
            const QPointF componentCentroid = hullCentroid(hull);
            const narrowColumn* column = nullptr;
            if (centerPasses) {
                for (const narrowColumn& candidate : narrowColumns) {
                    if (distance(componentCentroid, candidate.centroid) <= centroidRadius + candidate.radius + 0.35) {
                        column = &candidate;
                        break;
                    }
                }
            }
            // 例外按“柱”分级，不按碎片：
            //  · 柱有实心截面：悬垂的唯一通行证是“冲着孔”——圆（柱轴+柱半径）与
            //    某孔空腔相交（overlapsHole），且要么延伸 ≥ 板厚（真柱子：1.23mm
            //    刀形脚穿 Ø0.8 孔、脚尖离轴 0.70 但截面盖到 Ø1.0 孔口），
            //    要么轴已在孔空腔内（浅柱：锁脚延伸 1.50 在 Ø3.2 安装孔
            //    里、连接器尾腿、耳片）。不对孔的实心柱是本体特征贴着脚——
            //    开关脚的支撑耳延伸 2.95mm、截面圆离槽腔边界 0.25mm——它必须停住
            //    下降（坐面 −7.500mm＝295.3mil）。
            //    延伸不足板厚又不对孔的是本体的一段——屏蔽卡扣 11 顶点延伸
            //    0.40mm、开关凸缘 16 顶点延伸 0.51mm、DIP 凸缘 0.23mm、球头
            //    0.40mm——触板停住，坐面落在该柱最低的切片（下降先碰到它的下缘）：
            //    凸缘跨 −3.94…−3.43 → −3.94＝155mil，
            //    卡扣柱最低切片 −6.825 → 269mil。
            //  · 柱没有实心截面（整根都是点/弦的稀疏采样残片）且贴上某根脚（安装爪、
            //    张开的脚尖、卡爪，张脚容差内）→ 有竖向延伸或已穿出板背就放行。
            //  · 既非脚又没有实心截面：汇入整层联合判据——合起来铺满超过最大孔空腔
            //    三倍的是本体底缘（壳角 −2.50 铺开 6×14mm），零星点/弦（联合面积
            //    为 0：本体角单点、一条弦）放行。单层、留在板厚内、贴着孔边的搭爪
            //    （延伸 0）不满足前两条，但它贴上脚、走第二条：延伸 0 且未穿出板背
            //    → 触板停住，否则本体沉入板下。
            bool thinBelowPlane = false;
            if (!fits && centerPasses && slice.first < 0.0 && column != nullptr) {
                if (column->solid) {
                    // 实心柱悬垂的通行证只有一张：冲着某个孔。深柱（延伸 ≥ 板厚）
                    // 要圆（轴+半径）与孔空腔相交——脚尖柱离轴 0.70、自身
                    // 半径使截面盖到 Ø1.0 孔口，overlapsHole 成立照旧悬垂；
                    // 支撑耳延伸 2.95 却离槽腔边界 1.30 > 1.05，耳朵不是脚、
                    // 必须停住（坐面 −7.500mm＝295.3mil）。
                    // 浅柱（延伸 < 板厚）凭 atHole 放行——锁脚延伸 1.50
                    // 但轴在 Ø3.2 安装孔空腔内，尾腿、耳片同理。
                    const bool deep = column->maxZ - column->minZ >= boardThicknessMm;
                    thinBelowPlane = (deep || column->atHole) && column->overlapsHole;
                } else {
                    // 非实心柱：有竖向延伸、已穿出板背、或离任何孔超过卡扣容差的，
                    // 是悬垂残片；单层、留在板厚内、贴着孔边的是咬在孔周的搭爪。
                    // 延伸门槛取 microDeltaMm 而非 maxZ > minZ：切片键量化到 1µm，
                    // 名义平面的本体棱边经三角化就有 1-2µm 的 z 散布，按“有任何
                    // 延伸”算柱子会把单层搭爪误放行成悬垂碎片（与 XY 模块的网格
                    // 噪声同一档；真爪/真柱的实测延伸 ≥ 0.17mm 量级）。
                    const bool hangsFree = column->maxZ - column->minZ >= microDeltaMm ||
                                           column->minZ < -boardThicknessMm || column->axisDist > latchAxisTolerance;
                    if (hangsFree && !column->atHole && column->maxZ - column->minZ >= 2.0 * boardThicknessMm &&
                        column->axisDist > 3.0 * maxHoleRadius) {
                        // 高而窄的塑料带（延伸 ≥ 两倍板厚）且离最近孔超过 3 倍孔半径
                        // ——那不是“没对准孔的脚”（脚错位量级在一个孔的尺度内），而是
                        // 壳体自带的支脚/肋：排针塑料支脚延伸 4.20mm、离最近针轴
                        // 1.83mm（3.3× 最大孔半径 Ø1.1），必须停住下降，否则元件
                        // 坐到位时支脚插进板里 0.5mm。
                        // 其余类别都不满足这个组合：电解电容支脚延伸 3.50 但离轴 0.70
                        // （1.4×）、连接器凸缘离轴 3.19（2.1×）、RJ45 屏蔽离轴 3.52
                        // （2.1×）、连接器尾腿延伸仅 1.18、电位器脚尖是实心柱。
                        thinBelowPlane = false;
                    } else if (!hangsFree) {
                        thinBelowPlane = false;  // 搭爪：触板停住。
                    } else if (column->onLeg) {
                        thinBelowPlane = true;  // 脚自身的采样残片：放行。
                    } else {
                        bodySliverVertices.insert(
                            bodySliverVertices.end(), component.second.begin(), component.second.end());
                        thinBelowPlane = true;  // 暂按放行，切片末由联合判据否决。
                    }
                }
            }

            if (passabilityDebug) {
                // axisDist — та же величина, по которой решают atHole/overlapsHole/
                // 卡扣容差（holeAxisDistance）。打印到孔心的距离会让日志在槽孔上
                // 与判定结论互相矛盾。
                double axisDist = std::numeric_limits<double>::max();
                for (const AltiumSeatingHole& hole : holes) {
                    axisDist = std::min(axisDist, holeAxisDistance(componentCentroid, hole));
                }
                QString line = QString::asprintf("[slice] z=%.3f comp n=%zu cx=%.2f cy=%.2f axisDist=%.2f %s",
                                                 slice.first,
                                                 component.second.size(),
                                                 componentCentroid.x(),
                                                 componentCentroid.y(),
                                                 axisDist,
                                                 fits ? "pass" : (thinBelowPlane ? "ignore" : "fail"));
                if (column != nullptr) {
                    line += QString::asprintf(
                        " col(colc=(%.2f,%.2f) ext=%.2f z=%.2f..%.2f solid=%d onLeg=%d atHole=%d ovlp=%d)",
                        column->centroid.x(),
                        column->centroid.y(),
                        column->maxZ - column->minZ,
                        column->minZ,
                        column->maxZ,
                        column->solid ? 1 : 0,
                        column->onLeg ? 1 : 0,
                        column->atHole ? 1 : 0,
                        column->overlapsHole ? 1 : 0);
                }
                qWarning().noquote() << line;
            }
            if (!fits && !thinBelowPlane) {
                passes = false;
                blocker = &component.second;
                break;
            }
        }
        // 联合判据：非脚窄碎片合起来的足迹明显超过（>3×）任何孔的空腔 → 这一层
        // 是本体底缘。深度不设限：塑料支脚可在 −4.25（两倍板厚之外），
        // 正是它该停住下降的地方；深悬的脚尖（−10.5）、卡爪（−2.12）、安装爪
        // （−2.77）都由 onLeg 单独放行，进不了这个桶。倍数要显著（>3×）：
        // 稀疏采样的边角合起来略大于一个孔时不足以定论（两个单点、一条弦，
        // 联合面积为 0，继续放行）。
        if (passes && !bodySliverVertices.empty() && largestHoleCavityArea > 0.0) {
            const std::vector<QPointF> unionHull = convexHull(bodySliverVertices);
            double area = 0.0;
            for (std::size_t i = 0; i < unionHull.size(); ++i) {
                area += unionHull[i].x() * unionHull[(i + 1) % unionHull.size()].y() -
                        unionHull[i].y() * unionHull[(i + 1) % unionHull.size()].x();
            }
            area = std::abs(area) / 2.0;
            if (area > 3.0 * largestHoleCavityArea) {
                passes = false;
                blocker = nullptr;  // 联合判据：没有单一触发碎片。
                if (passabilityDebug) {
                    qWarning().noquote() << QString::asprintf(
                        "[slice] z=%.3f body sliver aggregate area=%.2f > %.1fx hole cavity %.2f -> fail",
                        slice.first,
                        area,
                        3.0,
                        largestHoleCavityArea);
                }
            }
        }
        if (!passes) {
            // 触板的是某个水平特征（本体底缘、开关凸缘、屏蔽卡扣）时，下降先碰到
            // 它最低的下缘切片，而不是最先被扫到的那一层。向下找 1mm 以内（同一水平
            // 面的厚度量级）、整块落在触发特征轮廓内并贴着其边界的非实心碎片——
            // 那就是它的下缘：凸缘跨 −3.94…−3.43，−3.94 层只有它的
            // 下缘弦（2.95mm 宽，装不进 Ø3.10 孔），坐面应是 −3.94＝155mil，而不是
            // 凸缘主体所在的 −3.43＝135mil。更远处的碎片（安装爪尾端 −1.40、
            // 本体角 −5.98）是另一些特征，照旧由逐碎片/联合判据决定。
            result.valid = true;
            result.seat = slice.first;
            if (blocker == nullptr) {
                return result;
            }
            const std::vector<QPointF> blockerHull = convexHull(*blocker);
            for (const auto& lower : slices) {
                if (lower.first >= slice.first) {
                    break;
                }
                if (slice.first - lower.first > 1.0) {
                    continue;  // 超出同一水平面的厚度量级：不是它的下缘。
                }
                for (const auto& component : lower.second) {
                    bool lowerFits = false;
                    for (const AltiumSeatingHole& hole : holes) {
                        if (outlineFitsHole(component.second, hole)) {
                            lowerFits = true;
                            break;
                        }
                    }
                    if (lowerFits) {
                        continue;  // 装得进孔的是可通行的脚/柱，不参与。
                    }
                    const std::vector<QPointF> lowerHull = convexHull(component.second);
                    double lowerArea = 0.0;
                    for (std::size_t i = 0; i < lowerHull.size(); ++i) {
                        lowerArea += lowerHull[i].x() * lowerHull[(i + 1) % lowerHull.size()].y() -
                                     lowerHull[i].y() * lowerHull[(i + 1) % lowerHull.size()].x();
                    }
                    lowerArea = std::abs(lowerArea) / 2.0;
                    const QPointF lowerCentroid = hullCentroid(lowerHull);
                    double lowerRadius = 0.0;
                    for (const QPointF& vertex : lowerHull) {
                        lowerRadius = std::max(lowerRadius, distance(vertex, lowerCentroid));
                    }
                    if (lowerRadius > 0.0 && lowerArea >= 0.2 * kPi * lowerRadius * lowerRadius) {
                        continue;  // 实心截面：另一根柱/脚，不是本特征的下缘。
                    }
                    // 必须整块落在触发特征的轮廓内、且贴着它的边界——这才是该水平面
                    // 的下缘弦；轮廓内部的稀疏碎片（壳体范围内的安装爪尾端、
                    // 错位脚图案）照旧悬垂，不限制坐面。
                    bool inside = true;
                    bool onBoundary = false;
                    for (const QPointF& vertex : lowerHull) {
                        if (!pointInConvexPolygon(vertex, blockerHull)) {
                            inside = false;
                            break;
                        }
                    }
                    if (!inside) {
                        continue;
                    }
                    for (std::size_t i = 0; i < blockerHull.size(); ++i) {
                        const QPointF& a = blockerHull[i];
                        const QPointF& b = blockerHull[(i + 1) % blockerHull.size()];
                        if (distanceToSegment(lowerCentroid, a, b) <= lowerRadius + 0.35) {
                            onBoundary = true;
                            break;
                        }
                    }
                    if (!onBoundary) {
                        continue;
                    }
                    result.seat = std::min(result.seat, lower.first);
                }
            }
            return result;
        }
    }
    return result;
}

/**
 * @brief 给定一组脚柱与孔，选最优刚体平移 δ 并算出覆盖与告警。
 * @details 规则见 AltiumStepSeating::computeXYDelta 的说明；本函数是它的内核，
 *          被调用两次（只用实心截面的一轮、允许稀疏网格直径采样弦的一轮），由
 *          computeXYDelta 按“实际应用的覆盖”挑一轮。
 */
AltiumXYAlign alignLegsToHoles(const std::vector<Leg>& legs, const std::vector<AltiumSeatingHole>& holes) {
    AltiumXYAlign align;
    align.holesTotal = holes.size();
    align.legsTotal = legs.size();
    if (legs.empty()) {
        align.warning = QString::asprintf(
            "%zu drill hole(s): no leg cross-section found below board plane; "
            "XY placement unchanged",
            holes.size());
        return align;
    }

    // 完全二分匹配（Kuhn 增广路）：脚落进孔 = 平移 δ 后脚轴落在孔轴上，容差为
    // 孔半径 − 脚内切半径（横向余量）+ 质心中位数的网格三角化抖动容差 0.15mm
    // （扁平引脚按宽度穿圆孔；脚比孔宽出 ≤容差仍算落进孔并如实告警，远超孔的
    // 脚不算）。每孔独占一脚。
    //
    // 脚比孔宽（内切半径 ≥ 孔半径）时横向余量为负，取 0：只剩质心抖动容差——
    // 即必须轴心重合。宽 1.0mm 的刀形脚穿 Ø0.5 孔是过盈配合：轴心对齐才挤
    // 得进，偏 0.2mm 就压在板面上。没有这条时容差为负，任何平移都算不出覆盖，
    // 整块元件留在错位上。
    const auto legFitsHole =
        [&](const QPointF& leg, double inradius, const QPointF& delta, const AltiumSeatingHole& hole) {
            const double lateralSlack = qMax(0.0, hole.radius - inradius);
            return holeAxisDistance(leg + delta, hole) <= lateralSlack + legAxisNoiseTolerance + 1e-6;
        };
    // 脚真正穿过孔（不含过盈）：横向余量非负。用于 valid/告警——过盈的脚按轴心
    // 对齐算“落进孔”（这样错位才能被平移补偿），但它并没有真的穿过去，必须如实
    // 说出来（宽法兰压在 Ø 小孔上不能报“完美对齐”）。
    const auto legPassesHole =
        [&](const QPointF& leg, double inradius, const QPointF& delta, const AltiumSeatingHole& hole) {
            return holeAxisDistance(leg + delta, hole) <= hole.radius - inradius + legAxisNoiseTolerance + 1e-6;
        };
    const auto matchLegs = [&](const QPointF& delta) {
        std::vector<int> holeOwner(holes.size(), -1);  // 孔 → 脚编号（独占）。
        // 增广路按“脚”递归：当前脚逐个试孔，孔已被占时递归去给占有者（另一根脚）
        // 另找孔。visited 标记的是本轮已试过的孔，整条递归链共用。
        // 注意脚编号与孔编号是两个索引空间：visited 按孔数定容、按孔编号索引，
        // 递归参数始终是脚编号——脚数多于孔数时混用会越界写位向量（稀疏网格可使
        // 脚柱数成倍于孔数）。
        std::function<bool(std::size_t, std::vector<bool>&)> tryLeg = [&](std::size_t leg, std::vector<bool>& visited) {
            for (std::size_t hole = 0; hole < holes.size(); ++hole) {
                if (visited[hole]) {
                    continue;
                }
                visited[hole] = true;
                if (!legFitsHole(legs[leg].centroid, legs[leg].inradius, delta, holes[hole])) {
                    continue;
                }
                const int owner = holeOwner[hole];
                if (owner == -1 || tryLeg(static_cast<std::size_t>(owner), visited)) {
                    holeOwner[hole] = static_cast<int>(leg);
                    return true;
                }
            }
            return false;
        };
        for (std::size_t leg = 0; leg < legs.size(); ++leg) {
            std::vector<bool> visited(holes.size(), false);
            tryLeg(leg, visited);
        }
        return holeOwner;
    };

    // 平移质量：匹配对数、其中“轴心真重合”（残差 ≤ 网格抖动容差）的对数、平均残差。
    // 对数相同的情况下轴心贴合度决定放置对不对——实测一例：δ.y=−3.203 匹配
    // 16 对但 14 根脚挂在 0.242mm 残差上（针贴着孔壁），δ.y=−3.438 匹配 15 对而
    // 平均残差 0.050（针在孔中心）——多一对偶然贴合不如少一对但全部对中。
    struct matchQuality {
        std::size_t pairs = 0;
        std::size_t tight = 0;  // 残差 ≤ legAxisNoiseTolerance 的对（轴心重合）。
        double meanResidual = 0.0;  // 平均轴心残差（“落进孔”的物理量）。
        double meanCenterResidual = 0.0;  // 平均到孔心的残差（authoring 对齐偏好）。
        double meanNormalizedCenter = 0.0;  // 到孔心残差 ÷ 该脚横向余量+噪声 的均值。
    };

    const auto quality = [&](const QPointF& delta) {
        matchQuality q;
        double sum = 0.0;
        double sumCenter = 0.0;
        double sumNormalized = 0.0;
        const std::vector<int> owners = matchLegs(delta);
        for (std::size_t hole = 0; hole < owners.size(); ++hole) {
            const int owner = owners[hole];
            if (owner == -1) {
                continue;
            }
            const QPointF placed = legs[static_cast<std::size_t>(owner)].centroid + delta;
            const double residual = holeAxisDistance(placed, holes[hole]);
            const double center = distance(placed, holes[hole].center);
            ++q.pairs;
            sum += residual;
            sumCenter += center;
            // 横向余量小的脚（过盈/宽刃）几乎没有滑移自由——它必须对中；余量大的
            // 脚可以停在槽内任何处。归一化残差把这个差别量出来。
            const double lateralSlack = qMax(0.0, holes[hole].radius - legs[static_cast<std::size_t>(owner)].inradius);
            sumNormalized += center / (lateralSlack + legAxisNoiseTolerance);
            if (residual <= legAxisNoiseTolerance + 1e-9) {
                ++q.tight;
            }
        }
        q.meanResidual = q.pairs > 0 ? sum / static_cast<double>(q.pairs) : 0.0;
        q.meanCenterResidual = q.pairs > 0 ? sumCenter / static_cast<double>(q.pairs) : 0.0;
        q.meanNormalizedCenter = q.pairs > 0 ? sumNormalized / static_cast<double>(q.pairs) : 0.0;
        return q;
    };

    // 候选平移：δ=0（当前放置——已对齐的均匀库同覆盖取最小 |δ|，零位移胜出）
    // + 每对“孔轴投影 − 脚质心”（脚落在孔轴上的必要平移；槽孔取轴上最近点，
    // 沿槽方向的多余位移为零——若存在完全对齐方案，其 δ 必在其中之一）+ 各脚
    // “最近孔轴 − 脚”向量的分量中位数（对称脚图案的整体错位：脚绕中心两侧偏移
    // 方向相反时 {孔 − 脚} 候选里没有只对齐一个分轴的平移——脚 y 对称偏
    // 0.27、x 统一偏 0.35 时，中位数给出 (-0.35, 0)）。
    std::vector<QPointF> candidates;
    candidates.reserve(legs.size() * holes.size() + 2);
    const auto addCandidate = [&](const QPointF& candidate) {
        if (std::hypot(candidate.x(), candidate.y()) < microDeltaMm) {
            return;  // 网格噪声级别的“改善”不值得移动（δ=0 已在候选集中）。
        }
        for (const QPointF& existing : candidates) {
            if (distance(candidate, existing) < 1e-6) {
                return;
            }
        }
        candidates.push_back(candidate);
    };
    addCandidate(QPointF(0.0, 0.0));
    for (const Leg& leg : legs) {
        for (const AltiumSeatingHole& hole : holes) {
            // 两套候选：脚↔孔心（authoring 约定：模型按孔中心 authored）与脚↔孔轴
            // 投影（槽孔沿轴的自由度）。中心候选保覆盖时优先（见比较器）——槽孔
            // 元件的其余特征（安装柱、本体）与孔中心相称，沿轴滑移会把它们错位。
            addCandidate(hole.center - leg.centroid);
            addCandidate(holeAxisProjection(leg.centroid, hole) - leg.centroid);
        }
    }
    {
        std::vector<double> offsetX, offsetY;
        for (const Leg& leg : legs) {
            const AltiumSeatingHole* nearest = nullptr;
            double nearestDist = std::numeric_limits<double>::max();
            for (const AltiumSeatingHole& hole : holes) {
                const double d = holeAxisDistance(leg.centroid, hole);
                // 等距“最近孔”（对称脚对上下两排孔距离相同）按规范键选择（孔心 x、
                // 再 y、再半长），不取焊盘书写顺序——否则中位数候选随源库变化。
                const bool closer = d < nearestDist - 1e-9;
                const bool tied = std::abs(d - nearestDist) <= 1e-9 && nearest != nullptr;
                bool take = closer;
                if (tied) {
                    if (hole.center.x() != nearest->center.x()) {
                        take = hole.center.x() < nearest->center.x();
                    } else if (hole.center.y() != nearest->center.y()) {
                        take = hole.center.y() < nearest->center.y();
                    } else {
                        take = hole.segmentHalfLength > nearest->segmentHalfLength;
                    }
                }
                if (take) {
                    nearestDist = std::min(d, nearestDist);
                    nearest = &hole;
                }
            }
            if (nearest != nullptr) {
                const QPointF projection = holeAxisProjection(leg.centroid, *nearest);
                offsetX.push_back(projection.x() - leg.centroid.x());
                offsetY.push_back(projection.y() - leg.centroid.y());
            }
        }
        if (!offsetX.empty()) {
            addCandidate(QPointF(medianValue(offsetX), medianValue(offsetY)));
        }
    }

    // 候选平移择优：只考虑“匹配对数不少於最大值−1”的候选（一对的余地留给偶然贴合），
    // 在其中先比轴心真重合的对数 tight（残差 ≤ 网格抖动容差），再比对数，再比平均
    // 残差，最后比 |δ|。实测：δ.y=−3.203 匹配 16 对但 14 根脚挂 0.242mm
    // 残差（针贴孔壁），δ.y=−3.438 匹配 15 对而平均残差 0.050（针在孔中心）——一对
    // 偶然贴合不值 0.19mm 的整体错位。tight 只在“差一对以内”的范围内比较：整套图案
    // 均匀偏 0.24mm 时 18 对全松，此时只对中 3 根的平移没有资格胜出。
    // 全局择优（与候选的加入顺序无关）：给每个候选算质量后按对数分两组——
    // maxPairs 组与 maxPairs−1 组。组内先比轴心真重合对数 tight，再比轴向残差、
    // 孔心残差、归一化残差，最后 |δ|；组间用四分之一规则决定是否拿一对覆盖率
    // 换贴合度。单趟顺序比较有结构性缺陷：中位数候选总是最后加入，
    // 带着 maxPairs 无条件走“对数更多”分支压过先前组里的贴合最优解——
    // 实测：“孔−脚”候选 (0.275,4.380) 把 12 根脚踩在孔轴上（残差
    // 0.005mm），只比中位数候选 (0.020,4.101) 少一对（14 对 vs 15 对，差的
    // 一枚安装卡扣以 0.008mm 擦过 Ø1.04 孔），顺序比较会选 15 对那个，十根
    // 信号针集体偏 0.38mm（15mil）——孔够大，视觉“进了孔”，但不在中心。
    struct scoredCandidate {
        QPointF delta;
        matchQuality qualityValue;
        double norm = 0.0;
    };

    auto betterInGroup = [](const scoredCandidate& a, const scoredCandidate& b) {
        if (a.qualityValue.tight != b.qualityValue.tight) {
            return a.qualityValue.tight > b.qualityValue.tight;
        }
        if (std::abs(a.qualityValue.meanResidual - b.qualityValue.meanResidual) > 1e-9) {
            return a.qualityValue.meanResidual < b.qualityValue.meanResidual;
        }
        if (std::abs(a.qualityValue.meanCenterResidual - b.qualityValue.meanCenterResidual) > 1e-9) {
            // 轴向残差相同（脚都贴在槽轴上，沿槽滑移不算错位）时取更接近孔心
            // 的平移：模型按孔中心 authored，槽的轴向自由度只属于 seating，不
            // 属于放置。实测：δ=−4.200 与 −4.850 轴向残差同为 0，
            // |δ|-tie-break 选了滑向零的 −4.200，把本体特征（安装柱）从孔心
            // 拽偏 0.65mm——元件吊起 1.756mm。中心化 −4.850 才是 authoring。
            return a.qualityValue.meanCenterResidual < b.qualityValue.meanCenterResidual;
        }
        if (std::abs(a.qualityValue.meanNormalizedCenter - b.qualityValue.meanNormalizedCenter) > 1e-9) {
            // 平均孔心残差也相同（脚成对对称：δ 增大让上排对中、下排偏出，减小
            // 则相反——均值天然相等）时按横向余量归一化：宽脚（余量小）滑移余地
            // 小，必须对中；窄脚（余量大）本就能停在槽内任何处。实测：
            // 上排脚 in=0.15（余量 0.15）、下排 in=0.05（余量 0.25），两个 δ 的
            // 平均偏心同为 0.173mm，归一化后 0.425 vs 0.581——宽脚对中的那个
            // 才是 authoring（滑向窄脚对中的那个几何上是歪的：本体跟着偏）。
            return a.qualityValue.meanNormalizedCenter < b.qualityValue.meanNormalizedCenter;
        }
        if (a.norm != b.norm) {
            return a.norm < b.norm;
        }
        // 完全平手（镜像对称图案：两个等长平移对 tight/残差/归一化/|δ| 全部相同，
        // hypot 逐位相等）→ 按 δ 分量字典序收尾：结果只由几何决定，不再取决于
        // 候选的加入顺序——而加入顺序来自库中焊盘的书写顺序，换一家画同图案的
        // 封装就会翻转选择。两解在图案上等价，取确定者即可，不存在更“对”的那个。
        if (a.delta.x() != b.delta.x()) {
            return a.delta.x() < b.delta.x();
        }
        return a.delta.y() < b.delta.y();
    };
    std::vector<scoredCandidate> scored;
    scored.reserve(candidates.size() + 1);
    scored.push_back({QPointF(0.0, 0.0), quality(QPointF(0.0, 0.0)), 0.0});
    for (const QPointF& candidate : candidates) {
        scored.push_back({candidate, quality(candidate), std::hypot(candidate.x(), candidate.y())});
    }
    std::size_t maxPairs = 0;
    for (const scoredCandidate& entry : scored) {
        maxPairs = std::max(maxPairs, entry.qualityValue.pairs);
    }
    const scoredCandidate* topGroup = nullptr;  // 对数 = maxPairs
    const scoredCandidate* runnerGroup = nullptr;  // 对数 = maxPairs − 1
    for (const scoredCandidate& entry : scored) {
        if (entry.qualityValue.pairs == maxPairs) {
            if (topGroup == nullptr || betterInGroup(entry, *topGroup)) {
                topGroup = &entry;
            }
        } else if (entry.qualityValue.pairs + 1 == maxPairs) {
            if (runnerGroup == nullptr || betterInGroup(entry, *runnerGroup)) {
                runnerGroup = &entry;
            }
        }
    }
    const scoredCandidate* chosen = topGroup;
    if (runnerGroup != nullptr && topGroup != nullptr &&
        runnerGroup->qualityValue.tight >= topGroup->qualityValue.tight + (maxPairs + 3) / 4) {
        // 少一对（合格线只放宽一对）：只有“对中数多出整幅图案四分之一”才拿覆盖率
        // 换贴合度——16 对的图案里 tight 2→13 是真错位被纠正；只多对中
        // 一两根却丢一整对平移的，是拿整体图案换局部巧合。
        chosen = runnerGroup;
    }
    const matchQuality base = scored.front().qualityValue;
    const matchQuality best = chosen != nullptr ? chosen->qualityValue : base;
    const double bestNorm = chosen != nullptr ? chosen->norm : 0.0;
    QPointF delta = chosen != nullptr ? chosen->delta : QPointF(0.0, 0.0);
    const std::size_t bestCoverage = best.pairs;
    const std::size_t baseCoverage = base.pairs;
    align.bestPairs = best.pairs;
    align.bestTight = best.tight;

    // 移动必须同时满足两条：① 比当前放置确有改善（覆盖更多，或同覆盖下轴心贴合
    // 更好）；② 通过图案匹配门。门只在 ① 成立时评估过一次——而择优现在允许“同覆盖
    // 更贴合”的平移，漏掉 ② 就会把单脚巧合落孔的元件挪走：实测 1 脚 2 孔的元件
    // 为把一根脚贴得更准走了 3.5mm 与 5.0mm、2 脚 6 孔的挪 2.54mm，全都没有填满
    // 孔图案。
    const bool improvesVsBase =
        best.pairs > base.pairs || (best.pairs == base.pairs && best.tight > base.tight) ||
        (best.pairs == base.pairs && best.tight == base.tight && best.meanResidual < base.meanResidual - 1e-9) ||
        (best.pairs == base.pairs && best.tight == base.tight &&
         std::abs(best.meanResidual - base.meanResidual) <= 1e-9 &&
         best.meanCenterResidual < base.meanCenterResidual - 1e-9);
    if (!improvesVsBase) {
        delta = QPointF(0.0, 0.0);
    } else {
        // 只有把多数“较小图案”落进对方图案、并且孔图案过半被填满的平移才是整体
        // authoring 错位。门限实际是 max(2, ⌈孔数/2⌉)（min(脚数,孔数) 项恒不大于
        // 孔数项，保留只为形式对称）。两个条件各挡一类误判：
        //  · 若按脚数取多数，“脚远多于孔”的元件会被永远卡死——电位器 11 脚 5 孔
        //    （3 信号脚 + 开关脚 + 安装耳）的最佳平移把 3 脚塞进 3 孔、5 孔只剩
        //    2 个安装孔无脚，这是确凿错位；按孔取多数则放行（同理连接器、屏蔽
        //    封装类）。
        //  · 只看脚图案会把“脚是孔图案的子集”误对齐——RJ45（4 脚 10 孔：
        //    8 个信号孔分两排 + 2 个安装孔）模型只采到一排 4 针，把它们整排套进
        //    下排孔（4/4 脚、4/10 孔）看似完美，实际把元件从两排孔的正中间挪开
        //    0.435mm，上排 4 孔全空。孔过半（≥⌈holes/2⌉）要求填的是真图案。
        // 至少 2 对——单根脚（宽板/耳片质心碰巧落在孔上）不足以移动放置。全部脚
        // 落进孔（≥2 根）是确凿的图案重合，不受 8mm 上限约束——脚↔孔
        // authoring 错位本身可达 9.7mm 量级；上限只约束部分覆盖的平移。
        const std::size_t smallerPattern = std::min(legs.size(), holes.size());
        const std::size_t required = std::max<std::size_t>({2, (smallerPattern + 1) / 2, (holes.size() + 1) / 2});
        const bool fullLegs = bestCoverage == legs.size() && legs.size() >= 2;
        if (bestNorm > 8.0 && !fullLegs) {
            delta = QPointF(0.0, 0.0);
            align.warning = QString::asprintf(
                "best leg-to-hole alignment shift %.2fmm exceeds 8mm; "
                "placement unchanged",
                bestNorm);
        } else if (bestCoverage < required) {
            delta = QPointF(0.0, 0.0);
            align.warning = QString::asprintf(
                "%zu leg(s) and %zu hole(s): best shift aligns only %zu pair(s), "
                "below %zu needed for a pattern match; placement unchanged",
                legs.size(),
                holes.size(),
                bestCoverage,
                required);
        }
    }

    const std::vector<int> owners = matchLegs(delta);
    align.delta = delta;
    std::vector<bool> legInterference(legs.size(), false);  // 轴心对齐但截面过盈的脚。
    for (std::size_t hole = 0; hole < owners.size(); ++hole) {
        const int owner = owners[hole];
        if (owner == -1) {
            continue;
        }
        ++align.holesFilled;
        const std::size_t leg = static_cast<std::size_t>(owner);
        if (!legPassesHole(legs[leg].centroid, legs[leg].inradius, delta, holes[hole])) {
            legInterference[leg] = true;
        }
    }
    align.legsPlaced = align.holesFilled;
    align.valid = align.legsPlaced == legs.size() && align.holesFilled == holes.size() &&
                  std::none_of(legInterference.begin(), legInterference.end(), [](bool v) { return v; });

    if (!align.valid && align.warning.isEmpty()) {
        QStringList details;
        std::vector<bool> legPlaced(legs.size(), false);
        for (int owner : owners) {
            if (owner >= 0) {
                legPlaced[static_cast<std::size_t>(owner)] = true;
            }
        }
        for (std::size_t leg = 0; leg < legs.size() && details.size() < 8; ++leg) {
            if (!legPlaced[leg] || legInterference[leg]) {
                std::size_t nearest = 0;
                double nearestAxis = std::numeric_limits<double>::max();
                for (std::size_t hole = 0; hole < holes.size(); ++hole) {
                    const double d = holeAxisDistance(legs[leg].centroid + delta, holes[hole]);
                    if (d < nearestAxis) {
                        nearestAxis = d;
                        nearest = hole;
                    }
                }
                if (legs[leg].hullRadius > holes[nearest].radius) {
                    details.append(QString::asprintf("leg (%.2f,%.2f) cross-section %.2fmm wide > hole %.2fmm%s",
                                                     legs[leg].centroid.x(),
                                                     legs[leg].centroid.y(),
                                                     legs[leg].hullRadius * 2.0,
                                                     holes[nearest].radius * 2.0,
                                                     legPlaced[leg] ? " (axis aligned, interference fit)" : ""));
                } else {
                    details.append(QString::asprintf("leg (%.2f,%.2f) %.2fmm off any hole axis",
                                                     legs[leg].centroid.x(),
                                                     legs[leg].centroid.y(),
                                                     nearestAxis));
                }
            }
        }
        for (std::size_t hole = 0; hole < owners.size() && details.size() < 8; ++hole) {
            if (owners[hole] == -1) {
                details.append(QString::asprintf("hole (%.2f,%.2f) r=%.2f has no leg",
                                                 holes[hole].center.x(),
                                                 holes[hole].center.y(),
                                                 holes[hole].radius));
            }
        }
        align.warning = QString::asprintf("legs %zu/%zu placed, holes %zu/%zu filled%s%s",
                                          align.legsPlaced,
                                          legs.size(),
                                          align.holesFilled,
                                          holes.size(),
                                          details.isEmpty() ? "" : "; ",
                                          details.join(QLatin1String("; ")).toLatin1().constData());
    }
    return align;
}

/**
 * @brief 选择满足孔位匹配门槛的平面移动量。
 * @param points STEP 模型顶点。
 * @param holes STEP 坐标系中的孔腔。
 * @return 平移、匹配覆盖量及干涉诊断。
 */
AltiumXYAlign AltiumStepSeating::computeXYDelta(const std::vector<AltiumStepPoint>& points,
                                                const std::vector<AltiumSeatingHole>& holes) {
    if (points.empty() || holes.empty()) {
        AltiumXYAlign align;
        align.holesTotal = holes.size();
        align.warning = QString::asprintf(
            "%zu drill hole(s): no STEP vertices below board plane; "
            "XY placement unchanged",
            holes.size());
        return align;
    }
    const bool debug = debugEnabled();
    const auto slices = sliceComponents(points, channelThreshold(holes));
    double maxHoleRadius = 0.0;
    for (const AltiumSeatingHole& hole : holes) {
        maxHoleRadius = std::max(maxHoleRadius, hole.radius);
    }

    // 两轮脚柱识别：
    //
    //  1. 只用实心截面（凸包面积判据）——稠密网格的正常情形，也是常规放置正确
    //     的元件赖以定位的那一轮（编码器 3 脚、电解电容 2 脚、RJ45 4 脚）。
    //  2. 额外收下稀疏 BREP 的两点直径采样弦（见 collectLegs）——DC 座、连接器、
    //     RJ45、SIM 座的脚在导出网格里塌成两点弦，第一轮认不出脚
    //     （legs=0/0）或认不全，元件只能靠基准放置规则，而基准规则对三角孔图案
    //     是错的。
    //
    // 择优序：① 本轮认出的脚有没有全部落进孔（自证完整）；② 落进孔的脚数；③ 平移
    // 更小者（同样可信就别多搬）；④ 脚柱数（诊断更实）；全平取实心轮。
    // 只看脚数会出错：4 脚 10 孔的变压器案例里弦轮把安装凸缘也算成脚（32 根），δ=0 时
    // 其中 6 根正好压在孔轴上，“6 > 4”就推翻了实心轮 4/4 全进的确凿对齐（4 个信号
    // 孔反而空了）。③ 挡住另一类：两轮都是 4 对时，实心轮 δ 4.66mm、弦轮
    // 7.60mm，同样覆盖取小者；8 脚 8 孔的排针实心轮 δ=0（8 孔已满）而弦轮要搬 1.0mm，
    // 也取不动的那个。弦还会把本体卡爪、盘缘弧算成脚（脚柱数 3 → 14），
    // 无条件采用就永远凑不齐“全部脚进孔”，8mm 上限重新咬住大错位、把本来正确的
    // 放置推回原位。
    AltiumXYAlign solid = alignLegsToHoles(collectLegs(slices, maxHoleRadius, false, false), holes);
    AltiumXYAlign chord = alignLegsToHoles(collectLegs(slices, maxHoleRadius, true, false), holes);
    // 择优序：① 本轮认出的脚有没有全部落进孔（自证完整，按候选质量而非门后结果——
    // 被门打回的那轮不代表没认出图案，4 脚 10 孔的实心轮 4/4 全进却被孔数门
    // 拒回 δ=0，若按门后覆盖比较，弦轮 6/32 会“显得更好”而绕过门）；② 候选匹配对数；
    // ③ 轴心真重合的对数；④ 平移更小；⑤ 脚柱数（诊断更实）。全平取实心轮。
    const auto complete = [](const AltiumXYAlign& a) { return a.legsTotal > 0 && a.bestPairs == a.legsTotal; };
    const auto better = [&](const AltiumXYAlign& a, const AltiumXYAlign& b) {
        const bool ca = complete(a);
        const bool cb = complete(b);
        if (ca != cb) {
            return ca;
        }
        if (a.bestPairs != b.bestPairs) {
            return a.bestPairs > b.bestPairs;
        }
        if (a.bestTight != b.bestTight) {
            return a.bestTight > b.bestTight;
        }
        const double na = std::hypot(a.delta.x(), a.delta.y());
        const double nb = std::hypot(b.delta.x(), b.delta.y());
        if (std::abs(na - nb) > 1e-9) {
            return na < nb;
        }
        return a.legsTotal > b.legsTotal;
    };
    const bool useChords = better(chord, solid);
    AltiumXYAlign chosen = useChords ? chord : solid;
    chosen.chordRound = useChords;  // 报告消费方需要知道脚柱数是否来自弦轮（虚高可能）。

    // 调试明细按选中的那一轮重算一遍（两轮都打会翻倍且互相矛盾）。
    if (debug) {
        collectLegs(slices, maxHoleRadius, useChords, true);
    }
    return chosen;
}

/**
 * @brief 检查当前和其他轴向姿态下的表贴端子接触。
 * @param vertices STEP 模型顶点。
 * @param frame 模型坐标到渲染平面的旋转。
 * @param modelXyMm 模型在渲染平面的平移量。
 * @param pads 板上焊盘的几何信息。
 * @return 当前接触状态及可用的替代姿态统计。
 */
AltiumSmdTerminalCheck AltiumStepSeating::checkSmdTerminals(const std::vector<AltiumStepPoint>& vertices,
                                                            const AltiumModelFrame& frame,
                                                            const QPointF& modelXyMm,
                                                            const std::vector<AltiumSmdPadRect>& pads) {
    AltiumSmdTerminalCheck result;
    result.padsTotal = pads.size();
    if (pads.empty() || vertices.empty()) {
        result.skipped = true;
        return result;
    }
    double zMin = std::numeric_limits<double>::max();
    for (const AltiumStepPoint& vertex : vertices) {
        zMin = std::min(zMin, vertex.z);
    }
    std::vector<AltiumStepPoint> band;
    for (const AltiumStepPoint& vertex : vertices) {
        if (vertex.z <= zMin + 0.05) {
            band.push_back(vertex);
        }
    }
    // 接触带太稀疏（球栅切点、退化底面采样）就没有可信的端子足迹可言。
    if (band.size() < std::max<std::size_t>(4, pads.size())) {
        result.skipped = true;
        return result;
    }
    constexpr double padTouchToleranceMm = 0.15;  // 与脚轴噪声容差同一档。
    const auto touched = [&](double deltaDeg) {
        const double rad = deltaDeg * kPi / 180.0;
        const double cs = std::cos(rad);
        const double sn = std::sin(rad);
        std::size_t hit = 0;
        for (const AltiumSmdPadRect& pad : pads) {
            const double prot = -pad.rotDeg * kPi / 180.0;
            const double pc = std::cos(prot);
            const double ps = std::sin(prot);
            bool any = false;
            for (const AltiumStepPoint& vertex : band) {
                // ΔROTZ 作用在 STEP 平面（rx=ry=0 时与 Altium 先转 Z 再投影
                // 严格等价；镜像框架下语义本就随作者约定漂移）。
                const QPointF rotated(vertex.x * cs - vertex.y * sn, vertex.x * sn + vertex.y * cs);
                const QPointF r = frame.toRender(rotated) + modelXyMm;
                const QPointF d = r - pad.center;
                if (pad.round) {
                    if (std::hypot(d.x(), d.y()) <= pad.halfX + padTouchToleranceMm) {
                        any = true;
                        break;
                    }
                } else {
                    const QPointF local(d.x() * pc - d.y() * ps, d.x() * ps + d.y() * pc);
                    if (std::abs(local.x()) <= pad.halfX + padTouchToleranceMm &&
                        std::abs(local.y()) <= pad.halfY + padTouchToleranceMm) {
                        any = true;
                        break;
                    }
                }
            }
            if (any) {
                ++hit;
            }
        }
        return hit;
    };
    result.padsTouched = touched(0.0);
    for (const int deg : {90, 180, 270}) {
        const std::size_t alt = touched(static_cast<double>(deg));
        if (alt > result.altTouched) {
            result.altTouched = alt;
            result.altDeg = deg;
            result.altVariants = 1;
        } else if (alt == result.altTouched && alt > 0) {
            ++result.altVariants;
        }
    }
    if (result.altTouched <= result.padsTouched) {
        // 替代朝毫不更好：不存在“换个朝向就对上了”的解释。
        result.altDeg = 0;
        result.altTouched = result.padsTouched;
        result.altVariants = 0;
    }
    return result;
}

}  // namespace EasyKiConverter
