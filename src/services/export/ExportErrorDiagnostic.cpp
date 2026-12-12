#include "core/network/INetworkClient.h"
#include "utils/TargetCapabilities.h"
#include "utils/logging/ErrorDiagnostic.h"

namespace EasyKiConverter {

/**
 * @brief 在业务边界提取受控字段，不保存原始错误或网络响应。
 * @param task 任务 UUID。
 * @param format 目标枚举。
 * @param stage 阶段名。
 * @param component 元器件编号。
 * @param status 失败进度。
 * @param retryRun 用户发起的重试轮次。
 */
ErrorDiagnostic::ErrorDiagnostic(const QUuid& task,
                                 TargetEdaFormat format,
                                 const QString& stage,
                                 const QString& component,
                                 const ExportItemStatus& status,
                                 int retryRun)
    : m_task(task) {
    setContext(stage, component);
    m_retryRun = retryRun;
    static const auto targets = targetCapabilities();  ///< 固定能力表，避免批量错误反复构建列表。
    // capability：项目维护的目标名称及其枚举值。
    for (const auto& capability : targets) {
        if (capability.format == format) {
            m_target = capability.id;
            break;
        }
    }
    using Failure = ExportItemStatus::Failure;
    if (status.failure != Failure::Preload && status.failure != Failure::Start && !m_component.isEmpty())
        m_retry = status.retryCount;
    if (status.hasNetworkDiagnostic || status.networkRetryCount >= 0) {
        const auto type = static_cast<NetworkErrorType>(status.networkErrorType);  ///< 网络层提供的错误分类。
        if (status.networkStatusCode >= 100 && status.networkStatusCode <= 599)
            m_http = status.networkStatusCode;
        m_networkRetry = status.networkRetryCount;
        m_cancelled = status.networkWasCancelled;
        m_errorType = NetworkDiagnostic::errorTypeToString(type);
        if (type == NetworkErrorType::None || type == NetworkErrorType::Other) {
            if (m_http == 401)
                m_errorType = QStringLiteral("AuthenticationRequired");
            else if (m_http >= 500)
                m_errorType = QStringLiteral("ServerError");
            else
                m_errorType = QStringLiteral("Other");
        }
        if (m_cancelled)
            m_reason = QStringLiteral("请求已取消");
        else if (type == NetworkErrorType::Offline)
            m_reason = QStringLiteral("Network disabled by offline mode");
        else if (type == NetworkErrorType::Timeout)
            m_reason = QStringLiteral("网络请求超时");
        else if (m_http == 401)
            m_reason = QStringLiteral("身份验证失败");
        else
            m_reason = QStringLiteral("网络请求失败");
        return;
    }
    // 仅由失败枚举选择诊断，不将异常文本作为原因。
    switch (status.failure) {
        case Failure::Preload:
            m_reason = QStringLiteral("器件预加载失败");
            break;
        case Failure::Start:
            m_reason = QStringLiteral("导出启动失败");
            break;
        case Failure::Directory:
            m_reason = QStringLiteral("Failed to create output directory");
            break;
        case Failure::TemporaryPath:
            m_reason = QStringLiteral("Failed to create 3D model temporary path");
            break;
        case Failure::Write:
            m_reason = QStringLiteral("目标文件写入失败");
            break;
        case Failure::Commit:
            m_reason = QStringLiteral("导出事务提交失败");
            break;
        case Failure::Export:
            m_reason = QStringLiteral("导出失败");
            break;
    }
}

}  // namespace EasyKiConverter
