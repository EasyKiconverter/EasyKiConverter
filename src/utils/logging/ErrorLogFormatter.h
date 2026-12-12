#ifndef ERRORLOGFORMATTER_H
#define ERRORLOGFORMATTER_H

#include <QByteArray>
#include <QRegularExpression>

#include <utility>

namespace EasyKiConverter {

/**
 * @brief 对持久化错误记录省略请求内容和常见凭据后生成文本。
 */
class ErrorLogFormatter {
public:
    static constexpr qsizetype maxLength = 32768;  ///< 单条正文允许处理的 UTF-16 代码单元上限。

    /**
     * @brief 生成不包含任何原始正文片段的长度提示。
     * @param length 正文原始 UTF-16 代码单元数。
     * @return 超长正文的替代文本。
     */
    static QString omission(qsizetype length) {
        return QStringLiteral("[超长消息已省略，原始长度：%1]").arg(length);
    }

    /**
     * @brief 对原始消息或直写进度文本执行持久化前脱敏。
     * @param message 待检查的日志文本。
     * @return 删除常见敏感内容后的单行文本。
     */
    static QString sanitize(const QString& message) {
        // 不能在凭据或查询串中间截断再匹配，否则敏感前缀可能逃过识别。
        if (message.size() > maxLength)
            return omission(message.size());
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
        // Qt 流式输出可能多次转义引号。普通凭据允许空格和 &，不能套用 URL 参数分隔规则。
        static const QRegularExpression secret(QStringLiteral(
            "(?i)(\\b(?:password|passwd|token|access[ _-]?token|refresh[_-]?token|access[_-]?key|api[ _-]?key|"
            "client[_-]?secret|secret|credential|session(?:id)?)|密码|令牌|密钥|凭证)"
            "[\\\\\"']*\\s*[:：=].*"));
        ///< 仅识别字段名和赋值符，无法确定凭据结束位置时省略剩余文本。
        static const QRegularExpression bearer(QStringLiteral("(?i)\\bbearer\\s+.*"));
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
            QStringLiteral("(?:^|(?<=\\] )|(?i:\\b(?:http request|request)\\s*:\\s*)|[\"'])"
                           "(?:GET|POST|PUT|PATCH|DELETE|HEAD|OPTIONS|CONNECT|TRACE)\\s+/\\S*"));
        ///< 无协议和查询串时，识别行首、日志前缀、请求标签或 Qt 引号后的大写方法。
        static const QRegularExpression structured(QStringLiteral("\\{.*$"));  ///< 内嵌结构化正文。
        // 先处理完整地址，避免请求行按空格截断引号内的查询值。
        redactAddresses(safe);
        // 这些规则都覆盖到行尾，合并后只需替换起点最早的区间。
        // 在同一份文本上定位，避免 Basic 等局部替换先吃掉字段名、赋值符或正文标签。
        qsizetype start = safe.size();  ///< 首个需要保守隐藏到行尾的位置。
        QString replacement;  ///< 最早命中的敏感内容对应的提示。
        // pattern 为原文匹配规则，marker 为该类型的省略提示。
        const auto protectTail = [&](const QRegularExpression& pattern, const QString& marker) {
            const auto match = pattern.match(safe);  ///< 当前规则的首个敏感区间。
            if (match.hasMatch() && match.capturedStart() < start) {
                start = match.capturedStart();
                replacement = pattern.captureCount() ? match.captured(1) + marker : marker;
            }
        };
        protectTail(header, QStringLiteral("[认证信息已省略]"));
        protectTail(secret, QStringLiteral("=[凭据已省略]"));
        protectTail(body, QStringLiteral("[请求或响应内容已省略]"));
        protectTail(structured, QStringLiteral("[结构化内容已省略]"));
        protectTail(bearer, QStringLiteral("[凭据已省略]"));
        if (start < safe.size()) {
            safe.truncate(start);
            safe.append(replacement);
        }
        safe.replace(requestLine, QStringLiteral("[HTTP 请求已省略]"));
        safe.replace(bareRequest, QStringLiteral("[HTTP 请求已省略]"));
        redactBasic(safe);
        return safe;
    }

private:
    /**
     * @brief 按连续非空白片段扫描地址，每个片段只检查一次相对路径及查询串。
     * @param text 待隐藏地址的单行日志。
     */
    static void redactAddresses(QString& text) {
        if (!text.contains('/'))
            return;
        const bool hasQuery = text.contains('?');  ///< 无查询符时跳过全部相对路径检查。
        if (!hasQuery && !text.contains("://"))
            return;
        static const QRegularExpression token(QStringLiteral("[^\\s\"'<>]+"));  ///< 地址候选片段。
        static const QRegularExpression scheme(QStringLiteral("(?i)\\b(?:https?|ftp)://"));  ///< 支持的网络协议。
        const QStringView line(text);  ///< 扫描期间只读原文，避免反复移动剩余内容。
        const auto lastSingle = line.lastIndexOf('\'');  ///< 单引号的最后位置。
        const auto lastDouble = line.lastIndexOf('"');  ///< 双引号的最后位置。
        QString result;  ///< 需要替换时按顺序拼接保留的诊断。
        qsizetype copied = 0;  ///< 已处理到的原文位置。
        auto tokens = token.globalMatchView(line);  ///< 跳过已扫描的片段，不从每个斜杠重新匹配。
        while (tokens.hasNext()) {
            const auto part = tokens.next();  ///< 当前非空白片段。
            const auto value = part.capturedView();  ///< 不复制候选地址。
            const auto slash = value.indexOf('/');  ///< 当前片段中首个路径分隔符。
            if (slash < 0)
                continue;
            const auto absolute = scheme.matchView(value).capturedStart();  ///< 绝对地址起点，未匹配时为负。
            const bool relative = hasQuery && value.indexOf('?', slash + 1) >= 0;  ///< 查询符属于当前路径。
            if (absolute < 0 && !relative)
                continue;
            qsizetype begin =
                part.capturedStart() +
                (relative && (absolute < 0 || slash < absolute) ? slash : absolute);  ///< 需要隐藏的地址起点。
            qsizetype end = part.capturedEnd();  ///< 地址后第一个分隔符。
            const auto quote = begin > copied ? line.at(begin - 1) : QChar();  ///< 可能包裹地址的起始引号。
            const bool wrapped = quote == '\'' || quote == '"';  ///< 是否存在外层引号。
            if (wrapped)
                --begin;
            result += line.sliced(copied, begin - copied);
            result += QStringLiteral("[地址已省略]");
            if (end < line.size() && (line.at(end) == '\'' || line.at(end) == '"')) {
                // 仅成对且边界明确的外层引号可以结束地址，参数内部引号后的文本可能仍是凭据。
                if (!wrapped || line.at(end) != quote || line.at(end - 1) == '=' || line.at(end - 1) == '\\' ||
                    end != (quote == '\'' ? lastSingle : lastDouble) ||
                    (end + 1 < line.size() && !line.at(end + 1).isSpace())) {
                    copied = line.size();
                    break;
                }
                ++end;
            }
            copied = end;
        }
        if (copied > 0) {
            result += line.sliced(copied);
            text = std::move(result);
        }
    }

