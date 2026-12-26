#ifndef UPDATECHECKERSERVICE_H
#define UPDATECHECKERSERVICE_H

#include "UpdateDownloadService.h"
#include "UpdateSession.h"
#include "core/network/AsyncNetworkRequest.h"

#include <QElapsedTimer>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QVariantList>

#include <functional>

namespace EasyKiConverter {

class INetworkClient;

/**
 * @brief 管理 GitHub Release 更新检查、缓存和用户提醒策略。
 *
 * 网络请求统一通过 INetworkClient 注入，默认使用项目的 NetworkClient 单例；
 * 测试可以注入 MockNetworkClient，避免访问真实 GitHub 服务。
 */
class UpdateCheckerService : public QObject {
    Q_OBJECT
    Q_PROPERTY(QObject* session READ session CONSTANT)
    Q_PROPERTY(QString channel READ channel WRITE setChannel NOTIFY preferencesChanged)
    Q_PROPERTY(bool autoDownload READ autoDownload WRITE setAutoDownload NOTIFY preferencesChanged)
    Q_PROPERTY(bool installOnExit READ installOnExit WRITE setInstallOnExit NOTIFY preferencesChanged)
    Q_PROPERTY(QString distribution READ distribution CONSTANT)
    Q_PROPERTY(QString architecture READ architecture CONSTANT)
    Q_PROPERTY(bool canAutoInstall READ canAutoInstall NOTIFY preferencesChanged)
    Q_PROPERTY(bool trustedChannel READ trustedChannel NOTIFY preferencesChanged)
    Q_PROPERTY(QObject* download READ download CONSTANT)
    Q_PROPERTY(QVariantList recentVersions READ recentVersions NOTIFY historyChanged)
    Q_PROPERTY(QString historyStatus READ historyStatus NOTIFY historyChanged)
    Q_PROPERTY(bool checking READ checking NOTIFY checkingChanged)
    Q_PROPERTY(bool hasUpdate READ hasUpdate NOTIFY updateStateChanged)
    Q_PROPERTY(bool dismissed READ dismissed NOTIFY updateStateChanged)
    Q_PROPERTY(QString currentVersion READ currentVersion CONSTANT)
    Q_PROPERTY(QString latestVersion READ latestVersion NOTIFY updateStateChanged)
    Q_PROPERTY(QString releaseName READ releaseName NOTIFY updateStateChanged)
    Q_PROPERTY(QString releaseUrl READ releaseUrl NOTIFY updateStateChanged)
    Q_PROPERTY(QString latestReleasePageUrl READ latestReleasePageUrl CONSTANT)
    Q_PROPERTY(QString assetUrl READ assetUrl NOTIFY updateStateChanged)
    Q_PROPERTY(QString error READ error NOTIFY updateStateChanged)
    Q_PROPERTY(bool rateLimited READ rateLimited NOTIFY updateStateChanged)
    Q_PROPERTY(Status status READ status NOTIFY statusChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY statusChanged)
    Q_PROPERTY(bool autoCheckEnabled READ autoCheckEnabled WRITE setAutoCheckEnabled NOTIFY autoCheckEnabledChanged)
    Q_PROPERTY(qint64 lastCheckTime READ lastCheckTime NOTIFY metadataChanged)
    Q_PROPERTY(qint64 lastSuccessfulCheckTime READ lastSuccessfulCheckTime NOTIFY metadataChanged)

public:
    /**
     * @brief 更新检查状态。
     */
    enum class Status {
        NotChecked,  ///< 尚未执行更新检查。
        Checking,  ///< 正在请求远程版本信息。
        UpdateAvailable,  ///< 检测到可用的新版本。
        UpToDate,  ///< 当前版本已是最新版本。
        Failed,  ///< 更新检查失败。
        Ignored,  ///< 用户已忽略当前版本。
    };
    Q_ENUM(Status)

    /**
     * @brief 创建使用项目默认网络客户端的更新服务。
     * @param parent Qt 对象父级，可为空
     */
    explicit UpdateCheckerService(QObject* parent = nullptr);

    /**
     * @brief 创建可注入测试网络客户端的更新服务。
     * @param networkClient 网络客户端，不由本对象管理其生命周期
     * @param parent Qt 对象父级，可为空
     */
    explicit UpdateCheckerService(INetworkClient& networkClient, QObject* parent = nullptr);
    /**
     * @brief 销毁更新检查服务。
     */
    ~UpdateCheckerService() override;

