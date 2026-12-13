#ifndef FILEAPPENDER_H
#define FILEAPPENDER_H

#include "IAppender.h"
#include "LogLevel.h"

#include <QAtomicInt>
#include <QDeadlineTimer>
#include <QFile>
#include <QMutex>
#include <QQueue>
#include <QThread>
#include <QWaitCondition>

#include <atomic>

namespace EasyKiConverter {

/**
 * @brief 文件日志输出器
 * 
 * 支持以下特性：
 * - 按大小滚动（默认 10MB）
 * - 保留历史文件数量限制
 * - 异步写入（后台线程）
 * - 缓冲刷新
 * - 路径安全验证
 * - 有界队列防止内存溢出
 */
class FileAppender : public IAppender {
public:
    /**
     * @brief 构造函数
     * @param filePath 日志文件路径
     * @param maxSize 最大文件大小（字节），超过此大小会滚动
     * @param maxFiles 最大保留文件数（包含当前文件）
     * @param async 是否启用异步写入
     * @param sharedFile 是否跨进程协调文件写入和滚动。
     * @param deferred 是否等首条异步消息入队时才启动写线程。
     */
    explicit FileAppender(const QString& filePath,
                          qint64 maxSize = 10 * 1024 * 1024,  // 10MB
                          int maxFiles = 5,
                          bool async = true,
                          bool sharedFile = false,
                          bool deferred = false);

    /**
     * @brief 析构函数
     */
    ~FileAppender() override;

    /**
     * @brief 输出日志到文件
     * @param record 待写入的日志记录。
     * @param formatted 已格式化的日志文本。
     */
    void append(const LogRecord& record, const QString& formatted) override;

    /**
     * @brief 使用辅助进程限时追加并刷新同步日志的最后一条记录。
     * @param record 即将终止进程的致命记录。
     * @param deadline 与其他致命输出共用的截止时间。
     * @return 文件确认写入且已刷新时返回 true。
     */
    bool appendFinalRecord(const LogRecord& record, const QDeadlineTimer& deadline);

    /**
     * @brief 刷新缓冲区到文件
     */
    void flush() override;

    /**
     * @brief 等待写线程完成此前消息及文件缓冲刷新。
     * @param timeoutMs 最大等待时间（毫秒）。
     * @return 刷新成功时返回 true；超时或写入失败时返回 false。
     */
    bool flushWithTimeout(int timeoutMs) override;

    /**
     * @brief 关闭文件和后台线程
     */
    void close() override;

    /**
     * @brief 停止接收日志并等待写线程协作退出。
     * @param timeoutMs 最长等待时间（毫秒）。
     * @return 成功退出且没有写入错误时返回 true。
     */
    bool closeWithTimeout(int timeoutMs) override;

    /**
     * @brief 设置最大文件大小
     * @param maxSize 最大文件大小（字节）。
     */
    void setMaxSize(qint64 maxSize) {
        m_maxSize = maxSize;
    }

    /**
     * @brief 获取最大文件大小
     */
    qint64 maxSize() const {
        return m_maxSize.load();
    }

    /**
     * @brief 设置最大文件数
     * @param maxFiles 最大保留文件数。
     */
    void setMaxFiles(int maxFiles) {
        m_maxFiles = qMax(1, maxFiles);
    }

    /**
     * @brief 获取最大文件数
     */
    int maxFiles() const {
        return m_maxFiles.load();
    }

    /**
     * @brief 获取当前日志文件路径
     */
    QString filePath() const {
        return m_filePath;
    }

    /**
     * @brief 是否启用异步写入
     */
    bool isAsync() const {
        return m_async;
    }

    /**
     * @brief 设置异步队列最大大小
     * @param maxSize 最大消息数（0 表示无限制，默认 10000）
     */
    void setMaxQueueSize(int maxSize) {
        QMutexLocker locker(&m_queueMutex);  ///< 保护队列大小配置。
        m_maxQueueSize = maxSize;
    }

    /**
     * @brief 获取异步队列最大大小
     */
    int maxQueueSize() const {
        QMutexLocker locker(&m_queueMutex);  ///< 保护队列大小配置。
        return m_maxQueueSize;
    }

    /**
     * @brief 检查文件路径是否可接收消息；延迟模式在首次入队后异步确认打开结果。
     */
    bool isValidPath() const {
        return m_pathValid.load();
    }