    /**
     * @brief 单独识别 Basic 认证，保留普通英文验证和配置错误。
     * @param text 已去除认证头和地址的单行日志。
     */
    static void redactBasic(QString& text) {
        if (!text.contains(QStringLiteral("basic"), Qt::CaseInsensitive))
            return;
        static const QRegularExpression basic(QStringLiteral("(?i)\\bbasic\\s+(?=(\\S+))"));
        ///< 只消费认证方式，不跳过后续可能独立出现的 Basic 字段。
        static const QString auth = QStringLiteral(
            "\\b(?:HTTP(?:/\\d(?:\\.\\d)?)?\\s+(?:401|407)|auth(?:entication|orization)?|credentials?)\\b");
        ///< 认证字段或失败状态码。
        static const QRegularExpression before(QStringLiteral("(?i)") + auth +
                                               QStringLiteral("(?:\\s+failed)?[:=\\s\"']*$"));
        ///< 紧邻认证方式的前置提示，不能跨越无关的诊断语句。
        static const QRegularExpression after(QStringLiteral("(?i)^[,;:\\s\"']*") + auth);
        ///< 紧邻候选值的后置提示。
        static const QRegularExpression failedAfter(QStringLiteral("(?i)^\\s+failed[:\\s]+") + auth);
        ///< 非单词凭据与认证状态之间允许出现失败标记。
        static const QRegularExpression encoded(QStringLiteral("^[\\\\\"']*([A-Za-z0-9+/]+)(=*)"));
        ///< 无认证提示时检查可恢复的用户名密码和异常填充。
        static const QRegularExpression word(QStringLiteral("^[A-Za-z]+[\"']?$"));
        ///< 普通英文单词不具备特殊字符或数字等凭据特征。
        static const QRegularExpression terminal(QStringLiteral("(?i)^\\s*(?:failed\\s*)?[\"']?$"));
        ///< 认证状态后仅剩候选值或单独的失败标记。
        constexpr qsizetype window = 64;  ///< 限制每次查看的相邻诊断长度。
        const QStringView line(text);  ///< 匹配过程始终使用原文位置。
        QString result;  ///< 按顺序保留各段非敏感诊断。
        qsizetype copied = 0;  ///< 已处理到的原文位置。
        auto matches = basic.globalMatchView(line);  ///< 同一条日志中可能包含多个候选字段。
        while (matches.hasNext()) {
            const auto match = matches.next();  ///< 当前认证方式和候选值。
            if (match.capturedStart() < copied)
                continue;
            const auto token = match.capturedView(1);  ///< 可能带有无效填充或特殊字符的凭据。
            const auto left = line.left(match.capturedStart()).right(window);  ///< 只检查邻近的前文。
            const auto right = line.sliced(match.capturedEnd(1));  ///< 候选值之后的诊断。
            const bool plainWord = word.matchView(token).hasMatch();  ///< 纯英文词需要更明确的认证边界。
            const bool adjacent = after.matchView(right.left(window)).hasMatch() ||
                                  (!plainWord && failedAfter.matchView(right.left(window)).hasMatch()) ||
                                  (before.matchView(left).hasMatch() &&
                                   (!plainWord || (right.size() <= window && terminal.matchView(right).hasMatch())));
            ///< 普通英文句子不能仅凭附近出现 HTTP 认证状态就判为凭据。
            if (!adjacent) {
                const auto candidate = encoded.matchView(token);  ///< 分离数据与尾部填充。
                const auto value = candidate.capturedView(1).toLatin1();  ///< 编码候选值。
                const auto padding = candidate.capturedLength(2);  ///< 原始填充数量。
                const bool malformed = padding > 0 && (padding > 2 || (value.size() + padding) % 4 != 0);
                ///< 带异常填充的独立 Basic 值按潜在凭据处理。
                if (!malformed && !QByteArray::fromBase64(value, QByteArray::AbortOnBase64DecodingErrors).contains(':'))
                    continue;
            }
            result += line.sliced(copied, match.capturedStart() - copied);
            result += QStringLiteral("[凭据已省略]");
            copied = match.capturedEnd(1);
            // 引号或转义可能跨越空格，边界不明时不能保留剩余片段。
            if (token.contains('\\') || token.startsWith('"') || token.startsWith('\'') ||
                token.left(token.size() - 1).contains('"') || token.left(token.size() - 1).contains('\'')) {
                copied = line.size();
                break;
            }
            // Qt 自动包裹整条消息时，保留闭合引号。
            if (token.endsWith('"') || token.endsWith('\''))
                --copied;
        }
        if (copied > 0) {
            result += line.sliced(copied);
            text = std::move(result);
        }
    }
};

}  // namespace EasyKiConverter

#endif  // ERRORLOGFORMATTER_H
