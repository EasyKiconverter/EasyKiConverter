#ifndef FILELOGPROCESS_H
#define FILELOGPROCESS_H

#include <QDeadlineTimer>
#include <QJsonArray>
#include <QJsonObject>
#include <QProcess>
#include <QProcessEnvironment>

#include <atomic>
#include <memory>

namespace EasyKiConverter {

/**
 * @brief 在当前线程管理内部文件日志进程及其请求确认。
 */
class FileLogProcess {
public:
    /**
     * @brief 创建进程控制器；取消标志必须在控制器销毁前保持有效。
     * @param cancel 可选的协作取消标志。
     * @param environment 子进程使用的环境变量。
     */
    explicit FileLogProcess(const std::atomic_bool* cancel = nullptr,
                            const QProcessEnvironment& environment = QProcessEnvironment::systemEnvironment());
    /** @brief 停止仍在运行的子进程。 */
    ~FileLogProcess();

    /**
     * @brief 将析构时的等待限制在调用方的剩余预算内。
     * @param deadline 终止请求和延后回收之间允许等待的截止时间。
     */
    void limitReapingTo(const QDeadlineTimer& deadline) {
        m_reapDeadline = deadline;
    }

    /**
     * @brief 启动子进程并打开日志文件。
     * @param path 日志文件路径。
     * @param maxSize 文件滚动大小。
     * @param maxFiles 保留的文件数量。
     * @param timeoutMs 初始化总时限（毫秒）。
     * @param sharedFile 是否协调多个进程对同一文件的访问。
     * @return 成功初始化时返回 true。
     */
    bool open(const QString& path, qint64 maxSize, int maxFiles, int timeoutMs, bool sharedFile = false);

    /**
     * @brief 启动直接继承指定标准流的控制台输出进程。
     * @param isError 是否继承标准错误作为日志目标。
     * @param timeoutMs 启动和初始化的总时限（毫秒）。
     * @return 子进程确认初始化时返回 true。
     */
    bool openConsole(bool isError, int timeoutMs);

    /**
     * @brief 向控制台进程发送一批原始字节并等待确认。
     * @param data 已格式化的控制台输出。
     * @param timeoutMs 等待时限；负数表示等待至取消。
     * @return 子进程确认成功时返回 true。
     */
    bool appendConsole(const QByteArray& data, int timeoutMs = -1);

    /**
     * @brief 写入并刷新一批日志。
     * @param messages 已格式化的日志消息。
     * @param timeoutMs 等待时限；负数表示等待至取消。
     * @param maxSize 可选的当前文件滚动大小。
     * @param maxFiles 可选的当前保留文件数量。
     * @return 子进程确认成功时返回 true。
     */
    bool append(const QJsonArray& messages, int timeoutMs = -1, qint64 maxSize = -1, int maxFiles = -1);

    /**
     * @brief 请求刷新子进程中的文件。
     * @param timeoutMs 等待时限；负数表示等待至取消。
     * @return 子进程确认成功时返回 true。
     */
    bool flush(int timeoutMs = -1);

    /**
     * @brief 请求关闭子进程中的文件。
     * @param timeoutMs 等待时限；负数表示等待至取消。
     * @return 子进程确认成功时返回 true。
     */
    bool close(int timeoutMs = -1);

    /**
     * @brief 中止子进程并在指定时间内等待回收。
     * @param timeoutMs 最长等待时间（毫秒）。
     * @return 子进程已经退出并回收时返回 true。
     */
    bool terminate(int timeoutMs = 1000);

    /**
     * @brief 返回最近一次通信或设备错误。
     * @return 最近一次错误的诊断文本。
     */
    QString lastError() const {
        return m_lastError;
    }

private:
    /**
     * @brief 发送一条请求并等待子进程确认或取消。
     * @param request 待发送的请求对象。
     * @param timeoutMs 等待时限；负数表示等待至取消。
     * @return 收到成功应答时返回 true。
     */
    bool exchange(const QJsonObject& request, int timeoutMs);

    std::unique_ptr<QProcess> m_process;  ///< 负责文件 I/O 的子进程。
    const std::atomic_bool* m_cancel;  ///< 父输出器发出的协作取消标志。
    QDeadlineTimer m_reapDeadline{QDeadlineTimer::Forever};  ///< 析构等待的可选截止时间。
    QString m_lastError;  ///< 最近一次通信或设备错误。
};

}  // namespace EasyKiConverter

#endif  // FILELOGPROCESS_H
