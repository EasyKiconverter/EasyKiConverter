#include "FileLogProcess.h"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QDir>
#include <QJsonDocument>

#ifdef Q_OS_WIN
#    include <windows.h>
#endif

namespace EasyKiConverter {

FileLogProcess::FileLogProcess(const std::atomic_bool* cancel, const QProcessEnvironment& environment)
    : m_process(std::make_unique<QProcess>()), m_cancel(cancel) {
    QProcessEnvironment childEnvironment = environment;  ///< 辅助进程的环境及父进程身份。
#ifdef Q_OS_LINUX
    childEnvironment.insert(QStringLiteral("EASYKI_LOG_PARENT_PID"),
                            QString::number(QCoreApplication::applicationPid()));
#endif
    m_process->setProcessEnvironment(childEnvironment);
}

FileLogProcess::~FileLogProcess() {
    const int waitMs =
        m_reapDeadline.isForever() ? 1000 : static_cast<int>(qMin<qint64>(1000, m_reapDeadline.remainingTime()));
    ///< 保留普通析构时限，致命路径预算耗尽时仍发出终止请求。
    if (terminate(waitMs))
        return;

    // QProcess 的析构会无界等待仍未退出的子进程。将其转交应用线程，
    // 等系统最终结束该进程时再回收；没有事件循环时由操作系统在进程退出时回收资源。
    // 关闭请求管道，使子进程在受阻 I/O 恢复后读到 EOF 并自行退出。
    m_process->closeWriteChannel();
    QProcess* pending = m_process.release();  ///< 等待操作系统最终结束的辅助进程。
    if (QCoreApplication::instance() && !QCoreApplication::closingDown()) {
        QObject::connect(pending, &QProcess::finished, pending, &QObject::deleteLater);
        pending->moveToThread(QCoreApplication::instance()->thread());
    }
}

/**
 * @brief 在指定时限内启动文件日志进程并打开目标文件。
 * @param path 日志文件路径。
 * @param maxSize 单个文件的滚动大小。
 * @param maxFiles 保留的日志文件数量。
 * @param timeoutMs 初始化总时限（毫秒）。
 * @param sharedFile 是否协调多个进程对同一文件的访问。
 * @return 子进程确认文件可用时返回 true。
 */
bool FileLogProcess::open(const QString& path, qint64 maxSize, int maxFiles, int timeoutMs, bool sharedFile) {
    if (timeoutMs < 0) {
        m_lastError = QStringLiteral("Invalid log worker startup timeout");
        return false;
    }
    const QDeadlineTimer deadline(timeoutMs);  ///< 子进程启动和文件初始化共用的时限。
    m_process->setStandardErrorFile(QProcess::nullDevice());
    m_process->start(QCoreApplication::applicationFilePath(), {QStringLiteral("--internal-log-writer")});
    if (!m_process->waitForStarted(static_cast<int>(qMax<qint64>(0, deadline.remainingTime())))) {
        m_lastError = QStringLiteral("Failed to start log worker: %1").arg(m_process->errorString());
        return false;
    }
    const QJsonObject request{{QStringLiteral("op"), QStringLiteral("open")},
                              {QStringLiteral("path"), path},
                              {QStringLiteral("max_size"), maxSize},
                              {QStringLiteral("max_files"), maxFiles},
                              {QStringLiteral("shared"), sharedFile}};  ///< 日志文件初始化请求。
    return exchange(request, static_cast<int>(qMax<qint64>(0, deadline.remainingTime())));
}

/**
 * @brief 启动继承目标标准流的控制台日志进程。
 * @param isError 是否使用标准错误作为输出目标。
 * @param timeoutMs 启动和初始化总时限（毫秒）。
 * @return 子进程确认准备就绪时返回 true。
 */
bool FileLogProcess::openConsole(bool isError, int timeoutMs) {
    if (timeoutMs < 0) {
        m_lastError = QStringLiteral("Invalid console worker startup timeout");
        return false;
    }
    const QDeadlineTimer deadline(timeoutMs);  ///< 子进程启动及初始化共用的时限。
    m_process->setProcessChannelMode(isError ? QProcess::ForwardedErrorChannel : QProcess::ForwardedOutputChannel);
    m_process->setReadChannel(isError ? QProcess::StandardOutput : QProcess::StandardError);
    QString program = QCoreApplication::applicationFilePath();  ///< 支持内部日志协议的可执行程序。
#ifdef Q_OS_WIN
    HANDLE inherited = nullptr;  ///< 仅在真实控制台路径使用的可继承句柄副本。
    const HANDLE target = GetStdHandle(isError ? STD_ERROR_HANDLE : STD_OUTPUT_HANDLE);  ///< 当前目标标准流。
    DWORD mode = 0;  ///< 用于判断目标是否为真实控制台的模式。
    if (target && target != INVALID_HANDLE_VALUE && GetConsoleMode(target, &mode)) {
        if (!DuplicateHandle(
                GetCurrentProcess(), target, GetCurrentProcess(), &inherited, 0, TRUE, DUPLICATE_SAME_ACCESS)) {
            m_lastError = QStringLiteral("Failed to duplicate console handle: Windows error %1").arg(GetLastError());
            return false;
        }
        program = QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("easyki-log-worker.exe"));
        m_process->setCreateProcessArgumentsModifier([inherited, isError](QProcess::CreateProcessArguments* args) {
            // 控制台子系统进程继承当前控制台，另一标准流仍用于协议确认。
            args->flags &= ~CREATE_NO_WINDOW;
            args->startupInfo->dwFlags |= STARTF_USESTDHANDLES;
            if (isError)
                args->startupInfo->hStdError = inherited;
            else
                args->startupInfo->hStdOutput = inherited;
        });
    }
#endif
    m_process->start(
        program,
        {QStringLiteral("--internal-console-writer"), isError ? QStringLiteral("stderr") : QStringLiteral("stdout")});
#ifdef Q_OS_WIN
    if (inherited) {
        m_process->setCreateProcessArgumentsModifier({});
        CloseHandle(inherited);
    }
#endif
    if (!m_process->waitForStarted(static_cast<int>(qMax<qint64>(0, deadline.remainingTime())))) {
        m_lastError = QStringLiteral("Failed to start console worker: %1").arg(m_process->errorString());
        return false;
    }
    return exchange({{QStringLiteral("op"), QStringLiteral("open")}},
                    static_cast<int>(qMax<qint64>(0, deadline.remainingTime())));
}

