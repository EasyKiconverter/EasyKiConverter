/**
 * @file UpdateBackup.cpp
 * @brief 保留最近三次已结束的升级恢复点，未知或被修改的文件不参与清理。
 */
#include "UpdateBackup.h"

#include "UpdateStoragePath.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLockFile>
#include <QSaveFile>
#include <QUuid>

namespace EasyKiConverter::UpdateBackup {
namespace {
/**
 * @brief 只把规范 UUID 作为目录名。
 */
bool validId(const QString& id) {
    const QUuid uuid(id);  ///< 旧记录及外部路径均不可定位备份。
    return !uuid.isNull() && uuid.toString(QUuid::WithoutBraces) == id;
}

/**
 * @brief 拒绝目录连接和符号链接。
 */
bool local(const QFileInfo& info) {
    return !info.isSymLink() && !info.isJunction() && info.canonicalFilePath() == info.absoluteFilePath();
}

/**
 * @brief 原子提交单个文件，禁止回退到直接覆盖。
 */
bool save(const QString& path, const QByteArray& data) {
    QSaveFile file(path);  ///< 用户配置及列表只供当前用户读取。
    return file.open(QIODevice::WriteOnly) && file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner) &&
           file.write(data) == data.size() && file.commit();
}

/**
 * @brief 文件内容变化后不再自动清理。
 */
QString digest(const QByteArray& bytes) {
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}

/**
 * @brief 校验所有权标记、精确文件集合及内容，拒绝额外文件与链接。
 */
QJsonObject inspect(const QDir& dir) {
    if (!validId(dir.dirName()) || !local(QFileInfo(dir.absolutePath())))
        return {};
    const auto files = dir.entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::System |
                                         QDir::NoDotAndDotDot);  ///< 额外文件禁止清理。
    if (files.size() != 3)
        return {};
    for (const auto& entry : files)
        if (!entry.isFile() || !local(entry))
            return {};
    QFile marker(dir.filePath("transaction.json"));  ///< 不从记录中读取路径。
    if (!marker.open(QIODevice::ReadOnly) || marker.size() > 4096)
        return {};
    const auto data = QJsonDocument::fromJson(marker.read(4097)).object();  ///< 本应用的固定格式。
    if (data["schema"] != "EasyKiConverter.backup.v1" || data["id"] != dir.dirName() ||
        data["created"].toInteger() <= 0)
        return {};
    for (const auto name : {"config.json", "components.json"}) {
        QFile file(dir.filePath(name));  ///< 流式核对大配置文件。
        QCryptographicHash hash(QCryptographicHash::Sha256);  ///< 用户编辑后保留原文件。
        if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file) ||
            data[name].toString() != QString::fromLatin1(hash.result().toHex()))
            return {};
    }
    return data;
}

/**
 * @brief 未知或需要人工恢复的事务不能被淘汰。
 */
bool terminal(const QString& status) {
    return status == "completed" || status == "cancelled" || status == "rolledBack" || status == "failed";
}
}  // namespace

/**
 * @brief 仅使用新建的独占目录，写入失败时撤销本次已创建的文件。
 */
bool create(const QString& directory,
            const QString& id,
            const QString& source,
            const QString& target,
            const QByteArray& config,
            const QByteArray& components) {
    const auto root = updateStorageRoot(directory);  ///< 使用已检查的路径进行创建和失败清理。
    if (root.isEmpty() || !validId(id) || !QDir().mkpath(root) || !local(QFileInfo(root)) ||
        !QDir(root).mkdir(id, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner))
        return false;
    const QDir dir(QDir(root).filePath(id));  ///< 不覆盖其他事务的恢复点。
    const QJsonObject record{{"schema", "EasyKiConverter.backup.v1"},
                             {"id", id},
                             {"source", source},
                             {"target", target},
                             {"created", QDateTime::currentMSecsSinceEpoch()},
                             {"status", "prepared"},
                             {"config.json", digest(config)},
                             {"components.json", digest(components)}};  ///< 最后提交的完成标志。
    const bool first = save(dir.filePath("config.json"), config);  ///< 记录实际创建的文件。
    const bool second = first && save(dir.filePath("components.json"), components);  ///< 组件列表和配置属于同一事务。
    if (second && save(dir.filePath("transaction.json"), QJsonDocument(record).toJson()))
        return true;
    if (local(QFileInfo(dir.path()))) {
        if (second)
            QFile::remove(dir.filePath("components.json"));
        if (first)
            QFile::remove(dir.filePath("config.json"));
        QDir(root).rmdir(id);
    }
    return false;
}

/**
 * @brief 只在确认终态时淘汰较旧恢复点，保留本次恢复点和另外两份。
 */
void finish(const QString& directory, const QString& id, const QString& status) {
    const auto root = updateStorageRoot(directory);  ///< 恢复阶段重新检查，不能沿用旧的路径授权。
    if (root.isEmpty() || !validId(id) || !terminal(status) || !local(QFileInfo(root)))
        return;
    const QDir parent(root);  ///< 只遍历恢复点根目录的直接子目录。
    QLockFile lock(parent.filePath(".cleanup.lock"));  ///< 不与其他进程并发清理。
    if (!lock.tryLock(0))
        return;
    const QDir current(parent.filePath(id));  ///< 只有与本次健康结果关联的恢复点可改变状态。
    auto record = inspect(current);  ///< 不为未知目录补写标记。
    if (record.isEmpty())
        return;
    if (!terminal(record["status"].toString())) {
        record["status"] = status;
        if (!save(current.filePath("transaction.json"), QJsonDocument(record).toJson()))
            return;
    }
    QMultiMap<qint64, QString> eligible;  ///< 相同毫秒的独立事务均保留排序位置。
    for (const auto& name : parent.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks)) {
        if (name == id || !validId(name))
            continue;
        const auto data = inspect(QDir(parent.filePath(name)));  ///< 不触碰仍在交接的备份。
        if (terminal(data["status"].toString()))
            eligible.insert(data["created"].toInteger(), name);
    }
    while (eligible.size() > 2) {
        const auto name = eligible.first();  ///< 仅尝试一次，文件占用时保留。
        eligible.erase(eligible.begin());
        const QDir dir(parent.filePath(name));  ///< 删除前复查内容。
        if (!terminal(inspect(dir)["status"].toString()))
            continue;
        if (QFile::remove(dir.filePath("config.json")) && QFile::remove(dir.filePath("components.json")) &&
            QFile::remove(dir.filePath("transaction.json")))
            parent.rmdir(name);
    }
}

/**
 * @brief 限制最近已提示结果的数量，支持多个安装目录交替启动。
 */
bool remember(QJsonObject& prefs, const QString& id, const QString& status) {
    if (id.isEmpty())
        return status == "recoveryRequired";
    if (!terminal(status) && status != "recoveryRequired")
        return false;
    const auto key = id + ":" + status;  ///< 同一事务的恢复结果发生变化时仍应告知用户。
    auto recent = prefs["reportedTransactions"].toArray();  ///< 只保留最近的结果标识。
    if (recent.contains(key))
        return false;
    recent.append(key);
    while (recent.size() > 32)
        recent.removeFirst();
    prefs["reportedTransactions"] = recent;
    prefs.remove("lastResult");
    return true;
}
}  // namespace EasyKiConverter::UpdateBackup
