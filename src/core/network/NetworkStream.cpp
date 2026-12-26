/**
 * @file NetworkStream.cpp
 * @brief 受控流式网络响应的包装实现。
 */
#include "NetworkStream.h"

#include <QTimer>

namespace EasyKiConverter {

/**
 * @brief 包装已创建的网络回复并接管其生命周期。
 * @param reply 已发起的网络回复对象，所有权转移至本流。
 * @param parent Qt 父对象。
 * @return 转发就绪读取和完成信号的流对象。
 */
NetworkStream* NetworkStream::wrap(QNetworkReply* reply, QObject* parent) {
    return new NetworkStream(reply, QUrl(), {}, 0, QString(), parent);
}

/**
 * @brief 创建尚未发起请求的待启动流。
 * @param url 请求地址。
 * @param headers 附加请求头。
 * @param timeoutMs 传输超时（毫秒）。
 * @param parent Qt 父对象。
 * @return 待启动流对象，由 start() 发起请求。
 */
NetworkStream* NetworkStream::createPending(const QUrl& url,
                                            const QVector<StreamHeader>& headers,
                                            int timeoutMs,
                                            QObject* parent) {
    return new NetworkStream(nullptr, url, headers, timeoutMs, QString(), parent);
}

/**
 * @brief 创建不发起请求的失败占位流。
 * @param error 失败原因文本。
 * @param parent Qt 父对象。
 * @return 将异步发射完成信号的失败流。
 */
NetworkStream* NetworkStream::createFailed(const QString& error, QObject* parent) {
    auto* stream = new NetworkStream(nullptr, QUrl(), {}, 0, error, parent);  ///< 占位失败流。
    QTimer::singleShot(0, stream, [stream]() {
        if (!stream->m_notified.exchange(true)) {
            emit stream->finished();
        }
    });
    return stream;
}

/**
 * @brief 构造流对象。
 * @param reply 已创建的网络回复，可为空。
 * @param url 待启动流的请求地址。
 * @param headers 待启动流的附加请求头。
 * @param timeoutMs 传输超时（毫秒）。
 * @param error 占位失败流的原因文本。
 * @param parent Qt 父对象。
 */
NetworkStream::NetworkStream(QNetworkReply* reply,
                             const QUrl& url,
                             const QVector<StreamHeader>& headers,
                             int timeoutMs,
                             const QString& error,
                             QObject* parent)
    : QObject(parent)
    , m_reply(reply)
    , m_url(url)
    , m_headers(headers)
    , m_timeoutMs(timeoutMs)
    , m_failed(reply == nullptr && !error.isEmpty()) {
    if (m_reply) {
        m_reply->setParent(this);
        connectReply();
    }
}

/**
 * @brief 析构时释放底层网络回复。
 */
NetworkStream::~NetworkStream() {
    if (m_reply) {
        m_reply->disconnect(this);
        if (!m_reply->isFinished()) {
            m_reply->abort();
        }
        m_reply->deleteLater();
        m_reply = nullptr;
    }
}

/**
 * @brief 使用受控网络管理器发起请求。
 * @param manager 发起请求的网络管理器。
 */
void NetworkStream::start(QNetworkAccessManager* manager) {
    if (m_reply || m_failed || !manager || !m_url.isValid()) {
        return;
    }
    QNetworkRequest request(m_url);  ///< 首跳和重定向均禁用自动凭证和压缩。
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    request.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
    if (m_timeoutMs > 0) {
        request.setTransferTimeout(m_timeoutMs);
    }
    for (const StreamHeader& header : m_headers) {
        request.setRawHeader(header.name, header.value);
    }
    m_reply = manager->get(request);
    m_reply->setParent(this);
    if (m_readBufferSize > 0) {
        m_reply->setReadBufferSize(m_readBufferSize);
    }
    connectReply();
}

/**
 * @brief 将底层回复信号转发为流信号。
 */
void NetworkStream::connectReply() {
    if (!m_reply) {
        return;
    }
    connect(m_reply, &QNetworkReply::readyRead, this, &NetworkStream::readyRead);
    connect(m_reply, &QNetworkReply::finished, this, [this]() {
        if (!m_notified.exchange(true)) {
            emit finished();
        }
    });
}

/**
 * @brief 返回 HTTP 状态码。
 * @return HTTP 状态码；未收到响应时为零。
 */
int NetworkStream::statusCode() const {
    return m_reply ? m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() : 0;
}

/**
 * @brief 返回手动重定向策略下的跳转目标。
 * @return 跳转目标；无跳转时为空 URL。
 */
QUrl NetworkStream::redirectTarget() const {
    if (!m_reply) {
        return {};
    }
    const auto target =
        m_reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();  ///< 服务器声明的跳转。
    return target.isRelative() ? m_reply->url().resolved(target) : target;
}

/**
 * @brief 读取响应头取值。
 * @param name 请求头名称。
 * @return 请求头字节；缺失时为空。
 */
QByteArray NetworkStream::rawHeader(const QByteArray& name) const {
    return m_reply ? m_reply->rawHeader(name) : QByteArray();
}

/**
 * @brief 判断响应是否包含指定请求头。
 * @param name 请求头名称。
 * @return 存在时返回 true。
 */
bool NetworkStream::hasRawHeader(const QByteArray& name) const {
    return m_reply ? m_reply->hasRawHeader(name) : false;
}

/**
 * @brief 返回底层网络错误码。
 * @return Qt 网络错误枚举。
 */
QNetworkReply::NetworkError NetworkStream::networkError() const {
    return m_reply ? m_reply->error() : QNetworkReply::UnknownNetworkError;
}

/**
 * @brief 返回待读取的字节数。
 * @return 当前缓冲区可读字节数。
 */
qint64 NetworkStream::bytesAvailable() const {
    return m_reply ? m_reply->bytesAvailable() : 0;
}

/**
 * @brief 读取至多指定字节的数据。
 * @param maxSize 单次读取上限。
 * @return 实际读取的字节块。
 */
QByteArray NetworkStream::read(qint64 maxSize) {
    return m_reply ? m_reply->read(maxSize) : QByteArray();
}

/**
 * @brief 判断流是否已结束。
 * @return 已结束时返回 true。
 */
bool NetworkStream::isFinished() const {
    return m_failed || (m_reply && m_reply->isFinished());
}

/**
 * @brief 中止当前传输。
 */
void NetworkStream::abort() {
    if (!m_reply) {
        return;
    }
    m_reply->disconnect(this);
    if (!m_reply->isFinished()) {
        m_reply->abort();
    }
}

/**
 * @brief 设置底层读缓冲上限；待启动流在发起请求时生效。
 * @param size 缓冲区字节上限。
 */
void NetworkStream::setReadBufferSize(qint64 size) {
    m_readBufferSize = size;
    if (m_reply) {
        m_reply->setReadBufferSize(size);
    }
}

/**
 * @brief 断开与指定接收者的连接并延迟释放本流。
 * @param receiver 不再接收信号的业务对象。
 */
void NetworkStream::releaseTo(QObject* receiver) {
    disconnect(receiver);
    abort();
    deleteLater();
}

}  // namespace EasyKiConverter
