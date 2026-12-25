/**
 * @file UpdateDownloadService.h
 * @brief 流式接收已匹配的发布制品，将文件操作和复核交给独立线程。
 */
#pragma once

#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QHash>
#include <QJsonObject>
#include <QThread>
#include <QTimer>

#include <atomic>
#include <functional>

namespace EasyKiConverter {

class INetworkClient;
class NetworkStream;
class UpdateTransferStorage;
struct TransferResult;

/**
 * @brief 已匹配的下载地址、尺寸和原始摘要，不包含授权凭据。
 */
struct UpdateAsset {
    QUrl url;  ///< 首跳的官方资产链接。
    qint64 size{0};  ///< 发布记录声明的字节数。
    QByteArray digest;  ///< 预期的二进制 SHA-256 摘要。

    /**
     * @brief 仅接受具有完整大小和摘要的唯一制品。
     * @param release 已通过版本检查的发布记录。
     * @param selected 已按分发身份匹配的链接。
     */
    static UpdateAsset fromRelease(const QJsonObject& release, const QString& selected);
    /**
     * @brief 复核目标版本、标签和平台文件名的一致性。
     * @param version 目标版本。
     */
    bool validFor(const QString& version) const;

    /**
     * @brief 统一的制品身份比较，必须地址、SHA-256 摘要和大小全部一致。
     * @param other 另一制品身份。
     */
    bool sameArtifact(const UpdateAsset& other) const {
        return url == other.url && digest == other.digest && size == other.size;
    }
};

/**
 * @brief 只接收内部版本服务选择的制品。下载、暂停和复核期间只允许一个活动任务。
 */
class UpdateDownloadService : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(QString version READ version NOTIFY changed)
    Q_PROPERTY(qint64 received READ received NOTIFY changed)
    Q_PROPERTY(qint64 total READ total NOTIFY changed)
    Q_PROPERTY(bool active READ active NOTIFY changed)
    Q_PROPERTY(qint64 bytesPerSecond READ bytesPerSecond NOTIFY changed)
    Q_PROPERTY(qint64 remainingSeconds READ remainingSeconds NOTIFY changed)
    Q_PROPERTY(bool installerReady READ installerReady NOTIFY changed)
    Q_PROPERTY(QUrl folder READ folder NOTIFY changed)

public:
    /**
     * @brief 创建下载服务，测试可注入模拟网络客户端和临时目录。
     * @param parent 所属对象。
     * @param network 受控网络客户端，为空时使用 NetworkClient 单例。
     * @param directory 下载根目录，留空使用系统下载目录。
     */
    explicit UpdateDownloadService(QObject* parent = nullptr,
                                   INetworkClient* network = nullptr,
                                   const QString& directory = {});
    ~UpdateDownloadService() override;

    /**
     * @brief 仅表示已校验安装程序的摘要，安装仍需认证发布者。
     */
    bool installerReady() const {
        return m_state == State::Ready && m_asset.url.fileName().endsWith("-installer.exe");
    }

    /**
     * @brief 供安装服务核对已下载的版本与制品。
     */
    const UpdateAsset& downloadedAsset() const {
        return m_asset;
    }

    /**
     * @brief 启动下载或恢复同一版本的合法进度。
     * @param version 目标版本。
     * @param asset 已匹配的发布制品。
     */
    void start(const QString& version, const UpdateAsset& asset);

    /**
     * @brief 异步发现进度，不主动联网。返回是否已经安排查询。
     * @param available 调用方校验过的候选制品。
     */
    bool restore(const QHash<QString, UpdateAsset>& available);

    /**
     * @brief 异步检查指定版本的本地记录。
     * @param version 版本号。
     * @param asset 已匹配制品。
     */
    bool restore(const QString& version, const UpdateAsset& asset) {
        return restore({{version, asset}});
    }

