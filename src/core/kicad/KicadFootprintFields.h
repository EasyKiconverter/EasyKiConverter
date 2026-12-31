#pragma once

#include "core/ir/FootprintIR.h"

#include <algorithm>

namespace EasyKiConverter::KicadFootprintFields {

/**
 * @brief 将封装文本作为单个 S 表达式原子写出，避免分隔符改变字段结构。
 * @param value 未转义的原始文本。
 * @param alwaysQuote 是否始终使用引号。
 */
inline QString atom(QString value, bool alwaysQuote = false) {
    if (!alwaysQuote && !value.isEmpty() && std::all_of(value.cbegin(), value.cend(), [](QChar ch) {
            return ch.isLetterOrNumber() || ch == '_' || ch == '-' || ch == '.' || ch == ':';
        }))
        return value;
    value.replace("\\", "\\\\").replace("\"", "\\\"");
    value.replace("\n", "\\n").replace("\r", "\\r").replace("\t", "\\t");
    return '"' + value + '"';
}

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
