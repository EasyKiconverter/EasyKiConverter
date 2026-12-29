#include "FileAppender.h"

#include "FileLogProcess.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDeadlineTimer>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QStandardPaths>

#include <algorithm>
#include <limits>

#ifdef Q_OS_UNIX
#    include <sys/stat.h>
#endif

namespace EasyKiConverter {

// 允许的日志目录列表（相对于用户数据目录或应用目录）
static const QStringList s_allowedDirs = {
    ///< 允许的日志目录相对路径列表。
    QString(),  // 应用程序目录
    "logs",  // logs 子目录
    "log",  // log 子目录
};

/**
 * @brief 创建文件输出器并验证日志文件路径。
 * @param filePath 日志文件路径。
 * @param maxSize 单个日志文件允许的最大字节数。
 * @param maxFiles 保留的日志文件数量上限。
 * @param async 是否启用异步日志写入。
 * @param sharedFile 是否启用跨进程协调。
 * @param deferred 是否延迟启动异步日志写线程。
 */
FileAppender::FileAppender(const QString& filePath,
                           qint64 maxSize,
                           int maxFiles,
                           bool async,
                           bool sharedFile,
                           bool deferred)
    // 初始化日志滚动、异步写入和路径状态。
    : m_sharedFile(sharedFile), m_maxSize(maxSize), m_maxFiles(qMax(1, maxFiles)), m_async(async) {
    if (m_async) {
        // 异步模式也必须先完成路径校验，避免为目录等无效目标启动写线程和日志子进程。
        if (!validateAndNormalizePath(filePath) || QFileInfo(m_filePath).isDir()) {
            m_lastError = QStringLiteral("Invalid or unsafe file path: %1").arg(filePath);
            m_pathValid = false;
            m_writeFailed = true;
            return;
        }
        m_workerInputPath = filePath;
        m_running.storeRelaxed(1);
        m_writerThread = QThread::create([this]() { writerThreadFunc(); });
        if (deferred) {
            // 先允许有界入队，实际文件可用性由后台线程确认。
            m_deferred = true;
            m_pathValid = !filePath.isEmpty();
            return;
        }
        m_writerThread->start();
        bool initialized = false;  ///< 子进程是否在启动时限内完成初始化。
        {
            QMutexLocker locker(&m_queueMutex);  ///< 等待写线程报告初始化结果。
            const QDeadlineTimer deadline(6500);  ///< 子进程启动和文件打开的总等待时间。
            while (!m_initDone && m_initCondition.wait(&m_queueMutex, deadline)) {
            }
            initialized = m_initDone;
            if (!initialized) {
                m_abortWrite.store(true);
                m_pathValid = false;
            }
        }
        if (!initialized) {
            QMutexLocker locker(&m_fileMutex);  ///< 保存初始化超时诊断。
            m_lastError = QStringLiteral("Timed out initializing log file: %1").arg(m_filePath);
        }
        return;
    }
    // 验证和规范化路径
    if (!validateAndNormalizePath(filePath)) {
        m_lastError = "Invalid or unsafe file path: " + filePath;
        m_pathValid = false;
        return;
    }

    m_pathValid = true;

#ifdef Q_OS_UNIX
    // 命名管道在没有接收端时打开即可能永久阻塞，不能作为日志文件。
    struct stat pathInfo{};  ///< 已存在日志目标的设备类型。

    const QByteArray nativePath = QFile::encodeName(m_filePath);  ///< 用于检查设备类型的本地路径。
    if (::stat(nativePath.constData(), &pathInfo) == 0 && S_ISFIFO(pathInfo.st_mode)) {
        m_lastError = QStringLiteral("Cannot use named pipe as log file: %1").arg(m_filePath);
        m_pathValid = false;
        return;
    }
#endif

    // 确保目录存在
    QFileInfo fileInfo(m_filePath);  ///< 日志文件的文件信息。
    QDir dir = fileInfo.absoluteDir();  ///< 日志文件所在目录。
    if (!dir.exists()) {
        if (!dir.mkpath(".")) {
            m_lastError = "Failed to create directory: " + dir.absolutePath();
            m_pathValid = false;
            return;
        }
    }

    // 打开文件
    if (!openFile()) {
        m_lastError = QStringLiteral("Failed to open log file %1: %2").arg(m_filePath, m_file.errorString());
        m_pathValid = false;
        return;
    }
}

/**
 * @brief 关闭文件输出器并刷新剩余日志。
 */
FileAppender::~FileAppender() {
    if (!closeWithTimeout(3000) && m_writerThread) {
        m_abortWrite.store(true);
        m_writerThread->wait();
        delete m_writerThread;
        m_writerThread = nullptr;
        QMutexLocker locker(&m_fileMutex);  ///< 写线程结束后关闭文件。
        m_file.close();
    }
}

/**
 * @brief 校验并规范化日志文件路径。
 * @param filePath 待校验的日志文件路径。
 * @return 路径安全且规范化成功时返回 true。
 */
bool FileAppender::validateAndNormalizePath(const QString& filePath) {
    if (filePath.isEmpty()) {
        return false;
    }

    // 检查路径中的危险字符和模式
    QString cleanPath = filePath;  ///< 待校验的清理后路径文本。

    // 检查路径遍历攻击模式
    if (cleanPath.contains("..") || cleanPath.contains("~")) {
        return false;
    }

    // 检查绝对路径是否指向系统敏感目录
    QFileInfo fileInfo(cleanPath);  ///< 输入日志路径的文件信息。
    if (fileInfo.isDir()) {
        // 目录不能作为日志文件，否则异步子进程打开时行为依赖平台。
        return false;
    }
    QString absolutePath = fileInfo.absoluteFilePath();  ///< 日志路径的绝对形式。

    // 规范化路径（解析符号链接等）
    QDir dir = fileInfo.absoluteDir();  ///< 日志文件所在的绝对目录。
    m_baseDir = dir.absolutePath();

    // 获取规范的绝对路径
    QString canonicalDir = dir.canonicalPath();  ///< 解析符号链接后的目录路径。
    if (!canonicalDir.isEmpty()) {
        m_baseDir = canonicalDir;
    }

    // 检查路径是否在允许的目录范围内
    if (!isPathInAllowedDir(absolutePath)) {
        return false;
    }

    // 存储规范化的路径
    m_filePath = absolutePath;
    m_canonicalPath = absolutePath;

    return true;
}

/**
 * @brief 检查路径是否位于允许的日志目录范围内。
 * @param path 待检查的日志文件路径。
 * @return 路径位于允许目录内时返回 true。
 */
bool FileAppender::isPathInAllowedDir(const QString& path) const {
    // 允许的根目录列表
    QStringList allowedRoots;  ///< 允许的日志根目录列表。

    // 应用程序目录
    if (QCoreApplication::instance()) {
        allowedRoots << QCoreApplication::applicationDirPath();
    }

    // 用户数据目录
    allowedRoots << QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    allowedRoots << QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    const QDir temporaryDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation));  ///< 系统临时目录。
    // macOS 上 /var 与 /private/var 可指向同一临时目录，调用方可能已解析链接。
    allowedRoots << temporaryDir.absolutePath() << temporaryDir.canonicalPath();

    // 用户主目录
    allowedRoots << QDir::homePath();

    // 当前工作目录
    allowedRoots << QDir::currentPath();

    // 检查路径是否在允许的根目录下
    for (const QString& root : allowedRoots) {
        if (!root.isEmpty() && path.startsWith(root.endsWith('/') ? root : root + '/')) {
            return true;
        }
    }

    return false;
}

