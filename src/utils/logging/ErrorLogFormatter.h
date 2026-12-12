#ifndef ERRORLOGFORMATTER_H
#define ERRORLOGFORMATTER_H

#include "PatternFormatter.h"

#include <QRegularExpression>

namespace EasyKiConverter {

/**
 * @brief 对持久化错误记录省略请求内容和常见凭据后生成文本。
 */
class ErrorLogFormatter : public IFormatter {
public:
    /**
     * @brief 格式化错误日志，去除 URL、凭据和请求正文。
     * @param record 原始日志记录。
     * @return 可写入错误日志的单行文本。
     */
    QString format(const LogRecord& record) override {
        LogRecord safe = record;  ///< 用于持久化的脱敏记录副本。
        safe.message = sanitize(safe.message);
        PatternFormatter formatter(PatternFormatter::simplePattern());  ///< 保留时间、级别和模块的输出格式。
        return formatter.format(safe);
    }

    /**
     * @brief 对已格式化消息或进度文本执行持久化前脱敏。
     * @param message 待检查的日志文本。
     * @return 删除常见敏感内容后的单行文本。
     */
    static QString sanitize(const QString& message) {
        QString safe = message;  ///< 待脱敏的单行日志文本。
        while (safe.startsWith(QLatin1Char('\n')) || safe.startsWith(QLatin1Char('\r')))
            safe.remove(0, 1);
        safe = safe.section(QLatin1Char('\n'), 0, 0).section(QLatin1Char('\r'), 0, 0);
        static const QRegularExpression url(QStringLiteral("(?i)\\b(?:https?|ftp)://[^\\s\\\"'<>]+"));
        ///< 需要整体省略的网络地址及其参数。
        static const QRegularExpression bearer(QStringLiteral("(?i)\\b(?:bearer|basic)\\s+[^\\s,;]+"));
        ///< 独立出现的授权凭据。
        static const QRegularExpression secret(QStringLiteral(
            "(?i)\\b(password|passwd|token|access[_-]?token|refresh[_-]?token|access[_-]?key|api[_-]?key|"
            "client[_-]?secret|secret|authorization|cookie|credential)"
            "[\\\"']?\\s*[:=]\\s*(?:\\\"[^\\\"]*\\\"|'[^']*'|[^\\s,;&]+)"));
        ///< 常见凭据字段和值。
        static const QRegularExpression chineseSecret(
            QStringLiteral("(密码|令牌|密钥|凭证)\\s*[:：=]\\s*(?:\\\"[^\\\"]*\\\"|'[^']*'|[^\\s,;，；]+)"));
        ///< 常见中文凭据标签和值。
        static const QRegularExpression body(
            QStringLiteral("(?i)\\b(?:request|response)\\s*(?:body|payload|data|content)\\s*[:=].*$|"
                           "(?:请求|响应)(?:正文|内容|数据|体)\\s*[:：=].*$"));
        ///< 带标签的完整请求或响应内容。
        static const QRegularExpression requestLine(
            QStringLiteral("(?i)\\b(?:GET|POST|PUT|PATCH|DELETE|HEAD)\\s+\\S+(?:\\s+HTTP/\\d(?:\\.\\d)?)?"));
        ///< 省略包含请求路径和参数的 HTTP 请求行。
        static const QRegularExpression structured(QStringLiteral("\\{.*$"));  ///< 内嵌结构化正文。
        safe.replace(requestLine, QStringLiteral("[HTTP 请求已省略]"));
        safe.replace(url, QStringLiteral("[地址已省略]"));
        safe.replace(bearer, QStringLiteral("[凭据已省略]"));
        safe.replace(secret, QStringLiteral("\\1=[凭据已省略]"));
        safe.replace(chineseSecret, QStringLiteral("\\1=[凭据已省略]"));
        safe.replace(body, QStringLiteral("[请求或响应内容已省略]"));
        safe.replace(structured, QStringLiteral("[结构化内容已省略]"));
        return safe;
    }

    /**
     * @brief 创建独立的错误日志格式化器。
     * @return 新格式化器实例。
     */
    QSharedPointer<IFormatter> clone() const override {
        return QSharedPointer<ErrorLogFormatter>::create();
    }
};

}  // namespace EasyKiConverter

#endif  // ERRORLOGFORMATTER_H