    /**
     * @brief 返回当前是否正在检查。
     */
    bool checking() const {
        return m_checking;
    }

    /**
     * @brief 返回是否存在高于当前版本的 Release。
     */
    bool hasUpdate() const {
        return m_hasUpdate;
    }

    /**
     * @brief 返回当前 Release 是否已被关闭提醒。
     */
    bool dismissed() const {
        return m_dismissed;
    }

    /**
     * @brief 返回应用当前版本。
     */
    QString currentVersion() const;

    /**
     * @brief 返回最新 Release 版本。
     */
    QString latestVersion() const {
        return m_latestVersion;
    }

    /**
     * @brief 返回最新 Release 名称。
     */
    QString releaseName() const {
        return m_releaseName;
    }

    /**
     * @brief 返回 Release 页面地址。
     */
    QString releaseUrl() const {
        return m_releaseUrl;
    }

    /**
     * @brief 返回官方最新 Release 页面地址，供检查失败时人工访问。
     */
    QString latestReleasePageUrl() const {
        return QStringLiteral("https://github.com/EasyKiconverter/EasyKiConverter/releases/latest");
    }

    /**
     * @brief 返回匹配平台的资产地址。
     */
    QString assetUrl() const {
        return m_assetUrl;
    }

    /**
     * @brief 返回最近一次检查错误。
     */
    QString error() const {
        return m_error;
    }

    /**
     * @brief 返回最近一次检查是否被 GitHub 访问限制。
     */
    bool rateLimited() const {
        return m_rateLimited;
    }

    /**
     * @brief 返回当前检查状态。
     */
    Status status() const {
        return m_status;
    }

    /**
     * @brief 返回供 QML 使用的状态键。
     */
    QString statusText() const;
    /**
     * @brief 返回是否启用启动时自动检查。
     */
    bool autoCheckEnabled() const;
    /**
     * @brief 返回当前通道最近一次检查时间。
     */
    qint64 lastCheckTime() const;
    /**
     * @brief 返回当前通道最近一次成功检查时间。
     */
    qint64 lastSuccessfulCheckTime() const;

    /**
     * @brief 检查更新。
     * @param force 为 true 时绕过自动检查间隔
     */
    Q_INVOKABLE void checkForUpdates(bool force = true);
    /**
     * @brief 稍后提醒，重启后仍保持当前版本的提醒状态。
     */
    Q_INVOKABLE void dismissUpdate();
    /**
     * @brief 忽略当前 Release，直到出现更高版本。
     */
    Q_INVOKABLE void ignoreUpdate();
    /**
     * @brief 清除当前内存中的关闭状态。
     */
    Q_INVOKABLE void resetDismissed();
    /**
     * @brief 设置是否启用启动时自动检查。
     * @param enabled 是否启用自动检查
     */
    Q_INVOKABLE void setAutoCheckEnabled(bool enabled);
    /**
     * @brief 手动读取最近一次缓存的 Release 信息。
     */
    Q_INVOKABLE void loadCachedRelease();

    /**
     * @brief 校验项目版本并移除标签前缀，保留显示精度。
     * @param version 待规范化的版本字符串
     * @return 规范化版本字符串，无效时为空
     */
    static QString normalizeVersion(const QString& version);
    /**
     * @brief 按数字版本、阶段、日期和序号判断远程版本是否高于当前版本。
     * @param currentVersion 当前版本字符串
     * @param latestVersion 远程最新版本字符串
     * @return 远程版本较新时返回 true
     */
    static bool isRemoteVersionNewer(const QString& currentVersion, const QString& latestVersion);

    /**
     * @brief 按用户请求读取最近的稳定版本，不修改自动更新检查状态。
     */
    Q_INVOKABLE void loadRecentVersions();

    /**
     * @brief 只从已验证批次推进版本和序列下限，兼容旧的无版本记录。
     */
    static void advanceFloor(QJsonObject& prefs,
                             const QString& channel,
                             const QHash<QString, UpdateCandidate>& verified);

    /**
     * @brief 提供下载状态和取消入口。
     */
    QObject* download() {
        return &m_download;
    }

    /**
     * @brief 仅下载本次历史查询中已匹配的完整制品。
     * @param version 选择的版本号。
     */
    Q_INVOKABLE void downloadVersion(const QString& version);
    /**
     * @brief 用户主动下载普通制品，禁止复用到自动下载和安装调度。
     * @param version 用户选定的发布版本。
     */
    Q_INVOKABLE void downloadOnly(const QString& version);

