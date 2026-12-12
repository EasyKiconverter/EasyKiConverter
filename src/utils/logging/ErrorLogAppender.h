#ifndef ERRORLOGAPPENDER_H
#define ERRORLOGAPPENDER_H

#include "ErrorLogFormatter.h"
#include "FileAppender.h"
#include "PatternFormatter.h"

namespace EasyKiConverter {

/**
 * @brief 独立于常规日志级别的错误文件输出器。
 */
class ErrorLogAppender : public FileAppender {
public:
    /**
     * @brief 创建使用跨进程锁和有界异步队列的错误文件输出器。
     * @param filePath 错误日志路径。
     * @param maxSize 单个文件滚动大小。
     * @param maxFiles 包含当前文件的最大保留数量。
     * @param includeConfigured 是否同时接收显式日志配置允许的消息。
     */
    explicit ErrorLogAppender(const QString& filePath,
                              qint64 maxSize = 10 * 1024 * 1024,
                              int maxFiles = 5,
                              bool includeConfigured = false)
        : FileAppender(filePath, maxSize, maxFiles, true, true, !includeConfigured)
        , m_includeConfigured(includeConfigured) {
        // 仅在正文脱敏完成后添加时间、级别和模块。
        setFormatter(QSharedPointer<PatternFormatter>::create(PatternFormatter::simplePattern()));
    }

    /**
     * @brief 判断默认错误文件是否接受该级别。
     * @param level 待检查的日志级别。
     * @return 错误、致命或显式配置允许的级别返回 true。
     */
    bool acceptsLevel(LogLevel level) const override {
        return m_includeConfigured || level == LogLevel::Error || level == LogLevel::Fatal;
    }

    /**
     * @brief 允许错误和致命记录独立于常规级别配置。
     * @param level 待检查的日志级别。
     * @return 错误或致命级别时返回 true。
     */
    bool acceptsUnconfiguredLevel(LogLevel level) const override {
        return level == LogLevel::Error || level == LogLevel::Fatal;
    }

    /**
     * @brief 同一路径被显式指定时保留进度输出。
     * @return 同时接收显式日志时返回 true。
     */
    bool acceptsProgress() const override {
        return m_includeConfigured;
    }

    /**
     * @brief 默认错误日志失败不改变导出结果，显式指定时保留现有语义。
     * @return 同时承载显式日志配置时返回 true。
     */
    bool affectsOutcome() const override {
        return m_includeConfigured;
    }

    /**
     * @brief 格式化前限制正文长度，保留日志元数据和受控导出上下文。
     * @param record 完整的原始日志记录，不修改其他输出器使用的正文。
     */
    void appendRecord(const LogRecord& record) override {
        if (!acceptsLevel(record.level))
            return;
        LogRecord safe = record;  ///< 仅用于错误文件的记录副本。
        const auto prefix =
            qBound<qsizetype>(0, record.contextLength, record.message.size());  ///< 业务层提供的前缀长度。
        const auto length = record.message.size() - prefix;  ///< 仅统计原始正文。
        if (prefix > 0 && record.message.size() > ErrorLogFormatter::maxLength) {
            // 临界长度的正文不应因为附加了任务信息而被丢弃。
            const QString context = prefix <= ErrorLogFormatter::maxLength
                                        ? ErrorLogFormatter::sanitize(record.message.left(prefix))
                                        : QString();  ///< 有界的诊断前缀。
            safe.message = context + (length > ErrorLogFormatter::maxLength
                                          ? ErrorLogFormatter::omission(length)
                                          : ErrorLogFormatter::sanitize(record.message.mid(prefix)));
        } else {
            safe.message = ErrorLogFormatter::sanitize(record.message);
        }
        FileAppender::append(safe, formatRecord(safe));
    }

    /**
     * @brief 对直写进度或外部已格式化记录执行一次脱敏后入队。
     * @param record 原始日志记录。
     * @param formatted 格式化后的正文。
     */
    void append(const LogRecord& record, const QString& formatted) override {
        if (acceptsLevel(record.level))
            FileAppender::append(record, ErrorLogFormatter::sanitize(formatted));
    }

private:
    bool m_includeConfigured;  ///< 是否同时承载用户指定到同一路径的日志。
};

}  // namespace EasyKiConverter

#endif  // ERRORLOGAPPENDER_H
