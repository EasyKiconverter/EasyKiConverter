#pragma once

#include "core/ir/FootprintIR.h"

namespace EasyKiConverter::KicadFootprintFields {

/**
 * @brief 独立序列化当前层级的开窗参数，省略继承项。
 * @param margins 封装或焊盘自身的开窗设置。
 */
inline QString aperture(const IR::ApertureMargins& margins) {
    QString result;  ///< 与封装和焊盘共用的字段序列。
    const auto append = [&](const QString& name, const std::optional<double>& value) {
        if (value)
            result += QString(" (%1 %2)").arg(name, QString::number(*value, 'g', 15));
    };  ///< 零值必须保留，避免错误继承上一级。
    append("solder_mask_margin", margins.maskMm);
    append("solder_paste_margin", margins.pasteMm);
    append("solder_paste_margin_ratio", margins.pasteRatio);
    return result;
}

}  // namespace EasyKiConverter::KicadFootprintFields
