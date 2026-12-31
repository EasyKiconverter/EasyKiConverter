/**
 * @file UpdateSession.h
 * @brief 协调更新状态、任务保护和独立安装交接。
 */
#pragma once

#include "UpdateCatalog.h"

#include <QTimer>

#include <memory>

namespace EasyKiConverter {
class InstallStrategy;

/**
 * @brief 更新中心单一状态来源，安装助手不能自行要求主进程退出。
 */
class UpdateSession final : public QObject {
    Q_OBJECT
    Q_PROPERTY(Phase phase READ phase NOTIFY changed)
    Q_PROPERTY(Error error READ error NOTIFY changed)
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(QString reason READ reason NOTIFY changed)
    Q_PROPERTY(bool committing READ committing NOTIFY changed)
    Q_PROPERTY(bool locked READ locked NOTIFY changed)
    Q_PROPERTY(bool waiting READ waiting NOTIFY changed)
    Q_PROPERTY(bool hasLog READ hasLog NOTIFY changed)
    Q_PROPERTY(QString result READ result NOTIFY changed)
    Q_PROPERTY(QString scheduleMode READ scheduleMode NOTIFY changed)
    Q_PROPERTY(QString pendingVersion READ pendingVersion NOTIFY changed)
public:
    /**
     * @brief 业务阶段，校验和事务结果由实际完成事件驱动。
     */
    enum class Phase {
        Idle,
        Checking,
        UpToDate,
        Available,
        Downloading,
        Paused,
        Verifying,
        Ready,
        Invalidated,
        WaitingForTasks,
        Preparing,
        Installing,
        Restarting,
        Completed,
        Cancelled,
        Failed,
        Recovering,
        RolledBack,
        RecoveryRequired
    };
    Q_ENUM(Phase)
    /**
     * @brief 可翻译的失败类型，不传播临时下载授权信息。
     */
    enum class Error {
        None,
        Network,
        Storage,
        Trust,
        Compatibility,
        Permission,
        Installation,
        Busy,
        Timeout,
        Invalid,
        Launch
    };
    Q_ENUM(Error)

    /**
     * @brief 订阅下载状态；实际安装只在主程序提供任务检查后可用。
     */
    explicit UpdateSession(UpdateDownloadService& download);
    ~UpdateSession() override;
    /**
     * @brief 检查状态转换是否允许。
     */
    static bool allowed(Phase from, Phase to);
    /**
     * @brief 进入新状态，拒绝非法迁移。
     */
    bool transition(Phase next, Error error = Error::None);

    /**
     * @brief 读取当前阶段。
     */
    Phase phase() const {
        return m_phase;
    }

    /**
     * @brief 读取失败原因。
     */
    Error error() const {
        return m_error;
    }

    /**
     * @brief 返回稳定的界面阶段标识。
     */
    QString state() const;
    /**
     * @brief 返回稳定的界面错误标识。
     */
    QString reason() const;

    /**
     * @brief 在准备到提交期间阻止冲突操作。
     */
    bool committing() const {
        return m_committing;
    }

    /**
     * @brief 独占交接期间阻止新操作。
     */
    bool locked() const {
        return m_phase == Phase::Preparing || m_phase == Phase::Installing || m_phase == Phase::Restarting;
    }

    /**
     * @brief 是否在等待用户选定的安装时机。
     */
    bool waiting() const {
        return m_phase == Phase::WaitingForTasks;
    }

    /**
     * @brief 当前事务是否记录了可查看的本地日志。
     */
    bool hasLog() const {
        return !m_log.isEmpty();
    }

    /**
     * @brief 读取恢复结果，正常查询不会覆盖通知。
     */
    QString result() const {
        return m_result;
    }

    /**
     * @brief 返回用户预约的安装时机。
     */
    QString scheduleMode() const {
        return waiting() ? (m_onExit ? "exit" : "tasks") : "";
    }

    /**
     * @brief 已经确认的目标版本。
     */
    QString pendingVersion() const {
        return m_pending.version;
    }

    /**
     * @brief 保存主窗口提供的实时退出条件。
     */
    void setGuard(std::function<bool()> guard) {
        m_guard = std::move(guard);
    }

    /**
     * @brief 保存尚未导出的元件列表，支持手动恢复。
     */
    void setWorkspace(std::function<QStringList()> workspace) {
        m_workspace = std::move(workspace);
    }

    /**
     * @brief 启动就绪后报告健康状态，检查上一事务。
     */
    void recover();

    /**
     * @brief 系统更新在检查和最终重启前需要重新确认没有活动任务。
     */
    bool mayExit() const {
        return m_guard && m_guard() && !m_download.active() && !waiting() && !locked();
    }

    /**
     * @brief 使用已认证的目标和策略请求安装。
     */
    QString schedule(const UpdateCandidate& candidate, const QString& when, bool explicitChoice);
    /**
     * @brief 反映非冲突的查询结果。
     */
    void checked(Phase next);
    /**
     * @brief 由正常退出路径询问是否需要延迟关闭窗口。
     */
    Q_INVOKABLE bool interceptExit();
    /**
     * @brief 在交接前取消等待或准备。
     */
    Q_INVOKABLE void cancel();
    /**
     * @brief 打开已知事务日志。
     */
    Q_INVOKABLE void openLog() const;
    /**
     * @brief 关闭本次结果提示。
     */
    Q_INVOKABLE void acknowledge();
signals:
    /**
     * @brief 状态或错误变化。
     */
    void changed();
    /**
     * @brief 已完成可信握手，请窗口控制器走正常退出逻辑。
     */
    void exitApproved();

private:
    void prepare();
    void commitPrepared();
    void reflectDownload();
    Phase m_phase = Phase::Idle;  ///< 当前阶段。
    Error m_error = Error::None;  ///< 对应的错误。
    UpdateDownloadService& m_download;  ///< 生命周期由上层服务保证。
    std::function<bool()> m_guard;  ///< 主程序业务任务检查。
    std::shared_ptr<InstallStrategy> m_strategy;  ///< 保持交接句柄。
    std::function<QStringList()> m_workspace;  ///< 只有主线程可以读取视图模型。
    bool m_committing = false;  ///< 助手进入最终确认后不可再次提交。
    QTimer m_poll;  ///< 等待任务结束的低频检查。
    UpdateCandidate m_pending;  ///< 用户已确认的目标快照。
    bool m_onExit = false;  ///< 仅拦截用户明确退出。
    bool m_explicit = false;  ///< 用户明确选择历史版本。
    QString m_result;  ///< 本次启动发现的事务结果。
    QString m_log;  ///< 当前安装目录的日志。
};
}  // namespace EasyKiConverter
