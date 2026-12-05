#include "AltiumSchSymbolGeometryNormalizer.h"

#include "utils/AltiumSymbolConversionUtils.h"

#include <QPointF>

#include <algorithm>
#include <climits>
#include <cmath>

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
 *          随后按引脚连接端的网格余数对整个符号做一次统一平移，使电气连接点
 *          落在 100 mil 全局网格上；全程不修改任何图元形状（无 snapping）。
 * @param component 待归一化的 Altium 符号组件。
 */
void AltiumSchSymbolGeometryNormalizer::normalize(AltiumSchComponent& component) {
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
