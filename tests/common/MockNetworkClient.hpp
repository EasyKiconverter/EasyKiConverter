#ifndef MOCKNETWORKCLIENT_HPP
#define MOCKNETWORKCLIENT_HPP

#include "core/network/AsyncNetworkRequest.h"
#include "core/network/INetworkClient.h"
#include "core/network/NetworkStream.h"

#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QString>
#include <QTimer>

namespace EasyKiConverter::Test {

class MockNetworkClient : public INetworkClient {
public:
    struct ResponseSpec {
        NetworkResult result;
    };

    /**
     * @brief 通过注入的模拟传输层检查真实请求头，不访问外网。
     * @param url 测试请求地址。
     * @param manager 接管请求的模拟网络管理器。
     * @param type 资源类型。
     */
    static AsyncNetworkRequest* startWithTransport(const QUrl& url, QNetworkAccessManager& manager, ResourceType type) {
        // 调用方负责在模拟响应结束后释放请求。
        auto* request = new AsyncNetworkRequest(url, &manager, type, RetryPolicy(), QByteArray(), nullptr);
        request->start();
        return request;
    }

    /**
     * @brief 设置流式请求使用的模拟传输管理器。
     * @param manager 接管流式请求的模拟网络管理器，生命周期由测试管理。
     */
    void setStreamTransport(QNetworkAccessManager* manager) {
        m_streamTransport = manager;
    }

    /**
     * @brief 模拟离线开关，为真时所有请求立即失败。
     * @param offline 是否处于离线状态。
     */
    void setOffline(bool offline) {
        m_offline = offline;
    }

    /**
     * @brief 返回 openStream 被调用的次数。
     * @return 流式请求开启次数。
     */
    int streamOpenCount() const {
        return m_streamOpenCount;
    }

    /**
     * @brief 注册一个可按 URL 查询的 JSON 响应。
     */
    void addJsonResponse(const QString& url, const QJsonObject& object, int statusCode = 200) {
        NetworkResult result;
        result.success = true;
        result.statusCode = statusCode;
        result.data = QJsonDocument(object).toJson(QJsonDocument::Compact);
        result.diagnostic.url = url;
        m_getResponses.insert(url, result);
    }

    /**
     * @brief 注册一个可按 URL 查询的原始响应。
     * @param url 模拟请求地址。
     * @param data 响应正文。
     * @param statusCode 响应状态码。
     */
    void addResponse(const QString& url, const QByteArray& data, int statusCode = 200) {
        NetworkResult result;
        result.success = true;
        result.statusCode = statusCode;
        result.data = data;
        result.diagnostic.url = url;
        m_getResponses.insert(url, result);
    }

    /**
     * @brief 注册手动重定向响应。
     * @param url 被请求的地址。
     * @param redirect 跳转目标。
     * @param statusCode 响应状态码，默认 302。
     */
    void addRedirectResponse(const QString& url, const QUrl& redirect, int statusCode = 302) {
        NetworkResult result;  ///< 本次跳转响应结果。
        result.success = true;
        result.statusCode = statusCode;
        result.redirectUrl = redirect;
        result.diagnostic.url = url;
        m_getResponses.insert(url, result);
    }

    /**
     * @brief 注册失败响应并同步设置可识别的 HTTP 错误分类。
     * @param url 模拟请求地址。
     * @param error 底层错误文本。
     * @param statusCode 响应状态码。
     * @param retryCount 请求实际重试次数。
     */
    void addErrorResponse(const QString& url, const QString& error, int statusCode = 0, int retryCount = 0) {
        NetworkResult result;  ///< 本次请求的离线结果。
        result.retryCount = retryCount;
        result.success = false;
        result.statusCode = statusCode;
        result.error = error;
        result.diagnostic.statusCode = statusCode;
        result.diagnostic.url = url;
        if (statusCode == 403) {
            result.diagnostic.errorType = NetworkErrorType::Forbidden;
        } else if (statusCode == 429) {
            result.diagnostic.errorType = NetworkErrorType::RateLimited;
            result.diagnostic.wasRateLimited = true;
        } else if (statusCode == 404) {
            result.diagnostic.errorType = NetworkErrorType::NotFound;
        }
        m_getResponses.insert(url, result);
    }

