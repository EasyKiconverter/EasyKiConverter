#pragma once

/**
 * @file ImporterRegistry.h
 * @brief 格式导入器描述和检测注册表。
 */

#include "ParseDiagnostics.h"
#include "TextParsers.h"
#include "core/ir/ComponentIR.h"
#include "core/ir/FootprintIR.h"
#include "core/ir/SymbolIR.h"

#include <QList>
#include <QString>
#include <QStringList>

#include <functional>

namespace EasyKiConverter::Parser {

/**
 * @brief 一次导入解析的结果。
 * @details 结构错误时仍尽量返回已解析产物，诊断中保留错误细节。
 *          产物覆盖符号、封装与完整组件，便于库格式互转时按目标能力导出。
 */
struct ImportOutcome {
    QList<IR::SymbolComponentIR> symbols;  ///< 解析得到的符号 IR 列表，保持源文件顺序。
    QList<IR::FootprintComponentIR> footprints;  ///< 解析得到的封装 IR 列表。
    QList<IR::ComponentIR> components;  ///< 解析得到的完整组件 IR（含符号与封装关联）。
    SymbolDiagnosticsMap symbolDiagnostics;  ///< 按符号名归属的诊断映射（符号内字段错误归属到该符号）。
};

/**
 * @brief 导入解析回调：读取文件名与字节内容，输出符号 IR 并写入诊断。
 */
using ImportParseCallback =
    std::function<ImportOutcome(const QString& fileName, const QByteArray& content, ParseDiagnostics* diagnostics)>;

/**
 * @brief 一个格式导入器的能力描述和保守探测函数。
 */
struct ImporterDescriptor {
    QString id;  ///< 稳定的导入器唯一标识。
    QString displayName;  ///< 面向用户显示的格式名称。
    DetectedFormat format = DetectedFormat::Unknown;  ///< 导入器对应的格式枚举。
    QStringList extensions;  ///< 可优先用于探测的文件扩展名列表。
    std::function<bool(const QString&, const QByteArray&)> probe;  ///< 基于文件名和内容的保守探测函数。
    ImportParseCallback parse;  ///< 可选解析回调；为空表示尚未支持解析。
};

/**
 * @brief 管理格式导入器注册和输入格式探测。
 * @details 注册表只负责选择解析器，不负责持有格式专用模型或执行转换。
 */
class ImporterRegistry {
public:
    /**
     * @brief 注册一个唯一 ID 的导入器描述。
     * @param descriptor 待注册的导入器描述。
     * @return 注册成功时返回 true。
     */
    bool registerImporter(const ImporterDescriptor& descriptor);

    /**
     * @brief 注册当前已实现解析器的内置描述。
     * @details 方法可重复调用；只会补充缺失的内置 ID，不会覆盖调用方注册的描述。
     * @return 所有内置描述均注册成功或已存在时返回 true。
     */
    bool registerBuiltInImporters();

    /**
     * @brief 清空当前注册的导入器。
     */
    void clear();

    /**
     * @brief 返回全部注册描述，顺序与注册顺序一致。
     */
    const QList<ImporterDescriptor>& importers() const;

    /**
     * @brief 按文件名和内容选择第一个可处理的导入器。
     * @param fileName 输入文件名。
     * @param content 输入文件内容。
     * @return 找到时返回描述指针，否则返回空指针。
     */
    const ImporterDescriptor* detect(const QString& fileName, const QByteArray& content) const;

    /**
     * @brief 为已注册导入器挂接解析回调，便于上层接入格式专用 Parser/Converter。
     * @param id 目标导入器唯一标识。
     * @param callback 解析回调；传入空函数表示清除已有回调。
     * @return 找到并更新对应描述时返回 true。
     */
    bool setParseCallback(const QString& id, ImportParseCallback callback);

private:
    QList<ImporterDescriptor> m_importers;  ///< 按注册顺序保存的导入器描述。
};

}  // namespace EasyKiConverter::Parser
