#ifndef ERRORLOGFORMATTER_H
#define ERRORLOGFORMATTER_H

#include "ErrorDiagnostic.h"
#include "LogRecord.h"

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
     * @brief 未经审核的正文只保留省略提示，不推断凭据、请求或诊断边界。
     * @param message 原始日志或同路径的显式进度消息。
     * @return 与正文内容无关的安全提示。
     */
    static QString sanitize(const QString& message) {
        return message.size() > maxLength ? omission(message.size()) : QStringLiteral("[未验证正文已省略]");
    }

    /**
     * @brief 结构化诊断仅使用经过业务层验证的字段，不拼入原始错误。
     * @param record 当前记录，原始消息仍可供其他输出器使用。
     * @return 默认日志的单行正文。
     */
    static QString persistentMessage(const LogRecord& record) {
        if (!record.diagnostic)
            return sanitize(record.message);
        QString text = record.diagnostic->summary();  ///< 受控字段和内部原因。
        if (record.message.size() > maxLength)
            text += " " + omission(record.message.size());
        return text;
    }
};

}  // namespace EasyKiConverter

#endif  // ERRORLOGFORMATTER_H