    /**
     * @brief 获取最后一次错误信息
     */
    QString lastError() const {
        QMutexLocker locker(&m_fileMutex);  ///< 保护与滚动线程共享的错误文本。
        return m_lastError;
    }

private:
    struct FlushMarker {
        bool done = false;  ///< 写线程是否已确认刷新。
        bool success = false;  ///< 刷新前的写入及刷新是否成功。
    };

    struct QueueEntry {
        QString message;  ///< 待写入的日志消息。
        QSharedPointer<FlushMarker> flush;  ///< 非空时为刷新屏障。
    };

    QString m_filePath;  ///< 当前日志文件路径。
    QString m_workerInputPath;  ///< 子进程验证前的原始日志路径。
    bool m_sharedFile = false;  ///< 是否由辅助进程协调同一文件的跨进程写入。
    QString m_canonicalPath;  ///< 解析后的规范化日志路径。
    QString m_baseDir;  ///< 日志文件所在基础目录。
    std::atomic<qint64> m_maxSize;  ///< 单个日志文件的最大字节数。
    std::atomic_int m_maxFiles;  ///< 保留的历史日志文件数量上限。
    bool m_async;  ///< 是否使用异步写入线程。
    int m_maxQueueSize = 10000;  ///< 异步日志队列大小上限。
    std::atomic_bool m_pathValid{false};  ///< 当前路径是否允许提交日志。
    QString m_lastError;  ///< 最近一次路径或文件操作错误。

    QFile m_file;  ///< 当前打开的日志文件。
    mutable QRecursiveMutex m_fileMutex;  ///< 支持嵌套调用的文件递归锁。
    QMutex m_closeMutex;  ///< 串行化关闭操作及线程对象生命周期。

    // 异步写入相关
    QThread* m_writerThread = nullptr;  ///< 异步日志写入线程。
    QQueue<QueueEntry> m_writeQueue;  ///< 待写入的日志消息和刷新屏障队列。
    mutable QMutex m_queueMutex;  ///< 保护日志消息队列的互斥量。
    QWaitCondition m_queueCondition;  ///< 唤醒异步写入线程的条件变量。
    QWaitCondition m_flushCondition;  ///< 等待写线程确认刷新的条件变量。
    QWaitCondition m_initCondition;  ///< 等待文件日志子进程完成初始化。
    bool m_deferred = false;  ///< 是否仍在等待首条记录，由队列锁保护。
    bool m_initDone = false;  ///< 子进程是否已完成初始化。
    std::atomic_bool m_abortWrite{false};  ///< 关闭超时后请求取消子进程通信。
    int m_pendingMessages = 0;  ///< 当前队列中的普通消息数量。
    bool m_accepting = true;  ///< 是否仍接受异步消息。
    bool m_writeFailed = false;  ///< 写线程是否检测到写入错误。
    QAtomicInt m_running;  ///< 异步写入线程运行状态。
    QAtomicInt m_queueOverflow;  ///< 队列溢出标志。

    /**
     * @brief 验证和规范化文件路径
     * @param filePath 待校验的日志文件路径。
     * @return 路径安全且规范化成功时返回 true。
     */
    bool validateAndNormalizePath(const QString& filePath);

    /**
     * @brief 检查路径是否在允许的目录范围内
     * @param path 待检查的日志文件路径。
     * @return 路径位于允许目录内时返回 true。
     */
    bool isPathInAllowedDir(const QString& path) const;

    /**
     * @brief 打开日志文件
     */
    bool openFile();

    /**
     * @brief 滚动日志文件
     * @return 滚动和重新打开成功时返回 true。
     */
    bool rollOver();

    /**
     * @brief 清理旧日志文件
     * @return 旧文件已删除或不存在时返回 true。
     */
    bool cleanupOldFiles();

    /**
     * @brief 后台写入线程函数
     */
    void writerThreadFunc();

    /**
     * @brief 直接写入（同步模式或关闭时使用）
     * @param formatted 已格式化的日志文本。
     */
    bool writeDirect(const QString& formatted);

    /**
     * @brief 检查是否需要滚动
     */
    bool needsRollover() const;
};

}  // namespace EasyKiConverter

#endif  // FILEAPPENDER_H
