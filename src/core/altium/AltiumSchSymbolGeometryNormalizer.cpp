#include "AltiumSchSymbolGeometryNormalizer.h"

#include "utils/AltiumSymbolConversionUtils.h"

#include <QPointF>

#include <algorithm>
#include <climits>
#include <cmath>
#include <numeric>
#include <optional>

namespace EasyKiConverter {

namespace {

/**
 * @brief 计算引脚的外部连接端。
 * @details Altium 的引脚位置是主体端，连接端沿引脚方向偏移引脚长度。
 * @param pin 待计算的 Altium 引脚。
 * @return 引脚外部连接端坐标。
 */
QPointF computePinConnectionPoint(const AltiumSchPin& pin) {
    // 根据引脚朝向从主体端计算外部连接端。
    switch (pin.orientation) {
        case AltiumModels::PinOrientation::Right:
            return QPointF(pin.locationX + pin.length, pin.locationY);
        case AltiumModels::PinOrientation::Left:
            return QPointF(pin.locationX - pin.length, pin.locationY);
        case AltiumModels::PinOrientation::Up:
            return QPointF(pin.locationX, pin.locationY + pin.length);
        case AltiumModels::PinOrientation::Down:
            return QPointF(pin.locationX, pin.locationY - pin.length);
    }
    return QPointF(pin.locationX, pin.locationY);
}

/**
 * @brief 对称四舍五入到 DXP（10 mil）粒度，与写入器的存储精度一致。
 * @param value 原始坐标。
 * @return DXP 值（单位：10 mil）。
 */
int toStoredDxp(int value) {
    if (value >= 0)
        return (value + 50000) / 100000;
    return (value - 50000) / 100000;
}

/**
 * @brief 将坐标量化到 Altium SchLib 的 10 mil 吸附网格。
 * @param value 待量化的原始坐标。
 * @return 吸附到 10 mil 网格后的坐标。
 */
int quantizeToSnapGrid(int value) {
    constexpr int kSnapGrid = 100000;  // Altium SchLib 的 10 mil 网格单位。
    if (value >= 0)
        return ((value + kSnapGrid / 2) / kSnapGrid) * kSnapGrid;
    return ((value - kSnapGrid / 2) / kSnapGrid) * kSnapGrid;
}

/**
 * @brief 将单个引脚连接端吸附到网格并反推主体端位置。
 * @param pin 待调整的 Altium 引脚。
 */
void quantizePinConnectionPoint(AltiumSchPin& pin) {
    const QPointF connection = computePinConnectionPoint(pin);  // 当前引脚的未量化连接端。
    const int quantizedConnectionX = quantizeToSnapGrid(static_cast<int>(connection.x()));  // 量化后的连接端 X 坐标。
    const int quantizedConnectionY = quantizeToSnapGrid(static_cast<int>(connection.y()));  // 量化后的连接端 Y 坐标。
    // 反向计算主体端，确保吸附只改变连接端位置而不改变引脚长度。
    switch (pin.orientation) {
        case AltiumModels::PinOrientation::Right:
            pin.locationX = quantizedConnectionX - pin.length;
            pin.locationY = quantizedConnectionY;
            break;
        case AltiumModels::PinOrientation::Left:
            pin.locationX = quantizedConnectionX + pin.length;
            pin.locationY = quantizedConnectionY;
            break;
        case AltiumModels::PinOrientation::Up:
            pin.locationX = quantizedConnectionX;
            pin.locationY = quantizedConnectionY - pin.length;
            break;
        case AltiumModels::PinOrientation::Down:
            pin.locationX = quantizedConnectionX;
            pin.locationY = quantizedConnectionY + pin.length;
            break;
    }
}

/**
 * @brief 计算当前部件同侧引脚的自适应间距。
 * @details 引脚较多时优先使用 50/75 mil；如果引脚文字高度更大，则按文字安全间距扩展。
 * @param component 待布局的 Altium 符号组件。
 * @param ownerPartId 当前部件编号。
 * @return 同侧引脚使用的原始坐标间距。
 */
int adaptivePinSpacing(const AltiumSchComponent& component, int ownerPartId) {
    constexpr int kCompactPinSpacing = 500000;  // 高密度部件的 50 mil 基础间距。
    constexpr int kMediumPinSpacing = 750000;  // 中等密度部件的 75 mil 基础间距。
    constexpr int kDefaultPinSpacing = 1000000;  // 普通部件的 100 mil 基础间距。
    constexpr int kHighDensityThreshold = 32;  // 进入高密度间距策略的单侧引脚数量。
    constexpr int kMediumDensityThreshold = 16;  // 进入中等密度间距策略的单侧引脚数量。
    constexpr int kTextClearance = 100000;  // 相邻引脚文字之间保留的 10 mil 安全间距。
    constexpr double kDefaultFontSizeMm = 1.27;  // 无效字号使用的 50 mil 默认字号。

    int sideCounts[4] = {0, 0, 0, 0};  // 当前部件四个方向的引脚数量。
    for (const AltiumSchPin& pin : component.pins) {
        if (pin.ownerPartId != ownerPartId)
            continue;
        const int side = static_cast<int>(pin.orientation);  // 当前引脚的方向编号。
        if (side >= 0 && side < 4)
            ++sideCounts[side];
    }
    const int maxSideCount =
        qMax(qMax(sideCounts[0], sideCounts[1]), qMax(sideCounts[2], sideCounts[3]));  // 单侧最大引脚数。
    // spacing：当前部件根据引脚密度计算出的规范化间距。
    int spacing = maxSideCount >= kHighDensityThreshold
                      ? kCompactPinSpacing
                      : (maxSideCount >= kMediumDensityThreshold ? kMediumPinSpacing
                                                                 : kDefaultPinSpacing);  // 当前部件的规范化引脚间距。

    int maximumTextHeight = 0;  // 当前部件引脚文字的最大估算高度。
    for (const AltiumSchPin& pin : component.pins) {
        if (pin.ownerPartId == ownerPartId && !pin.isHidden &&
            ((pin.showName && !pin.name.trimmed().isEmpty()) ||
             (pin.showDesignator && !pin.designator.trimmed().isEmpty()))) {
            // 原生引脚文本没有独立图元，按默认 50 mil 字号预留高度。
            maximumTextHeight = qMax(maximumTextHeight, 500000);
        }
    }
    for (const AltiumSchText& text : component.texts) {
        if (!text.isPinLabel || text.sourcePinIndex < 0 || text.sourcePinIndex >= component.pins.size())
            continue;
        const AltiumSchPin& pin = component.pins.at(text.sourcePinIndex);  // 当前文字对应的引脚。
        if (pin.ownerPartId != ownerPartId || !text.isDisplayed || text.isHidden)
            continue;
        // fontSizeMm：当前引脚文字使用的有效字号。
        const double fontSizeMm = std::isfinite(text.fontSizeMm) && text.fontSizeMm > 0.0
                                      ? text.fontSizeMm
                                      : kDefaultFontSizeMm;  // 当前文字使用的有效字号。
        const int textHeight = static_cast<int>(std::ceil(fontSizeMm / 0.0254 * 10000.0));  // 文字估算高度。
        maximumTextHeight = qMax(maximumTextHeight, textHeight);
    }
    if (maximumTextHeight > 0)
        spacing = qMax(spacing, quantizeToSnapGrid(maximumTextHeight + kTextClearance));
    return spacing;
}

/**
 * @brief 按引脚侧分组量化连接端。
 * @details 同侧连接端重合时沿切线方向逐格错开，避免多个引脚占用同一连接点。
 * @param pins 待量化的符号引脚列表。
 * @param ownerPartId 当前部件编号。
 * @param preferredCenterX 可选的垂直侧引脚切线中心。
 * @param preferredCenterY 可选的水平侧引脚切线中心。
 * @param pinSpacing 同侧引脚之间的原始坐标间距。
 */
void quantizePinConnectionGroups(QList<AltiumSchPin>& pins,
                                 int ownerPartId,
                                 std::optional<int> preferredCenterX = std::nullopt,
                                 std::optional<int> preferredCenterY = std::nullopt,
                                 int pinSpacing = 1000000) {
    for (int side = 0; side < 4; ++side) {
        QList<int> indices;  // 当前方向对应的引脚索引。
        // 判断当前引脚组是否沿水平方向排列。
        const bool horizontal = side == static_cast<int>(AltiumModels::PinOrientation::Right) ||
                                side == static_cast<int>(AltiumModels::PinOrientation::Left);
        for (int i = 0; i < pins.size(); ++i) {
            if (pins[i].ownerPartId == ownerPartId && static_cast<int>(pins[i].orientation) == side)
                indices.append(i);
        }
        std::sort(indices.begin(), indices.end(), [&](int lhs, int rhs) {
            const QPointF left = computePinConnectionPoint(pins[lhs]);  // 左侧排序元素的连接端。
            const QPointF right = computePinConnectionPoint(pins[rhs]);  // 右侧排序元素的连接端。
            return horizontal ? (left.y() < right.y()) : (left.x() < right.x());
        });

        QList<int> tangents;  // 当前侧引脚连接端的量化切线坐标。
        for (int index : indices) {
            quantizePinConnectionPoint(pins[index]);
            const QPointF connection = computePinConnectionPoint(pins[index]);  // 当前引脚的连接端。
            tangents.append(horizontal ? static_cast<int>(connection.y()) : static_cast<int>(connection.x()));
        }
        if (tangents.isEmpty())
            continue;

        // 以原始连接端或调用方指定的主体中心为基准扩展间距，避免只向一侧推移。
        const int originalCenter =
            std::accumulate(tangents.cbegin(), tangents.cend(), 0LL) / static_cast<long long>(tangents.size());
        const std::optional<int>& preferredCenter =
            horizontal ? preferredCenterY : preferredCenterX;  // 当前侧的首选中心。
        const int tangentCenter = preferredCenter.value_or(originalCenter);  // 当前侧引脚的规范化切线中心。
        // firstTangent：当前引脚组按规范间距排列后的首个切线坐标。
        const int firstTangent = quantizeToSnapGrid(static_cast<int>(
            tangentCenter - static_cast<long long>(pinSpacing) * (tangents.size() - 1) / 2));  // 当前组的首个切线坐标。
        for (int order = 0; order < indices.size(); ++order) {
            const int tangent = firstTangent + order * pinSpacing;  // 当前引脚的规范化切线坐标。
            AltiumSchPin& pin = pins[indices.at(order)];  // 当前待布局的引脚。
            // 按引脚方向更新与主体平行的切线坐标。
            switch (pin.orientation) {
                case AltiumModels::PinOrientation::Right:
                case AltiumModels::PinOrientation::Left:
                    pin.locationY = tangent;
                    break;
                case AltiumModels::PinOrientation::Up:
                case AltiumModels::PinOrientation::Down:
                    pin.locationX = tangent;
                    break;
            }
        }
    }
}

/**
 * @brief 估算引脚名称在 SchLib 中占用的水平宽度。
 * @details 该估算用于确定主体最小宽度，避免长名称侵入符号中心；实际字体仍由 SchLib 字体表渲染。
 * @param text 待估算的引脚名称文本。
 * @return 估算后的原始坐标宽度。
 */
int estimatePinLabelWidth(const AltiumSchText& text) {
    constexpr double kDefaultFontSizeMm = 1.27;  // 未提供有效字号时使用的 50 mil 字号。
    constexpr double kAverageGlyphWidth = 0.58;  // 拉丁字符平均宽度占字号高度的比例。
    // fontSizeMm：用于估算引脚名称宽度的规范化字号。
    const double fontSizeMm = std::isfinite(text.fontSizeMm) && text.fontSizeMm > 0.0
                                  ? qMin(text.fontSizeMm, kDefaultFontSizeMm)
                                  : kDefaultFontSizeMm;  // 用于布局的规范化字号。
    const double widthMm = fontSizeMm * kAverageGlyphWidth * qMax(1, text.text.size());  // 估算的文本宽度。
    return static_cast<int>(std::ceil(widthMm / 0.0254 * 10000.0));
}

/**
 * @brief 根据引脚名称扩展矩形主体的水平边界。
 * @param component 待调整的 Altium 符号组件。
 * @param bodyMinX 主体原始最小 X 坐标。
 * @param bodyMaxX 主体原始最大 X 坐标。
 * @param requiredHalfWidth 引脚名称所需的主体半宽。
 * @param ownerPartId 当前部件编号。
 * @return 扩展后的主体边界。
 */
QPair<int, int> expandBodyForPinLabels(AltiumSchComponent& component,
                                       int bodyMinX,
                                       int bodyMaxX,
                                       int requiredHalfWidth,
                                       int ownerPartId) {
    const int centerX = (bodyMinX + bodyMaxX) / 2;  // 主体水平中心。
    const int currentHalfWidth = (bodyMaxX - bodyMinX) / 2;  // 当前主体半宽。
    if (requiredHalfWidth <= currentHalfWidth)
        return {bodyMinX, bodyMaxX};

    constexpr double kSnapGrid = 100000.0;  // 引脚连接端使用的 10 mil 网格。
    const int expandedMinX =
        static_cast<int>(std::floor((centerX - requiredHalfWidth) / kSnapGrid) * kSnapGrid);  // 向外吸附的左边界。
    const int expandedMaxX =
        static_cast<int>(std::ceil((centerX + requiredHalfWidth) / kSnapGrid) * kSnapGrid);  // 向外吸附的右边界。
    for (AltiumSchRectangle& rectangle : component.rectangles) {
        if (rectangle.ownerPartId != ownerPartId)
            continue;
        const int rectangleMinX = qMin(rectangle.locationX, rectangle.cornerX);  // 当前矩形最小 X 坐标。
        const int rectangleMaxX = qMax(rectangle.locationX, rectangle.cornerX);  // 当前矩形最大 X 坐标。
        if (rectangleMinX != bodyMinX && rectangleMaxX != bodyMaxX)
            continue;
        if (rectangle.locationX <= rectangle.cornerX) {
            if (rectangleMinX == bodyMinX)
                rectangle.locationX = expandedMinX;
            if (rectangleMaxX == bodyMaxX)
                rectangle.cornerX = expandedMaxX;
        } else {
            if (rectangleMinX == bodyMinX)
                rectangle.cornerX = expandedMinX;
            if (rectangleMaxX == bodyMaxX)
                rectangle.locationX = expandedMaxX;
        }
    }
    return {expandedMinX, expandedMaxX};
}

/**
 * @brief 根据当前部件的水平引脚范围调整主体的垂直边界。
 * @details 仅调整矩形和圆角矩形的外侧边界；其他图元会扩大保护范围，避免调整主体时裁剪有效几何。
 * @param component 待调整的 Altium 符号组件。
 * @param ownerPartId 当前部件编号。
 * @param bodyMinX 当前部件主体的最小 X 坐标。
 * @param bodyMinY 当前部件主体的最小 Y 坐标。
 * @param bodyMaxY 当前部件主体的最大 Y 坐标。
 * @param pinBodyMargin 引脚范围与主体边界之间的安全间距。
 * @return 调整后的主体垂直边界。
 */
QPair<int, int> fitBodyHeightToPins(AltiumSchComponent& component,
                                    int ownerPartId,
                                    int bodyMinX,
                                    int bodyMinY,
                                    int bodyMaxY,
                                    int pinBodyMargin) {
    QList<int> horizontalPinYs;  // 当前部件左右引脚的主体端纵坐标。
    for (const AltiumSchPin& pin : component.pins) {
        if (pin.ownerPartId != ownerPartId)
            continue;
        if (pin.orientation == AltiumModels::PinOrientation::Left ||
            pin.orientation == AltiumModels::PinOrientation::Right)
            horizontalPinYs.append(pin.locationY);
    }
    if (horizontalPinYs.isEmpty())
        return {bodyMinY, bodyMaxY};

    const int pinMinY = *std::min_element(horizontalPinYs.cbegin(), horizontalPinYs.cend());  // 引脚范围下边界。
    const int pinMaxY = *std::max_element(horizontalPinYs.cbegin(), horizontalPinYs.cend());  // 引脚范围上边界。
    int fittedMinY = pinMinY - pinBodyMargin;  // 按引脚范围计算的主体下边界。
    int fittedMaxY = pinMaxY + pinBodyMargin;  // 按引脚范围计算的主体上边界。

    // 非矩形图元属于不可裁剪的保护几何，主体边界必须覆盖它们。
    const auto includeProtectedY = [&fittedMinY, &fittedMaxY](int minY, int maxY) {
        fittedMinY = qMin(fittedMinY, minY);
        fittedMaxY = qMax(fittedMaxY, maxY);
    };
    const auto includeProtectedPoint = [&includeProtectedY](const QPointF& point) {
        const int y = static_cast<int>(std::lround(point.y()));  // 顶点已使用原始坐标单位。
        includeProtectedY(y, y);
    };
    const auto isPinOneMarker = [bodyMinX, bodyMaxY](const AltiumSchEllipse& ellipse) {
        constexpr int kMarkerRadiusLimit = 300000;  // Pin-1 小圆标记的最大 30 mil 半径。
        constexpr int kMarkerTolerance = 2000000;  // Pin-1 标记相对主体左上角允许的 200 mil 范围。
        return ellipse.radiusX <= kMarkerRadiusLimit && ellipse.radiusY <= kMarkerRadiusLimit &&
               ellipse.centerX <= bodyMinX + kMarkerTolerance && ellipse.centerY >= bodyMaxY - kMarkerTolerance;
    };
    for (const AltiumSchLine& line : component.lines) {
        if (line.ownerPartId == ownerPartId)
            includeProtectedY(qMin(line.locationY, line.cornerY), qMax(line.locationY, line.cornerY));
    }
    for (const AltiumSchArc& arc : component.arcs) {
        if (arc.ownerPartId == ownerPartId)
            includeProtectedY(arc.centerY - arc.radius, arc.centerY + arc.radius);
    }
    for (const AltiumSchEllipse& ellipse : component.ellipses) {
        if (ellipse.ownerPartId == ownerPartId && !isPinOneMarker(ellipse))
            includeProtectedY(ellipse.centerY - ellipse.radiusY, ellipse.centerY + ellipse.radiusY);
    }
    for (const AltiumSchPie& pie : component.pies) {
        if (pie.ownerPartId == ownerPartId)
            includeProtectedY(pie.centerY - pie.radius, pie.centerY + pie.radius);
    }
    for (const AltiumSchEllipticalArc& arc : component.ellipticalArcs) {
        if (arc.ownerPartId == ownerPartId)
            includeProtectedY(arc.centerY - arc.radiusY, arc.centerY + arc.radiusY);
    }
    for (const AltiumSchPolygon& polygon : component.polygons) {
        if (polygon.ownerPartId != ownerPartId)
            continue;
        for (const QPointF& point : polygon.vertices)
            includeProtectedPoint(point);
    }
    for (const AltiumSchPolyline& polyline : component.polylines) {
        if (polyline.ownerPartId != ownerPartId)
            continue;
        for (const QPointF& point : polyline.vertices)
            includeProtectedPoint(point);
    }
    for (const AltiumSchPath& path : component.paths) {
        if (path.ownerPartId != ownerPartId)
            continue;
        for (const QPointF& point : path.vertices)
            includeProtectedPoint(point);
    }
    for (const AltiumSchBezier& bezier : component.beziers) {
        if (bezier.ownerPartId != ownerPartId)
            continue;
        for (const QPointF& point : bezier.controlPoints)
            includeProtectedPoint(point);
    }
    for (const AltiumSchIeee& ieee : component.ieeeSymbols) {
        if (ieee.ownerPartId == ownerPartId)
            includeProtectedY(ieee.locationY, ieee.locationY);
    }
    for (const AltiumSchTextFrame& frame : component.textFrames) {
        if (frame.ownerPartId == ownerPartId)
            includeProtectedY(qMin(frame.locationY, frame.cornerY), qMax(frame.locationY, frame.cornerY));
    }
    for (const AltiumSchImage& image : component.images) {
        if (image.ownerPartId == ownerPartId)
            includeProtectedY(qMin(image.locationY, image.cornerY), qMax(image.locationY, image.cornerY));
    }

    if (fittedMinY < fittedMaxY) {
        for (AltiumSchRectangle& rectangle : component.rectangles) {
            if (rectangle.ownerPartId != ownerPartId)
                continue;
            const int rectangleMinY = qMin(rectangle.locationY, rectangle.cornerY);  // 当前矩形下边界。
            const int rectangleMaxY = qMax(rectangle.locationY, rectangle.cornerY);  // 当前矩形上边界。
            if (rectangleMinY != bodyMinY && rectangleMaxY != bodyMaxY)
                continue;
            if (rectangle.locationY <= rectangle.cornerY) {
                if (rectangleMinY == bodyMinY)
                    rectangle.locationY = fittedMinY;
                if (rectangleMaxY == bodyMaxY)
                    rectangle.cornerY = fittedMaxY;
            } else {
                if (rectangleMinY == bodyMinY)
                    rectangle.cornerY = fittedMinY;
                if (rectangleMaxY == bodyMaxY)
                    rectangle.locationY = fittedMaxY;
            }
        }
        for (AltiumSchRoundRectangle& rectangle : component.roundRectangles) {
            if (rectangle.ownerPartId != ownerPartId)
                continue;
            const int rectangleMinY = qMin(rectangle.locationY, rectangle.cornerY);  // 当前圆角矩形下边界。
            const int rectangleMaxY = qMax(rectangle.locationY, rectangle.cornerY);  // 当前圆角矩形上边界。
            if (rectangleMinY != bodyMinY && rectangleMaxY != bodyMaxY)
                continue;
            if (rectangle.locationY <= rectangle.cornerY) {
                if (rectangleMinY == bodyMinY)
                    rectangle.locationY = fittedMinY;
                if (rectangleMaxY == bodyMaxY)
                    rectangle.cornerY = fittedMaxY;
            } else {
                if (rectangleMinY == bodyMinY)
                    rectangle.cornerY = fittedMinY;
                if (rectangleMaxY == bodyMaxY)
                    rectangle.locationY = fittedMaxY;
            }
        }
        return {fittedMinY, fittedMaxY};
    }
    return {bodyMinY, bodyMaxY};
}

/**
 * @brief 求使最多连接端精确落在 100 mil 网格上的统一平移量。
 * @details DXP 记录按 10 mil 粒度分别舍入锚点与长度，因此平移量也必须取
 *          10 mil 的整数倍；逐候选枚举 0..90 mil，统计精确命中网格的引脚数，
 *          平局时取首个候选（最小平移量）。
 * @param anchors 各引脚锚点在该轴上的坐标（原始单位）。
 * @param deltas 各引脚连接端相对锚点的带符号偏移（原始单位，垂直引脚为 0）。
 * @return 应施加的平移量；无引脚时返回 0。
 */
int bestGridShift(const QList<int>& anchors, const QList<int>& deltas) {
    constexpr int kGrid = 1000000;  // 100 mil 的原始单位。
    constexpr int kStep = 100000;  // 候选平移步长：10 mil。
    int bestShift = 0;  // 当前最优平移量。
    int bestHits = -1;  // 当前最优的网格命中数。
    for (int shift = 0; shift < kGrid; shift += kStep) {
        int hits = 0;  // 该候选平移下的网格命中引脚数。
        for (int i = 0; i < anchors.size(); ++i) {
            // 连接端 = 锚点 ± 长度（DXP），与写入器的独立舍入一致。
            const int tipDxp = toStoredDxp(anchors.at(i) - shift) + toStoredDxp(deltas.at(i));
            if ((tipDxp * 100000) % kGrid == 0)
                ++hits;
        }
        if (hits > bestHits) {
            bestHits = hits;
            bestShift = shift;
        }
    }
    return bestShift;
}

}  // namespace

/**
 * @brief 计算包围盒并平移所有符号图元。
 * @details 使用图形包围盒中心作为统一原点，同时保留引脚和文本的相对位置。
 *          随后统一平移以改善连接端网格对齐，并按部件调整矩形主体和引脚布局。
 * @param component 待归一化的 Altium 符号组件。
 */
void AltiumSchSymbolGeometryNormalizer::normalize(AltiumSchComponent& component) {
    constexpr int kMinimumPinLength = 100000;  // 引脚最短长度为 10 mil。
    for (AltiumSchPin& pin : component.pins) {
        // 有效长度保持原样，仅修复无法显示的短引脚。
        if (pin.length >= kMinimumPinLength)
            continue;
        const int adjustment = kMinimumPinLength - pin.length;  // 延长时保持外部连接端的位置。
        switch (pin.orientation) {
            case AltiumModels::PinOrientation::Right:
                pin.locationX -= adjustment;
                break;
            case AltiumModels::PinOrientation::Left:
                pin.locationX += adjustment;
                break;
            case AltiumModels::PinOrientation::Up:
                pin.locationY -= adjustment;
                break;
            case AltiumModels::PinOrientation::Down:
                pin.locationY += adjustment;
                break;
        }
        pin.length = kMinimumPinLength;
    }
    int minX = INT_MAX, minY = INT_MAX, maxX = INT_MIN, maxY = INT_MIN;  // 所有图元的原始包围盒边界。
    const auto include = [&](int x, int y) {
        minX = qMin(minX, x);
        minY = qMin(minY, y);
        maxX = qMax(maxX, x);
        maxY = qMax(maxY, y);
    };
    const auto includeSchematicPoint = [&include](const QPointF& point) {
        include(static_cast<int>(std::lround(point.x())), static_cast<int>(std::lround(point.y())));
    };
    for (const auto& pin : component.pins) {
        include(pin.locationX, pin.locationY);
        const QPointF connection = computePinConnectionPoint(pin);  // 当前引脚外部连接端。
        include(static_cast<int>(connection.x()), static_cast<int>(connection.y()));
    }
    for (const auto& rect : component.rectangles) {
        include(rect.locationX, rect.locationY);
        include(rect.cornerX, rect.cornerY);
    }
    for (const auto& rect : component.roundRectangles) {
        include(rect.locationX, rect.locationY);
        include(rect.cornerX, rect.cornerY);
    }
    for (const auto& line : component.lines) {
        include(line.locationX, line.locationY);
        include(line.cornerX, line.cornerY);
    }
    for (const auto& arc : component.arcs) {
        include(arc.centerX - arc.radius, arc.centerY - arc.radius);
        include(arc.centerX + arc.radius, arc.centerY + arc.radius);
    }
    for (const auto& ellipse : component.ellipses) {
        include(ellipse.centerX - ellipse.radiusX, ellipse.centerY - ellipse.radiusY);
        include(ellipse.centerX + ellipse.radiusX, ellipse.centerY + ellipse.radiusY);
    }
    for (const auto& pie : component.pies) {
        include(pie.centerX - pie.radius, pie.centerY - pie.radius);
        include(pie.centerX + pie.radius, pie.centerY + pie.radius);
    }
    for (const auto& arc : component.ellipticalArcs) {
        include(arc.centerX - arc.radiusX, arc.centerY - arc.radiusY);
        include(arc.centerX + arc.radiusX, arc.centerY + arc.radiusY);
    }
    for (const auto& polygon : component.polygons)
        for (const QPointF& point : polygon.vertices)
            includeSchematicPoint(point);
    for (const auto& polyline : component.polylines)
        for (const QPointF& point : polyline.vertices)
            includeSchematicPoint(point);
    for (const auto& path : component.paths)
        for (const QPointF& point : path.vertices)
            includeSchematicPoint(point);
    for (const auto& bezier : component.beziers)
        for (const QPointF& point : bezier.controlPoints)
            includeSchematicPoint(point);
    for (const auto& ieee : component.ieeeSymbols)
        include(ieee.locationX, ieee.locationY);
    for (const auto& text : component.texts)
        include(text.locationX, text.locationY);
    for (const auto& frame : component.textFrames) {
        include(frame.locationX, frame.locationY);
        include(frame.cornerX, frame.cornerY);
    }
    for (const auto& image : component.images) {
        include(image.locationX, image.locationY);
        include(image.cornerX, image.cornerY);
    }
    for (const auto& parameter : component.parameters) {
        if (parameter.locationX != 0 || parameter.locationY != 0)
            include(parameter.locationX, parameter.locationY);
    }
    if (minX == INT_MAX)
        return;

    // 统一平移量：取包围盒中心并吸附到导出坐标网格（10 mil = 100000 原始单位）。
    // 平移量若非网格整数倍，所有顶点会带上 .5 网格小数；浮点误差会让相邻顶点
    // 舍入方向不一致，微小三角形（如 LED 箭头尖端）会被扭曲成不规则形状。
    const int offsetX = static_cast<int>(std::lround((minX + maxX) / 200000.0)) * 100000;  // X 方向原点偏移。
    int offsetY = static_cast<int>(std::lround((minY + maxY) / 200000.0)) * 100000;  // Y 方向原点偏移。

    // 对整个符号施加同一平移向量，所有图元的相对几何保持不变。
    const auto translateAll = [&](int dx, int dy) {
        for (auto& pin : component.pins) {
            pin.locationX -= dx;
            pin.locationY -= dy;
        }
        for (auto& rect : component.rectangles) {
            rect.locationX -= dx;
            rect.locationY -= dy;
            rect.cornerX -= dx;
            rect.cornerY -= dy;
        }
        for (auto& rect : component.roundRectangles) {
            rect.locationX -= dx;
            rect.locationY -= dy;
            rect.cornerX -= dx;
            rect.cornerY -= dy;
        }
        for (auto& line : component.lines) {
            line.locationX -= dx;
            line.locationY -= dy;
            line.cornerX -= dx;
            line.cornerY -= dy;
        }
        for (auto& arc : component.arcs) {
            arc.centerX -= dx;
            arc.centerY -= dy;
        }
        for (auto& ellipse : component.ellipses) {
            ellipse.centerX -= dx;
            ellipse.centerY -= dy;
        }
        for (auto& pie : component.pies) {
            pie.centerX -= dx;
            pie.centerY -= dy;
        }
        for (auto& arc : component.ellipticalArcs) {
            arc.centerX -= dx;
            arc.centerY -= dy;
        }
        for (auto& polygon : component.polygons)
            for (QPointF& point : polygon.vertices)
                point = QPointF(point.x() - dx, point.y() - dy);
        for (auto& polyline : component.polylines)
            for (QPointF& point : polyline.vertices)
                point = QPointF(point.x() - dx, point.y() - dy);
        for (auto& path : component.paths)
            for (QPointF& point : path.vertices)
                point = QPointF(point.x() - dx, point.y() - dy);
        for (auto& bezier : component.beziers)
            for (QPointF& point : bezier.controlPoints)
                point = QPointF(point.x() - dx, point.y() - dy);
        for (auto& ieee : component.ieeeSymbols) {
            ieee.locationX -= dx;
            ieee.locationY -= dy;
        }
        for (auto& text : component.texts) {
            text.locationX -= dx;
            text.locationY -= dy;
        }
        for (auto& frame : component.textFrames) {
            frame.locationX -= dx;
            frame.locationY -= dy;
            frame.cornerX -= dx;
            frame.cornerY -= dy;
        }
        for (auto& image : component.images) {
            image.locationX -= dx;
            image.locationY -= dy;
            image.cornerX -= dx;
            image.cornerY -= dy;
        }
        for (auto& parameter : component.parameters) {
            parameter.locationX -= dx;
            parameter.locationY -= dy;
        }
    };
    translateAll(offsetX, offsetY);

    // 100 mil 全局网格对齐：逐候选平移量枚举，选择使最多连接端精确命中网格的平移。
    // DXP 记录按 10 mil 粒度分别舍入锚点和长度，平移量取 10 mil 整数倍保证坐标保持整数。
    QList<int> anchorX;  // 各引脚锚点 X 坐标。
    QList<int> anchorY;  // 各引脚锚点 Y 坐标。
    QList<int> deltaX;  // 各引脚连接端相对锚点的 X 偏移。
    QList<int> deltaY;  // 各引脚连接端相对锚点的 Y 偏移。
    for (const auto& pin : component.pins) {
        const QPointF connection = computePinConnectionPoint(pin);  // 当前引脚连接端。
        anchorX.append(pin.locationX);
        anchorY.append(pin.locationY);
        deltaX.append(static_cast<int>(connection.x()) - pin.locationX);
        deltaY.append(static_cast<int>(connection.y()) - pin.locationY);
    }
    translateAll(bestGridShift(anchorX, deltaX), bestGridShift(anchorY, deltaY));

    // 回退编号原先使用源引脚位置，必须在平移后同步到引脚主体端。
    for (AltiumSchText& text : component.texts) {
        if (!text.isFallbackPinNumber || text.sourcePinIndex < 0 || text.sourcePinIndex >= component.pins.size())
            continue;
        const AltiumSchPin& pin = component.pins.at(text.sourcePinIndex);  // 回退编号对应的规范化引脚。
        text.locationX = pin.locationX;
        text.locationY = pin.locationY;
    }

    // 汇总平移后的图形边界，文本和参数字段必须以此边界为基准布局。
    int graphicMinX = INT_MAX, graphicMinY = INT_MAX;  // 可见图形的最小边界。
    int graphicMaxX = INT_MIN, graphicMaxY = INT_MIN;  // 可见图形的最大边界。
    const auto includeGraphic = [&](int x, int y) {
        graphicMinX = qMin(graphicMinX, x);
        graphicMinY = qMin(graphicMinY, y);
        graphicMaxX = qMax(graphicMaxX, x);
        graphicMaxY = qMax(graphicMaxY, y);
    };
    const auto includeGraphicPoint = [&includeGraphic](const QPointF& point) {
        includeGraphic(static_cast<int>(std::lround(point.x())), static_cast<int>(std::lround(point.y())));
    };
    for (const auto& rect : component.rectangles) {
        includeGraphic(qMin(rect.locationX, rect.cornerX), qMin(rect.locationY, rect.cornerY));
        includeGraphic(qMax(rect.locationX, rect.cornerX), qMax(rect.locationY, rect.cornerY));
    }
    for (const auto& rect : component.roundRectangles) {
        includeGraphic(qMin(rect.locationX, rect.cornerX), qMin(rect.locationY, rect.cornerY));
        includeGraphic(qMax(rect.locationX, rect.cornerX), qMax(rect.locationY, rect.cornerY));
    }
    for (const auto& line : component.lines) {
        includeGraphic(qMin(line.locationX, line.cornerX), qMin(line.locationY, line.cornerY));
        includeGraphic(qMax(line.locationX, line.cornerX), qMax(line.locationY, line.cornerY));
    }
    for (const auto& arc : component.arcs) {
        includeGraphic(arc.centerX - arc.radius, arc.centerY - arc.radius);
        includeGraphic(arc.centerX + arc.radius, arc.centerY + arc.radius);
    }
    for (const auto& ellipse : component.ellipses) {
        includeGraphic(ellipse.centerX - ellipse.radiusX, ellipse.centerY - ellipse.radiusY);
        includeGraphic(ellipse.centerX + ellipse.radiusX, ellipse.centerY + ellipse.radiusY);
    }
    for (const auto& pie : component.pies) {
        includeGraphic(pie.centerX - pie.radius, pie.centerY - pie.radius);
        includeGraphic(pie.centerX + pie.radius, pie.centerY + pie.radius);
    }
    for (const auto& arc : component.ellipticalArcs) {
        includeGraphic(arc.centerX - arc.radiusX, arc.centerY - arc.radiusY);
        includeGraphic(arc.centerX + arc.radiusX, arc.centerY + arc.radiusY);
    }
    for (const auto& polygon : component.polygons)
        for (const QPointF& point : polygon.vertices)
            includeGraphicPoint(point);
    for (const auto& polyline : component.polylines)
        for (const QPointF& point : polyline.vertices)
            includeGraphicPoint(point);
    for (const auto& path : component.paths)
        for (const QPointF& point : path.vertices)
            includeGraphicPoint(point);
    for (const auto& bezier : component.beziers)
        for (const QPointF& point : bezier.controlPoints)
            includeGraphicPoint(point);
    for (const auto& ieee : component.ieeeSymbols)
        includeGraphic(ieee.locationX, ieee.locationY);
    for (const auto& image : component.images) {
        includeGraphic(qMin(image.locationX, image.cornerX), qMin(image.locationY, image.cornerY));
        includeGraphic(qMax(image.locationX, image.cornerX), qMax(image.locationY, image.cornerY));
    }
    if (graphicMinX == INT_MAX) {
        // 没有独立图形时，以引脚范围作为最后的安全锚点，避免文本落在未定义位置。
        for (const auto& pin : component.pins) {
            includeGraphic(pin.locationX, pin.locationY);
            const QPointF connection = computePinConnectionPoint(pin);  // 无图形时使用的引脚连接端。
            includeGraphic(static_cast<int>(connection.x()), static_cast<int>(connection.y()));
        }
    }

    // 将每个部件的引脚主体端投影到本部件主体边界，避免部件之间互相扩大边界。
    const auto normalizePartBody = [&](int ownerPartId) {
        int bodyMinX = INT_MAX, bodyMinY = INT_MAX;  // 当前部件主体的最小边界。
        int bodyMaxX = INT_MIN, bodyMaxY = INT_MIN;  // 当前部件主体的最大边界。
        for (const auto& rect : component.rectangles) {
            if (rect.ownerPartId != ownerPartId)
                continue;
            bodyMinX = qMin(bodyMinX, qMin(rect.locationX, rect.cornerX));
            bodyMinY = qMin(bodyMinY, qMin(rect.locationY, rect.cornerY));
            bodyMaxX = qMax(bodyMaxX, qMax(rect.locationX, rect.cornerX));
            bodyMaxY = qMax(bodyMaxY, qMax(rect.locationY, rect.cornerY));
        }
        for (const auto& rect : component.roundRectangles) {
            if (rect.ownerPartId != ownerPartId)
                continue;
            bodyMinX = qMin(bodyMinX, qMin(rect.locationX, rect.cornerX));
            bodyMinY = qMin(bodyMinY, qMin(rect.locationY, rect.cornerY));
            bodyMaxX = qMax(bodyMaxX, qMax(rect.locationX, rect.cornerX));
            bodyMaxY = qMax(bodyMaxY, qMax(rect.locationY, rect.cornerY));
        }
        if (bodyMinX == INT_MAX)
            return;

        constexpr int kPinTextGap = 200000;  // 引脚主体端与名称之间的 20 mil 间距。
        constexpr int kCenterTextGap = 200000;  // 左右名称列与主体中心之间的 20 mil 间距。
        int longestPinLabelWidth = 0;  // 当前部件中最长引脚名称的估算宽度。
        for (const AltiumSchPin& pin : component.pins) {
            if (pin.ownerPartId != ownerPartId || pin.isHidden || !pin.showName || pin.name.trimmed().isEmpty() ||
                (pin.orientation != AltiumModels::PinOrientation::Left &&
                 pin.orientation != AltiumModels::PinOrientation::Right))
                continue;
            AltiumSchText label;  // 用默认字号估算原生引脚名称宽度。
            label.text = pin.name;
            longestPinLabelWidth = qMax(longestPinLabelWidth, estimatePinLabelWidth(label));
        }
        for (const AltiumSchText& text : component.texts) {
            if (!text.isPinLabel || text.isPinNumber || text.sourcePinIndex < 0 ||
                text.sourcePinIndex >= component.pins.size())
                continue;
            const AltiumSchPin& pin = component.pins.at(text.sourcePinIndex);  // 当前名称对应的引脚。
            if (pin.ownerPartId != ownerPartId)
                continue;
            if (pin.orientation == AltiumModels::PinOrientation::Left ||
                pin.orientation == AltiumModels::PinOrientation::Right)
                longestPinLabelWidth = qMax(longestPinLabelWidth, estimatePinLabelWidth(text));
        }
        if (longestPinLabelWidth > 0) {
            const int requiredHalfWidth =
                longestPinLabelWidth + kPinTextGap + kCenterTextGap;  // 主体为引脚文字预留的半宽。
            const QPair<int, int> expandedBounds =
                expandBodyForPinLabels(component, bodyMinX, bodyMaxX, requiredHalfWidth, ownerPartId);
            bodyMinX = expandedBounds.first;
            bodyMaxX = expandedBounds.second;
        }
        const int pinSpacing = adaptivePinSpacing(component, ownerPartId);  // 当前部件的自适应引脚间距。
        // 先按最终引脚间距量化连接端，确保主体高度覆盖规范化后的完整引脚范围。
        quantizePinConnectionGroups(component.pins, ownerPartId, std::nullopt, std::nullopt, pinSpacing);
        const QPair<int, int> fittedYBounds =
            fitBodyHeightToPins(component, ownerPartId, bodyMinX, bodyMinY, bodyMaxY, qMax(750000, pinSpacing));
        bodyMinY = fittedYBounds.first;
        bodyMaxY = fittedYBounds.second;
        for (auto& pin : component.pins) {
            if (pin.ownerPartId != ownerPartId)
                continue;
            // 将引脚主体端投影到对应的矩形边界，保持引脚方向和主体连接一致。
            switch (pin.orientation) {
                case AltiumModels::PinOrientation::Right:
                    pin.locationX = bodyMaxX;
                    break;
                case AltiumModels::PinOrientation::Left:
                    pin.locationX = bodyMinX;
                    break;
                case AltiumModels::PinOrientation::Up:
                    pin.locationY = bodyMaxY;
                    break;
                case AltiumModels::PinOrientation::Down:
                    pin.locationY = bodyMinY;
                    break;
            }
        }
        // 投影主体端后以主体中心再次量化，使高引脚数部件在主体内保持上下平衡。
        quantizePinConnectionGroups(
            component.pins, ownerPartId, (bodyMinX + bodyMaxX) / 2, (bodyMinY + bodyMaxY) / 2, pinSpacing);
        // 重新覆盖居中后的引脚范围，避免最终量化把引脚推到主体边界之外。
        const QPair<int, int> finalFittedYBounds =
            fitBodyHeightToPins(component, ownerPartId, bodyMinX, bodyMinY, bodyMaxY, qMax(750000, pinSpacing));
        bodyMinY = finalFittedYBounds.first;
        bodyMaxY = finalFittedYBounds.second;
        for (AltiumSchPin& pin : component.pins) {
            if (pin.ownerPartId != ownerPartId)
                continue;
            // 主体重新收紧后再次投影垂直引脚，防止连接端随旧边界残留在主体内部或外部。
            if (pin.orientation == AltiumModels::PinOrientation::Up)
                pin.locationY = bodyMaxY;
            else if (pin.orientation == AltiumModels::PinOrientation::Down)
                pin.locationY = bodyMinY;
        }
        constexpr int kPinOneMarkerRadiusLimit = 300000;  // 识别 Pin-1 小圆标记的最大 30 mil 半径。
        constexpr int kPinOneMarkerTolerance = 2000000;  // Pin-1 标记相对主体左上角允许的 200 mil 范围。
        constexpr int kPinOneMarkerInset = 1250000;  // Pin-1 标记相对主体左上角的 125 mil 内缩，避开顶部引脚。
        for (AltiumSchEllipse& ellipse : component.ellipses) {
            if (ellipse.ownerPartId != ownerPartId || ellipse.radiusX > kPinOneMarkerRadiusLimit ||
                ellipse.radiusY > kPinOneMarkerRadiusLimit)
                continue;
            // nearTopLeft：判断小椭圆是否仍位于主体左上角附近。
            const bool nearTopLeft = ellipse.centerX <= bodyMinX + kPinOneMarkerTolerance &&
                                     ellipse.centerY >= bodyMaxY - kPinOneMarkerTolerance;  // 是否接近主体左上角。
            if (!nearTopLeft)
                continue;
            // 将 Pin-1 标记重新锚定到最终主体左上角，避免主体收紧后标记漂移。
            ellipse.centerX = bodyMinX + kPinOneMarkerInset;
            ellipse.centerY = bodyMaxY - kPinOneMarkerInset;
        }
        // 主体扩展后再次以最终主体中心量化，消除单侧保护几何造成的视觉偏移。
        quantizePinConnectionGroups(
            component.pins, ownerPartId, (bodyMinX + bodyMaxX) / 2, (bodyMinY + bodyMaxY) / 2, pinSpacing);
    };
    const int partCount = qMax(1, component.partCount);  // 当前符号的有效部件数量。
    normalizePartBody(-1);
    for (int part = 1; part <= partCount; ++part)
        normalizePartBody(part);

    // 位号只归属第一个部件，并固定放在第一个部件主体的左上方。
    int firstPartMinX = INT_MAX, firstPartMaxY = INT_MIN;  // 第一个部件主体的左边界和上边界。
    // ownerPartId：图元所属部件；location/corner：图元的两个边界坐标。
    const auto includeFirstPartBounds = [&](int ownerPartId, int locationX, int locationY, int cornerX, int cornerY) {
        if (ownerPartId != 1)
            return;
        firstPartMinX = qMin(firstPartMinX, qMin(locationX, cornerX));
        firstPartMaxY = qMax(firstPartMaxY, qMax(locationY, cornerY));
    };
    for (const AltiumSchRectangle& rectangle : component.rectangles)
        includeFirstPartBounds(
            rectangle.ownerPartId, rectangle.locationX, rectangle.locationY, rectangle.cornerX, rectangle.cornerY);
    for (const AltiumSchRoundRectangle& rectangle : component.roundRectangles)
        includeFirstPartBounds(
            rectangle.ownerPartId, rectangle.locationX, rectangle.locationY, rectangle.cornerX, rectangle.cornerY);
    if (firstPartMinX == INT_MAX) {
        // 没有主体图形时，以第一个部件的引脚范围作为位号锚点。
        for (const AltiumSchPin& pin : component.pins) {
            if (pin.ownerPartId != 1)
                continue;
            const QPointF connection = computePinConnectionPoint(pin);  // 当前引脚的外部连接端。
            firstPartMinX = qMin(firstPartMinX, qMin(pin.locationX, static_cast<int>(connection.x())));
            firstPartMaxY = qMax(firstPartMaxY, qMax(pin.locationY, static_cast<int>(connection.y())));
        }
    }
    if (firstPartMinX != INT_MAX) {
        constexpr int kDesignatorLeftInset = 500000;  // 位号相对主体左边界的 50 mil 内缩。
        constexpr int kDesignatorTopGap = 300000;  // 位号与主体上边界之间的 30 mil 间距。
        component.designatorLocationX = firstPartMinX + kDesignatorLeftInset;
        component.designatorLocationY = firstPartMaxY + kDesignatorTopGap;
        component.hasDesignatorLocation = true;
    }

    // 源符号可能同时包含值文本和由 SchLib 生成的 Comment 字段；相同内容只保留一份可见记录。
    const auto comparableCommentValue = [](const QString& value) {
        QString normalized = value.trimmed();  // 去除空白后的待比较文本。
        const int suffixStart = normalized.lastIndexOf(QChar('('));  // 末尾部件后缀的起始位置。
        const int suffixLength = normalized.size() - suffixStart - 2;  // 括号内后缀字符数量。
        if (suffixStart > 0 && normalized.endsWith(QChar(')')) && suffixLength == 1 &&
            normalized.at(suffixStart + 1).isLetter()) {
            normalized = normalized.left(suffixStart).trimmed();  // 忽略末尾的部件后缀，例如 "(A)" 或 " (A)"。
        }
        return normalized;
    };
    // generatedCommentValue：写入器将生成的 Comment 字段内容。
    QString generatedCommentValue = component.sourceMetadata.value(QStringLiteral("value")).trimmed();
    if (generatedCommentValue.isEmpty())
        generatedCommentValue = component.name.trimmed();
    generatedCommentValue = comparableCommentValue(generatedCommentValue);
    for (AltiumSchParameter& parameter : component.parameters) {
        if (parameter.isHidden || generatedCommentValue.isEmpty())
            continue;
        // 来源参数即使名称不是 Value/Comment，只要内容等于器件值也不能参与部件字段布局。
        if (comparableCommentValue(parameter.value) == generatedCommentValue) {
            parameter.isHidden = true;
        }
    }
    for (AltiumSchText& text : component.texts) {
        if (text.isPinLabel || !text.isDisplayed || text.isHidden || text.text.trimmed().isEmpty())
            continue;
        const QString textValue = comparableCommentValue(text.text);  // 当前源文本的规范化内容。
        // duplicatesComment：当前源文本是否与语义化 Comment 字段重复。
        bool duplicatesComment = !generatedCommentValue.isEmpty() && textValue == generatedCommentValue;
        for (const AltiumSchParameter& parameter : component.parameters) {
            // samePart：参数是否作用于当前文本所属的部件。
            const bool samePart = parameter.ownerPartId == -1 || parameter.ownerPartId == text.ownerPartId;
            if (samePart && parameter.name.compare(QStringLiteral("Comment"), Qt::CaseInsensitive) == 0 &&
                !parameter.isHidden && textValue == comparableCommentValue(parameter.value)) {
                duplicatesComment = true;
                break;
            }
        }
        if (duplicatesComment) {
            // 语义化 Comment 字段由写入器保留，隐藏重复的源文本图元。
            text.isDisplayed = false;
            text.isHidden = true;
        }
    }

    // 引脚文本必须在投影和连接点量化后重新布局，避免沿用源坐标造成文本与引脚分离。
    constexpr int kPinTextGap = 200000;  // 引脚主体端或连接端与文字之间的 20 mil 间距。
    constexpr double kPinLabelFontSizeMm = 1.27;  // 引脚名称和编号使用的最大 50 mil 字号。
    for (AltiumSchText& text : component.texts) {
        if (!text.isPinLabel || text.sourcePinIndex < 0 || text.sourcePinIndex >= component.pins.size())
            continue;
        const AltiumSchPin& pin = component.pins.at(text.sourcePinIndex);  // 当前文本对应的规范化引脚。
        if (!std::isfinite(text.fontSizeMm) || text.fontSizeMm <= 0.0 || text.fontSizeMm > kPinLabelFontSizeMm)
            text.fontSizeMm = kPinLabelFontSizeMm;
        const QPointF connection = computePinConnectionPoint(pin);  // 当前引脚的外部连接端。
        // 名称位于主体内侧，编号位于连接端外侧；两者均保持水平正向显示。
        switch (pin.orientation) {
            case AltiumModels::PinOrientation::Right:
                if (text.isPinNumber) {
                    text.locationX = static_cast<int>(connection.x()) + kPinTextGap;
                    text.anchor = QStringLiteral("start");
                } else {
                    text.locationX = pin.locationX - kPinTextGap;
                    text.anchor = QStringLiteral("end");
                }
                text.locationY = pin.locationY;
                break;
            case AltiumModels::PinOrientation::Left:
                if (text.isPinNumber) {
                    text.locationX = static_cast<int>(connection.x()) - kPinTextGap;
                    text.anchor = QStringLiteral("end");
                } else {
                    text.locationX = pin.locationX + kPinTextGap;
                    text.anchor = QStringLiteral("start");
                }
                text.locationY = pin.locationY;
                break;
            case AltiumModels::PinOrientation::Up:
                text.locationX = pin.locationX;
                text.locationY =
                    text.isPinNumber ? static_cast<int>(connection.y()) + kPinTextGap : pin.locationY - kPinTextGap;
                text.anchor = QStringLiteral("middle");
                break;
            case AltiumModels::PinOrientation::Down:
                text.locationX = pin.locationX;
                text.locationY =
                    text.isPinNumber ? static_cast<int>(connection.y()) - kPinTextGap : pin.locationY + kPinTextGap;
                text.anchor = QStringLiteral("middle");
                break;
        }
        text.orientation = 0;
    }

    // 普通可见文本和可见参数统一居中放到图形下方；引脚标签仍由其引脚位置控制。
    QList<int> visibleTextIndices;  // 可下置的普通可见文本索引。
    for (int i = 0; i < component.texts.size(); ++i) {
        if (!component.texts[i].isPinLabel && component.texts[i].isDisplayed && !component.texts[i].isHidden)
            visibleTextIndices.append(i);
    }
    QList<int> visibleParameterIndices;  // 可下置的可见参数索引。
    for (int i = 0; i < component.parameters.size(); ++i) {
        if (!component.parameters[i].isHidden)
            visibleParameterIndices.append(i);
    }
    if (graphicMinX == INT_MAX || (visibleTextIndices.isEmpty() && visibleParameterIndices.isEmpty()))
        return;
    const int centerX = (graphicMinX + graphicMaxX) / 2;  // 图形边界的水平中心。
    constexpr int kFieldGap = 300000;  // 图形底部与第一个文本字段之间的间距。
    constexpr int kFieldSpacing = 2000000;  // 文本字段之间的垂直间距。
    int nextY = graphicMinY - kFieldGap;  // 下置文本字段的起始 Y 坐标。
    for (int order = 0; order < visibleTextIndices.size(); ++order) {
        auto& text = component.texts[visibleTextIndices[order]];  // 当前待布局的普通文本。
        text.locationX = centerX;
        text.locationY = nextY - order * kFieldSpacing;
        text.orientation = 0;
    }
    for (int order = 0; order < visibleParameterIndices.size(); ++order) {
        auto& parameter = component.parameters[visibleParameterIndices[order]];  // 当前待布局的参数字段。
        parameter.locationX = centerX;
        parameter.locationY = nextY - (visibleTextIndices.size() + order) * kFieldSpacing;
        parameter.orientation = 0;
    }
}

}  // namespace EasyKiConverter
