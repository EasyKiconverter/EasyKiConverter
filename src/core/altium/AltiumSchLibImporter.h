#pragma once

/**
 * @file AltiumSchLibImporter.h
 * @brief Altium SchLib 到统一符号 IR 的导入器。
 * @details 基于 AltiumSchLibReader 解析组件记录，转换引脚与基本图元为 SymbolComponentIR，
 *          覆盖互转输入侧；无法表达的字段写入 ParseDiagnostics。
 */

#include "core/ir/SymbolIR.h"
#include "core/parser/ParseDiagnostics.h"

#include <QByteArray>
#include <QString>

namespace EasyKiConverter {

/**
 * @brief Altium SchLib 导入结果。
 */
struct AltiumSchLibImportResult {
    QList<IR::SymbolComponentIR> symbols;  ///< 解析得到的符号 IR 列表。
    Parser::ParseDiagnostics diagnostics;  ///< 解析诊断。
    bool recognized = false;  ///< 是否识别为有效 SchLib。
};

/**
 * @brief Altium SchLib 导入器。
 */
class AltiumSchLibImporter {
public:
    /**
     * @brief 从 SchLib 文件导入符号。
     * @param filePath SchLib 文件路径。
     * @return 符号 IR 与诊断。
     */
    static AltiumSchLibImportResult importFile(const QString& filePath);
};

}  // namespace EasyKiConverter
