#ifndef ERRORLOGFORMATTER_H
#define ERRORLOGFORMATTER_H

#include <QByteArray>
#include <QList>
#include <QRegularExpression>

#include <algorithm>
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
                           "x[-_]api[-_]key|x[-_]auth[-_]token)[\\\\\"']*\\s*[:：=]|\\bdigest\\s+\\w+\\s*="));
        ///< 多字段认证头和 Cookie 不能按逗号或分号截断。
        // Qt 流式输出可能多次转义引号。普通凭据允许空格和 &，不能套用 URL 参数分隔规则。
        static const QRegularExpression secret(QStringLiteral(
            "(?i)(\\b(?:password|passwd|token|access[ _-]?token|refresh[_-]?token|access[_-]?key|api[ _-]?key|"
            "client[_-]?secret|secret|credential|session(?:id)?)|密码|令牌|密钥|凭证)"
            "[\\\\\"']*\\s*[:：=]"));
        ///< 仅识别字段名和赋值符，无法确定凭据结束位置时省略剩余文本。
        static const QRegularExpression bearer(QStringLiteral("(?i)\\bbearer\\s+"));
        ///< 独立授权值也可能包含转义引号和空白。
        static const QRegularExpression body(QStringLiteral(
            "(?i)\\b(?:(?:request|response)[ _-]*(?:body|payload|data|content)|body|payload)[\\\\\"']*\\s*[:：=]|"
            "(?:请求|响应)(?:正文|内容|数据|体)\\s*[:：=]"));
        ///< 带标签的完整请求或响应内容。
        static const QRegularExpression requestLine(
            QStringLiteral("(?i)\\b(?:GET|POST|PUT|PATCH|DELETE|HEAD|OPTIONS|CONNECT|TRACE)\\s+"
                           "(?:\\S+\\s+HTTP/\\d(?:\\.\\d)?|(?:https?|ftp)://\\S+|/[^\\s?]*\\?\\S*)"));
        ///< 嵌入诊断中的请求需要有协议版本、绝对 URL 或查询串，单独的本地路径不足以判定。
        static const QRegularExpression bareRequest(
            QStringLiteral("(?:^|(?<=\\] )|(?i:\\b(?:http request|request)\\s*:\\s*)|[\"'])"
                           "(?:GET|POST|PUT|PATCH|DELETE|HEAD|OPTIONS|CONNECT|TRACE)\\s+/\\S*"));
        ///< 无协议和查询串时，识别行首、日志前缀、请求标签或 Qt 引号后的大写方法。
        static const QRegularExpression structured(QStringLiteral("\\{"));  ///< 内嵌结构化正文。
        QList<Range> ranges;  ///< 所有区间均采用原文的 UTF-16 偏移，替换前不改写匹配依据。
        // pattern：请求行或带明确上下文的无版本请求。
        const auto collectRequests = [&](const QRegularExpression& pattern) {
            auto requests = pattern.globalMatch(safe);  ///< 同一条诊断可能包含多个请求。
            while (requests.hasNext()) {
                const auto request = requests.next();  ///< 完整请求及其目标。
                ranges.append({request.capturedStart(), request.capturedEnd(), QStringLiteral("[HTTP 请求已省略]")});
            }
        };
        collectRequests(requestLine);
        collectAddresses(safe, ranges);
        mergeRanges(ranges);
        const auto networkCount = ranges.size();  ///< 已确定边界的请求和地址区间数量。
        /**
         * @brief 仅将独立 HTTP 状态码视为诊断起点，避免误认凭据中的数字前缀。
         */
        static const QRegularExpression statusSuffix(
            QStringLiteral("(?i)^\\s+HTTP(?:/\\d(?:\\.\\d)?)?\\s+[1-5][0-9]{2}(?=[\\s%1]|$|[\"']$)")
                .arg(diagnosticPunctuation));
        // pattern 为字段起始规则，marker 为该类型的省略提示。
        const auto protectTail = [&](const QRegularExpression& pattern, const QString& marker) {
            qsizetype index = 0;  ///< 按原文顺序检查字段是否已被请求或地址覆盖。
            auto matches = pattern.globalMatch(safe);  ///< 仅匹配起始标记，避免跳过地址外的独立凭据。
            while (matches.hasNext()) {
                const auto match = matches.next();  ///< 当前字段或正文的起始标记。
                while (index < networkCount && ranges.at(index).end <= match.capturedStart())
                    ++index;
                // 地址内部的字段随请求一起隐藏，不能吞掉请求结束后的诊断。
                if (index < networkCount && ranges.at(index).start <= match.capturedStart() &&
                    match.capturedEnd() <= ranges.at(index).end) {
                    // 参数以赋值符结尾时，空白后可能仍是凭据。仅在诊断边界明确时保留后文。
                    if (match.capturedEnd() < ranges.at(index).end ||
                        statusSuffix.matchView(QStringView(safe).sliced(match.capturedEnd())).hasMatch())
                        continue;
                }
                ranges.append(
                    {match.capturedStart(), safe.size(), pattern.captureCount() ? match.captured(1) + marker : marker});
                break;
            }
        };
        protectTail(header, QStringLiteral("[认证信息已省略]"));
        protectTail(secret, QStringLiteral("=[凭据已省略]"));
        protectTail(body, QStringLiteral("[请求或响应内容已省略]"));
        protectTail(structured, QStringLiteral("[结构化内容已省略]"));
        protectTail(bearer, QStringLiteral("[凭据已省略]"));
        // 无版本的裸路径没有可靠的凭据结束边界，不能据此缩短字段的保护范围。
        collectRequests(bareRequest);
        collectBasic(safe, ranges);
        if (ranges.isEmpty())
            return safe;
        mergeRanges(ranges);
        QString result;  ///< 合并区间后一次拼接所有可保留的原文。
        qsizetype copied = 0;  ///< 下一段可保留文本的起点。
        // range：已合并且互不重叠的敏感区间。
        for (const auto& range : std::as_const(ranges)) {
            result += QStringView(safe).sliced(copied, range.start - copied);
            result += range.marker;
            copied = range.end;
        }
        result += QStringView(safe).sliced(copied);
        return result;
    }

