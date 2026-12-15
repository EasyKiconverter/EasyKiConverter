#ifndef IAPPENDER_H
#define IAPPENDER_H

#include "IFormatter.h"
#include "LogRecord.h"

#include <QSharedPointer>
#include <QString>

namespace EasyKiConverter {

/**
 * @brief 日志输出器接口
 * 
 * 负责将格式化后的日志输出到特定目标（控制台、文件等）
 */
class IAppender {
public:
    virtual ~IAppender() = default;

    /**
     * @brief 对已通过级别过滤的记录执行格式化和写入，允许输出器在格式化前处理正文。
     * @param record 尚未添加时间和模块前缀的日志记录。
     */
    virtual void appendRecord(const LogRecord& record) {
        append(record, formatRecord(record));
    }

    /**
     * @brief 判断输出器是否接受指定日志级别。
     * @param level 待检查的日志级别。
     * @return 允许交给该输出器时返回 true。
     */
    virtual bool acceptsLevel(LogLevel level) const {
        Q_UNUSED(level);
        return true;
    }

    /**
     * @brief 判断输出器是否独立接收被常规配置过滤的级别。
     * @param level 待检查的日志级别。
     * @return 独立接收该级别时返回 true。
     */
    virtual bool acceptsUnconfiguredLevel(LogLevel level) const {
        Q_UNUSED(level);
        return false;
    }

    /**
     * @brief 判断输出器是否接收不受级别过滤的用户进度。
     * @return 允许输出进度时返回 true。
     */
    virtual bool acceptsProgress() const {
        return true;
    }

    /**
     * @brief 判断输出失败是否改变调用方的整体成功状态。
     * @return 输出失败需要向调用方传播时返回 true。
     */
    virtual bool affectsOutcome() const {
        return true;
    }

    /**
     * @brief 输出日志记录
     * @param record 原始日志记录
     * @param formatted 格式化后的字符串
     */
    virtual void append(const LogRecord& record, const QString& formatted) = 0;

    /**
     * @brief 刷新缓冲区
     */
    virtual void flush() {}

    /**
     * @brief 在给定时限内刷新输出器。
     * @param timeoutMs 最长等待时间（毫秒）。
     * @return 刷新成功时返回 true；未实现限时刷新时返回 false。
     */
    virtual bool flushWithTimeout(int timeoutMs) {
        Q_UNUSED(timeoutMs);
        return false;
    }

    /**
     * @brief 关闭输出器
     */
    virtual void close() {}

    /**
     * @brief 请求关闭输出器并等待完成。
     * @param timeoutMs 最长等待时间（毫秒）。
     * @return 成功关闭时返回 true；未实现限时关闭时返回 false。
     */
    virtual bool closeWithTimeout(int timeoutMs) {
        Q_UNUSED(timeoutMs);
        return false;
    }

    /**
     * @brief 设置格式化器
     * @param formatter 日志格式化器。
     */
    void setFormatter(QSharedPointer<IFormatter> formatter) {
        m_formatter = formatter;
    }

    /**
     * @brief 获取格式化器
     */
    QSharedPointer<IFormatter> formatter() const {
        return m_formatter;
    }

    /**
     * @brief 格式化日志记录（使用设置的格式化器）
     * @param record 日志记录。
     */
    QString formatRecord(const LogRecord& record) const {
        if (m_formatter) {
            return m_formatter->format(record);
        }
        return record.message;
    }

protected:
    QSharedPointer<IFormatter> m_formatter;  ///< 当前日志格式化器。
};

}  // namespace EasyKiConverter

#endif  // IAPPENDER_H