    /**
     * @brief 注册主窗口的任务状态检查，未注册时禁止安装。
     * @param guard 可以安全退出时返回真。
     */
    void setInstallGuard(std::function<bool()> guard) {
        m_session.setGuard(std::move(guard));
    }

    /**
     * @brief 在用户确认后交接安装，返回空串或阻塞原因。
     * @param version 对话框确认的目标版本。
     */
    Q_INVOKABLE QString installVersion(const QString& version);
    /**
     * @brief 仅用户确认目标后可设置等待任务或退出时安装。
     */
    Q_INVOKABLE QString scheduleInstall(const QString& version, const QString& when);
    /**
     * @brief 打开系统托管的更新入口。
     */
    Q_INVOKABLE bool openSystemUpdate();

    /**
     * @brief 连接主窗口退出协调器。
     */
    UpdateSession* session() {
        return &m_session;
    }

    /**
     * @brief 当前主动选择的检查通道。
     */
    QString channel() const {
        return m_channel;
    }

    /**
     * @brief 通道切换使旧列表无效。
     */
    void setChannel(const QString& channel);

    /**
     * @brief 当前分发类型。
     */
    QString distribution() const {
        return m_host.type;
    }

    /**
     * @brief 当前程序的编译架构。
     */
    QString architecture() const {
        return m_host.architecture;
    }

    /**
     * @brief 是否已配置独立信任材料。
     */
    bool trustedChannel() const;
    /**
     * @brief 只有支持的分发策略及独立信任材料同时存在才显示安装选项。
     */
    bool canAutoInstall() const;

    /**
     * @brief 是否允许自动下载更高版本。
     */
    bool autoDownload() const {
        return m_autoDownload;
    }

    /**
     * @brief 设置自动下载偏好。
     */
    void setAutoDownload(bool enabled);

    /**
     * @brief 是否为常规升级预约退出安装。
     */
    bool installOnExit() const {
        return m_installOnExit;
    }

    /**
     * @brief 设置退出安装偏好。
     */
    void setInstallOnExit(bool enabled);

    /**
     * @brief 返回可供用户手动选择的版本及其浏览器链接。
     */
    QVariantList recentVersions() const {
        return m_recentVersions;
    }

    /**
     * @brief 返回历史版本请求的独立状态。
     */
    QString historyStatus() const {
        return m_historyStatus;
    }

signals:
    /**
     * @brief 当前用户更改更新偏好。
     */
    void preferencesChanged();
    /**
     * @brief 历史版本列表或请求状态发生变化。
     */
    void historyChanged();