private:
    inline static const QString diagnosticPunctuation = QStringLiteral(":,;：，；");  ///< 状态码和认证共用的标点。

    /** @brief 原文中左闭右开的敏感区间。 */
    struct Range {
        qsizetype start;  ///< 首个敏感字符的位置。
        qsizetype end;  ///< 首个不属于该区间的位置。
        QString marker;  ///< 区间对应的省略提示。
    };

    /**
     * @brief 合并交叠区间，保留最早匹配的提示，同起点优先使用先收集的请求提示。
     * @param ranges 需要原地排序和合并的敏感区间。
     */
    static void mergeRanges(QList<Range>& ranges) {
        if (ranges.size() < 2)
            return;
        // left 和 right：按原文起点比较的两个区间。
        std::stable_sort(ranges.begin(), ranges.end(), [](const Range& left, const Range& right) {
            return left.start < right.start;
        });
        qsizetype last = 0;  ///< 已合并的最后一个区间下标。
        // i：当前尚未合并的区间下标。
        for (qsizetype i = 1; i < ranges.size(); ++i) {
            if (ranges.at(i).start < ranges.at(last).end)
                ranges[last].end = std::max(ranges.at(last).end, ranges.at(i).end);
            else {
                ++last;
                if (last != i)
                    ranges[last] = std::move(ranges[i]);
            }
        }
        ranges.resize(last + 1);
    }

    /**
     * @brief 按连续非空白片段扫描地址，每个片段只检查一次相对路径及查询串。
     * @param text 待隐藏地址的单行日志。
     * @param ranges 追加地址区间的列表。
     */
    static void collectAddresses(const QString& text, QList<Range>& ranges) {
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
            if (end < line.size() && (line.at(end) == '\'' || line.at(end) == '"')) {
                // 仅成对且边界明确的外层引号可以结束地址，参数内部引号后的文本可能仍是凭据。
                if (!wrapped || line.at(end) != quote || line.at(end - 1) == '=' || line.at(end - 1) == '\\' ||
                    end != (quote == '\'' ? lastSingle : lastDouble) ||
                    (end + 1 < line.size() && !line.at(end + 1).isSpace())) {
                    ranges.append({begin, line.size(), QStringLiteral("[地址已省略]")});
                    break;
                }
                ++end;
            }
            ranges.append({begin, end, QStringLiteral("[地址已省略]")});
            copied = end;
        }
    }

    /**
     * @brief 单独识别 Basic 认证，保留普通英文验证和配置错误。
     * @param text 待检查的单行原文。
     * @param ranges 追加认证区间的列表。
     */
    static void collectBasic(const QString& text, QList<Range>& ranges) {
        if (!text.contains(QStringLiteral("basic"), Qt::CaseInsensitive))
            return;
        static const QString authStatus = QStringLiteral("HTTP(?:/\\d(?:\\.\\d)?)?\\s+(?:401|407)");
        ///< 表示需要身份验证的 HTTP 状态码。
        static const QString auth =
            QStringLiteral("\\b(?:%1|auth(?:entication|orization)?|credentials?)\\b").arg(authStatus);
        ///< 认证字段或失败状态码。
        static const QRegularExpression basic(
            QStringLiteral("(?i)\\bbasic\\s+(?=(\\S+?)(?=\\s|$|[%1]\\s*%2(?=[%1\\s\"']|$)))")
                .arg(diagnosticPunctuation, authStatus));
        ///< 仅当标点后紧跟独立认证状态码时提前结束候选值，避免截断凭据内部的特殊字符。
        static const QRegularExpression before(
            QStringLiteral("(?i)%1(?:\\s+failed)?[%2=\\s\"']*$").arg(auth, diagnosticPunctuation));
        ///< 紧邻认证方式的前置提示，不能跨越无关的诊断语句。
        static const QRegularExpression after(QStringLiteral("(?i)^[%1\\s\"']*%2").arg(diagnosticPunctuation, auth));
        ///< 紧邻候选值的后置提示。
        static const QRegularExpression failedAfter(
            QStringLiteral("(?i)^\\s+failed[%1\\s]+%2").arg(diagnosticPunctuation, auth));
        ///< 非单词凭据与认证状态之间允许出现失败标记。
        static const QRegularExpression encoded(QStringLiteral("^[\\\\\"']*([A-Za-z0-9+/]+)(=*)"));
        ///< 无认证提示时检查可恢复的用户名密码和异常填充。
        static const QRegularExpression word(QStringLiteral("^[A-Za-z]+[\"']?$"));
        ///< 普通英文单词不具备特殊字符或数字等凭据特征。
        static const QRegularExpression terminal(QStringLiteral("(?i)^\\s*(?:failed\\s*)?[\"']?$"));
        ///< 认证状态后仅剩候选值或单独的失败标记。
        constexpr qsizetype window = 64;  ///< 限制每次查看的相邻诊断长度。
        const QStringView line(text);  ///< 匹配过程始终使用原文位置。
        auto matches = basic.globalMatchView(line);  ///< 同一条日志中可能包含多个候选字段。
        while (matches.hasNext()) {
            const auto match = matches.next();  ///< 当前认证方式和候选值。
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
            auto end = match.capturedEnd(1);  ///< 边界明确时仅隐藏候选凭据。
            // 引号或转义可能跨越空格，边界不明时不能保留剩余片段。
            if (token.contains('\\') || token.startsWith('"') || token.startsWith('\'') ||
                token.left(token.size() - 1).contains('"') || token.left(token.size() - 1).contains('\'')) {
                end = line.size();
            } else if (token.endsWith('"') || token.endsWith('\'')) {
                // Qt 自动包裹整条消息时，保留闭合引号。
                --end;
            }
            ranges.append({match.capturedStart(), end, QStringLiteral("[凭据已省略]")});
        }
    }
};

}  // namespace EasyKiConverter

#endif  // ERRORLOGFORMATTER_H
