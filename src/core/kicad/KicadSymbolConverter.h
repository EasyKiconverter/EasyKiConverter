#pragma once

/**
 * @file KicadSymbolConverter.h
 * @brief KiCad 符号库模型到统一 IR 的适配入口。
 * @details 坐标/单位/引脚角度映射与 ExporterSymbol 的写出约定互逆：
 *          .kicad_sym 坐标已是 KiCad 空间（Y 向上、mm），IR 原样接收；
 *          引脚角度为 KiCad 约定（指向主体），IR PinDirection 表示外指方向。
 */

#include "KicadSymbolModel.h"
#include "core/ir/SymbolIR.h"
#include "core/parser/ParseDiagnostics.h"

#include <QList>

namespace EasyKiConverter {

/**
 * @brief KiCad 符号库到 IR 的转换结果。
 */
struct KicadSymbolIrConversionResult {
    QList<IR::SymbolComponentIR> symbols;  ///< 转换得到的符号 IR 列表，保持库内顺序。
};

/**
 * @brief 将 KicadSymbolLibrary 映射为 IR 符号列表。
 */
class KicadSymbolConverter {
public:
    /**
     * @brief 转换整个符号库到 IR。
     * @param library 已解析的符号库模型。
     * @param diagnostics 可选诊断接收器，记录降级与派生展开情况。
     * @return 转换结果；每个顶层符号对应一个 IR 符号。
     */
    static KicadSymbolIrConversionResult toIR(const Parser::KicadSymbolLibrary& library,
                                              Parser::ParseDiagnostics* diagnostics = nullptr);
};

}  // namespace EasyKiConverter
