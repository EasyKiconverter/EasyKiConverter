/**
 * @file InstallStrategy.h
 * @brief 统一安装交接协议。平台实现只接收经过签名验证的受限目标。
 */
#pragma once

#include "UpdateCatalog.h"

#include <memory>
#include <tuple>

namespace EasyKiConverter {

/** @brief 隔离各平台的授权、安装和生命周期管理。 */
class InstallStrategy {
public:
    virtual ~InstallStrategy() = default;
    /** @brief 在后台准备安装，返回空串表示可以安全退出。 */
    virtual QString prepare(const UpdateCandidate& candidate,
                            const QString& path,
                            quint64 minimum,
                            bool explicitChoice) = 0;
    /** @brief 用户取消、窗口关闭或任务冲突时撤销交接。 */
    virtual void cancel() = 0;
    /** @brief 最终提交交接，调用者随后执行统一关闭流程。 */
    virtual bool commit() = 0;

    /** @brief 按本机受支持的分发类型创建策略。 */
    static std::shared_ptr<InstallStrategy> create(const QString& type);
    /** @brief 健康确认、受限清理和未完成事务检查。 */
    static std::tuple<QString, QString, QString> recover();
    /** @brief 打开由系统管理的更新入口。 */
    static bool openSystemUpdate();
};
}  // namespace EasyKiConverter
