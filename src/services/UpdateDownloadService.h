/**
 * @file UpdateDownloadService.h
 * @brief 流式保存用户选择的更新包，不执行安装。
 */
#pragma once

#include <QCryptographicHash>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QSaveFile>
#include <QTemporaryDir>

#include <memory>

namespace EasyKiConverter {

/** @brief 从已经匹配的发布记录中提取下载所需的完整性信息。 */
struct UpdateAsset {
    QUrl url;  ///< 当前仓库中已匹配的制品链接。
    qint64 size{0};  ///< 发布记录声明的字节数。
    QByteArray digest;  ///< 预期的二进制 SHA-256 摘要。

    /**
     * @brief 仅接受具有完整大小和摘要的唯一制品。
     * @param release 已通过版本检查的发布记录。
     * @param selected 已按分发身份匹配的链接。
     */
    static UpdateAsset fromRelease(const QJsonObject& release, const QString& selected);
};

/**
 * @brief 每次只允许一个下载，只有校验通过后才提交文件。
 */
class UpdateDownloadService : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(QString version READ version NOTIFY changed)
    Q_PROPERTY(qint64 received READ received NOTIFY changed)
    Q_PROPERTY(qint64 total READ total NOTIFY changed)
    Q_PROPERTY(bool installerReady READ installerReady NOTIFY changed)
    Q_PROPERTY(QUrl folder READ folder NOTIFY changed)

public:
    /**
     * @brief 创建下载服务，测试可传入模拟网络和临时目录。
     * @param parent 所属对象。
     * @param network 外部网络管理器，生命周期须覆盖本服务。
     * @param directory 下载根目录，留空使用系统下载目录。
     */
    explicit UpdateDownloadService(QObject* parent = nullptr,
                                   QNetworkAccessManager* network = nullptr,
                                   const QString& directory = {});
    ~UpdateDownloadService() override;

    /**
     * @brief 仅允许已完成校验的安装程序进入安装确认。
     */
    bool installerReady() const {
        return m_state == "complete" && m_asset.url.fileName().endsWith("-installer.exe");
    }

    /**
     * @brief 供安装服务核对已下载的版本与制品。
     */
    const UpdateAsset& downloadedAsset() const {
        return m_asset;
    }

    /**
     * @brief 从已匹配的资产启动一次下载，不向界面开放任意地址。
     * @param version 已选择的版本。
     * @param asset 制品信息。
     */
    void start(const QString& version, const UpdateAsset& asset);
    /**
     * @brief 取消活动请求并清理未完成文件。
     */
    Q_INVOKABLE void cancel();

    /**
     * @brief 返回界面使用的下载状态。
     */
    QString state() const {
        return m_state;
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
     * @brief 仅在下载成功时提供本地目录。
     */
    QUrl folder() const {
        return m_folder;
    }

signals:
    /**
     * @brief 下载状态或累计字节数改变。
     */
    void changed();

private:
    /**
     * @brief 请求官方地址，逐跳核验重定向。
     * @param url 已核验的目标地址。
     */
    void request(const QUrl& url);
    /**
     * @brief 分块写入并同步计算文件摘要。
     */
    bool drain();
    /**
     * @brief 释放网络和临时文件资源。
     * @param state 终止状态。
     */
    void finish(const QString& state);

    QNetworkAccessManager* m_network;  ///< 首次下载时按需创建。
    QNetworkReply* m_reply{nullptr};  ///< 当前网络请求。
    QString m_directory;  ///< 下载根目录。
    QString m_state{"idle"};  ///< 当前状态。
    QString m_version;  ///< 目标版本。
    QUrl m_folder;  ///< 成功提交后的目录。
    UpdateAsset m_asset;  ///< 本次下载绑定的制品。
    qint64 m_received{0};  ///< 已写入数据量。
    int m_redirects{0};  ///< 已跟随的跳转次数。
    QCryptographicHash m_hash{QCryptographicHash::Sha256};  ///< 增量摘要。
    std::unique_ptr<QTemporaryDir> m_staging;  ///< 隔离不同次下载，避免覆盖已有文件。
    std::unique_ptr<QSaveFile> m_file;  ///< 校验成功前不暴露最终文件。
};
}  // namespace EasyKiConverter
