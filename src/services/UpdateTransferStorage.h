/**
 * @file UpdateTransferStorage.h
 * @brief 仅由下载线程使用的文件、进度记录和摘要管理。
 */
#pragma once

#include "UpdateDownloadService.h"

#include <QFile>
#include <QLockFile>

#include <memory>

namespace EasyKiConverter {
/**
 * @brief 工作线程返回的值对象，不向界面暴露文件句柄。
 */
struct TransferResult {
    /**
     * @brief 各种磁盘操作结果。
     */
    enum class Code { Missing, Writable, Complete, Unchanged, Storage, Invalid, Invalidated, Interrupted };
    Code code{Code::Missing};  ///< 操作结果。
    QString version;  ///< 已确认的版本。
    UpdateAsset asset;  ///< 实际匹配的制品。
    QString directory;  ///< 仅完整文件提供目录。
    qint64 bytes{0};  ///< 已写入长度。
    QByteArray etag;  ///< 可复用的强实体标记。
};

/**
 * @brief 绑定到下载线程，每个任务独占随机子目录，进度不记录重定向地址。
 */
class UpdateTransferStorage final : public QObject {
public:
    /**
     * @brief 初始化磁盘服务。
     * @param root 测试指定的目录，留空时使用用户下载目录。
     * @param epoch 服务取消时变化的批次。
     */
    UpdateTransferStorage(const QString& root, const std::atomic<quint64>& epoch);
    ~UpdateTransferStorage() override;

    /**
     * @brief 标记当前操作可接受的批次。
     */
    void begin(quint64 epoch) {
        m_generation = epoch;
    }

    /**
     * @brief 匹配已保存的记录，重新计算前缀摘要。
     * @param available 已核实的目标制品。
     * @param discovery 只发现已有记录，不创建新文件。
     * @param fresh 服务端拒绝续传时丢弃旧前缀。
     */
    TransferResult prepare(const QHash<QString, UpdateAsset>& available, bool discovery, bool fresh = false);
    /**
     * @brief 写入有界数据块并按频率刷新进度。
     */
    TransferResult append(const QByteArray& block, const QByteArray& etag);
    /**
     * @brief 对实际文件重新校验，通过后在同一目录发布。
     */
    TransferResult commit();
    /**
     * @brief 强制复核或按文件变动判断。
     */
    TransferResult verify(bool force);
    /**
     * @brief 中断时只保留具有强实体标记的可恢复文件。
     */
    TransferResult suspend();
    /**
     * @brief 仅清理由本对象管理的未完成任务和元数据。
     */
    TransferResult discard();
    /**
     * @brief 异步取消时不允许清理其他制品的记录。
     * @param requested 已取消的制品。
     */
    TransferResult release(const UpdateAsset& requested);

private:
    TransferResult result(TransferResult::Code code) const;
    TransferResult create();
    TransferResult openPartial(const QJsonObject& record);
    TransferResult checkFile(const QString& path, qint64 size, const QByteArray& expected);
    bool checkpoint(bool committed);
    bool lock();
    void close();
    bool interrupted() const;
    QString fileName() const;
    QString partialName() const;
    QString recordName() const;

    QString m_root;  ///< 系统下载目录或隔离测试目录。
    QString m_directory;  ///< 已检查过的独立下载子目录。
    QString m_version;  ///< 当前处理的版本。
    UpdateAsset m_asset;  ///< 已经过版本管理服务确认的制品。
    qint64 m_length{0};  ///< 已写入或已核实的长度。
    qint64 m_checkpoint{0};  ///< 最后持久化的位置。
    QByteArray m_etag;  ///< 强实体标记。
    QFile* m_part{nullptr};  ///< 持有写入权的暂存文件，始终在存储线程创建。
    std::unique_ptr<QLockFile> m_lock;  ///< 阻止两个实例同时续写同一暂存文件。
    QCryptographicHash m_hash{QCryptographicHash::Sha256};  ///< 分块摘要。
    QElapsedTimer m_saved;  ///< 进度记录的节流时钟。
    qint64 m_modified{0};  ///< 上次复核时的文件修改时间。
    qint64 m_metadataChanged{0};  ///< 文件属性变动时间。
    const std::atomic<quint64>& m_epoch;  ///< 主线程发出的取消批次。
    quint64 m_generation{0};  ///< 正在处理的批次。
};
}  // namespace EasyKiConverter
