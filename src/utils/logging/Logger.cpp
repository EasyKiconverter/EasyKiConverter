#include "Logger.h"

#include "ConsoleAppender.h"
#include "ErrorLogFormatter.h"
#include "FileAppender.h"
#include "FileLogProcess.h"
#include "PatternFormatter.h"

#include <QDateTime>
#include <QDeadlineTimer>
#include <QMutexLocker>
#include <QReadLocker>
#include <QThread>
#include <QWriteLocker>

namespace EasyKiConverter {

QThreadStorage<QString> Logger::s_threadNames;  ///< 线程本地日志名称存储。

/**
 * @brief 获取全局 Logger 单例。
 */
Logger* Logger::instance() {
    static Logger instance;  ///< 进程级 Logger 单例对象。
    return &instance;
}

/**
 * @brief 构造日志器并初始化默认状态。
 */
Logger::Logger() {}

/**
 * @brief 关闭日志器及其输出器。
 */
Logger::~Logger() {
    close();
}

/**
 * @brief 设置全局日志级别。
 * @param level 日志级别。
 */
void Logger::setGlobalLevel(LogLevel level) {
    m_globalLevel.storeRelaxed(static_cast<int>(level));
}

/**
 * @brief 设置指定模块的日志级别。
 * @param module 日志模块。
 * @param level 日志级别。
 */
void Logger::setModuleLevel(LogModule module, LogLevel level) {
    QWriteLocker locker(&m_moduleLevelsLock);  ///< 保护模块级别映射的写锁。
    m_moduleLevels[module] = level;
}

/**
 * @brief 获取模块级别，未设置时回退到全局级别。
 * @param module 日志模块。
 */
LogLevel Logger::moduleLevel(LogModule module) const {
    QReadLocker locker(&m_moduleLevelsLock);  ///< 保护模块级别映射的读锁。
    return m_moduleLevels.value(module, static_cast<LogLevel>(m_globalLevel.loadRelaxed()));
}

/**
 * @brief 清除指定模块的日志级别覆盖。
 * @param module 日志模块。
 */
void Logger::clearModuleLevel(LogModule module) {
    QWriteLocker locker(&m_moduleLevelsLock);  ///< 保护模块级别映射的写锁。
    m_moduleLevels.remove(module);
}

/**
 * @brief 清除全部模块日志级别覆盖。
 */
void Logger::clearAllModuleLevels() {
    QWriteLocker locker(&m_moduleLevelsLock);  ///< 保护模块级别映射的写锁。
    m_moduleLevels.clear();
}

/**
 * @brief 注册一个日志输出器。
 * @param appender 日志输出器。
 */
void Logger::addAppender(QSharedPointer<IAppender> appender) {
    QMutexLocker locker(&m_appendersMutex);  ///< 保护输出器列表的互斥锁。
    if (!m_appenders.contains(appender)) {
        m_appenders.append(appender);
    }
}

/**
 * @brief 移除一个日志输出器。
 * @param appender 日志输出器。
 */
void Logger::removeAppender(QSharedPointer<IAppender> appender) {
    QMutexLocker locker(&m_appendersMutex);  ///< 保护输出器列表的互斥锁。
    m_appenders.removeOne(appender);
}

/**
 * @brief 移除全部日志输出器。
 */
void Logger::clearAppenders() {
    QList<QSharedPointer<IAppender>> removed;  ///< 在释放锁后销毁的输出器。
    {
        QMutexLocker locker(&m_appendersMutex);  ///< 保护输出器列表的互斥锁。
        removed.swap(m_appenders);
    }
    removed.clear();
}

/**
 * @brief 获取当前已注册的日志输出器快照。
 */
QList<QSharedPointer<IAppender>> Logger::appenders() const {
    QMutexLocker locker(&m_appendersMutex);  ///< 保护输出器列表的互斥锁。
    return m_appenders;
}

/**
 * @brief 构造日志记录并分发给所有输出器。
 * @param level 日志级别。
 * @param module 日志模块。
 * @param message 日志消息。
 * @param file 源文件名。
 * @param function 函数名。
 * @param line 源代码行号。
 * @param diagnostic 供默认错误文件使用的独立诊断。
 */
void Logger::log(LogLevel level,
                 LogModule module,
                 const QString& message,
                 const char* file,
                 const char* function,
                 int line,
                 const QSharedPointer<const ErrorDiagnostic>& diagnostic) {
    // 独立输出器可接收被常规配置过滤的错误。
    const bool configured = passesConfiguredLevel(level, module);  ///< 普通输出器是否接受该级别。
    if (!configured && !shouldLog(level, module)) {
        return;
    }

    // 构建日志记录
    LogRecord record;  ///< 当前待分发的日志记录。
    record.level = level;
    record.module = module;
    record.diagnostic = diagnostic;
    record.message = message;
    record.timestamp = QDateTime::currentMSecsSinceEpoch();
    record.threadId = QThread::currentThreadId();

    if (file) {
        record.fileName = QString::fromUtf8(file);
    }
    if (function) {
        record.functionName = QString::fromUtf8(function);
    }
    record.line = line;

    // 获取线程名称
    if (s_threadNames.hasLocalData()) {
        record.threadName = s_threadNames.localData();
    }

    // 发射信号
    emit logRecord(record);

    // 分发到各 Appender
    const auto sinks = appenders();  ///< 持有引用的输出器快照，避免 I/O 阻塞列表锁。
    const bool terminating = level == LogLevel::Fatal && diagnostic;  ///< 业务方即将终止进程的结构化错误。
    QDeadlineTimer deadline;  ///< 默认文件、显式同步文件及标准错误共用的出口时限。
    bool failed = false;  ///< 独立错误文件是否未能及时刷新。
    bool fatalConsole = false;  ///< 是否需通过限时机制发送控制台诊断。
    QList<FileAppender*> finalFiles;  ///< 默认文件与控制台完成后尝试写入的显式同步文件。
    if (terminating) {
        deadline.setRemainingTime(2500);
        // appender：优先记录到独立错误文件，避免显式输出影响落盘。
        for (const auto& appender : sinks) {
            if (!appender->acceptsUnconfiguredLevel(level) || !appender->acceptsLevel(level))
                continue;
            appender->appendRecord(record);
            if (!appender->flushWithTimeout(static_cast<int>(qMin<qint64>(2000, deadline.remainingTime()))))
                failed = true;
        }
    }

    // appender：当前接收日志的输出器。
    for (const auto& appender : sinks) {
        if (!appender->acceptsLevel(level) || (!configured && !appender->acceptsUnconfiguredLevel(level)))
            continue;
        if (terminating) {
            if (appender->acceptsUnconfiguredLevel(level))
                continue;
            if (dynamic_cast<ConsoleAppender*>(appender.data())) {
                fatalConsole = true;
                continue;
            }
            auto* file = dynamic_cast<FileAppender*>(appender.data());  ///< 可选的独立显式文件。
            if (file && !file->isAsync()) {
                finalFiles.append(file);
                continue;
            }
        }
        appender->appendRecord(record);
    }
    if (level == LogLevel::Fatal) {
        if (!terminating) {
            // appender：Qt 致命消息返回后也可能立即终止。
            for (const auto& appender : sinks) {
                if (appender->acceptsUnconfiguredLevel(level) && !appender->flushWithTimeout(2000))
                    failed = true;
            }
        }
        if (failed || fatalConsole) {
            // 绕过 Qt 和日志分发器，避免递归；多个输出器失败时也只报告一次。
            const auto summary = QStringLiteral("[FATAL] [%1] %2\n")
                                     .arg(logModuleToString(module), ErrorLogFormatter::persistentMessage(record))
                                     .toUtf8();  ///< 只使用受控字段，禁止输出原始异常。
            const QDeadlineTimer consoleLimit(500);  ///< 标准错误写入的独立上限。
            const QDeadlineTimer consoleDeadline = terminating ? qMin(consoleLimit, deadline) : consoleLimit;
            ///< 控制台最多等待半秒，且不得延长结构化致命记录的时限。
            FileLogProcess console;  ///< 由辅助进程承担可能阻塞的标准错误写入。
            console.limitReapingTo(consoleDeadline);
            if (!consoleDeadline.hasExpired() &&
                console.openConsole(true, static_cast<int>(consoleDeadline.remainingTime())) &&
                console.appendConsole(summary, static_cast<int>(consoleDeadline.remainingTime())))
                (void)console.close(static_cast<int>(consoleDeadline.remainingTime()));
        }
        // file：保留显式文件的最后一条日志，且不挤占默认文件或控制台的时间。
        for (auto* file : finalFiles) {
            if (deadline.hasExpired())
                break;
            (void)file->appendFinalRecord(record, deadline);
        }
    }
}

/**
 * @brief 在错误事件发生时创建不可变诊断，不影响普通日志分配。
 * @param module 日志模块。
 * @param event 固定事件。
 * @param message 仅供常规输出的消息。
 * @param stage 写入阶段。
 * @param component 器件编号。
 */
void Logger::logError(LogModule module,
                      ErrorDiagnostic::Event event,
                      const QString& message,
                      const QString& stage,
                      const QString& component) {
    const auto diagnostic = QSharedPointer<ErrorDiagnostic>::create(event, stage, component);  ///< 已验证的事件快照。
    // 元件服务初始化失败后将立即终止，必须在返回前限时刷新首条记录。
    const auto level =
        event == ErrorDiagnostic::Event::ServiceInit ? LogLevel::Fatal : LogLevel::Error;  ///< 事件级别。
    log(level, module, message, nullptr, nullptr, 0, diagnostic);
}

/**
 * @brief 将 CLI 人读进度按输出器配置发送。
 * @param message 已格式化的进度或状态文本。
 */
void Logger::writeProgress(const QString& message) {
    LogRecord record;  ///< 供输出器选择输出流的进度记录。
    record.level = LogLevel::Info;
    record.module = LogModule::Core;
    record.message = message;
    const auto sinks = appenders();  ///< 保持输出器生命周期的快照。
    // sink：当前接收进度的输出器。
    for (const auto& sink : sinks) {
        if (sink->acceptsProgress() && sink->acceptsLevel(record.level))
            sink->append(record, message);
    }
}

/**
 * @brief 判断指定日志是否应按级别输出。
 * @param level 日志级别。
 * @param module 日志模块。
 */
bool Logger::shouldLog(LogLevel level, LogModule module) const {
    if (passesConfiguredLevel(level, module))
        return true;
    const auto sinks = appenders();  ///< 检查可独立接收日志的输出器快照。
    // sink：当前检查的日志输出器。
    for (const auto& sink : sinks) {
        if (sink->acceptsUnconfiguredLevel(level) && sink->acceptsLevel(level))
            return true;
    }
    return false;
}

/**
 * @brief 按全局和模块配置检查日志级别。
 * @param level 待检查的日志级别。
 * @param module 待检查的日志模块。
 * @return 配置允许输出时返回 true。
 */
bool Logger::passesConfiguredLevel(LogLevel level, LogModule module) const {
    // 快速路径：先检查全局级别（使用原子变量，无锁）
    int globalLvl = m_globalLevel.loadRelaxed();  ///< 当前全局日志级别数值。
    if (static_cast<int>(level) < globalLvl) {
        // 如果全局级别已经过滤掉了，直接返回
        // 但还需要检查模块级别（可能模块级别更低）

        // 检查模块级别（需要读锁）
        QReadLocker locker(&m_moduleLevelsLock);  ///< 保护模块级别映射的读锁。
        if (m_moduleLevels.isEmpty()) {
            return false;  // 没有模块级别设置，全局过滤生效
        }

        auto it = m_moduleLevels.find(module);  ///< 当前模块级别迭代器。
        if (it == m_moduleLevels.end()) {
            return false;  // 该模块没有特定设置，全局过滤生效
        }

        // 模块有特定设置，使用模块级别
        return static_cast<int>(level) >= static_cast<int>(it.value());
    }

    // 全局级别检查通过
    // 但还需要检查模块是否有更严格的级别设置
    QReadLocker locker(&m_moduleLevelsLock);  ///< 保护模块级别映射的读锁。
    auto it = m_moduleLevels.find(module);  ///< 当前模块级别迭代器。
    if (it != m_moduleLevels.end()) {
        return static_cast<int>(level) >= static_cast<int>(it.value());
    }

    return true;  // 模块没有特定设置，使用全局结果
}

/**
 * @brief 刷新全部日志输出器。
 */
void Logger::flush() {
    const auto sinks = appenders();  ///< 保持输出器生命周期并避免占用列表锁。
    // appender：当前需要刷新的输出器。
    for (const auto& appender : sinks) {
        appender->flush();
    }
}

/**
 * @brief 依次刷新输出器并共享统一截止时间。
 * @param timeoutMs 总等待时限（毫秒）。
 * @return 所有输出器成功刷新时返回 true。
 */
bool Logger::flushWithTimeout(int timeoutMs) {
    if (timeoutMs < 0)
        return false;
    const QDeadlineTimer deadline(timeoutMs);  ///< 所有输出器共享的截止时间。
    const auto sinks = appenders();  ///< 保持生命周期的输出器快照。
    bool success = true;  ///< 累计刷新结果。
    // sink：当前需要限时刷新的输出器。
    for (const auto& sink : sinks) {
        const int remaining = static_cast<int>(qMax<qint64>(0, deadline.remainingTime()));  ///< 剩余等待时间。
        if (!sink->flushWithTimeout(remaining) && sink->affectsOutcome())
            success = false;
    }
    return success;
}

/**
 * @brief 关闭全部日志输出器。
 */
void Logger::close() {
    const auto sinks = appenders();  ///< 保持输出器生命周期并避免占用列表锁。
    // appender：当前需要关闭的输出器。
    for (const auto& appender : sinks) {
        appender->close();
    }
}

/**
 * @brief 在共享截止时间内协作关闭全部输出器。
 * @param timeoutMs 总等待时间（毫秒）。
 * @return 所有输出器成功关闭时返回 true。
 */
bool Logger::closeWithTimeout(int timeoutMs) {
    if (timeoutMs < 0)
        return false;
    const QDeadlineTimer deadline(timeoutMs);  ///< 所有输出器共享的截止时间。
    const auto sinks = appenders();  ///< 保持生命周期的输出器快照。
    bool success = true;  ///< 累计关闭结果。
    // sink：当前需要限时关闭的输出器。
    for (const auto& sink : sinks) {
        const int remaining = static_cast<int>(qMax<qint64>(0, deadline.remainingTime()));  ///< 剩余等待时间。
        if (!sink->closeWithTimeout(remaining) && sink->affectsOutcome())
            success = false;
    }
    return success;
}

/**
 * @brief 设置当前线程的日志名称。
 * @param name 名称。
 */
void Logger::setThreadName(const QString& name) {
    s_threadNames.setLocalData(name);
}

/**
 * @brief 获取当前线程的日志名称。
 */
QString Logger::threadName() const {
    if (s_threadNames.hasLocalData()) {
        return s_threadNames.localData();
    }
    return QString();
}

/**
 * @brief 清除当前线程的日志名称。
 */
void Logger::clearThreadName() {
    if (s_threadNames.hasLocalData()) {
        s_threadNames.setLocalData(QString());
    }
}

// LogUtils 实现
/**
 * @brief 替换格式字符串中的第一个占位符。
 * @param result 输出结果。
 * @param replacement 替换文本。
 */
void LogUtils::replaceFirstPlaceholder(QString& result, const QString& replacement) {
    // 安全检查：避免对包含格式化字符的输入进行处理
    // 仅替换第一个 {} 占位符，不处理其他格式化字符
    int pos = result.indexOf(QStringLiteral("{}"));  ///< 第一个占位符的位置。
    if (pos >= 0) {
        // 对替换内容进行安全处理，转义可能的格式化字符
        QString safeReplacement = replacement;  ///< 不再执行二次格式化的替换文本。
        // 不对内容进行额外的格式化处理，直接替换
        result.replace(pos, 2, safeReplacement);
    }
}

// ScopedTracer 实现
/**
 * @brief 记录追踪操作的开始日志。
 */
ScopedTracer::ScopedTracer(LogModule module, const QString& operation)
    // 初始化追踪上下文和开始时间。
    : m_module(module), m_operation(operation), m_startTime(QDateTime::currentMSecsSinceEpoch()) {
    Logger::instance()->log(
        LogLevel::Trace, m_module, LogUtils::format("[BEGIN] {}", m_operation), nullptr, nullptr, 0);
}

/**
 * @brief 记录追踪操作的结束日志及耗时。
 */
ScopedTracer::~ScopedTracer() {
    qint64 elapsed = QDateTime::currentMSecsSinceEpoch() - m_startTime;  ///< 本次追踪操作耗时（毫秒）。
    Logger::instance()->log(
        LogLevel::Trace, m_module, LogUtils::format("[END] {} ({} ms)", m_operation, elapsed), nullptr, nullptr, 0);
}

// TimeLogger 实现
/**
 * @brief 创建时间日志记录器并记录开始时间。
 */
TimeLogger::TimeLogger(LogModule module, const QString& operation)
    // 初始化时间日志上下文和完成状态。
    : m_module(module), m_operation(operation), m_startTime(QDateTime::currentMSecsSinceEpoch()), m_finished(false) {}

TimeLogger::~TimeLogger() {
    if (!m_finished) {
        finish();
    }
}

/**
 * @brief 在时间日志中记录一个检查点。
 * @param name 名称。
 */
void TimeLogger::checkpoint(const QString& name) {
    qint64 elapsed = QDateTime::currentMSecsSinceEpoch() - m_startTime;  ///< 距开始时间的耗时（毫秒）。
    Logger::instance()->log(LogLevel::Debug,
                            m_module,
                            LogUtils::format("[{}] {} - {} ms", m_operation, name, elapsed),
                            nullptr,
                            nullptr,
                            0);
}

/**
 * @brief 记录完成日志并防止重复结束。
 */
void TimeLogger::finish() {
    if (!m_finished) {
        qint64 elapsed = QDateTime::currentMSecsSinceEpoch() - m_startTime;  ///< 距开始时间的总耗时（毫秒）。
        Logger::instance()->log(LogLevel::Info,
                                m_module,
                                LogUtils::format("[FINISH] {} ({} ms)", m_operation, elapsed),
                                nullptr,
                                nullptr,
                                0);
        m_finished = true;
    }
}

}  // namespace EasyKiConverter
