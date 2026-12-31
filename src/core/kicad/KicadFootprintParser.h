#pragma once

/**
 * @file KicadFootprintParser.h
 * @brief KiCad 封装库（.kicad_mod）S 表达式解析器。
 * @details 将 KiCad 封装文件解析为统一 FootprintComponentIR，
 *          覆盖焊盘、丝印/铜层图元、文本与三维模型关联；失败时写入 ParseDiagnostics。
 */

#include "core/ir/FootprintIR.h"
#include "core/ir/Model3DIR.h"
#include "core/parser/ParseDiagnostics.h"

#include <QByteArray>
#include <QString>

namespace EasyKiConverter::Parser {

/**
 * @brief 单个 KiCad 封装解析结果。
 */
struct KicadFootprintDocument {
    IR::FootprintComponentIR footprint;  ///< 解析得到的封装 IR。
    ParseDiagnostics diagnostics;  ///< 解析与字段级诊断。
    bool recognized = false;  ///< 是否识别为 KiCad 封装根节点。
};

/**
 * @brief KiCad 封装文件解析器。
 */
class KicadFootprintParser {
public:
    /**
     * @brief 从内存文本解析封装。
     * @param content UTF-8 或 ASCII 封装文本。
     * @param filePath 可选源文件路径，写入诊断。
     * @return 封装 IR 与诊断。
     */
    static KicadFootprintDocument parse(const QString& content, const QString& filePath = QString());

    /**
     * @brief 从原始字节检测编码后解析封装。
     * @param data 原始文件字节。
     * @param filePath 可选源文件路径。
     * @return 封装 IR 与诊断。
     */
    static KicadFootprintDocument parseBytes(const QByteArray& data, const QString& filePath = QString());
};

}  // namespace EasyKiConverter::Parser
