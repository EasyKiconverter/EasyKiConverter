/**
 * @file UpdateBackup.h
 * @brief 以安装事务标识管理配置和工作列表恢复点。
 */
#pragma once

#include <QJsonObject>

namespace EasyKiConverter::UpdateBackup {
/**
 * @brief 写入恢复点，最后提交包含文件摘要的事务记录。
 */
bool create(const QString& root,
            const QString& id,
            const QString& source,
            const QString& target,
            const QByteArray& config,
            const QByteArray& components);
/**
 * @brief 仅整理已终结且内容与本应用记录一致的恢复点。
 */
void finish(const QString& root, const QString& id, const QString& status);
/**
 * @brief 以事务和结果组合去重，不依赖日志时间。
 */
bool remember(QJsonObject& prefs, const QString& id, const QString& status);
}  // namespace EasyKiConverter::UpdateBackup
