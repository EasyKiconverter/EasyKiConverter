#include "FileLogWorker.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>

#include <cstdio>

namespace EasyKiConverter {
namespace {

/**
 * @brief 使用与日志目标不同的标准流发送一条应答。
 * @param response 应答使用的标准流。
 * @param success 当前请求是否成功。
 * @return 应答成功写入时返回 true。
 */
bool sendConsoleResponse(FILE* response, bool success) {
    const QJsonObject object{{QStringLiteral("ok"), success}};  ///< 当前请求的确认结果。
    QByteArray bytes = QJsonDocument(object).toJson(QJsonDocument::Compact);  ///< 序列化后的应答。
    bytes.append('\n');
    return fwrite(bytes.constData(), 1, static_cast<size_t>(bytes.size()), response) ==
               static_cast<size_t>(bytes.size()) &&
           fflush(response) == 0;
}

}  // namespace

/**
 * @brief 接收控制台字节并在目标流刷新后发送确认。
 * @param isError 是否向标准错误写入日志。
 * @return 正常关闭时返回 0，协议或设备失败时返回非零值。
 */
int runConsoleLogWorker(bool isError) {
    configureLogWorkerParentExit();
    FILE* target = isError ? stderr : stdout;  ///< 继承自父进程的日志目标流。
    FILE* response = isError ? stdout : stderr;  ///< 由父进程接收的确认流。
    QFile input;  ///< 父进程发送协议请求的标准输入。
    if (!input.open(stdin, QIODevice::ReadOnly))
        return 1;
    bool opened = false;  ///< 是否已收到初始化请求。
    while (true) {
        const QByteArray line = input.readLine();  ///< 当前逐行 JSON 请求。
        if (line.isEmpty())
            break;
        QJsonParseError error;  ///< 请求的 JSON 解析状态。
        const QJsonDocument document = QJsonDocument::fromJson(line, &error);  ///< 解析后的请求。
        if (error.error != QJsonParseError::NoError || !document.isObject()) {
            sendConsoleResponse(response, false);
            return 2;
        }
        const QJsonObject request = document.object();  ///< 当前操作对象。
        const QString operation = request.value(QStringLiteral("op")).toString();  ///< 请求操作。
        if (operation == QStringLiteral("open") && !opened) {
            opened = true;
            if (!sendConsoleResponse(response, true))
                return 1;
        } else if (operation == QStringLiteral("append") && opened &&
                   request.value(QStringLiteral("data")).isString()) {
            const QByteArray data = QByteArray::fromBase64(request.value(QStringLiteral("data")).toString().toLatin1());
            ///< 需要原样写入目标流的字节。
            const bool success = fwrite(data.constData(), 1, static_cast<size_t>(data.size()), target) ==
                                     static_cast<size_t>(data.size()) &&
                                 fflush(target) == 0;  ///< 目标流的写入和刷新结果。
            if (!sendConsoleResponse(response, success))
                return 1;
            if (!success)
                return 2;
        } else if ((operation == QStringLiteral("flush") || operation == QStringLiteral("close")) && opened) {
            const bool success = fflush(target) == 0;  ///< 请求刷新目标流的结果。
            if (!sendConsoleResponse(response, success))
                return 1;
            if (!success)
                return 2;
            if (operation == QStringLiteral("close"))
                return 0;
        } else {
            sendConsoleResponse(response, false);
            return 2;
        }
    }
    return 0;
}

}  // namespace EasyKiConverter
