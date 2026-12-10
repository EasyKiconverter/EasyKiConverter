#pragma once

#include "AsyncNetworkRequest.h"
#include "INetworkClient.h"

#include <QDeadlineTimer>
#include <QMutex>
#include <QWaitCondition>

#include <memory>

namespace EasyKiConverter {

/**
 * @brief 将异步网络完成信号转换为可安全等待的同步结果。
 * @details 该上下文只负责一次请求的结果交付，不处理请求取消或请求对象生命周期。
 */
class BlockingRequestContext final {
public:
    /**
     * @brief 连接完成通知并收取可能已经完成的请求结果。
     * @param request 待观察的请求，调用方负责其生命周期。
     * @return 接收同步结果的共享上下文。
     */
    static std::shared_ptr<BlockingRequestContext> observe(AsyncNetworkRequest* request) {
        auto context = std::make_shared<BlockingRequestContext>();  ///< 接收并缓存完成结果的上下文。
        QObject::connect(
            request,
            &AsyncNetworkRequest::finished,
            request,
            [context](const NetworkResult& result) { context->complete(result); },
            Qt::DirectConnection);
        if (request->isFinished())
            context->complete(request->result());
        return context;
    }

    /**
     * @brief 判断是否已经收到最终结果。
     * @return 已收到结果时返回 true。
     */
    bool isComplete() {
        QMutexLocker locker(&m_mutex);
        return m_finished;
    }

    /**
     * @brief 保存请求结果并唤醒等待线程。
     * @param result 异步请求产生的结果。
     */
    void complete(const NetworkResult& result) {
        QMutexLocker locker(&m_mutex);
        if (m_finished) {
            return;
        }
        m_result = result;
        m_finished = true;
        m_condition.wakeAll();
    }

    /**
     * @brief 阻塞等待请求完成。
     * @return 已保存的网络请求结果。
     */
    NetworkResult wait() {
        QMutexLocker locker(&m_mutex);
        while (!m_finished) {
            m_condition.wait(&m_mutex);
        }
        return m_result;
    }

    /**
     * @brief 在指定时限内等待请求结果。
     * @param timeoutMs 等待时限，单位毫秒。
     * @param result 收到完成结果时的输出对象。
     * @return 收到结果时返回 true，超时返回 false。
     */
    bool waitFor(int timeoutMs, NetworkResult* result) {
        QMutexLocker locker(&m_mutex);
        const QDeadlineTimer deadline(timeoutMs);  ///< 同步等待的最终时限。
        while (!m_finished) {
            if (!m_condition.wait(&m_mutex, deadline) && !m_finished)
                return false;
        }
        if (result)
            *result = m_result;
        return true;
    }

private:
    QMutex m_mutex;  ///< 保护完成状态和结果对象的互斥锁。
    QWaitCondition m_condition;  ///< 等待和唤醒同步请求线程的条件变量。
    NetworkResult m_result;  ///< 最近一次保存的网络请求结果。
    bool m_finished = false;  ///< 是否已经收到并保存请求结果。
};

}  // namespace EasyKiConverter
