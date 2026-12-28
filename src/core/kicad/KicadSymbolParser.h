#pragma once

/**
 * @file KicadSymbolParser.h
 * @brief KiCad 符号库（.kicad_sym）S-expression 解析入口。
 * @details 复用 SExpressionParser 建树，再映射为 KicadSymbolModel；非法数值、
 *          未知图元和缺失必填字段都写入 ParseDiagnostics，不静默吞错。
 */

#include "KicadSymbolModel.h"
#include "core/parser/ParseDiagnostics.h"
#include "core/parser/TextParsers.h"

#include <QByteArray>
#include <QString>

namespace EasyKiConverter::Parser {

/**
 * @brief 将 .kicad_sym 文本解析为格式专用模型。
 */
class KicadSymbolParser {
public:
    /**
     * @brief 解析符号库文本。
     * @param content 已解码的 UTF-8 符号库文本。
     * @param diagnostics 可选诊断接收器。
     * @param symbolDiagnostics 可选符号归属诊断映射；解析每个 symbol 期间产生的诊断记入该符号名下，
     *                          并在 diagnostics 非空时合并进全局诊断。跳过的符号定义不参与归属。
     * @return 解析出的符号库模型；结构错误时仍返回已解析部分。
     */
    static KicadSymbolLibrary parse(const QString& content,
                                    ParseDiagnostics* diagnostics = nullptr,
                                    SymbolDiagnosticsMap* symbolDiagnostics = nullptr);

    /**
     * @brief 解析符号库字节流，统一经过编码检测。
     * @param data 原始文件字节。
     * @param filePath 可选源文件路径，写入诊断。
     * @param diagnostics 可选诊断接收器。
     * @param symbolDiagnostics 可选符号归属诊断映射，语义同 parse。
     * @return 解析出的符号库模型；结构错误时仍返回已解析部分。
     */
    static KicadSymbolLibrary parseBytes(const QByteArray& data,
                                         const QString& filePath = QString(),
                                         ParseDiagnostics* diagnostics = nullptr,
                                         SymbolDiagnosticsMap* symbolDiagnostics = nullptr);
};

}  // namespace EasyKiConverter::Parser
