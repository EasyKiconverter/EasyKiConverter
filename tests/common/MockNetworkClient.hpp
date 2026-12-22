#ifndef MOCKNETWORKCLIENT_HPP
#define MOCKNETWORKCLIENT_HPP

#include "core/network/AsyncNetworkRequest.h"
#include "core/network/INetworkClient.h"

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

    NetworkResult get(const QUrl& url, const RetryPolicy& policy = {}) override {
        return get(url, ResourceType::Unknown, policy);
    }

    NetworkResult get(const QUrl& url, ResourceType resourceType, const RetryPolicy& policy = {}) override {
        Q_UNUSED(policy);
        m_lastUrl = url.toString();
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
        m_lastUrl = url.toString();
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
        auto* request = new AsyncNetworkRequest(QUrl(), nullptr, resourceType, RetryPolicy(), QByteArray(), nullptr);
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
    QHash<QString, NetworkResult> m_getResponses;  ///< 按 URL 保存的模拟 GET 响应。
    QHash<QString, NetworkResult> m_postResponses;  ///< 按 URL 保存的模拟 POST 响应。
    QString m_lastUrl;  ///< 最近一次访问的 URL。
};

}  // namespace EasyKiConverter::Test

#endif  // MOCKNETWORKCLIENT_HPP
