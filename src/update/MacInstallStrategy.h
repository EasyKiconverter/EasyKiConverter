/**
 * @file MacInstallStrategy.h
 * @brief 使用系统验证过的宿主和独立签名的 Sparkle 订阅源。
 */
#pragma once

#include "services/UpdateCatalog.h"

namespace EasyKiConverter {
class UpdateSession;

/** @brief 在工作线程验证宿主签名、公证状态及框架设置。 */
void prepareMacUpdater();
/**
 * @brief 仅向原生更新控制器提交清单已授权的目标。
 * @param candidate 已验证的发布记录。
 * @param session 在安装决定及重启前重新检查业务任务。
 */
bool openMacUpdate(const UpdateCandidate& candidate, UpdateSession* session);
}  // namespace EasyKiConverter
