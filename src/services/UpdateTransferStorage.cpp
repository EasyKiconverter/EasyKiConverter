/**
 * @file UpdateTransferStorage.cpp
 * @brief 串行处理断点、存储空间检查和大文件摘要，避免在界面线程访问磁盘。
 */
#include "UpdateTransferStorage.h"

#include "UpdateStoragePath.h"

#include <QDateTime>
#include <QDebug>
#include <QDirIterator>
#include <QFileInfo>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTemporaryDir>

#include <filesystem>

#ifdef Q_OS_WIN
#    include <windows.h>
#elif defined(Q_OS_MACOS)
#    include <sys/mount.h>
#endif

namespace EasyKiConverter {
namespace {
using Code = TransferResult::Code;
constexpr auto Record = "/.easyki-transfer-v1.json";  ///< 只识别本版本创建的进度。
constexpr auto LifeTime = 7 * 86400;  ///< 超过七天的断点失效，完整文件由用户管理。
constexpr qint64 Chunk = 256 * 1024;  ///< 摘要复核缓冲区上限。

/**
 * @brief 清理和续写前逐级检查目录，不穿过用户放入的目录链接或挂载式重解析点。
 * @param path 要验证的绝对路径。
 */
bool localDirectory(const QString& path) {
    if (!QDir::isAbsolutePath(path) || QDir::cleanPath(path) != path)
        return false;
    QDir current(path);  ///< 从子目录向根目录逐级复核。
    for (;;) {
        const QFileInfo node(current.absolutePath());  ///< 当前层级。
        if (!node.isDir() || node.isSymLink() || node.isJunction())
            return false;
#ifdef Q_OS_WIN
        const auto flags =
            GetFileAttributesW(QDir::toNativeSeparators(node.filePath()).toStdWString().c_str());  ///< 系统属性。
        if (flags == INVALID_FILE_ATTRIBUTES || (flags & FILE_ATTRIBUTE_REPARSE_POINT))
            return false;
#endif
        if (current.isRoot())
            return true;
        if (!current.cdUp())
            return false;
    }
}

/**
 * @brief 仅处理普通且没有额外硬链接的任务文件。
 * @param path 已从固定规则派生的本地文件。
 */
bool regularFile(const QString& path) {
    const QFileInfo file(path);  ///< 文件快照。
    if (!file.isFile() || file.isSymLink() || file.isJunction())
        return false;
#ifdef Q_OS_WIN
    const auto flags = GetFileAttributesW(QDir::toNativeSeparators(path).toStdWString().c_str());  ///< 系统属性。
    if (flags == INVALID_FILE_ATTRIBUTES || (flags & FILE_ATTRIBUTE_REPARSE_POINT))
        return false;
#endif
    std::error_code error;  ///< 权限或共享错误时保持原状。
    return std::filesystem::hard_link_count(file.filesystemFilePath(), error) == 1 && !error;
}

/**
 * @brief 仅接受实体标记，不允许进度记录注入请求头或降级为弱校验。
 * @param value 待检查的实体标记。
 */
bool strongTag(const QByteArray& value) {
    // 只使用可打印的带引号强标记，超长或不规范时从头下载。
    static const QRegularExpression pattern(QStringLiteral(R"(\A"[\x21\x23-\x7e]{1,256}"\z)"));
    return value.size() <= 258 && pattern.match(QString::fromLatin1(value)).hasMatch();
}

/**
 * @brief 复核文件系统允许当前用户使用的剩余空间。
 * @param directory 目标文件系统上的目录。
 * @param bytes 仍需写入的字节数。
 */
bool spaceAvailable(const QString& directory, qint64 bytes) {
    constexpr qint64 reserve = 65536;  ///< 预留进度文件及文件系统开销。
#ifdef Q_OS_MACOS
    // APFS 系统卷和数据卷共享目录树。直接查询目标目录，避免把只读系统卷视为下载卷。
    struct statfs volume{};  ///< 实际承载目标目录的挂载信息。
    if (::statfs(QFile::encodeName(directory).constData(), &volume) != 0 || !volume.f_bsize ||
        (volume.f_flags & MNT_RDONLY) != 0)
        return false;
    const auto required = static_cast<quint64>(bytes) + reserve;  ///< 按可用块数比较，避免容量乘法溢出。
    return volume.f_bavail >= (required + volume.f_bsize - 1) / volume.f_bsize;
#else
    const QStorageInfo volume(directory);  ///< 其他平台沿用 Qt 的卷信息检查。
    return volume.isValid() && volume.isReady() && !volume.isReadOnly() && volume.bytesAvailable() >= bytes + reserve;
#endif
}

/**
 * @brief 只解析有界的任务记录，任何磁盘内容都不能提供新下载地址或任意本地路径。
 * @param folder 经验证的候选目录。
 */
QJsonObject recordIn(const QString& folder) {
    QFile input(folder + Record);  ///< 仅使用固定名称。
    if (!localDirectory(folder) || !regularFile(input.fileName()) || !input.open(QIODevice::ReadOnly) ||
        input.size() > 8192)
        return {};
    const auto record = QJsonDocument::fromJson(input.read(8193)).object();  ///< 受限记录。
    if (record["schema"].toInt() != 1 || record["owner"].toString() != QFileInfo(folder).fileName() ||
        !record["complete"].isBool() || record["updated"].toInteger() <= 0)
        return {};
    return record;
}

/**
 * @brief 强制按当前请求的官方制品重新核对所有身份字段。
 * @param record 已读取的本地进度。
 * @param asset 来自调用方的发布制品。
 */
bool sameAsset(const QJsonObject& record, const UpdateAsset& asset) {
    const UpdateAsset saved{QUrl(record["url"].toString(), QUrl::StrictMode),
                            record["size"].toInteger(),
                            QByteArray::fromHex(record["sha256"].toString().toLatin1())};  ///< 记录保存的制品身份。
    return saved.sameArtifact(asset) && record["url"].toString() == asset.url.toString(QUrl::FullyEncoded) &&
           record["sha256"].toString() == QString::fromLatin1(asset.digest.toHex());
}
}  // namespace

UpdateTransferStorage::UpdateTransferStorage(const QString& root, const std::atomic<quint64>& epoch)
    : m_root(root), m_epoch(epoch) {}

UpdateTransferStorage::~UpdateTransferStorage() {
    suspend();
}

/**
 * @brief 在循环内响应服务退出和任务切换。
 */
bool UpdateTransferStorage::interrupted() const {
    return m_generation != m_epoch.load() || QThread::currentThread()->isInterruptionRequested();
}

/**
 * @brief 最终文件名从已验证的制品地址派生。
 */
QString UpdateTransferStorage::fileName() const {
    return m_directory + "/" + m_asset.url.fileName();
}

/**
 * @brief 部分文件固定以本次专属目录命名。
 */
QString UpdateTransferStorage::partialName() const {
    return m_directory + "/." + QFileInfo(m_directory).fileName() + ".part";
}

/**
 * @brief 记录名称与下载内容解耦。
 */
QString UpdateTransferStorage::recordName() const {
    return m_directory + Record;
}

/**
 * @brief 仅校验完成才提供目录。
 */
TransferResult UpdateTransferStorage::result(Code code) const {
    return {code, m_version, m_asset, code == Code::Complete ? m_directory : QString(), m_length, m_etag};
}

/**
 * @brief 释放当前进度文件和跨进程锁。
 */
void UpdateTransferStorage::close() {
    delete m_part;
    m_part = nullptr;
    m_lock.reset();
}

/**
 * @brief 获取此任务独占写入权，不抢占另一个程序正在使用的任务。
 */
bool UpdateTransferStorage::lock() {
    if (!localDirectory(m_directory))
        return false;
    const QString path = m_directory + "/.easyki-transfer.lock";  ///< 每个专属子目录持有独立锁。
    if ((QFileInfo::exists(path) || QFileInfo(path).isSymLink()) && !regularFile(path))
        return false;
    auto candidate = std::make_unique<QLockFile>(path);  ///< 防止双进程同时恢复同一记录。
    candidate->setStaleLockTime(0);
    if (!candidate->tryLock())
        return false;
    m_lock = std::move(candidate);
    return true;
}

/**
 * @brief 用原子替换保存已落盘字节、前缀摘要和实体标记，禁止持久化临时跳转。
 */
bool UpdateTransferStorage::checkpoint(bool committed) {
    if (!m_lock || !localDirectory(m_directory) ||
        ((QFileInfo::exists(recordName()) || QFileInfo(recordName()).isSymLink()) && !regularFile(recordName())) ||
        (m_part && !m_part->flush()))
        return false;
    // 仅在最终文件或已刷新进度上建立记录。
    const QJsonObject record{{"schema", 1},
                             {"owner", QFileInfo(m_directory).fileName()},
                             {"version", m_version},
                             {"url", m_asset.url.toString(QUrl::FullyEncoded)},
                             {"size", m_asset.size},
                             {"sha256", QString::fromLatin1(m_asset.digest.toHex())},
                             {"etag", QString::fromLatin1(m_etag)},
                             {"bytes", m_length},
                             {"prefix", QString::fromLatin1(m_hash.result().toHex())},
                             {"complete", committed},
                             {"updated", QDateTime::currentSecsSinceEpoch()}};
    const auto data = QJsonDocument(record).toJson(QJsonDocument::Compact);  ///< 原子进度快照。
    QSaveFile output(recordName());  ///< 不允许直接写入覆盖旧的有效记录。
    if (!output.open(QIODevice::WriteOnly) || output.write(data) != data.size() || !output.commit())
        return false;
    m_checkpoint = m_length;
    m_saved.restart();
    return true;
}

/**
 * @brief 仅清理记录证明归属的暂存文件，完整文件和用户另存内容一律保留。
 */
TransferResult UpdateTransferStorage::release(const UpdateAsset& requested) {
    if (!m_asset.sameArtifact(requested))
        return result(Code::Unchanged);
    return discard();
}

/**
 * @brief 只在记录有效时删除进度，禁止触及未经确认的目录和文件。
 */
TransferResult UpdateTransferStorage::discard() {
    if (m_part)
        m_part->close();
    if (!m_directory.isEmpty() && (m_lock || lock())) {
        const auto record = recordIn(m_directory);  ///< 清理前重新确认目录和制品信息。
        if (!record.isEmpty() && sameAsset(record, m_asset) && record["version"].toString() == m_version) {
            if (!record["complete"].toBool() && regularFile(partialName()))
                QFile::remove(partialName());
            if (!QFileInfo::exists(partialName()) && regularFile(recordName()))
                QFile::remove(recordName());
        }
        close();
        if (localDirectory(m_directory))
            QDir().rmdir(m_directory);
    }
    close();
    m_directory.clear();
    m_length = 0;
    m_etag.clear();
    return result(Code::Invalidated);
}

/**
 * @brief 正常退出、网络中止或暂停时只保留可安全恢复的前缀。
 */
TransferResult UpdateTransferStorage::suspend() {
    if (m_part && (!m_length || !strongTag(m_etag) || !checkpoint(false)))
        return discard();
    close();
    return result(Code::Writable);
}

/**
 * @brief 使用新建专属目录，禁止覆盖已有目标文件。
 */
TransferResult UpdateTransferStorage::create() {
    if (!spaceAvailable(m_root, m_asset.size)) {
        qWarning("Update download: volume unavailable, read-only or insufficient space");
        return result(Code::Storage);
    }
    QTemporaryDir staging(QDir(m_root).filePath("EasyKiConverter-XXXXXX"));  ///< 仅清理专有文件，禁止递归删除。
    staging.setAutoRemove(false);
    if (!staging.isValid()) {
        qWarning("Update download: cannot create staging directory");
        return result(Code::Storage);
    }
    m_directory = staging.path();
    m_hash.reset();
    m_length = 0;
    m_etag.clear();
    if (!lock() || !checkpoint(false)) {
        qWarning("Update download: cannot lock staging directory or persist initial checkpoint");
        close();
        if (localDirectory(m_directory))
            QDir().rmdir(m_directory);
        return result(Code::Storage);
    }
    m_part = new QFile(partialName());
    if (!m_part->open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        discard();
        return result(Code::Storage);
    }
    return result(Code::Writable);
}

/**
 * @brief 重新读取磁盘实际字节，检测同尺寸篡改和文件被移走的情况。
 */
TransferResult UpdateTransferStorage::checkFile(const QString& path, qint64 size, const QByteArray& expected) {
    QFile input(path);  ///< 不信任网络阶段计算的摘要作为磁盘内容证明。
    if (!localDirectory(m_directory) || !regularFile(path) || !input.open(QIODevice::ReadOnly) || input.size() != size)
        return result(Code::Invalidated);
    m_hash.reset();
    qint64 remaining = size;  ///< 防止文件增长导致无限读取。
    while (remaining > 0) {
        if (interrupted())
            return result(Code::Interrupted);
        const auto data = input.read(qMin(remaining, Chunk));  ///< 严格有界的文件分块。
        if (data.isEmpty())
            return result(Code::Invalidated);
        m_hash.addData(data);
        remaining -= data.size();
    }
    if (input.size() != size || m_hash.result() != expected)
        return result(Code::Invalidated);
    return result(Code::Complete);
}

/**
 * @brief 检查元数据变化，按需复算完整摘要。
 */
TransferResult UpdateTransferStorage::verify(bool force) {
    const QFileInfo current(fileName());  ///< 不复用上一次缓存的目录属性。
    if (m_directory.isEmpty() || !localDirectory(m_directory) || !regularFile(fileName()) ||
        current.size() != m_asset.size || !current.isReadable())
        return discard();
    const auto modified = current.lastModified().toMSecsSinceEpoch();  ///< 内容修改时间。
    const auto changed = current.metadataChangeTime().toMSecsSinceEpoch();  ///< 文件元数据变化时间。
    if (!force && modified == m_modified && changed == m_metadataChanged)
        return result(Code::Unchanged);
    const auto verified = checkFile(fileName(), m_asset.size, m_asset.digest);  ///< 变更后必须全量复核。
    if (verified.code == Code::Invalidated)
        return discard();
    m_modified = modified;
    m_metadataChanged = changed;
    return verified;
}

/**
 * @brief 验证服务端标记和已保存文件后才能以追加方式恢复。
 */
TransferResult UpdateTransferStorage::openPartial(const QJsonObject& record) {
    m_etag = record["etag"].toString().toLatin1();
    m_length = record["bytes"].toInteger();
    const QByteArray prefix =
        QByteArray::fromHex(record["prefix"].toString().toLatin1());  ///< 本地记录不替代发布摘要。
    if (!strongTag(m_etag) || m_length <= 0 || m_length >= m_asset.size || prefix.size() != 32)
        return discard();
    const auto valid = checkFile(partialName(), m_length, prefix);  ///< 重新生成增量计算所需的哈希上下文。
    if (valid.code == Code::Interrupted)
        return valid;
    if (valid.code != Code::Complete)
        return discard();
    if (!spaceAvailable(m_directory, m_asset.size - m_length)) {
        close();
        return result(Code::Storage);
    }
    m_part = new QFile(partialName());
    if (!regularFile(partialName()) ||
        !m_part->open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::ExistingOnly) ||
        m_part->size() != m_length) {
        close();
        return result(Code::Storage);
    }
    m_checkpoint = m_length;
    m_saved.restart();
    return result(Code::Writable);
}

