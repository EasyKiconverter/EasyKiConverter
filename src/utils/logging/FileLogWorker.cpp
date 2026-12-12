#include "FileLogWorker.h"

#include "FileAppender.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <cstdio>
#include <memory>

#ifdef Q_OS_LINUX
#    include <signal.h>
#    include <sys/prctl.h>
#    include <unistd.h>
#endif

namespace EasyKiConverter {

/**
 * @brief 尽力确保父进程异常退出时结束受阻的日志辅助进程。
 */
void configureLogWorkerParentExit() {
#ifdef Q_OS_LINUX
    const pid_t parent = getppid();  ///< 注册父进程退出信号前的父进程编号。
    bool hasExpectedParent = false;  ///< 是否提供了预期的父进程编号。
    const int expectedParent = qEnvironmentVariableIntValue("EASYKI_LOG_PARENT_PID", &hasExpectedParent);
    ///< 父进程启动辅助程序时提供的进程编号。
    if (hasExpectedParent && expectedParent > 0 && parent != expectedParent) {
        _exit(2);
    }
    if (parent <= 1 && !hasExpectedParent)
        return;
    if (prctl(PR_SET_PDEATHSIG, SIGKILL) == 0 && getppid() != parent)
        _exit(2);
#endif
}

namespace {

/**
 * @brief 向父进程发送一条完整的 JSON 应答。
 * @param success 操作是否成功。
 * @param error 操作失败时的诊断信息。
 * @return 应答成功写入时返回 true。
 */
bool sendResponse(bool success, const QString& error = {}) {
    QJsonObject response{{QStringLiteral("ok"), success}};  ///< 当前操作的应答对象。
    if (!error.isEmpty())
        response.insert(QStringLiteral("error"), error);
    QByteArray bytes = QJsonDocument(response).toJson(QJsonDocument::Compact);  ///< 待发送的 UTF-8 应答。
    bytes.append('\n');
    return fwrite(bytes.constData(), 1, static_cast<size_t>(bytes.size()), stdout) ==
               static_cast<size_t>(bytes.size()) &&
           fflush(stdout) == 0;
}

}  // namespace

/**
 * @brief 按顺序处理文件初始化、批量写入、刷新和关闭请求。
 * @return 正常关闭时返回 0，协议或输出失败时返回非零值。
 */
int runFileLogWorker() {
    configureLogWorkerParentExit();
    QFile input;  ///< 接收父进程请求的标准输入。
    if (!input.open(stdin, QIODevice::ReadOnly))
        return 1;
    std::unique_ptr<FileAppender> appender;  ///< 只在子进程中执行设备 I/O 的同步输出器。
    while (true) {
        const QByteArray line = input.readLine();  ///< 一条由换行符结束的请求。
        if (line.isEmpty())
            break;
        QJsonParseError parseError;  ///< 请求 JSON 的解析状态。
        const QJsonDocument document = QJsonDocument::fromJson(line, &parseError);  ///< 解析后的请求文档。
        if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
            sendResponse(false, QStringLiteral("Invalid log worker request"));
            return 2;
        }
        const QJsonObject request = document.object();  ///< 当前请求对象。
        const QString operation = request.value(QStringLiteral("op")).toString();  ///< 请求操作名称。
        if (operation == QStringLiteral("open") && !appender) {
            const QString path = request.value(QStringLiteral("path")).toString();  ///< 待打开的日志文件路径。
            const qint64 maxSize = request.value(QStringLiteral("max_size")).toInteger();  ///< 文件滚动大小。
            const int maxFiles = request.value(QStringLiteral("max_files")).toInt();  ///< 日志文件数量上限。
            if (path.isEmpty() || !request.value(QStringLiteral("max_size")).isDouble() || maxFiles <= 0) {
                if (!sendResponse(false, QStringLiteral("Invalid log file parameters")))
                    return 1;
                return 2;
            }
            appender = std::make_unique<FileAppender>(path, maxSize, maxFiles, false);
            if (!sendResponse(appender->isValidPath(), appender->lastError()))
                return 1;
            if (!appender->isValidPath())
                return 2;
        } else if (operation == QStringLiteral("append") && appender &&
                   request.value(QStringLiteral("messages")).isArray()) {
            if (request.value(QStringLiteral("max_size")).isDouble())
                appender->setMaxSize(request.value(QStringLiteral("max_size")).toInteger());
            if (request.value(QStringLiteral("max_files")).toInt() > 0)
                appender->setMaxFiles(request.value(QStringLiteral("max_files")).toInt());
            const QJsonArray messages = request.value(QStringLiteral("messages")).toArray();  ///< 待写入的日志批次。
            LogRecord record;  ///< 已格式化文本使用的空日志记录。
            // message：当前待写入的日志文本。
            for (const QJsonValue& message : messages) {
                if (!message.isString()) {
                    sendResponse(false, QStringLiteral("Invalid log message"));
                    return 2;
                }
                appender->append(record, message.toString());
            }
            const bool success = appender->flushWithTimeout(3000);  ///< 此批消息的写入和刷新结果。
            if (!sendResponse(success, success ? QString() : appender->lastError()))
                return 1;
            if (!success)
                return 2;
        } else if (operation == QStringLiteral("flush") && appender) {
            const bool success = appender->flushWithTimeout(3000);  ///< 文件缓冲区的刷新结果。
            if (!sendResponse(success, success ? QString() : appender->lastError()))
                return 1;
            if (!success)
                return 2;
        } else if (operation == QStringLiteral("close") && appender) {
            const bool success = appender->closeWithTimeout(3000);  ///< 最终刷新和关闭的结果。
            if (!sendResponse(success, success ? QString() : appender->lastError()))
                return 1;
            return success ? 0 : 2;
        } else {
            sendResponse(false, QStringLiteral("Unexpected log worker operation"));
            return 2;
        }
    }
    return appender && !appender->closeWithTimeout(3000) ? 2 : 0;
}

}  // namespace EasyKiConverter
