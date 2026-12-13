#include "ConsoleAppender.h"

#include "FileLogProcess.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QQueue>
#include <QScopeGuard>
#include <QTextStream>
#include <QThread>
#include <QWaitCondition>

#include <cstdio>
#include <memory>
#ifdef Q_OS_WIN
#    include <windows.h>
#else
#    include <unistd.h>
#endif

namespace EasyKiConverter {

// ANSI 转义序列定义
const QString ConsoleAppender::s_colorReset = QStringLiteral("\033[0m");  ///< 重置终端颜色的 ANSI 转义序列。
const QString ConsoleAppender::s_colorGray = QStringLiteral("\033[90m");  ///< Trace 日志的灰色 ANSI 转义序列。
const QString ConsoleAppender::s_colorCyan = QStringLiteral("\033[36m");  ///< Debug 日志的青色 ANSI 转义序列。
const QString ConsoleAppender::s_colorWhite = QStringLiteral("\033[37m");  ///< Info 日志的白色 ANSI 转义序列。
const QString ConsoleAppender::s_colorYellow = QStringLiteral("\033[33m");  ///< Warn 日志的黄色 ANSI 转义序列。
const QString ConsoleAppender::s_colorRed = QStringLiteral("\033[31m");  ///< Error 日志的红色 ANSI 转义序列。
const QString ConsoleAppender::s_bgRed = QStringLiteral("\033[41m");  ///< Fatal 日志的红色背景 ANSI 转义序列。

/**
 * @brief 创建控制台输出器并按需启动异步写入线程。
 * @param useColors 是否允许终端彩色输出。
 * @param async 是否启用异步写入。
 * @param stderrOnly 是否将所有消息写入标准错误流。
 */
ConsoleAppender::ConsoleAppender(bool useColors, bool async, bool stderrOnly)
    // 按输出设备能力初始化颜色和异步写入状态。
    : m_useColors(useColors)
    // 默认异步模式（更好的性能），使用 async 参数切换为同步模式
    , m_async(async)
    , m_stderrOnly(stderrOnly)
    , m_running(0)
    , m_queueOverflow(0) {
    // 设置默认颜色
    m_levelColors[LogLevel::Trace] = s_colorGray;
    m_levelColors[LogLevel::Debug] = s_colorCyan;
    m_levelColors[LogLevel::Info] = s_colorWhite;
    m_levelColors[LogLevel::Warn] = s_colorYellow;
    m_levelColors[LogLevel::Error] = s_colorRed;
    m_levelColors[LogLevel::Fatal] = s_colorWhite;

    // Fatal 级别使用红色背景
    m_levelBackgrounds[LogLevel::Fatal] = s_bgRed;

    // 启动异步写入线程
    if (m_async) {
        m_running.storeRelaxed(1);
        m_writerThread = QThread::create([this]() { writerThreadFunc(); });
        m_writerThread->start();
    }
}

/**
 * @brief 关闭异步写入线程并刷新控制台输出。
 */
ConsoleAppender::~ConsoleAppender() {
    if (!closeWithTimeout(3000) && m_writerThread) {
        m_abortWrite.store(true);
        m_writerThread->wait();
        delete m_writerThread;
        m_writerThread = nullptr;
    }
}

/**
 * @brief 将格式化日志追加到同步输出或异步队列。
 * @param record 日志记录。
 * @param formatted 已格式化的日志文本。
 */
void ConsoleAppender::append(const LogRecord& record, const QString& formatted) {
    QString output = formatted;  ///< 待写入控制台的文本。

    bool isError = m_stderrOnly || (record.level >= LogLevel::Error);  ///< 是否应写入标准错误流。
    if (m_useColors && supportsColors(isError)) {
        output = colorize(formatted, record.level);
    }

    output += "\n";
    QByteArray utf8 = output.toUtf8();  ///< UTF-8 编码后的日志数据。

    if (m_async) {
        // 异步写入：加入队列（带大小限制）
        QMutexLocker locker(&m_queueMutex);
        if (!m_accepting)
            return;

        // 检查队列大小
        if (m_maxQueueSize > 0 && m_pendingMessages >= m_maxQueueSize) {
            // 队列已满，丢弃最旧的消息
            m_queueOverflow.storeRelaxed(1);
            // it：正在检查的队列项。
            for (auto it = m_writeQueue.begin(); it != m_writeQueue.end(); ++it) {
                if (!it->flush) {
                    m_writeQueue.erase(it);
                    --m_pendingMessages;
                    break;
                }
            }
        }

        m_writeQueue.enqueue({utf8, isError, {}});
        ++m_pendingMessages;
        m_queueCondition.wakeOne();
    } else {
        // 同步写入
        QMutexLocker locker(&m_mutex);
        if (!m_accepting)
            return;
        if (!writeDirect(utf8, isError))
            m_writeFailed = true;
    }
}

/**
 * @brief 刷新异步队列和标准输出流。
 */
void ConsoleAppender::flush() {
    (void)flushWithTimeout(3000);
}

/**
 * @brief 等待写线程确认队列屏障和输出流刷新。
 * @param timeoutMs 最长等待时间（毫秒）。
 * @return 超时或输出失败时返回 false。
 */
bool ConsoleAppender::flushWithTimeout(int timeoutMs) {
    if (timeoutMs < 0)
        return false;
    const QDeadlineTimer deadline(timeoutMs);  ///< 整个等待过程的截止时间。
    if (!m_async) {
        if (!m_mutex.tryLock(timeoutMs))
            return false;
        const auto unlock = qScopeGuard([this]() { m_mutex.unlock(); });  ///< 自动释放同步输出锁。
        if (!flushStreams())
            m_writeFailed = true;
        return !m_writeFailed;
    }
    if (!m_queueMutex.tryLock(static_cast<int>(qMax<qint64>(0, deadline.remainingTime()))))
        return false;
    const auto unlock = qScopeGuard([this]() { m_queueMutex.unlock(); });  ///< 自动释放队列锁。
    if (!m_accepting)
        return false;
    const auto marker = QSharedPointer<FlushMarker>::create();  ///< 此次刷新的队列屏障。
    m_writeQueue.enqueue({{}, false, marker});
    m_queueCondition.wakeOne();
    while (!marker->done) {
        if (!m_flushCondition.wait(&m_queueMutex, deadline) && !marker->done) {
            // it：正在检查的刷新屏障或日志项。
            for (auto it = m_writeQueue.begin(); it != m_writeQueue.end(); ++it) {
                if (it->flush == marker) {
                    m_writeQueue.erase(it);
                    break;
                }
            }
            return false;
        }
    }
    return marker->success;
}

/**
 * @brief 停止异步写入线程并完成剩余输出。
 */
void ConsoleAppender::close() {
    (void)closeWithTimeout(3000);
}

/**
 * @brief 协作关闭写线程；超时时保留线程对象以供后续重试。
 * @param timeoutMs 最大等待时间（毫秒）。
 * @return 写线程完成且未发生写入错误时返回 true。
 */
bool ConsoleAppender::closeWithTimeout(int timeoutMs) {
    if (timeoutMs < 0)
        return false;
    const QDeadlineTimer deadline(timeoutMs);  ///< 关闭操作的统一截止时间。
    if (!m_closeMutex.tryLock(timeoutMs))
        return false;
    const auto unlockClose = qScopeGuard([this]() { m_closeMutex.unlock(); });  ///< 自动释放关闭锁。
    if (!m_async) {
        if (!m_mutex.tryLock(static_cast<int>(qMax<qint64>(0, deadline.remainingTime()))))
            return false;
        const auto unlock = qScopeGuard([this]() { m_mutex.unlock(); });  ///< 自动释放同步输出锁。
        m_accepting = false;
        return !m_writeFailed;
    }
    if (m_async && m_writerThread) {
        if (!m_queueMutex.tryLock(static_cast<int>(qMax<qint64>(0, deadline.remainingTime()))))
            return false;
        {
            const auto unlock = qScopeGuard([this]() { m_queueMutex.unlock(); });  ///< 防止关闭后继续入队。
            m_accepting = false;
            m_running.storeRelaxed(0);
            m_queueCondition.wakeAll();
        }
        if (!m_writerThread->wait(static_cast<unsigned long>(qMax<qint64>(0, deadline.remainingTime()))))
            return false;
        delete m_writerThread;
        m_writerThread = nullptr;
    }
    if (!m_queueMutex.tryLock(static_cast<int>(qMax<qint64>(0, deadline.remainingTime()))))
        return false;
    const auto unlock = qScopeGuard([this]() { m_queueMutex.unlock(); });  ///< 读取写线程最终错误状态。
    return !m_writeFailed;
}

/**
 * @brief 设置指定日志级别的前景颜色。
 * @param level 日志级别。
 * @param colorCode 前景颜色 ANSI 代码。
 */
void ConsoleAppender::setLevelColor(LogLevel level, const QString& colorCode) {
    m_levelColors[level] = colorCode;
}

/**
 * @brief 设置指定日志级别的背景颜色。
 * @param level 日志级别。
 * @param bgColorCode 背景颜色 ANSI 代码。
 */
void ConsoleAppender::setLevelBackground(LogLevel level, const QString& bgColorCode) {
    m_levelBackgrounds[level] = bgColorCode;
}

/**
 * @brief 根据目标输出设备判断是否可以安全输出 ANSI 颜色。
 * @param isError 是否检查标准错误流。
 * @return 目标流支持颜色时返回 true。
 */
bool ConsoleAppender::supportsColors(bool isError) {
#ifdef Q_OS_WIN
    // Windows 10+ 支持 ANSI 颜色
    HANDLE handle = GetStdHandle(isError ? STD_ERROR_HANDLE : STD_OUTPUT_HANDLE);  ///< 目标流的控制台句柄。
    DWORD mode = 0;  ///< 当前控制台模式。
    return handle && handle != INVALID_HANDLE_VALUE && GetConsoleMode(handle, &mode) &&
           SetConsoleMode(handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
#else
    // Unix/Linux/macOS 根据实际输出设备判断 ANSI 颜色支持。
    // 只有输出连接到真实终端时才启用颜色，管道、文件和测试捕获输出保持纯文本。
    const int descriptor = isError ? STDERR_FILENO : STDOUT_FILENO;  ///< 目标流的文件描述符。
    if (isatty(descriptor) != 1) {
        return false;
    }

    // TERM=dumb 明确表示终端不支持 ANSI 控制序列，不应强行覆盖用户环境。
    return qEnvironmentVariable("TERM") != QStringLiteral("dumb");
#endif
}

/**
 * @brief 为日志文本添加级别对应的颜色序列。
 * @param text 文本内容。
 * @param level 日志级别。
 */
QString ConsoleAppender::colorize(const QString& text, LogLevel level) const {
    QString result;  ///< 添加颜色控制序列后的日志文本。

    if (m_levelBackgrounds.contains(level)) {
        result += m_levelBackgrounds[level];
    }

    if (m_levelColors.contains(level)) {
        result += m_levelColors[level];
    }

    result += text;
    result += s_colorReset;

    return result;
}

/**
 * @brief 消费异步队列并写入对应输出流。
 */
void ConsoleAppender::writerThreadFunc() {
    std::unique_ptr<FileLogProcess> outputProcess;  ///< 将日志写入标准输出的辅助进程。
    std::unique_ptr<FileLogProcess> errorProcess;  ///< 将日志写入标准错误的辅助进程。
    bool outputFailed = false;  ///< 标准输出进程是否发生错误。
    bool errorFailed = false;  ///< 标准错误进程是否发生错误。
    const auto writeBatch = [&](const QByteArray& data, bool isError) {  ///< 写入并确认同一目标的日志批次。
        auto& process = isError ? errorProcess : outputProcess;  ///< 本批次使用的进程。
        bool& failed = isError ? errorFailed : outputFailed;  ///< 本目标的失败状态。
        if (failed)
            return false;
        if (!process) {
            process = std::make_unique<FileLogProcess>(&m_abortWrite);
            if (!process->openConsole(isError, 5000)) {
                failed = true;
                return false;
            }
        }
        if (!process->appendConsole(data)) {
            failed = true;
            return false;
        }
        return true;
    };
    while (true) {
        QByteArray data;  ///< 本轮发往同一标准流的日志字节。
        bool isError = false;  ///< 本轮是否写入标准错误。
        QSharedPointer<FlushMarker> marker;  ///< 本轮需要确认的刷新屏障。
        bool stopping = false;  ///< 是否已请求关闭并排空队列。
        {
            QMutexLocker locker(&m_queueMutex);  ///< 保护待处理消息及刷新屏障。
            while (m_writeQueue.isEmpty() && m_running.loadRelaxed() && !m_abortWrite.load() &&
                   !m_queueOverflow.loadRelaxed())
                m_queueCondition.wait(&m_queueMutex, 100);
            if (m_abortWrite.load())
                break;
            if (m_queueOverflow.fetchAndStoreRelaxed(0)) {
                data = QByteArrayLiteral("[WARNING] Log queue overflow, some messages were dropped\n");
                isError = m_stderrOnly;
            }
            int count = 0;  ///< 当前批次包含的队列消息数。
            while (!m_writeQueue.isEmpty() && count < 128 && data.size() < 262144) {
                const QueueEntry& next = m_writeQueue.head();  ///< 队列中下一条消息或屏障。
                if (next.flush) {
                    if (data.isEmpty())
                        marker = m_writeQueue.dequeue().flush;
                    break;
                }
                if (!data.isEmpty() && next.isError != isError)
                    break;
                const QueueEntry entry = m_writeQueue.dequeue();  ///< 本轮取出的普通日志消息。
                --m_pendingMessages;
                if (data.isEmpty())
                    isError = entry.isError;
                data.append(entry.data);
                ++count;
            }
            stopping = !m_running.loadRelaxed() && m_writeQueue.isEmpty() && data.isEmpty() && !marker;
        }
        if (stopping)
            break;
        if (!data.isEmpty() && !writeBatch(data, isError)) {
            QMutexLocker locker(&m_queueMutex);  ///< 保存目标流写入失败状态。
            m_writeFailed = true;
        }
        if (marker) {
            const bool outputFlushed = !outputProcess || (!outputFailed && outputProcess->flush());
            ///< 标准输出进程的刷新结果。
            const bool errorFlushed = !errorProcess || (!errorFailed && errorProcess->flush());
            ///< 标准错误进程的刷新结果。
            QMutexLocker locker(&m_queueMutex);  ///< 确认等待中的刷新屏障。
            if (!outputFlushed || !errorFlushed)
                m_writeFailed = true;
            marker->success = !m_writeFailed;
            marker->done = true;
            m_flushCondition.wakeAll();
        }
    }
    const auto closeProcess = [&](std::unique_ptr<FileLogProcess>& process, bool failed) {  ///< 关闭一个目标进程。
        if (!process)
            return true;
        if (failed || m_abortWrite.load()) {
            process->terminate();
            return false;
        }
        return process->close();
    };
    const bool outputClosed = closeProcess(outputProcess, outputFailed);  ///< 标准输出进程的关闭结果。
    const bool errorClosed = closeProcess(errorProcess, errorFailed);  ///< 标准错误进程的关闭结果。
    if (!outputClosed || !errorClosed) {
        QMutexLocker locker(&m_queueMutex);  ///< 保留最终关闭错误。
        m_writeFailed = true;
        m_flushCondition.wakeAll();
    }
}

/**
 * @brief 将日志字节写入标准输出或标准错误流。
 * @param data 数据缓冲区。
 * @param isError 是否为错误输出。
 */
bool ConsoleAppender::writeDirect(const QByteArray& data, bool isError) {
    FILE* out = isError ? stderr : stdout;  ///< 同步模式使用的标准流。
    const size_t written = fwrite(data.constData(), 1, static_cast<size_t>(data.size()), out);  ///< 已写入字节数。
    return written == static_cast<size_t>(data.size()) && fflush(out) == 0;
}

/**
 * @brief 刷新同步输出使用的标准流。
 * @return 两个标准流均刷新成功时返回 true。
 */
bool ConsoleAppender::flushStreams() {
    const bool outputFlushed = fflush(stdout) == 0;  ///< 标准输出刷新结果。
    const bool errorFlushed = fflush(stderr) == 0;  ///< 标准错误刷新结果。
    return outputFlushed && errorFlushed;
}

}  // namespace EasyKiConverter