/**
 * @brief 启动时只根据已获得的制品索引恢复，绝不从进度记录发起未知网络请求。
 */
TransferResult UpdateTransferStorage::prepare(const QHash<QString, UpdateAsset>& available,
                                              bool discovery,
                                              bool fresh) {
    if (fresh)
        discard();
    else
        suspend();
    m_directory.clear();
    m_length = 0;
    m_etag.clear();
    if (m_root.isEmpty())
        m_root = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    const auto checkedRoot = updateStorageRoot(m_root);  ///< 临时目录和断点记录始终使用同一物理路径。
    if (checkedRoot.isEmpty()) {
        qWarning("Update download: rejected storage root");
        return result(Code::Storage);
    }
    m_root = checkedRoot;
    if (discovery && !QDir(m_root).exists())
        return result(Code::Missing);
    if (!QDir().mkpath(m_root) || !localDirectory(m_root)) {
        qWarning("Update download: cannot create or validate storage root");
        return result(Code::Storage);
    }
    QString pending;  ///< 最近一次符合制品身份的断点。
    QString complete;  ///< 没有可恢复断点时优先返回最近的完整文件。
    qint64 lastPending = 0;  ///< 最近一次暂存时间。
    qint64 lastComplete = 0;  ///< 最近一次完成时间。
    QString stale;  ///< 同版本重新发布后失效的最近记录目录。
    QString staleVersion;  ///< 失效记录对应的目标版本。
    UpdateAsset staleAsset;  ///< 失效记录保存的旧制品身份。
    if (!fresh) {
        const QStringList filters{"EasyKiConverter-??????"};  ///< 不递归遍历下载目录。
        QDirIterator entries(m_root, filters, QDir::Dirs | QDir::NoSymLinks);  ///< 仅列出候选子目录。
        while (entries.hasNext()) {
            if (interrupted())
                return result(Code::Interrupted);
            const auto path = entries.next();  ///< 只读取约定名称且可核对归属的目录。
            const auto record = recordIn(path);  ///< 未识别的内容一律保留。
            if (record.isEmpty())
                continue;
            const auto version = record["version"].toString();  ///< 仅作本地候选索引。
            const auto stamp = record["updated"].toInteger();  ///< 进度更新时间。
            if (!record["complete"].toBool() && QDateTime::currentSecsSinceEpoch() - stamp > LifeTime) {
                // 过期清理只允许已知命名规则的官方制品，不读取记录中的本地路径。
                const UpdateAsset old{QUrl(record["url"].toString(), QUrl::StrictMode),
                                      record["size"].toInteger(),
                                      QByteArray::fromHex(record["sha256"].toString().toLatin1())};
                if (old.validFor(version) && sameAsset(record, old)) {
                    m_asset = old;
                    m_version = version;
                    m_directory = path;
                    if (lock()) {
                        // 另一进程可能刚好在此期间更新断点。
                        if (recordIn(path) == record)
                            discard();
                        else
                            close();
                    }
                    m_directory.clear();
                }
                continue;
            }
            if (!available.contains(version))
                continue;
            if (!sameAsset(record, available.value(version))) {
                // 同版本制品已重新发布：废弃失效记录，绝不删除用户已接收的文件。
                const UpdateAsset old{
                    QUrl(record["url"].toString(), QUrl::StrictMode),
                    record["size"].toInteger(),
                    QByteArray::fromHex(record["sha256"].toString().toLatin1())};  ///< 记录中的旧制品。
                stale = path;
                staleVersion = version;
                staleAsset = old;
                if (old.validFor(version) && sameAsset(record, old)) {
                    m_asset = old;
                    m_version = version;
                    m_directory = path;
                    if (lock()) {
                        // 另一进程可能刚好在此期间更新断点。
                        if (recordIn(path) == record)
                            discard();
                        else
                            close();
                    }
                    m_directory.clear();
                }
                continue;
            }
            if (record["complete"].toBool()) {
                if (stamp > lastComplete) {
                    complete = path;
                    lastComplete = stamp;
                }
            } else if (stamp > lastPending) {
                pending = path;
                lastPending = stamp;
            }
        }
    }
    m_directory = pending.isEmpty() ? complete : pending;
    if (!m_directory.isEmpty()) {
        if (!lock())
            return result(Code::Storage);
        const auto record = recordIn(m_directory);  ///< 获取锁后再次读取，避免使用过期记录。
        m_version = record["version"].toString();
        m_asset = available.value(m_version);
        if (!available.contains(m_version) || !sameAsset(record, m_asset)) {
            close();
            return result(Code::Invalidated);
        }
        TransferResult restored;  ///< 完整文件必须通过最终摘要，部分文件必须验证前缀。
        if (record["complete"].toBool() || QFileInfo::exists(fileName())) {
            m_length = m_asset.size;
            restored = verify(true);
            if (restored.code == Code::Complete && !record["complete"].toBool())
                checkpoint(true);
            close();
        } else {
            restored = openPartial(record);
            if (discovery)
                close();
        }
        if (discovery || restored.code != Code::Invalidated)
            return restored;
    } else if (discovery) {
        if (stale.isEmpty())
            return result(Code::Missing);
        // 发现失效记录时按失效交付，界面可据此提示重新下载。
        m_version = staleVersion;
        m_asset = staleAsset;
        return result(Code::Invalidated);
    }
    m_version = available.constBegin().key();
    m_asset = available.constBegin().value();
    return create();
}