    /**
     * @brief 废弃失效记录，绝不删除用户已经接收的文件。
     */
    void invalidate();
    /**
     * @brief 异步核对文件长度、位置和完整摘要。
     */
    Q_INVOKABLE void revalidate();
    /**
     * @brief 暂停当前请求并保存进度。
     */
    Q_INVOKABLE void pause();
    /**
     * @brief 按已核查的强实体标记继续下载。
     */
    Q_INVOKABLE void resume();
    /**
     * @brief 取消当前任务并清理专属暂存文件。
     */
    Q_INVOKABLE void cancel();

    /**
     * @brief 返回界面兼容状态。
     */
    QString state() const;

    /**
     * @brief 指示是否应阻止重复下载。
     */
    bool active() const {
        return m_state == State::Downloading || m_state == State::Paused || m_state == State::Verifying;
    }

    /**
     * @brief 返回本次任务的目标版本。
     */
    QString version() const {
        return m_version;
    }

    /**
     * @brief 返回已写入的字节数。
     */
    qint64 received() const {
        return m_received;
    }

    /**
     * @brief 返回预期总字节数。
     */
    qint64 total() const {
        return m_asset.size;
    }

    /**
     * @brief 返回最近采样的字节速率。
     */
    qint64 bytesPerSecond() const {
        return m_speed;
    }

    /**
     * @brief 估算剩余秒数，无法估算时返回负一。
     */
    qint64 remainingSeconds() const {
        return m_speed > 0 ? (total() - m_received + m_speed - 1) / m_speed : -1;
    }

    /**
     * @brief 仅在下载成功时提供本地目录。
     */
    QUrl folder() const {
        return m_folder;
    }

signals:
    /**
     * @brief 状态、速度或已下载字节数变化。
     */
    void changed();

private:
    /**
     * @brief 下载子状态，界面通过只读字符串兼容现有绑定。
     */
    enum class State { Idle, Downloading, Paused, Verifying, Ready, Invalidated, Cancelled, Network, Storage, Invalid };

    /**
     * @brief 工作线程上的单个串行操作。
     */
    using Operation = std::function<TransferResult(UpdateTransferStorage&)>;
    /**
     * @brief 主线程上接收存储结果。
     */
    using Completion = std::function<void(const TransferResult&)>;

    /**
     * @brief 返回实际使用的受控网络客户端。
     * @return 注入的客户端或 NetworkClient 单例。
     */
    INetworkClient& client() const;

    void dispatch(Operation work, Completion done);
    void stopRequest();
    void transition(State next);
    void request(const QUrl& url);
    void pump();
    void retry();
    void restart();
    void fail(State state);
    void verifyLocal(bool force);
    void prepared(const TransferResult& result, bool discovery);
    bool acceptHeaders();

    INetworkClient* m_network;  ///< 注入的网络客户端，为空时使用单例。
    NetworkStream* m_stream{nullptr};  ///< 当前流式响应。
    QString m_directory;  ///< 仅内部提供的下载根目录。
    State m_state{State::Idle};  ///< 当前子状态。
    QString m_version;  ///< 本次任务目标。
    QUrl m_folder;  ///< 完整制品所在的本地目录。
    UpdateAsset m_asset;  ///< 仅在同一任务内有效的制品。
    qint64 m_received{0};  ///< 已持久化的数据长度。
    qint64 m_speed{0};  ///< 采样速率。
    qint64 m_sampleBytes{0};  ///< 上次采样时的文件长度。
    QElapsedTimer m_sample;  ///< 单调采样时钟。
    QTimer m_monitor;  ///< 完成后检查文件被移走或变更的情况。
    QTimer m_backoff;  ///< 网络故障后有限重试。
    int m_redirects{0};  ///< 本次请求的跳转计数。
    int m_retries{0};  ///< 任务级故障次数。
    QByteArray m_etag;  ///< 仅存储强实体标记。
    bool m_headers{false};  ///< 当前响应头已验证。
    bool m_busy{false};  ///< 仅允许一块数据排队写入。
    std::atomic<quint64> m_epoch{0};  ///< 失效任务不能影响新任务。
    QThread m_ioThread;  ///< 首次下载时启动的专用磁盘线程。
    UpdateTransferStorage* m_storage{nullptr};  ///< 所有文件操作均在该对象所属线程进行。
};
}  // namespace EasyKiConverter
