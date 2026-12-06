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

        // 引脚连接端保持源绘制位置：不逐脚量化、不重排间距、不投影到主体边界。
        // 网格对齐已由前面的整体平移（bestGridShift）统一完成，相对布局保持不变；
        // 主体高度仍按引脚范围收紧，仅放大不缩小，避免长引脚悬空在主体之外。
        const QPair<int, int> fittedYBounds =
            fitBodyHeightToPins(component, ownerPartId, bodyMinX, bodyMinY, bodyMaxY, 1000000);
        bodyMinY = fittedYBounds.first;
        bodyMaxY = fittedYBounds.second;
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
