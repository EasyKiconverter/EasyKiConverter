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
                           "x[-_]api[-_]key|x[-_]auth[-_]token)[\\\\\"']*\\s*[:：=].*|\\bdigest\\s+\\w+\\s*=.*"));
        ///< 多字段认证头和 Cookie 不能按逗号或分号截断。
        static const QRegularExpression url(
            QStringLiteral("(?i)(?:\\b(?:https?|ftp)://|/[^\\s\"'<>?]*\\?)[^\\s\"'<>]+"
                           "(?:(?<=[=\\\\])[\"'].*)?"));
        ///< 网络地址及参数整体省略，查询值含原始或转义引号时保守隐藏尾部。
        // Qt 流式输出可能多次转义引号。普通凭据允许空格和 &，不能套用 URL 参数分隔规则。
        static const QRegularExpression secret(QStringLiteral(
            "(?i)(\\b(?:password|passwd|token|access[ _-]?token|refresh[_-]?token|access[_-]?key|api[ _-]?key|"
            "client[_-]?secret|secret|credential|session(?:id)?)|密码|令牌|密钥|凭证)"
            "[\\\\\"']*\\s*[:：=].*"));
        ///< 仅识别字段名和赋值符，无法确定凭据结束位置时省略剩余文本。
        static const QRegularExpression bearer(QStringLiteral("(?i)\\b(?:bearer|basic)\\s+.*"));
        ///< 独立授权值也可能包含转义引号和空白。
        static const QRegularExpression body(QStringLiteral(
            "(?i)\\b(?:(?:request|response)[ _-]*(?:body|payload|data|content)|body|payload)[\\\\\"']*\\s*[:：=].*$|"
            "(?:请求|响应)(?:正文|内容|数据|体)\\s*[:：=].*$"));
        ///< 带标签的完整请求或响应内容。
        static const QRegularExpression requestLine(
            QStringLiteral("(?i)\\b(?:GET|POST|PUT|PATCH|DELETE|HEAD|OPTIONS|CONNECT|TRACE)\\s+"
                           "(?:\\S+\\s+HTTP/\\d(?:\\.\\d)?|\\[地址已省略\\])"));
        ///< 嵌入诊断中的请求需要有协议版本、绝对 URL 或查询串，单独的本地路径不足以判定。
        static const QRegularExpression bareRequest(
            QStringLiteral("(?:^|(?<=\\] )|(?i:\\b(?:http request|request)\\s*:\\s*))"
                           "(?:GET|POST|PUT|PATCH|DELETE|HEAD|OPTIONS|CONNECT|TRACE)\\s+/\\S*"));
        ///< 无协议和查询串时，仅在行首、日志前缀后或明确请求标签后识别大写方法。
        static const QRegularExpression structured(QStringLiteral("\\{.*$"));  ///< 内嵌结构化正文。
        safe.replace(header, QStringLiteral("[认证信息已省略]"));
        // 先处理完整地址，避免请求行按空格截断引号内的查询值。
        safe.replace(url, QStringLiteral("[地址已省略]"));
        safe.replace(requestLine, QStringLiteral("[HTTP 请求已省略]"));
        safe.replace(bareRequest, QStringLiteral("[HTTP 请求已省略]"));
        safe.replace(bearer, QStringLiteral("[凭据已省略]"));
        safe.replace(secret, QStringLiteral("\\1=[凭据已省略]"));
        safe.replace(body, QStringLiteral("[请求或响应内容已省略]"));
        safe.replace(structured, QStringLiteral("[结构化内容已省略]"));
        return safe;
    }
};

}  // namespace EasyKiConverter

#endif  // ERRORLOGFORMATTER_H