    /**
     * @brief 注册网络层确认的超时结果。
     */
    void addTimeoutResponse(const QString& url) {
        NetworkResult result;
        result.success = false;
        result.error = QStringLiteral("Operation canceled");
        result.diagnostic.url = url;
        result.diagnostic.errorType = NetworkErrorType::Timeout;
        m_getResponses.insert(url, result);
    }

    /**
     * @brief 返回最近一次被 Mock 客户端访问的 URL。
     */
    QString lastUrl() const {
        return m_lastUrl;
    }

    /**
     * @brief 返回经过本客户端的网络请求累计次数。
     * @return GET 与 POST 请求次数之和（异步封装计入其底层调用）。
     */
    int requestCount() const {
        return m_requestCount;
    }

    NetworkResult get(const QUrl& url, const RetryPolicy& policy = {}) override {
        return get(url, ResourceType::Unknown, policy);
    }

    NetworkResult get(const QUrl& url, ResourceType resourceType, const RetryPolicy& policy = {}) override {
        Q_UNUSED(policy);
        ++m_requestCount;
        m_lastUrl = url.toString();
        if (m_offline) {
            NetworkResult offlineResult;  ///< 离线模式下的失败结果。
            offlineResult.success = false;
            offlineResult.error = QStringLiteral("Network disabled by offline mode");
            offlineResult.diagnostic.url = m_lastUrl;
            offlineResult.diagnostic.host = url.host();
            offlineResult.diagnostic.resourceType = resourceType;
            offlineResult.diagnostic.errorType = NetworkErrorType::Offline;
            return offlineResult;
        }
        NetworkResult result = m_getResponses.value(m_lastUrl);
        result.diagnostic.url = m_lastUrl;
        result.diagnostic.host = url.host();
        result.diagnostic.resourceType = resourceType;
        result.diagnostic.profileName = RequestProfiles::fromType(resourceType).name;
        return result;
    }

    NetworkResult post(const QUrl& url, const QByteArray& body, const RetryPolicy& policy = {}) override {
        return post(url, body, ResourceType::Unknown, policy);
    }

    /**
     * @brief 按资源类型返回预置的 POST 结果。
     */
    NetworkResult post(const QUrl& url,
                       const QByteArray& body,
                       ResourceType resourceType,
                       const RetryPolicy& policy = {}) override {
        Q_UNUSED(body);
        Q_UNUSED(policy);
        ++m_requestCount;
        m_lastUrl = url.toString();
        if (m_offline) {
            NetworkResult offlineResult;  ///< 离线模式下的失败结果。
            offlineResult.success = false;
            offlineResult.error = QStringLiteral("Network disabled by offline mode");
            offlineResult.diagnostic.url = m_lastUrl;
            offlineResult.diagnostic.errorType = NetworkErrorType::Offline;
            return offlineResult;
        }
        NetworkResult result = m_postResponses.value(m_lastUrl);
        result.diagnostic.url = m_lastUrl;
        result.diagnostic.host = url.host();
        result.diagnostic.resourceType = resourceType;
        result.diagnostic.profileName = RequestProfiles::fromType(resourceType).name;
        return result;
    }

    AsyncNetworkRequest* getAsync(const QUrl& url, ResourceType resourceType, const RetryPolicy& policy = {}) override {
        Q_UNUSED(policy);
        // 使用延迟完成避免信号在连接建立前发出
        // createFinished 会同步发出 finished 信号，
        // 如果不延迟，EasyedaApi 还没 connect 就收不到信号了
        auto* request = new AsyncNetworkRequest(url, nullptr, resourceType, RetryPolicy(), QByteArray(), nullptr);
        request->completeWithResultDelayed(get(url, resourceType, RetryPolicy()), 0);
        return request;
    }

    /**
     * @brief 创建一个不会自动完成的模拟请求。
     * @param url 待测请求地址。
     * @param timeoutMs 超时时间，零表示禁用。
     * @return 待测请求，由调用方释放。
     */
    AsyncNetworkRequest* createPending(const QUrl& url, int timeoutMs = 0) {
        RetryPolicy policy;  ///< 待测请求使用的重试和超时策略。
        policy.maxRetries = 0;
        policy.baseTimeoutMs = timeoutMs;
        auto* request =
            new AsyncNetworkRequest(url, &m_networkManager, ResourceType::Unknown, policy, QByteArray(), nullptr);
        request->start();
        return request;
    }