    /**
     * @brief 当前检查中状态发生变化。
     */
    void checkingChanged();
    /**
     * @brief 更新结果或提醒状态发生变化。
     */
    void updateStateChanged();
    /**
     * @brief 更新检查状态枚举发生变化。
     */
    void statusChanged();
    /**
     * @brief 自动检查开关发生变化。
     */
    void autoCheckEnabledChanged();
    /**
     * @brief 更新检查时间等元数据发生变化。
     */
    void metadataChanged();

private:
    /**
     * @brief 查询最新版本或历史列表，限流后改用公开页面，列表失败时可回退 latest 端点。
     * @param history 是否读取历史列表。
     * @param fallback 是否已进入备用查询。
     * @param latestFallback 是否改用 /releases/latest 单条端点。
     */
    void requestReleases(bool history, bool fallback, bool latestFallback = false);
    /**
     * @brief 消费发布查询结果并驱动各流水线的重试与展示更新，支持共享在途请求。
     * @param history 是否为历史列表流水线。
     * @param web 本次是否来自限流后的公开页面。
     * @param latestFallback 本次是否为 /releases/latest 单条端点。
     * @param result 网络结果。
     */
    void finishReleases(bool history, bool web, bool latestFallback, const NetworkResult& result);
    /**
     * @brief 从候选发布数组中选出语义版本最高的有效记录。
     * @param releases 候选发布数组。
     * @return 语义版本最高的有效记录，无有效候选时返回空对象。
     */
    QJsonObject selectHighestRelease(const QJsonArray& releases) const;
    /**
     * @brief 校验和展示历史列表。
     * @param document 统一的发布数组。
     * @param web 是否来自限流后的公开页面。
     */
    void applyHistory(const QJsonDocument& document, bool web);
    QElapsedTimer m_limitTimer;  ///< 两个入口共享的匿名接口冷却计时。
    QString m_limitError;  ///< 备用查询失败时保留原始限流原因。
    /**
     * @brief 更新正在检查状态并通知 QML。
     * @param checking 是否正在检查
     */
    void setChecking(bool checking);
    /**
     * @brief 更新内部检查状态并发出状态信号。
     * @param status 新的检查状态
     */
    void setStatus(Status status);
    /**
     * @brief 保存错误信息并切换到失败状态。
     * @param error 可读错误信息
     */
    void setError(const QString& error);
    /**
     * @brief 应用远程或缓存的 Release 信息。
     * @param release Release JSON 对象
     * @param fromCache 是否来自本地缓存
     * @return 信息有效并应用成功时返回 true
     */
    bool applyRelease(const QJsonObject& release, bool fromCache);
    /**
     * @brief 校验 Release JSON 是否包含可用信息。
     * @param release Release JSON 对象
     * @param reason 输出失败原因，可为空
     * @return 校验通过时返回 true
     */
    bool validateRelease(const QJsonObject& release, QString* reason) const;
    /**
     * @brief 更新当前 Release 的版本、名称和下载地址。
     * @param latestVersion 最新版本
     * @param releaseName Release 名称
     * @param releaseUrl Release 页面地址
     * @param assetUrl 当前平台资产地址
     */
    void applyUpdateInfo(const QString& latestVersion,
                         const QString& releaseName,
                         const QString& releaseUrl,
                         const QString& assetUrl);

    INetworkClient* m_networkClient{nullptr};  ///< 注入的网络客户端，不由本对象管理其生命周期。
    AsyncNetworkRequest* m_historyRequest{nullptr};  ///< 历史版本请求，与最新版本检查互不覆盖。
    void initializeUpdates();
    void verifyNext();
    void finishHistory();
    void persistPreferences();
    QString versionFor(const QJsonObject& release) const;
    UpdateDistribution m_host = UpdateDistribution::local();  ///< 本机分发身份。
    QString m_channel = "stable";  ///< 默认只接受正式发布。
    bool m_autoDownload = false;  ///< 仅自动下载可信升级。
    bool m_installOnExit = false;  ///< 只预约可信且非降级目标。
    bool m_freshTransfer = false;  ///< 仅本次新下载完成时允许触发退出安装预约。
    bool m_automatic = false;  ///< 自动检查关联的历史查询。
    UpdateCatalog m_catalog;  ///< 限制信任元数据的网络访问。
    QList<UpdateCandidate> m_queue;  ///< 待认证目标。
    QHash<QString, UpdateAsset> m_manualPackages;  ///< 独立于已认证候选的仅下载列表。
    QHash<QString, UpdateCandidate> m_verified;  ///< 签名及版本身份。

    UpdateDownloadService m_download;  ///< 独立于对话框生命周期的下载任务。
    UpdateSession m_session{m_download};  ///< 下载及安装协调器。
    QHash<QString, UpdateAsset> m_packages;  ///< 由服务持有的可下载制品，界面仅传版本号。
    QVariantList m_recentVersions;  ///< 语义序最高的五个发布版本。
    QString m_historyStatus{"idle"};  ///< 历史版本查询状态。
    AsyncNetworkRequest* m_activeRequest{nullptr};  ///< 当前活动的异步更新请求。
    bool m_checking{false};  ///< 是否正在执行更新检查。
    bool m_hasUpdate{false};  ///< 是否检测到可用更新。
    bool m_dismissed{false};  ///< 用户是否已关闭当前更新提醒。
    QString m_latestVersion;  ///< 最近一次获取到的远程版本。
    QString m_releaseName;  ///< 最近一次获取到的 Release 名称。
    QString m_releaseUrl;  ///< 最近一次获取到的 Release 页面地址。
    QString m_assetUrl;  ///< 当前平台对应的下载资产地址。
    QString m_error;  ///< 最近一次更新检查错误信息。
    bool m_rateLimited{false};  ///< 最近一次请求是否受到 GitHub 访问限制。
    Status m_status{Status::NotChecked};  ///< 当前更新检查状态。
};

}  // namespace EasyKiConverter

#endif  // UPDATECHECKERSERVICE_H