/**
 * @brief 向控制台辅助进程发送原始日志字节。
 * @param data 待输出的原始字节。
 * @param timeoutMs 应答时限（毫秒），负数表示等待至取消。
 * @return 子进程确认写入成功时返回 true。
 */
bool FileLogProcess::appendConsole(const QByteArray& data, int timeoutMs) {
    const QJsonObject request{{QStringLiteral("op"), QStringLiteral("append")},
                              {QStringLiteral("data"), QString::fromLatin1(data.toBase64())}};  ///< 原始字节请求。
    return exchange(request, timeoutMs);
}

/**
 * @brief 将日志批次及滚动配置发送给文件辅助进程。
 * @param messages 格式化后的日志消息。
 * @param timeoutMs 应答时限（毫秒），负数表示等待至取消。
 * @param maxSize 可选的滚动大小。
 * @param maxFiles 可选的保留文件数量。
 * @return 子进程确认批次写入成功时返回 true。
 */
bool FileLogProcess::append(const QJsonArray& messages, int timeoutMs, qint64 maxSize, int maxFiles) {
    QJsonObject request{{QStringLiteral("op"), QStringLiteral("append")},
                        {QStringLiteral("messages"), messages}};  ///< 批量写入及可选滚动配置。
    if (maxFiles > 0) {
        request.insert(QStringLiteral("max_size"), maxSize);
        request.insert(QStringLiteral("max_files"), maxFiles);
    }
    return exchange(request, timeoutMs);
}

/**
 * @brief 请求辅助进程刷新输出并等待确认。
 * @param timeoutMs 应答时限（毫秒），负数表示等待至取消。
 * @return 子进程确认刷新成功时返回 true。
 */
bool FileLogProcess::flush(int timeoutMs) {
    return exchange({{QStringLiteral("op"), QStringLiteral("flush")}}, timeoutMs);
}

/**
 * @brief 请求辅助进程关闭并等待其退出。
 * @param timeoutMs 应答与退出共享的时限（毫秒），负数表示等待至取消。
 * @return 子进程正常退出时返回 true。
 */
