/**
 * @file LinuxInstallStrategy.h
 * @brief Linux 原位升级与系统包安装入口。
 */
#pragma once

#include "services/InstallStrategy.h"

#include <tuple>

namespace EasyKiConverter {

namespace LinuxUpdate {

using RecoveryResult = std::tuple<QString, QString, QString>;  ///< 最终状态、日志位置及事务标识。

/**
 * @brief 在后台写入启动回执，并等候助手提交同一事务的最终结果。
 * @param root 当前安装位置对应的私有记录目录。
 * @param type 当前分发类型。
 * @param current 当前程序版本。
 * @param nonce 重启时收到的随机令牌。
 * @param timeoutMs 等候助手的最长毫秒数。
 */
RecoveryResult recoverTransaction(const QString& root,
                                  const QString& type,
                                  const QString& current,
                                  const QString& nonce,
                                  int timeoutMs);
}  // namespace LinuxUpdate

/**
 * @brief 在 GUI 和 CLI 启动前登记当前安装，安装程序独占期间拒绝启动。
 */
bool enterLinuxApplication();

/**
 * @brief 为受支持的 Linux 分发类型选择安装策略。
 * @param type 分发类型。
 */
std::shared_ptr<InstallStrategy> linuxStrategy(const QString& type);

/**
 * @brief 根据当前可执行文件和安装布局识别分发方式。
 */
QString linuxDistribution();

/**
 * @brief 主窗口成功启动后确认健康状态，读取上次安装结果。
 */
LinuxUpdate::RecoveryResult recoverLinux();

/**
 * @brief 使用桌面环境的应用商店查看系统更新。
 */
bool openLinuxUpdate();

/**
 * @brief 独立进程通过私有套接字完成验证、等待退出、替换及恢复。
 * @param arg 继承的匿名套接字描述符编号。
 */
int runLinuxUpdateWorker(const QString& arg);

}  // namespace EasyKiConverter
