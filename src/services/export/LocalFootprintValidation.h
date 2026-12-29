#pragma once

#include "ExportProgress.h"
#include "core/altium/utils/AltiumModelPlacement.h"
#include "core/ir/FootprintIR.h"

namespace EasyKiConverter {

/**
 * @brief 检查本地封装在目标库中无法保留的钻孔制造属性。
 * @param footprint 已完成来源格式解析的封装。
 * @param target 实际选中的目标格式。
 * @param embedStep 当前任务是否需要嵌入模型。
 * @return 首个无法表达的焊盘和原因，空串表示未发现冲突。
 */
inline QString localFootprintConflict(const IR::FootprintComponentIR& footprint,
                                      TargetEdaFormat target,
                                      bool embedStep) {
    if (target == TargetEdaFormat::Altium && embedStep) {
        const auto conflict = altiumPlacementConflict(footprint);  ///< 与底层模型写入器采用相同的限制。
        if (!conflict.isEmpty())
            return conflict;
    }
    if (target != TargetEdaFormat::KiCad) {
        if (footprint.margins.specified())
            return QStringLiteral("目标格式无法保留封装 %1 的默认阻焊或钢网开窗参数").arg(footprint.name);
        const auto hasCopperStyle = [](const auto& shapes) {  // 其他写入器不能同时承诺闭合铜形、填充及线宽。
            for (const auto& shape : shapes) {
                if (shape.filled.has_value() &&
                    (shape.layer == IR::LayerType::TopCopper || shape.layer == IR::LayerType::BottomCopper))
                    return true;
            }
            return false;
        };
        if (hasCopperStyle(footprint.rectangles) || hasCopperStyle(footprint.circles) ||
            hasCopperStyle(footprint.regions))
            return QStringLiteral("目标格式无法保留封装 %1 的铜层填充和描边").arg(footprint.name);
    }
    for (const auto& pad : footprint.pads) {  // 必须保留孔相对铜形的局部几何关系。
        if (target != TargetEdaFormat::KiCad && pad.margins.specified())
            return QStringLiteral("目标格式无法保留封装 %1 焊盘 %2 的阻焊或钢网开窗参数")
                .arg(footprint.name, pad.number);
        if (target != TargetEdaFormat::KiCad && pad.localGeometry && pad.shape == IR::PadShape::Polygon)
            return QStringLiteral("目标格式无法同时保留封装 %1 焊盘 %2 的多边形、描边及锚点铜形")
                .arg(footprint.name, pad.number);
        if (!pad.isThroughHole())
            continue;
        QString reason;  ///< 不允许以生成不同制造数据为代价继续写入。
        if (target != TargetEdaFormat::KiCad && !pad.copperOffset.isNull())
            reason = QStringLiteral("铜形偏移");
        else if (target != TargetEdaFormat::KiCad && target != TargetEdaFormat::Altium &&
                 // CADSTAR 已回读验证长圆焊盘的双轴记录，其余形状保持拒绝策略。
                 !(target == TargetEdaFormat::Cadstar && pad.shape == IR::PadShape::Oval) &&
                 (pad.drillAxis == IR::DrillAxis::LocalX || pad.drillAxis == IR::DrillAxis::LocalY))
            reason = QStringLiteral("槽孔局部轴向");
        else if (!pad.isPlated && (target == TargetEdaFormat::Cadstar || target == TargetEdaFormat::Eagle ||
                                   target == TargetEdaFormat::LibrePcb))
            reason = QStringLiteral("非镀通孔属性");
        if (!reason.isEmpty())
            return QStringLiteral("目标格式无法保留封装 %1 焊盘 %2 的%3").arg(footprint.name, pad.number, reason);
    }
    return {};
}

}  // namespace EasyKiConverter