bool FileLogProcess::close(int timeoutMs) {
    const QDeadlineTimer deadline = timeoutMs < 0 ? QDeadlineTimer(QDeadlineTimer::Forever) : QDeadlineTimer(timeoutMs);
    ///< 关闭应答及子进程退出共用的截止时间。
    if (!exchange({{QStringLiteral("op"), QStringLiteral("close")}}, timeoutMs))
        return false;
    while (m_process->state() != QProcess::NotRunning) {
        if (m_cancel && m_cancel->load()) {
            m_lastError = QStringLiteral("Log worker close cancelled");
            return false;
        }
        if (deadline.hasExpired()) {
            m_lastError = QStringLiteral("Log worker close timed out");
            return false;
        }
        const int interval = deadline.isForever() ? 50 : static_cast<int>(qMin<qint64>(50, deadline.remainingTime()));
        ///< 本次等待子进程退出的最长时间。
        m_process->waitForFinished(interval);
    }
    if (m_process->exitStatus() != QProcess::NormalExit || m_process->exitCode() != 0) {
        m_lastError = QStringLiteral("Log worker exited abnormally");
        return false;
    }
    return true;
}

/**
 * @brief 请求终止辅助进程并在时限内等待回收。
 * @param timeoutMs 最长等待时间（毫秒）。
 * @return 子进程已退出时返回 true。
 */
bool FileLogProcess::terminate(int timeoutMs) {
    if (timeoutMs < 0) {
        m_lastError = QStringLiteral("Invalid log worker termination timeout");
        return false;
    }
    if (m_process->state() != QProcess::NotRunning) {
        m_process->kill();
        if (!m_process->waitForFinished(timeoutMs) && m_process->state() != QProcess::NotRunning) {
            m_lastError = QStringLiteral("Log worker did not exit after termination request");
            return false;
        }
    }
    return true;
}

/**
 * @brief 发送协议请求并等待辅助进程确认。
 * @param request 待发送的协议请求。
 * @param timeoutMs 应答时限（毫秒），负数表示等待至取消。
 * @return 收到成功应答时返回 true。
 */
bool FileLogProcess::exchange(const QJsonObject& request, int timeoutMs) {
    const QDeadlineTimer deadline = timeoutMs < 0 ? QDeadlineTimer(QDeadlineTimer::Forever) : QDeadlineTimer(timeoutMs);
    ///< 当前请求的最长等待时间。
    QByteArray line = QJsonDocument(request).toJson(QJsonDocument::Compact);  ///< 序列化后的请求。
    line.append('\n');
    if (m_process->write(line) != line.size()) {
        m_lastError = QStringLiteral("Failed to send log worker request: %1").arg(m_process->errorString());
        return false;
    }
    while (!m_process->canReadLine()) {
        if (m_cancel && m_cancel->load()) {
            m_lastError = QStringLiteral("Log worker request cancelled");
            return false;
        }
        if (deadline.hasExpired()) {
            m_lastError = QStringLiteral("Log worker request timed out");
            return false;
        }
        const int interval = deadline.isForever() ? 50 : static_cast<int>(qMin<qint64>(50, deadline.remainingTime()));
        ///< 本次等待的最长时间，定期检查取消标志。
        if (!m_process->waitForReadyRead(interval) && m_process->state() == QProcess::NotRunning &&
            !m_process->canReadLine()) {
            m_lastError = QStringLiteral("Log worker exited before acknowledging request");
            return false;
        }
    }
    QJsonParseError error;  ///< 子进程应答的解析结果。
    const QJsonDocument document = QJsonDocument::fromJson(m_process->readLine(), &error);  ///< 当前请求的应答。
    if (error.error != QJsonParseError::NoError || !document.isObject() ||
        !document.object().value(QStringLiteral("ok")).isBool()) {
        m_lastError = QStringLiteral("Invalid log worker response");
        return false;
    }
    const QJsonObject response = document.object();  ///< 已验证格式的应答。
    if (!response.value(QStringLiteral("ok")).toBool()) {
        m_lastError = response.value(QStringLiteral("error")).toString(QStringLiteral("Log worker failed"));
        return false;
    }
    return true;
}

}  // namespace EasyKiConverter
