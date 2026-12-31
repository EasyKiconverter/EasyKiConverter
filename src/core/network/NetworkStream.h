#ifndef NETWORKSTREAM_H
#define NETWORKSTREAM_H

#include "INetworkClient.h"

#include <QByteArray>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QObject>
#include <QUrl>

#include <atomic>

namespace EasyKiConverter {

/**
 * @brief 受控流式网络响应，由 NetworkClient 创建并纳入离线门与并发统计。
 *
 * 包装 QNetworkReply 的增量读取语义，供更新下载等需要 Range 续传和分块写入的调用方使用。
 * 禁止在服务层直接创建 QNetworkAccessManager；所有流必须经 INetworkClient::openStream 获取。
 */
class NetworkStream : public QObject {
    Q_OBJECT

public:
    /**
     * @brief 包装已创建的网络回复并接管其生命周期。
     * @param reply 已发起的网络回复对象，所有权转移至本流。
     * @param parent Qt 父对象。
     * @return 转发就绪读取和完成信号的流对象。
     */
    static NetworkStream* wrap(QNetworkReply* reply, QObject* parent = nullptr);

    /**
     * @brief 创建尚未发起请求的待启动流。
     * @param url 请求地址。
     * @param headers 附加请求头。
     * @param timeoutMs 传输超时（毫秒）。
     * @param parent Qt 父对象。
     * @return 待启动流对象，由 start() 发起请求。
     */
    static NetworkStream* createPending(const QUrl& url,
                                        const QVector<StreamHeader>& headers,
                                        int timeoutMs,
                                        QObject* parent = nullptr);

    /**
     * @brief 创建不发起请求的失败占位流。
     * @param error 失败原因文本。
     * @param parent Qt 父对象。
     * @return 将异步发射完成信号的失败流。
     */
    static NetworkStream* createFailed(const QString& error, QObject* parent = nullptr);

    /**
     * @brief 析构时释放底层网络回复。
     */
    ~NetworkStream() override;

    /**
     * @brief 使用受控网络管理器发起请求；仅对待启动流有效。
     * @param manager 发起请求的网络管理器。
     */
    void start(QNetworkAccessManager* manager);

    /**
     * @brief 返回 HTTP 状态码；未收到响应时为零。
     * @return HTTP 状态码。
     */
    int statusCode() const;

    /**
     * @brief 返回手动重定向策略下的跳转目标。
     * @return 跳转目标；无跳转时为空 URL。
     */
    QUrl redirectTarget() const;

    /**
     * @brief 读取响应头取值。
     * @param name 请求头名称。
     * @return 请求头字节；缺失时为空。
     */
    QByteArray rawHeader(const QByteArray& name) const;

    /**
     * @brief 判断响应是否包含指定请求头。
     * @param name 请求头名称。
     * @return 存在时返回 true。
     */
    bool hasRawHeader(const QByteArray& name) const;

    /**
     * @brief 返回底层网络错误码。
     * @return Qt 网络错误枚举。
     */
    QNetworkReply::NetworkError networkError() const;

    /**
     * @brief 返回待读取的字节数。
     * @return 当前缓冲区可读字节数。
     */
    qint64 bytesAvailable() const;

    /**
     * @brief 读取至多指定字节的数据。
     * @param maxSize 单次读取上限。
     * @return 实际读取的字节块。
     */
    QByteArray read(qint64 maxSize);

    /**
     * @brief 判断流是否已结束。
     * @return 已结束时返回 true。
     */
    bool isFinished() const;

    /**
     * @brief 中止当前传输，不再接收新的响应数据。
     */
    void abort();

    /**
     * @brief 设置底层读缓冲上限；待启动流在发起请求时生效。
     * @param size 缓冲区字节上限。
     */
    void setReadBufferSize(qint64 size);

    /**
     * @brief 断开与指定接收者的连接并延迟释放本流。
     * @param receiver 不再接收信号的业务对象。
     */
    void releaseTo(QObject* receiver);

signals:
    /**
     * @brief 有新的响应数据可读。
     */
    void readyRead();

    /**
     * @brief 流已结束（成功、失败或取消）。
     */
    void finished();

private:
    /**
     * @brief 构造流对象。
     * @param reply 已创建的网络回复，可为空。
     * @param url 待启动流的请求地址。
     * @param headers 待启动流的附加请求头。
     * @param timeoutMs 传输超时（毫秒）。
     * @param error 占位失败流的原因文本。
     * @param parent Qt 父对象。
     */
    NetworkStream(QNetworkReply* reply,
                  const QUrl& url,
                  const QVector<StreamHeader>& headers,
                  int timeoutMs,
                  const QString& error,
                  QObject* parent);

    /**
     * @brief 将底层回复信号转发为流信号。
     */
    void connectReply();

    QNetworkReply* m_reply{nullptr};  ///< 被包装的网络回复，由本对象释放。
    QUrl m_url;  ///< 待启动流的请求地址。
    QVector<StreamHeader> m_headers;  ///< 待启动流的附加请求头。
    int m_timeoutMs{0};  ///< 传输超时（毫秒）。
    qint64 m_readBufferSize{0};  ///< 待应用的读缓冲上限。
    bool m_failed{false};  ///< 是否为不发起请求的失败占位流。
    std::atomic<bool> m_notified{false};  ///< 是否已发射完成信号。
};

}  // namespace EasyKiConverter

#endif  // NETWORKSTREAM_H
