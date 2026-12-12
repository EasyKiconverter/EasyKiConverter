#ifndef ERRORLOGFORMATTER_H
#define ERRORLOGFORMATTER_H

#include <QRegularExpression>

namespace EasyKiConverter {

/**
 * @brief 对持久化错误记录省略请求内容和常见凭据后生成文本。
 */
class ErrorLogFormatter {
public:
    /**
     * @brief 对已格式化消息或进度文本执行持久化前脱敏。
     * @param message 待检查的日志文本。
     * @return 删除常见敏感内容后的单行文本。
     */
    static QString sanitize(const QString& message) {
        QString safe = message;  ///< 待脱敏的单行日志文本。
        // 仅保留第一行，防止续行凭据或正文被当成独立诊断。
        const auto end = safe.indexOf(QLatin1Char('\n'));  ///< 第一处换行位置。
        if (end >= 0)
            safe.truncate(end);
        const auto carriage = safe.indexOf(QLatin1Char('\r'));  ///< 第一处回车位置。
        if (carriage >= 0)
            safe.truncate(carriage);
        static const QRegularExpression header(
            QStringLiteral("(?i)\\b(?:(?:set[-_ ]?)?cookie2?|(?:proxy[-_ ]?)?authorization|"
                           "x[-_]api[-_]key|x[-_]auth[-_]token)[\"']?\\s*[:：=].*|\\bdigest\\s+\\w+\\s*=.*"));
        ///< 多字段认证头和 Cookie 不能按逗号或分号截断。
        static const QRegularExpression url(
            QStringLiteral("(?i)(?:\\b(?:https?|ftp)://|/[^\\s\"'<>?]*\\?)[^\\s\"'<>]+"));
        ///< 需要整体省略的网络地址及其参数。
        static const QRegularExpression bearer(
            QStringLiteral("(?i)\\b(?:bearer|basic)\\s+(?:\"[^\"]*\"|'[^']*'|[^\\s,;]+)"));
        ///< 独立出现的授权凭据。
        static const QRegularExpression secret(QStringLiteral(
            "(?i)\\b(password|passwd|token|access[ _-]?token|refresh[_-]?token|access[_-]?key|api[ _-]?key|"
            "client[_-]?secret|secret|credential|session(?:id)?)"
            "[\\\"']?\\s*[:：=]\\s*(?:\\\"(?:\\\\.|[^\\\"\\\\])*(?:\\\"|$)|'[^']*(?:'|$)|[^\\s,;&]+)"));
        ///< 常见凭据字段和值。
        static const QRegularExpression chineseSecret(
            QStringLiteral("(密码|令牌|密钥|凭证)\\s*[:：=]\\s*(?:\\\"[^\\\"]*\\\"|'[^']*'|[^\\s,;，；]+)"));
        ///< 常见中文凭据标签和值。
        static const QRegularExpression body(QStringLiteral(
            "(?i)\\b(?:(?:request|response)[ _-]*(?:body|payload|data|content)|body|payload)[\\\"']?\\s*[:：=].*$|"
            "(?:请求|响应)(?:正文|内容|数据|体)\\s*[:：=].*$"));
        ///< 带标签的完整请求或响应内容。
        static const QRegularExpression requestLine(
            QStringLiteral("(?i)\\b(?:GET|POST|PUT|PATCH|DELETE|HEAD|OPTIONS|CONNECT|TRACE)\\s+(?:(?:/|https?://"
                           ")\\S*|\\S+(?=\\s+HTTP/\\d))(?:\\s+HTTP/\\d(?:\\.\\d)?)?"));
        ///< 省略包含请求路径和参数的 HTTP 请求行。
        static const QRegularExpression structured(QStringLiteral("\\{.*$"));  ///< 内嵌结构化正文。
        safe.replace(header, QStringLiteral("[认证信息已省略]"));
        safe.replace(requestLine, QStringLiteral("[HTTP 请求已省略]"));
        safe.replace(url, QStringLiteral("[地址已省略]"));
        safe.replace(bearer, QStringLiteral("[凭据已省略]"));
        safe.replace(secret, QStringLiteral("\\1=[凭据已省略]"));
        safe.replace(chineseSecret, QStringLiteral("\\1=[凭据已省略]"));
        safe.replace(body, QStringLiteral("[请求或响应内容已省略]"));
        safe.replace(structured, QStringLiteral("[结构化内容已省略]"));
        return safe;
    }
};

}  // namespace EasyKiConverter

#endif  // ERRORLOGFORMATTER_H
