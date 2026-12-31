#pragma once

#include <QJsonObject>
#include <QSharedPointer>
#include <QString>

namespace EasyKiConverter {
class CommandLineParser;
struct LibraryConversionPlan;
struct NetworkDiagnostic;

/**
 * @brief 提供不初始化网络服务的 CLI 能力查询和本地预检。
 */
class CliMachine final {
public:
    /**
     * @brief 生成当前版本的目标能力清单。
     * @param version 程序版本。
     * @return 版本化能力清单。
     */
    static QJsonObject capabilities(const QString& version);

    /**
     * @brief 只读解析输入并检查本地输出计划。
     * @param parser 已通过参数校验的命令行参数。
     * @param version 程序版本。
     * @param error 接收预检错误。
     * @param logPath 本次启动固定的普通日志路径，省略时读取显式参数。
     * @param snapshot 本地库输入快照的可选接收器。
     * @return 版本化预检结果。
     */
    static QJsonObject preflight(const CommandLineParser& parser,
                                 const QString& version,
                                 QString& error,
                                 const QString& logPath = {},
                                 QSharedPointer<const LibraryConversionPlan>* snapshot = nullptr);

    /**
     * @brief 只读检查导出报告并生成保守的重试计划。
     * @param path 导出报告路径。
     * @param version 程序版本。
     * @param error 接收校验错误。
     * @return 版本化重试计划或错误对象。
     */
    static QJsonObject retryPlan(const QString& path, const QString& version, QString& error);

    /**
     * @brief 检查报告路径与输入、输出及覆盖策略是否冲突。
     * @param parser 已解析的命令行参数。
     * @return 错误说明；路径安全时为空。
     */
    static QString reportPathError(const CommandLineParser& parser);

    /**
     * @brief 获取 GUI 和 CLI 共用的默认错误日志路径。
     * @return 应用本地数据目录下的日志路径，目录不可用时为空。
     */
    static QString defaultErrorLogPath();

    /**
     * @brief 判断显式路径能否与默认错误日志共用输出器。
     * @param path 显式日志路径。
     * @return 解析后为同一路径时返回 true。
     */
    static bool sharesErrorLog(const QString& path);

    /**
     * @brief 检查日志文件是否与输入、报告或导出目录冲突。
     * @param parser 已解析的命令行参数。
     * @param logPath 待检查的日志文件路径。
     * @return 路径存在冲突时返回诊断，否则返回空字符串。
     */
    static QString logPathError(const CommandLineParser& parser, const QString& logPath);

    /**
     * @brief 解析已存在的符号链接并保留尚未创建的路径分量。
     * @param path 待解析的路径。
     * @return 绝对路径；链接循环或无法解析时返回空字符串。
     */
    static QString resolvePath(const QString& path);

    /**
     * @brief 创建机器可读的错误结果。
     * @param version 程序版本。
     * @param code 稳定错误码。
     * @param message 可读错误信息。
     * @return 版本化错误对象。
     */
    static QJsonObject error(const QString& version, const QString& code, const QString& message);

    /**
     * @brief 将下载诊断转换为稳定原因码。
     * @param message 下载阶段返回的错误信息。
     * @param retryable 接收是否可重试的结果。
     * @return 稳定原因码。
     */
    static QString downloadReason(const QString& message, bool* retryable);

    /**
     * @brief 根据结构化网络诊断生成稳定原因码。
     * @param diagnostic 网络请求返回的诊断信息。
     * @param retryable 接收是否可以重试。
     * @return 稳定原因码；信息不足时返回通用错误。
     */
    static QString networkReason(const NetworkDiagnostic& diagnostic, bool* retryable);
};
}  // namespace EasyKiConverter
