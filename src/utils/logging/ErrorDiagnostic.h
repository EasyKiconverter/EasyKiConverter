#pragma once

#include <QString>
#include <QUuid>

namespace EasyKiConverter {

enum class TargetEdaFormat;
struct ExportItemStatus;

/**
 * @brief 只接收已知业务字段的错误快照。不得持有请求、正文、路径或原始错误。
 */
struct ErrorDiagnostic {
    /** @brief 具有固定含义的内部故障，不接收任意描述。 */
    enum class Event {
        CacheRestore,  ///< 缓存元数据恢复失败。
        CacheRollback,  ///< 缓存迁移回滚失败。
        QmlCreation,  ///< 界面对象无法创建。
        QmlRoot,  ///< 主界面根对象缺失。
        TrayIcon,  ///< 系统托盘图标加载失败。
        WriteException,  ///< 写入时发生异常。
        Allocation,  ///< 写入时内存分配失败。
        DeleteLimit,  ///< 安全删除数量超限。
        ServiceInit  ///< 元件服务初始化失败，即将终止进程，按 FATAL 刷新。
    };

    /**
     * @brief 通过受控事件和可选器件信息构建非导出服务的诊断。
     * @param event 出错的内部操作。
     * @param stage 写入阶段名称。
     * @param component 需要校验的器件编号。
     */
    explicit ErrorDiagnostic(Event event, const QString& stage = {}, const QString& component = {});

    /**
     * @brief 从导出进度提取可持久化的值，丢弃不符合约束的标识符。
     * @param task 任务 UUID。
     * @param format 目标枚举。
     * @param stage 注册的导出阶段。
     * @param component 待验证的器件编号。
     * @param status 提供失败分类和网络状态的进度快照。
     * @param retryRun 用户触发的重试轮次。
     */
    ErrorDiagnostic(const QUuid& task,
                    TargetEdaFormat format,
                    const QString& stage,
                    const QString& component,
                    const ExportItemStatus& status,
                    int retryRun = 0);

    /**
     * @brief 将验证后的快照转换为单行诊断。
     * @return 不含原始正文的可读文本。
     */
    QString summary() const;

private:
    /**
     * @brief 只接受注册过的阶段名、数字版本和 LCSC 编号。
     * @param stage 候选阶段。
     * @param component 候选器件编号。
     */
    void setContext(const QString& stage, const QString& component);

    int m_retryRun = 0;  ///< 当前任务的手动重试轮次。
    QUuid m_task;  ///< 任务编号，空值表示未开始任务。
    QString m_version;  ///< 应用的数字版本。
    QString m_target;  ///< 目标能力表中的稳定名称。
    QString m_stage;  ///< 已注册的业务阶段。
    QString m_component;  ///< 验证后的 LCSC 编号。
    QString m_reason;  ///< 由内部分类映射的固定描述。
    QString m_errorType;  ///< 网络错误类型的稳定名称。
    int m_http = 0;  ///< 有效 HTTP 状态码。
    int m_retry = -1;  ///< 导出项重试次数。
    int m_networkRetry = -1;  ///< 网络请求重试次数。
    bool m_cancelled = false;  ///< 网络层是否报告取消。
};

}  // namespace EasyKiConverter