/**
 * @brief 将日志记录追加到文件或异步队列。
 * @param record 待写入的日志记录。
 * @param formatted 已格式化的日志文本。
 */
void FileAppender::append(const LogRecord& record, const QString& formatted) {
    Q_UNUSED(record);

    if (!m_pathValid) {
        return;
    }

    if (m_async) {
        // 异步写入：加入队列（带大小限制）
        QMutexLocker locker(&m_queueMutex);
        if (!m_accepting)
            return;

        if (m_deferred) {
            m_deferred = false;
            m_writerThread->start();
        }
        // 检查队列大小
        if (m_maxQueueSize > 0 && m_pendingMessages >= m_maxQueueSize) {
            // 队列已满，设置溢出标记并丢弃最旧的消息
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

        m_writeQueue.enqueue({formatted, {}});
        ++m_pendingMessages;
        m_queueCondition.wakeOne();
    } else {
        // 同步写入
        QMutexLocker locker(&m_fileMutex);  ///< 防止同步关闭时重新打开文件。
        if (!m_accepting)
            return;
        if (!writeDirect(formatted))
            m_writeFailed = true;
    }
}

/**
 * @brief 将同步文件的最后一次磁盘操作交给可终止的辅助进程。
 * @param record 需要写入的致命记录。
 * @param deadline 整个致命记录分发的截止时间。
 * @return 辅助进程确认写入并刷新时返回 true。
 */
bool FileAppender::appendFinalRecord(const LogRecord& record, const QDeadlineTimer& deadline) {
    if (m_async || !m_pathValid || deadline.hasExpired() || !m_fileMutex.tryLock())
        return false;
    const auto unlock = qScopeGuard([this] { m_fileMutex.unlock(); });  ///< 防止同步写入或滚动同时访问目标。
    if (!m_accepting)
        return false;

    const QJsonArray messages{formatRecord(record)};  ///< 保留显式文件的常规格式。
    FileLogProcess process;  ///< 由子进程承担文件打开、滚动和写入。
    process.limitReapingTo(deadline);
    if (!process.open(m_filePath, maxSize(), maxFiles(), static_cast<int>(deadline.remainingTime()), m_sharedFile))
        return false;
    return !deadline.hasExpired() && process.append(messages, static_cast<int>(deadline.remainingTime()));
}

/**
 * @brief 刷新异步队列和日志文件。
 */
void FileAppender::flush() {
    (void)flushWithTimeout(5000);
}

/**
 * @brief 等待写线程确认队列屏障和文件刷新。
 * @param timeoutMs 最长等待时间（毫秒）。
 * @return 超时、文件不可用或写入失败时返回 false。
 */
bool FileAppender::flushWithTimeout(int timeoutMs) {
    if (timeoutMs < 0)
        return false;
    const QDeadlineTimer deadline(timeoutMs);  ///< 整个等待过程的截止时间。
    if (!m_pathValid)
        return false;
    if (!m_async) {
        if (!m_fileMutex.tryLock(timeoutMs))
            return false;
        const auto unlock = qScopeGuard([this]() { m_fileMutex.unlock(); });  ///< 自动释放文件锁。
        if (!m_file.isOpen() || !m_file.flush()) {
            m_lastError = QStringLiteral("Failed to flush log file %1: %2").arg(m_filePath, m_file.errorString());
            m_writeFailed = true;
        }
        return !m_writeFailed;
    }
    if (!m_queueMutex.tryLock(static_cast<int>(qMax<qint64>(0, deadline.remainingTime()))))
        return false;
    const auto unlock = qScopeGuard([this]() { m_queueMutex.unlock(); });  ///< 自动释放队列锁。
    if (!m_accepting)
        return false;
    if (m_deferred)
        return true;
    const auto marker = QSharedPointer<FlushMarker>::create();  ///< 此次刷新的队列屏障。
    m_writeQueue.enqueue({{}, marker});
    m_queueCondition.wakeOne();
    while (!marker->done) {
        if (m_initDone && !m_pathValid.load())
            return false;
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
 * @brief 停止异步线程并关闭日志文件。
 */
void FileAppender::close() {
    (void)closeWithTimeout(3000);
}

/**
 * @brief 协作关闭写线程；超时时保留线程对象以供后续重试。
 * @param timeoutMs 最大等待时间（毫秒）。
 * @return 写线程和文件成功关闭时返回 true。
 */
bool FileAppender::closeWithTimeout(int timeoutMs) {
    if (timeoutMs < 0)
        return false;
    const QDeadlineTimer deadline(timeoutMs);  ///< 关闭操作的统一截止时间。
    if (!m_closeMutex.tryLock(timeoutMs))
        return false;
    const auto unlockClose = qScopeGuard([this]() { m_closeMutex.unlock(); });  ///< 自动释放关闭锁。
    if (m_async && m_writerThread) {
        if (!m_queueMutex.tryLock(static_cast<int>(qMax<qint64>(0, deadline.remainingTime()))))
            return false;
        {
            const auto unlock = qScopeGuard([this]() { m_queueMutex.unlock(); });  ///< 防止关闭后继续入队。
            m_accepting = false;
            m_running.storeRelaxed(0);
            m_queueCondition.wakeAll();
        }
        if (!m_writerThread->wait(static_cast<unsigned long>(qMax<qint64>(0, deadline.remainingTime())))) {
            // 可选输出器关闭超时后取消受阻通信；显式日志仍可在设备恢复后再次等待。
            if (!affectsOutcome())
                m_abortWrite.store(true);
            return false;
        }
        delete m_writerThread;
        m_writerThread = nullptr;
    }

    if (m_async) {
        if (!m_queueMutex.tryLock(static_cast<int>(qMax<qint64>(0, deadline.remainingTime()))))
            return false;
        const auto unlock = qScopeGuard([this]() { m_queueMutex.unlock(); });  ///< 读取写线程的最终刷新结果。
        return !m_writeFailed;
    }

    bool flushed = true;  ///< 最终文件刷新结果。
    if (!m_fileMutex.tryLock(static_cast<int>(qMax<qint64>(0, deadline.remainingTime()))))
        return false;
    const auto unlockFile = qScopeGuard([this]() { m_fileMutex.unlock(); });  ///< 自动释放文件锁。
    m_accepting = false;
    if (m_file.isOpen()) {
        flushed = m_file.flush();
        if (!flushed)
            m_lastError = QStringLiteral("Failed to flush log file %1: %2").arg(m_filePath, m_file.errorString());
        m_file.close();
    }
    if (!flushed)
        m_writeFailed = true;
    return flushed && !m_writeFailed && m_pathValid.load();
}

/**
 * @brief 打开当前日志文件并验证路径安全性。
 */
bool FileAppender::openFile() {
    QMutexLocker locker(&m_fileMutex);

    if (m_file.isOpen()) {
        m_file.close();
    }

    m_file.setFileName(m_filePath);

    // 验证文件路径没有被篡改
    QFileInfo fileInfo(m_file);  ///< 当前日志文件的文件信息。
    if (!isPathInAllowedDir(fileInfo.absoluteFilePath())) {
        return false;
    }

    return m_file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text);
}

/**
 * @brief 滚动当前日志文件并清理旧文件。
 * @return 滚动和重新打开成功时返回 true。
 */
bool FileAppender::rollOver() {
    // 使用递归锁，允许在 writeDirect 中调用
    QMutexLocker locker(&m_fileMutex);

    if (m_file.isOpen()) {
        if (!m_file.flush()) {
            m_lastError =
                QStringLiteral("Failed to flush log file %1 during rollover: %2").arg(m_filePath, m_file.errorString());
            m_pathValid = false;
            m_file.close();
            return false;
        }
        m_file.close();
    }

    // 只保留当前文件时，不生成历史文件。
    if (m_maxFiles <= 1) {
        if (!cleanupOldFiles()) {
            m_pathValid = false;
            return false;
        }
        if (!QFile::remove(m_filePath)) {
            m_pathValid = false;
            m_lastError = QStringLiteral("Failed to remove log file during rollover: %1").arg(m_filePath);
            return false;
        }
        if (!openFile()) {
            m_pathValid = false;
            m_lastError = QStringLiteral("Failed to reopen log file %1: %2").arg(m_filePath, m_file.errorString());
            return false;
        }
        return true;
    }

    // 同一秒内可能多次滚动，序号必须大于仍保留的同秒历史文件。
    const QFileInfo activeFile(m_filePath);  ///< 当前日志文件的路径信息。
    const QString timestamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss"));  ///< 滚动时间。
    const QString prefix = activeFile.baseName() + QLatin1Char('_') + timestamp + QLatin1Char('_');  ///< 同秒文件前缀。
    const QString suffix = activeFile.completeSuffix().isEmpty()
                               ? QString()
                               : QLatin1Char('.') + activeFile.completeSuffix();  ///< 历史文件扩展名。
    const QDir directory = activeFile.absoluteDir();  ///< 历史日志所在目录。
    const QStringList directoryFiles = directory.entryList(QDir::Files | QDir::Hidden);  ///< 日志目录中的文件。
    int highest = 0;  ///< 同秒已使用的最大合法序号。
    // name：当前检查的目录文件名。
    for (const QString& name : directoryFiles) {
        if (!name.startsWith(prefix) || !name.endsWith(suffix) || name.size() <= prefix.size() + suffix.size())
            continue;
        const QString number = name.mid(prefix.size(), name.size() - prefix.size() - suffix.size());  ///< 文件序号。
        bool valid = false;  ///< 文件名中的序号是否有效。
        const int value = number.toInt(&valid);  ///< 当前文件的序号值。
        if (valid)
            highest = qMax(highest, value);
    }
    if (highest == std::numeric_limits<int>::max()) {
        m_pathValid = false;
        m_lastError = QStringLiteral("No available log rollover name for: %1").arg(m_filePath);
        return false;
    }
    const QString sequence = QString::number(highest + 1).rightJustified(10, QLatin1Char('0'));  ///< 新文件的滚动序号。
    const QString rolledName = directory.filePath(prefix + sequence + suffix);  ///< 本次滚动的目标路径。

    if (!QFile::rename(m_filePath, rolledName)) {
        m_pathValid = false;
        m_lastError = QStringLiteral("Failed to rename log file during rollover: %1").arg(m_filePath);
        return false;
    }

    // 重新打开新文件
    m_file.setFileName(m_filePath);
    if (!m_file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
        m_pathValid = false;
        m_lastError = QStringLiteral("Failed to reopen log file %1: %2").arg(m_filePath, m_file.errorString());
        return false;
    }
    // 只有当前日志成功归档并重新打开后才清理历史文件。
    if (!cleanupOldFiles()) {
        m_pathValid = false;
        return false;
    }
    return true;
}

/**
 * @brief 删除超过数量限制的历史日志文件。
 * @return 删除成功或无需删除时返回 true。
 */
bool FileAppender::cleanupOldFiles() {
    // 注意：此函数在 rollOver 中调用，已持有 m_fileMutex
    QDir dir = QFileInfo(m_filePath).absoluteDir();  ///< 日志文件所在目录。
    QString baseName = QFileInfo(m_filePath).baseName();  ///< 日志文件基础名称。
    QString suffix = QFileInfo(m_filePath).completeSuffix();  ///< 日志文件完整扩展名。
    const QString extension = suffix.isEmpty() ? QString() : QLatin1Char('.') + suffix;  ///< 历史文件扩展名。
    /**
     * @brief 匹配本日志器生成的历史文件名。
     */
    const QRegularExpression pattern(
        QStringLiteral("\\A%1_\\d{8}_\\d{6}_\\d+%2\\z")
            .arg(QRegularExpression::escape(baseName), QRegularExpression::escape(extension)));
    const QStringList directoryFiles = dir.entryList(QDir::Files | QDir::Hidden, QDir::Name);  ///< 目录中的文件。
    QStringList files;  ///< 按名称筛选的历史日志文件列表。
    // name：当前筛选的历史文件名。
    for (const QString& name : directoryFiles) {
        if (pattern.match(name).hasMatch())
            files.append(name);
    }

    // 兼容旧版未补零的序号，同一秒内按实际数值从旧到新排序。
    std::sort(files.begin(), files.end(), [&suffix](const QString& left, const QString& right) {
        const int suffixLength = suffix.isEmpty() ? 0 : suffix.size() + 1;  ///< 扩展名及分隔符的长度。
        const QString leftBase = left.left(left.size() - suffixLength);  ///< 不含扩展名的左侧文件名。
        const QString rightBase = right.left(right.size() - suffixLength);  ///< 不含扩展名的右侧文件名。
        const qsizetype leftSeparator = leftBase.lastIndexOf(QLatin1Char('_'));  ///< 左侧文件序号分隔符。
        const qsizetype rightSeparator = rightBase.lastIndexOf(QLatin1Char('_'));  ///< 右侧文件序号分隔符。
        if (leftSeparator >= 0 && rightSeparator >= 0 &&
            leftBase.left(leftSeparator) == rightBase.left(rightSeparator)) {
            bool leftValid = false;  ///< 左侧序号是否有效。
            bool rightValid = false;  ///< 右侧序号是否有效。
            const int leftIndex = leftBase.mid(leftSeparator + 1).toInt(&leftValid);  ///< 左侧序号。
            const int rightIndex = rightBase.mid(rightSeparator + 1).toInt(&rightValid);  ///< 右侧序号。
            if (leftValid && rightValid && leftIndex != rightIndex)
                return leftIndex < rightIndex;
        }
        return left < right;
    });

    // 删除超出数量限制的旧文件
    while (files.size() > m_maxFiles - 1) {
        QString toRemove = dir.absoluteFilePath(files.takeFirst());  ///< 当前待删除的超限日志路径。
        QFile oldFile(toRemove);  ///< 当前需要删除的历史日志文件。
        if (!oldFile.remove() && QFileInfo::exists(toRemove)) {
            m_lastError = QStringLiteral("Failed to remove old log file %1: %2").arg(toRemove, oldFile.errorString());
            return false;
        }
    }
    return true;
}

/**
 * @brief 消费异步日志队列并写入文件。
 */
void FileAppender::writerThreadFunc() {
    FileLogProcess process(&m_abortWrite);  ///< 当前写线程管理的文件日志子进程。
    const bool initialized = process.open(m_workerInputPath, m_maxSize.load(), m_maxFiles.load(), 5000, m_sharedFile);
    ///< 文件初始化结果。
    if (!initialized) {
        QMutexLocker locker(&m_fileMutex);  ///< 保存子进程初始化诊断。
        m_lastError =
            QStringLiteral("Failed to initialize log file %1: %2").arg(m_workerInputPath, process.lastError());
    }
    {
        QMutexLocker locker(&m_queueMutex);  ///< 通知构造线程初始化已完成。
        m_pathValid = initialized && !m_abortWrite.load();
        m_initDone = true;
        m_writeFailed = !m_pathValid.load();
        if (m_writeFailed) {
            m_accepting = false;
            m_writeQueue.clear();
            m_pendingMessages = 0;
            m_flushCondition.wakeAll();
        }
        m_initCondition.wakeAll();
    }
    if (!m_pathValid.load())
        return;

    bool failed = false;  ///< 子进程是否已经报告设备或通信失败。
    while (true) {
        QJsonArray messages;  ///< 本轮发送给子进程的日志批次。
        QSharedPointer<FlushMarker> marker;  ///< 日志批次之后需要确认的刷新屏障。
        bool stopping = false;  ///< 队列排空且已请求关闭。
        {
            QMutexLocker locker(&m_queueMutex);  ///< 保护消息队列和刷新屏障。
            while (m_writeQueue.isEmpty() && m_running.loadRelaxed() && !m_abortWrite.load() &&
                   !m_queueOverflow.loadRelaxed())
                m_queueCondition.wait(&m_queueMutex, 100);
            if (m_abortWrite.load())
                break;
            if (m_queueOverflow.fetchAndStoreRelaxed(0)) {
                // 默认错误文件仅保存错误级别；溢出意味着错误记录已经丢失。
                if (m_sharedFile)
                    messages.append(
                        QStringLiteral("[%1] [ERROR] [Core] 错误日志队列溢出，部分记录已丢失")
                            .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz"))));
                else
                    messages.append(
                        QStringLiteral("[WARNING] Log queue overflow occurred, some messages were dropped"));
            }
            qsizetype batchSize = 0;  ///< 当前批次的近似 UTF-16 字符数。
            while (!m_writeQueue.isEmpty() && messages.size() < 128 && batchSize < 131072) {
                if (m_writeQueue.head().flush) {
                    if (messages.isEmpty())
                        marker = m_writeQueue.dequeue().flush;
                    break;
                }
                const QueueEntry entry = m_writeQueue.dequeue();  ///< 本轮取出的普通日志记录。
                --m_pendingMessages;
                batchSize += entry.message.size();
                messages.append(entry.message);
            }
            stopping = !m_running.loadRelaxed() && m_writeQueue.isEmpty() && messages.isEmpty() && !marker;
        }
        if (stopping)
            break;
        if (!failed && !messages.isEmpty() && !process.append(messages, -1, m_maxSize.load(), m_maxFiles.load())) {
            failed = true;
            {
                QMutexLocker locker(&m_fileMutex);  ///< 保存子进程的写入错误。
                m_lastError = process.lastError();
            }
            QMutexLocker locker(&m_queueMutex);  ///< 停止接收无法写入的新消息。
            m_writeFailed = true;
            m_accepting = false;
            m_running.storeRelaxed(0);
        }
        if (marker) {
            if (!failed && !process.flush()) {
                failed = true;
                QMutexLocker locker(&m_fileMutex);  ///< 保存子进程的刷新错误。
                m_lastError = process.lastError();
            }
            QMutexLocker locker(&m_queueMutex);  ///< 确认等待中的刷新屏障。
            if (failed) {
                m_writeFailed = true;
                m_accepting = false;
                m_running.storeRelaxed(0);
            }
            marker->success = !m_writeFailed;
            marker->done = true;
            m_flushCondition.wakeAll();
        }
    }
    if (!failed && !m_abortWrite.load() && !process.close()) {
        failed = true;
        QMutexLocker locker(&m_fileMutex);  ///< 保存子进程的最终关闭错误。
        m_lastError = process.lastError();
    }
    if (failed || m_abortWrite.load()) {
        process.terminate();
        QMutexLocker locker(&m_queueMutex);  ///< 保留失败状态并唤醒刷新等待者。
        m_writeFailed = true;
        m_flushCondition.wakeAll();
    }
}

/**
 * @brief 将格式化文本写入文件并按需触发滚动。
 * @param formatted 已格式化的日志文本。
 */
bool FileAppender::writeDirect(const QString& formatted) {
    QMutexLocker locker(&m_fileMutex);

    if (!m_pathValid) {
        return false;
    }

    if (!m_file.isOpen()) {
        if (!openFile()) {
            m_lastError = QStringLiteral("Failed to open log file %1: %2").arg(m_filePath, m_file.errorString());
            return false;
        }
    }

    if (m_file.isOpen()) {
        const QByteArray bytes = formatted.toUtf8();  ///< UTF-8 编码的日志正文。
        if (m_file.write(bytes) != bytes.size() || m_file.write("\n") != 1) {
            m_lastError = QStringLiteral("Failed to write log file %1: %2").arg(m_filePath, m_file.errorString());
            return false;
        }

        // 检查是否需要滚动（避免在锁内调用 rollOver，因为它也使用同一个递归锁）
        if (needsRollover()) {
            locker.unlock();  // 释放锁
            return rollOver();  // rollOver 会重新获取锁
        }
        return true;
    }
    return false;
}

/**
 * @brief 判断日志文件是否达到滚动大小限制。
 */
bool FileAppender::needsRollover() const {
    return !m_file.isSequential() && m_file.size() >= m_maxSize;
}

}  // namespace EasyKiConverter