    /**
     * @brief 检查异步请求的 HTTP 状态重试判断。
     * @param statusCode HTTP 状态码。
     * @param error Qt 网络错误码。
     * @return 允许重试时返回 true。
     */
    bool shouldRetry(int statusCode, QNetworkReply::NetworkError error) {
        RetryPolicy policy;  ///< 允许重试的测试策略。
        policy.maxRetries = 1;
        AsyncNetworkRequest request(
            QUrl(), nullptr, ResourceType::Unknown, policy, QByteArray(), nullptr);  ///< 未启动的测试请求。
        return request.shouldRetryInternal(statusCode, error, 0);
    }

    /**
     * @brief 创建尚未启动的请求，供并发完成测试使用。
     * @return 待测请求，由调用方释放。
     */
    AsyncNetworkRequest* createUnstarted() {
        return new AsyncNetworkRequest(QUrl(), nullptr, ResourceType::Unknown, RetryPolicy(), QByteArray(), nullptr);
    }

    /**
     * @brief 将测试结果发布给未启动的请求。
     * @param request 待完成请求。
     * @param result 要发布的结果。
     */
    void completeRequest(AsyncNetworkRequest* request, const NetworkResult& result) {
        request->completeWithResult(result);
    }

    /**
     * @brief 用模拟的同步结果创建已完成的 POST 请求。
     */
    AsyncNetworkRequest* postAsync(const QUrl& url,
                                   const QByteArray& body,
                                   ResourceType resourceType,
                                   const RetryPolicy& policy = {}) override {
        Q_UNUSED(policy);
        return AsyncNetworkRequest::createFinished(post(url, body, resourceType, policy));
    }

    /**
     * @brief 打开受控流式 GET 通道。
     * @param url 请求地址。
     * @param headers 附加请求头。
     * @param resourceType 资源类型。
     * @param policy 重试与超时策略。
     * @return 受管流对象；离线或未注入传输时返回失败流。
     */
    NetworkStream* openStream(const QUrl& url,
                              const QVector<StreamHeader>& headers,
                              ResourceType resourceType,
                              const RetryPolicy& policy = {}) override {
        Q_UNUSED(resourceType);
        ++m_streamOpenCount;
        m_lastUrl = url.toString();
        if (m_offline) {
            return NetworkStream::createFailed(QStringLiteral("Network disabled by offline mode"));
        }
        if (!m_streamTransport) {
            return NetworkStream::createFailed(QStringLiteral("Mock stream transport missing"));
        }
        QNetworkRequest request(url);  ///< 与生产路径一致的受控请求属性。
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
        request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
        request.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
        request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
        request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
        request.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
        request.setTransferTimeout(policy.baseTimeoutMs > 0 ? policy.baseTimeoutMs : 30000);
        for (const StreamHeader& header : headers) {
            request.setRawHeader(header.name, header.value);
        }
        QNetworkReply* reply = m_streamTransport->get(request);  ///< 模拟传输层返回的回复。
        return NetworkStream::wrap(reply);
    }

    /**
     * @brief 模拟客户端不收集运行时统计。
     */
    NetworkRuntimeStats runtimeStats() const override {
        return {};
    }

    QString formatRuntimeStats() const override {
        return QStringLiteral("MockNetworkClient runtime stats unavailable");
    }

private:
    QNetworkAccessManager m_networkManager;  ///< 为挂起请求提供事件循环所属的网络管理器。
    QNetworkAccessManager* m_streamTransport{nullptr};  ///< 流式请求使用的模拟传输管理器。
    QHash<QString, NetworkResult> m_getResponses;  ///< 按 URL 保存的模拟 GET 响应。
    QHash<QString, NetworkResult> m_postResponses;  ///< 按 URL 保存的模拟 POST 响应。
    QString m_lastUrl;  ///< 最近一次访问的 URL。
    bool m_offline{false};  ///< 是否模拟离线模式。
    int m_requestCount{0};  ///< 经过本客户端的网络请求累计次数。
    int m_streamOpenCount{0};  ///< openStream 累计调用次数。
};

}  // namespace EasyKiConverter::Test

#endif  // MOCKNETWORKCLIENT_HPP
