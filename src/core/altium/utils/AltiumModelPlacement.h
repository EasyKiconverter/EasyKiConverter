#pragma once

#include "core/ir/FootprintIR.h"

#include <cmath>
#include <limits>

namespace EasyKiConverter {

/**
 * @brief 检查用户要求嵌入的本地模型能否直接写入 PcbLib 元件体。
 * @param footprint 具有本地原点的源封装。
 * @return 无法安全表达的原因，可写入时为空。
 */
inline QString altiumPlacementConflict(const IR::FootprintComponentIR& footprint) {
    if (!footprint.preserveLogicalOrigin)
        return {};
    for (const auto& model : footprint.models3d) {  // 仅检查实际嵌入的 STEP 引用。
        if (!model.hasStepData())
            continue;
        if (model.scale.x != 1 || model.scale.y != 1 || model.scale.z != 1)
            return QStringLiteral("Altium 封装 %1 的 STEP 模型 %2 不支持非单位缩放").arg(footprint.name, model.name());
        const auto offset = model.translation();  ///< 本地模型毫米偏移。
        constexpr double limit = std::numeric_limits<qint32>::max() * 0.0254 / 10000.0;  ///< 原生有符号坐标上限。
        for (double value : {offset.x, offset.y, offset.z}) {  // 超出范围时禁止钳制导致模型错位。
            if (!std::isfinite(value) || std::abs(value) > limit)
                return QStringLiteral("Altium 封装 %1 的模型 %2 位置超出范围").arg(footprint.name, model.name());
        }
    }
    return {};
}

}  // namespace EasyKiConverter