/**
 * @brief 串行写入分块，最多每兆字节或每秒持久化一次续传进度。
 */
TransferResult UpdateTransferStorage::append(const QByteArray& block, const QByteArray& etag) {
    if (interrupted())
        return result(Code::Interrupted);
    if (!m_part || block.isEmpty() || block.size() > m_asset.size - m_length)
        return result(Code::Invalid);
    if (m_length == 0)
        m_etag = strongTag(etag) ? etag : QByteArray();
    if (m_part->write(block) != block.size())
        return result(Code::Storage);
    m_hash.addData(block);
    m_length += block.size();
    if ((m_length - m_checkpoint >= 1024 * 1024 || m_saved.elapsed() >= 1000) && !checkpoint(false))
        return result(Code::Storage);
    return result(Code::Writable);
}

/**
 * @brief 完整传输后复核磁盘字节，在同一专属目录中改名发布。
 */
TransferResult UpdateTransferStorage::commit() {
    if (!m_part || m_length != m_asset.size || m_hash.result() != m_asset.digest)
        return result(Code::Invalid);
    if (!checkpoint(false))
        return result(Code::Storage);
    m_part->close();
    const auto verified = checkFile(partialName(), m_length, m_asset.digest);  ///< 拒绝修改或截断后的暂存文件。
    if (verified.code != Code::Complete || interrupted())
        return result(interrupted() ? Code::Interrupted : Code::Invalid);
    if (!localDirectory(m_directory) || !regularFile(partialName()) || QFileInfo::exists(fileName()) ||
        QFileInfo(fileName()).isSymLink() || !m_part->rename(fileName()))
        return result(Code::Storage);
    delete m_part;
    m_part = nullptr;
    const QFileInfo finalFile(fileName());  ///< 记录本次完成时的文件特征。
    m_modified = finalFile.lastModified().toMSecsSinceEpoch();
    m_metadataChanged = finalFile.metadataChangeTime().toMSecsSinceEpoch();
    const bool recorded = checkpoint(true);  ///< 记录失败不能误报为已持久化。
    close();
    return result(recorded ? Code::Complete : Code::Storage);
}
}  // namespace EasyKiConverter
