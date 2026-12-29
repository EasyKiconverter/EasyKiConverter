#pragma once

#include "ExportProgress.h"
#include "core/ir/FootprintIR.h"
#include "utils/TargetCapabilities.h"

namespace EasyKiConverter {

/**
 * @brief 根据用户选择和本地快照判断当前封装是否能写入所需模型。
 * @param footprint 本地封装及已加载模型。
 * @param options 用户请求的格式和开关。
 */
inline bool hasSelectedLocalModel(const IR::FootprintComponentIR& footprint, const ExportOptions& options) {
    if (!options.exportModel3D || !options.exportFootprint)
        return false;
    const bool separateFiles = options.targetFormat == TargetEdaFormat::KiCad;  ///< 模型文件随封装目录提交。
    for (const auto& model : footprint.models3d) {  // 嵌入目标只接受 STEP。
        if ((options.needsEmbeddedModel3DStep() && model.hasStepData()) ||
            (separateFiles && options.needsModel3DWrl() && !model.wrlData.isEmpty()))
            return true;
    }
    return false;
}

/**
 * @brief 保留用户明确启用的本地模型，不依据引用是否存在反向打开开关。
 * @param options 当前 GUI 或 CLI 导出请求。
 * @param footprints 本批次本地封装。
 */
inline void selectLocalModels(ExportOptions& options, const QMap<QString, IR::FootprintComponentIR>& footprints) {
    if (!options.exportModel3D)
        return;
    bool supported = options.targetFormat == TargetEdaFormat::KiCad;  ///< 仅已接入本地写入的目标可以消费快照。
    for (const auto& target : targetCapabilities()) {  // 嵌入式目标按能力表过滤。
        if (target.format == options.targetFormat && target.embeddedModel)
            supported = true;
    }
    if (supported) {
        for (const auto& footprint : footprints) {  // 至少一个封装包含请求的格式。
            if (hasSelectedLocalModel(footprint, options))
                return;
        }
    }
    options.exportModel3D = false;
}

}  // namespace EasyKiConverter
