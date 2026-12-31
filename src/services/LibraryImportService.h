#pragma once

/**
 * @file LibraryImportService.h
 * @brief 符号库文件导入服务：文件列表 → 格式探测 → 解析回调 → IR。
 * @details 服务层封装 ImporterRegistry 与格式专用 Parser/Converter，UI 不直接触碰解析器。
 *          单文件失败不阻断其他文件，保持与 CLI 诊断机制一致的部分成功语义。
 */

#include "core/ir/ComponentIR.h"
#include "core/ir/FootprintIR.h"
#include "core/ir/SymbolIR.h"
#include "core/parser/ImporterRegistry.h"
#include "core/parser/ParseDiagnostics.h"

#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

namespace EasyKiConverter {

/**
 * @brief 批次级三维模型缓存：同一文件只读一次，多封装共享。
 */
struct ModelBatchCache {
    QMap<QString, QByteArray> bytesByPath;  ///< 规范化路径到模型字节。
    qint64 used = 0;  ///< 批次累计已加载字节。
    qint64 limit = 256 * 1024 * 1024;  ///< 批次级资源预算。
    int hits = 0;  ///< 命中缓存次数。
    int loads = 0;  ///< 实际磁盘读取次数。
};

/**
 * @brief 单个库文件的导入结果。
 */
struct LibraryImportFileResult {
    QString filePath;  ///< 输入文件路径。
    QString importerId;  ///< 命中的导入器 ID；未识别时为空。
    QList<IR::SymbolComponentIR> symbols;  ///< 本文件解析得到的符号 IR 列表。
    QList<IR::FootprintComponentIR> footprints;  ///< 本文件解析得到的封装 IR 列表。
    QList<IR::ComponentIR> components;  ///< 本文件解析得到的完整组件 IR。
    Parser::ParseDiagnostics diagnostics;  ///< 本文件解析诊断。
    Parser::SymbolDiagnosticsMap symbolDiagnostics;  ///< 按符号名归属的诊断映射（供上层按符号决策）。
    bool ok = false;  ///< 本文件是否成功产出产物且未出现解析错误。

    /**
     * @brief 判断是否产出任意可导出 IR。
     * @return 符号、封装或组件任一非空时返回 true。
     */
    bool hasExportableIr() const {
        return !symbols.isEmpty() || !footprints.isEmpty() || !components.isEmpty();
    }
};

/**
 * @brief 批量库文件导入汇总结果。
 */
struct LibraryImportResult {
    QList<IR::SymbolComponentIR> symbols;  ///< 全部成功文件的符号，保持输入顺序。
    QList<IR::FootprintComponentIR> footprints;  ///< 全部成功文件的封装，保持输入顺序。
    QList<IR::ComponentIR> components;  ///< 全部成功文件的完整组件，保持输入顺序。
    Parser::ParseDiagnostics diagnostics;  ///< 汇总诊断（含失败文件与无回调导入器提示）。
    QList<LibraryImportFileResult> files;  ///< 逐文件导入结果。

    /**
     * @brief 判断是否至少导入到一个可导出产物。
     * @return 符号、封装或组件任一非空时返回 true。
     */
    bool hasSuccessfulImport() const {
        return !symbols.isEmpty() || !footprints.isEmpty() || !components.isEmpty();
    }
};

/**
 * @brief 符号库导入服务。
 * @details 负责读取输入文件、探测格式并调用注册的解析回调产出符号 IR。
 */
class LibraryImportService {
public:
    /**
     * @brief 使用内置导入器注册表构造服务，并挂接 KiCad 解析回调。
     */
    LibraryImportService();

    /**
     * @brief 使用调用方提供的注册表构造服务（不接管所有权）。
     * @param registry 调用方持有的导入器注册表；为空时回退到内置注册表。
     */
    explicit LibraryImportService(Parser::ImporterRegistry* registry);

    /**
     * @brief 批量导入库文件。
     * @param filePaths 输入文件路径列表。
     * @param modelDirectory 用户明确选择的模型根目录，默认只匹配封装同级文件。
     * @param modelCache 可选批次级模型缓存；为空时使用内部独立预算。
     * @return 汇总导入结果；单文件失败不影响其他文件。
     */
    LibraryImportResult importFiles(const QStringList& filePaths,
                                    const QString& modelDirectory = {},
                                    ModelBatchCache* modelCache = nullptr) const;

    /**
     * @brief 导入单个库文件。
     * @param filePath 输入文件路径。
     * @param modelDirectory 用户明确选择的模型根目录，默认只匹配封装同级文件。
     * @param modelCache 可选批次级模型缓存；为空时使用内部独立预算。
     * @return 单文件导入结果。
     */
    LibraryImportFileResult importFile(const QString& filePath,
                                       const QString& modelDirectory = {},
                                       ModelBatchCache* modelCache = nullptr) const;

    /**
     * @brief 返回当前使用的导入器注册表。
     * @return 注册表只读引用。
     */
    const Parser::ImporterRegistry& registry() const;

    /**
     * @brief 为注册表挂接内置解析回调（当前含 kicad-symbol-lib）。
     * @param registry 目标注册表。
     */
    static void attachBuiltinParseCallbacks(Parser::ImporterRegistry& registry);

private:
    Parser::ImporterRegistry m_ownedRegistry;  ///< 服务自有的内置注册表。
    Parser::ImporterRegistry* m_registry = nullptr;  ///< 实际使用的注册表指针。
};

}  // namespace EasyKiConverter
