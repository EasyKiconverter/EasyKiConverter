#include "../common/MockNetworkClient.hpp"
#include "../common/TestPaths.hpp"
#include "core/update/WindowsUpdatePackage.h"
#include "services/ConfigService.h"
#include "services/UpdateBackup.h"
#include "services/UpdateCheckerService.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QNetworkReply>
#include <QScopeGuard>
#include <QSysInfo>
#include <QTemporaryDir>
#include <QTimer>
#include <QUuid>
#include <QtTest>

#include <cstring>

using namespace EasyKiConverter;
using EasyKiConverter::Test::MockNetworkClient;

namespace {

/**
 * @brief 以两段异步响应模拟下载或重定向，不访问真实网络。
 */
class PackageReply final : public QNetworkReply {
public:
    /**
     * @brief 构造一次可取消的分块响应。
     * @param request 原始请求。
     * @param body 响应字节。
     * @param redirect 模拟跳转地址。
     * @param parent 模拟网络管理器。
     */
    PackageReply(const QNetworkRequest& request, const QByteArray& body, const QUrl& redirect, QObject* parent)
        : QNetworkReply(parent), m_body(body) {
        setUrl(request.url());
        setRequest(request);
        open(QIODevice::ReadOnly | QIODevice::Unbuffered);
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, redirect.isEmpty() ? 200 : 302);
        if (body.isNull())
            setError(QNetworkReply::RemoteHostClosedError, "offline");
        if (!redirect.isEmpty())
            setAttribute(QNetworkRequest::RedirectionTargetAttribute, redirect);
        QTimer::singleShot(0, this, [this]() {
            if (isFinished())
                return;
            m_available = m_body.size() / 2;
            emit readyRead();
            if (isFinished())
                return;
            m_available = m_body.size();
            setFinished(true);
            emit finished();
        });
    }

    /**
     * @brief 终止后不再交付剩余内容。
     */
    void abort() override {
        setFinished(true);
    }

    /**
     * @brief 返回当前可读字节数。
     */
    qint64 bytesAvailable() const override {
        return m_available - m_offset;
    }

protected:
    /**
     * @brief 仅复制当前分段中的字节。
     * @param data 读取缓冲区。
     * @param length 本次最大长度。
     */
    qint64 readData(char* data, qint64 length) override {
        const auto count = qMin(length, bytesAvailable());  ///< 实际复制长度。
        std::memcpy(data, m_body.constData() + m_offset, count);
        m_offset += count;
        return count;
    }

private:
    QByteArray m_body;  ///< 模拟制品内容。
    qint64 m_available{0};  ///< 已到达的字节总数。
    qint64 m_offset{0};  ///< 已读取的字节总数。
};

/**
 * @brief 模拟下载服务的独立网络客户端。
 */
class PackageNetwork final : public MockNetworkClient {
public:
    QByteArray body{"sample package"};  ///< 仅用于测试的模拟文件。
    QUrl redirect;  ///< 首跳的模拟目标。
    QNetworkRequest lastRequest;  ///< 记录实际发出的请求头，避免仅测试解析函数。

    PackageNetwork() {
        m_transport.owner = this;
        setStreamTransport(&m_transport);
    }

    /**
     * @brief 返回用于底层传输测试的模拟管理器。
     * @return 模拟传输管理器。
     */
    QNetworkAccessManager& transport() {
        return m_transport;
    }

private:
    /**
     * @brief 根据请求域名返回首跳或最终响应的传输层。
     */
    class Transport final : public QNetworkAccessManager {
    public:
        PackageNetwork* owner{nullptr};  ///< 所属测试网络。

    protected:
        /**
         * @brief 根据请求域名返回首跳或最终响应。
         * @param request 当前请求。
         */
        QNetworkReply* createRequest(Operation, const QNetworkRequest& request, QIODevice*) override {
            owner->lastRequest = request;
            return new PackageReply(
                request, owner->body, request.url().host() == "github.com" ? owner->redirect : QUrl(), this);
        }
    };

    Transport m_transport;  ///< 提供模拟回复的传输管理器。
};

constexpr auto RELEASES_URL = "https://api.github.com/repos/EasyKiconverter/EasyKiConverter/releases/latest";

// 构造统一的稳定或预发布 Release 模拟响应。
/**
 * @brief 验证 release 测试场景。
 * @param tag Release 标签字符串。
 * @param draft Release 是否处于草稿或预发布状态。
 * @param prerelease Release 是否处于草稿或预发布状态。
 */
QJsonObject release(const QString& tag, bool draft = false, bool prerelease = false) {
    return QJsonObject{
        {QStringLiteral("tag_name"), tag},
        {QStringLiteral("name"), QStringLiteral("EasyKiConverter %1").arg(tag)},
        {QStringLiteral("html_url"),
         QStringLiteral("https://github.com/EasyKiconverter/EasyKiConverter/releases/tag/%1").arg(tag)},
        {QStringLiteral("draft"), draft},
        {QStringLiteral("prerelease"), prerelease},
        {QStringLiteral("assets"),
         QJsonArray{
             QJsonObject{
                 {QStringLiteral("name"), QStringLiteral("EasyKiConverter-x86_64.AppImage")},
                 {QStringLiteral("browser_download_url"),
                  QStringLiteral("https://example.com/EasyKiConverter-linux.AppImage")},
             },
             QJsonObject{
                 {QStringLiteral("name"), QStringLiteral("EasyKiConverter-aarch64.AppImage")},
                 {QStringLiteral("browser_download_url"),
                  QStringLiteral("https://example.com/EasyKiConverter-linux-arm64.AppImage")},
             },
             QJsonObject{
                 {QStringLiteral("name"), QStringLiteral("EasyKiConverter-x64.zip")},
                 {QStringLiteral("browser_download_url"),
                  QStringLiteral("https://example.com/EasyKiConverter-windows-x64.zip")},
             },
             QJsonObject{
                 {QStringLiteral("name"), QStringLiteral("EasyKiConverter-arm64.msix")},
                 {QStringLiteral("browser_download_url"),
                  QStringLiteral("https://example.com/EasyKiConverter-windows-arm64.msix")},
             },
             QJsonObject{
                 {QStringLiteral("name"), QStringLiteral("EasyKiConverter-intel.dmg")},
                 {QStringLiteral("browser_download_url"),
                  QStringLiteral("https://example.com/EasyKiConverter-macos-intel.dmg")},
             },
             QJsonObject{
                 {QStringLiteral("name"), QStringLiteral("EasyKiConverter-arm64.dmg")},
                 {QStringLiteral("browser_download_url"),
                  QStringLiteral("https://example.com/EasyKiConverter-macos-arm64.dmg")},
             },
         }},
    };
}

/**
 * @brief 返回当前测试平台应选择的资产地址。
 */
QString expectedAssetUrl() {
    // 所有平台均拒绝通过未验签的外站资产跳转下载。
    return {};
}

/**
 * @brief 统计 GET 次数的模拟客户端，用于验证切换刷新与手动刷新去重。
 */
class CountingNetwork : public MockNetworkClient {
public:
    int getRequests = 0;  ///< 已发出的 GET 请求总数。

    /**
     * @brief 记录一次请求后转发给基类返回预置响应。
     * @param url 请求地址。
     * @param resourceType 资源类型。
     * @param policy 重试策略。
     * @return 预置的网络结果。
     */
    NetworkResult get(const QUrl& url, ResourceType resourceType, const RetryPolicy& policy = {}) override {
        ++getRequests;
        return MockNetworkClient::get(url, resourceType, policy);
    }
};

}  // namespace

class TestUpdateCheckerService : public QObject {
    Q_OBJECT

private slots:
    void releaseChannels();
    void signedAssetSelection();
    /** @brief 维护版本晚发布也不能使主线更新失效。 */
    void maintenanceReleaseFloor();
    void transactionBackups();
    void resultIdentity();
    void lifecycleTransitions();
    void recentStableVersions();
    void verifiedDownload();
    void windowsDistributionSelection();
    void matchesDownloadIdentity();
    void staleArtifactBlocksInstallSchedule();
    void catalogUsesNetworkClient();
    void initTestCase();
    void init();
    void cleanup();
    void semVerComparisonSupportsReleaseCandidates();
    void sharedVersionVectors();
    void displayVersion();
    void legacyDismissal();
    void invalidVersionDoesNotReportUpdate();
    void invalidReleaseIsRejected();
    void draftAndPrereleaseAreRejected();
    void startupAutoCheckIsDisabledByDefault();
    void dismissAndIgnorePersistSeparately();
    void newerReleaseClearsIgnoredVersion();
    void automaticCheckHonorsIntervalAndManualCheckBypassesIt();
    void networkFailureFallsBackToCachedRelease();
    void rateLimitFailureExposesFriendlyState();
    void rateLimitedPublicReleases();
    void releaseRequestHeaders();
    void unmatchedAssetFallsBackToReleasePage();
    /** @brief 各通道独立保存检查时间，互不覆盖节流状态。 */
    void channelScopedCheckTimes();
    /** @brief 旧全局检查时间在无通道记录时仍可作为节流来源。 */
    void legacyGlobalUpdateTimesRemainCompatible();
    /** @brief 忽略与稍后提醒按通道隔离，避免跨通道误伤。 */
    void channelScopedDismissalState();
    /** @brief 发布缓存按通道隔离，网络失败不串用其他通道缓存。 */
    void channelScopedCachedRelease();
    /** @brief 切换通道后主动刷新最新版本，且与手动刷新去重。 */
    void channelSwitchRefreshesLatestAndDeduplicates();
    /** @brief 各通道更新记录可独立持久化并在重载后保持。 */
    void channelScopedSettingsPersistAcrossReload();
    /** @brief 自动更新目标取语义版本最高，不取发布日期序第一。 */
    void semanticMaxOutranksPublicationDate();
    /** @brief 历史列表前五必须包含语义最高版本，不得因日期序落后被丢弃。 */
    void historyRetainsSemanticMaxBeyondDateOrder();
    /** @brief 限流回退公开页时也按语义最高收敛，不盲从 Latest 徽标。 */
    void rateLimitedPageKeepsSemanticMax();
    /** @brief 列表接口不可用时仍可回退 /releases/latest 单条数据源。 */
    void latestEndpointFallbackWhenListUnavailable();

private:
    void prepareConfig();

    // m_configDirectory：测试使用的文件系统路径。
    QTemporaryDir m_configDirectory;
    // m_configPath：测试使用的文件系统路径。
    QString m_configPath;
};

/**
 * @brief 验证大小与摘要检查、跳转白名单、取消清理和完整文件提交。
 */
void TestUpdateCheckerService::verifiedDownload() {
    QTemporaryDir dir;  ///< 与用户下载目录隔离。
    QVERIFY(dir.isValid());
    PackageNetwork network;  ///< 仅使用模拟响应。
    UpdateDownloadService service(nullptr, &network, dir.path());  ///< 受测下载器。
    const QString name = "EasyKiConverter-3.1.17-windows-x86_64-installer.exe";  ///< 模拟文件名。
    // 地址必须和正式发布路径完全一致。
    const QString url = "https://github.com/EasyKiconverter/EasyKiConverter/releases/download/v3.1.17/" + name;
    const auto hash = QCryptographicHash::hash(network.body, QCryptographicHash::Sha256);  ///< 预期摘要。
    // 构造含摘要和长度的资产元数据。
    QJsonObject record{{"name", name},
                       {"browser_download_url", url},
                       {"size", network.body.size()},
                       {"digest", "sha256:" + QString::fromLatin1(hash.toHex())}};
    // 从模拟记录生成不可由界面指定的制品。
    const auto parse = [&]() { return UpdateAsset::fromRelease({{"assets", QJsonArray{record}}}, url); };
    const auto asset = parse();  ///< 正常制品。
    QCOMPARE(asset.digest, hash);
    record["digest"] = "sha256:bogus";
    QCOMPARE(parse().size, 0);
    record.remove("digest");
    QCOMPARE(parse().size, 0);
    service.start("3.1.18", asset);
    QCOMPARE(service.state(), "invalid");
    const auto original = network.body;  ///< 恢复网络时使用的完整制品。
    network.body = QByteArray();
    service.start("3.1.17", asset);
    QTRY_COMPARE(service.state(), "network");
    network.body = original;
    network.redirect = QUrl("https://example.org/other");
    service.start("3.1.17", asset);
    QTRY_COMPARE(service.state(), "invalid");
    network.redirect = QUrl("https://release-assets.githubusercontent.com/asset");
    auto bad = asset;  ///< 模拟提前结束、超长和内容损坏。
    bad.size++;
    service.start("3.1.17", bad);
    QTRY_COMPARE(service.state(), "invalid");
    bad.size = 2;
    service.start("3.1.17", bad);
    QTRY_COMPARE(service.state(), "invalid");
    bad = asset;
    bad.digest.fill('x');
    service.start("3.1.17", bad);
    QTRY_COMPARE(service.state(), "invalid");
    service.start("3.1.17", asset);
    service.cancel();
    QCOMPARE(service.state(), "cancelled");
    QVERIFY(service.folder().isEmpty());
    QVERIFY(QDir(dir.path()).isEmpty());
    service.start("3.1.17", asset);
    service.start("3.1.18", bad);
    QTRY_COMPARE(service.state(), "complete");
    QVERIFY(service.installerReady());
    QCOMPARE(service.version(), "3.1.17");
    QCOMPARE(service.received(), asset.size);
    QFile file(QDir(service.folder().toLocalFile()).filePath(name));  ///< 校验通过的文件。
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), network.body);
}

/**
 * @brief 验证版本历史过滤、方向、数量上限和网络失败隔离。
 */
void TestUpdateCheckerService::recentStableVersions() {
    // 使用独立的模拟请求，不触发实际网络访问。
    MockNetworkClient network;
    const QString url =
        "https://api.github.com/repos/EasyKiconverter/EasyKiConverter/releases?per_page=30";  ///< 列表接口。
    auto invalid = release("v3.1.16");  ///< 非官方页面不能作为回退地址。
    invalid["html_url"] = "https://example.com/other";
    auto latest = release("v3.1.13");  ///< 带有发布日期的正式版。
    latest["published_at"] = "2026-12-01T00:00:00Z";
    // 包含重复版本、草稿、预发布和超出显示上限的正式版本。
    const QJsonArray items{invalid,
                           release("v3.1.15", true),
                           release("v3.1.14", false, true),
                           release("nightly"),
                           latest,
                           release("3.1.13"),
                           release("v3.1.12"),
                           release("v3.1.11"),
                           release("v3.1.10"),
                           release("v3.1.9"),
                           release("v3.1.8")};
    network.addResponse(url, QJsonDocument(items).toJson());
    UpdateCheckerService service(network);  ///< 仅测试独立的版本列表。
    const auto previous = service.status();  ///< 原先的自动检查状态。
    service.loadRecentVersions();
    QCOMPARE(service.historyStatus(), "loading");
    QTRY_COMPARE(service.historyStatus(), "ready");
    const auto versions = service.recentVersions();  ///< 过滤后的版本列表。
    QCOMPARE(versions.size(), 5);
    QCOMPARE(service.installVersion("3.1.13"), "invalid");
    QCOMPARE(versions.first().toMap()["version"].toString(), "3.1.13");
    QCOMPARE(versions.first().toMap()["published"].toString(), "2026-12-01");
    QVERIFY(!versions.first().toMap()["downloadReason"].toString().isEmpty());
    QVERIFY(versions.at(1).toMap()["current"].toBool());
    QVERIFY(versions.at(2).toMap()["older"].toBool());
    QCOMPARE(versions.last().toMap()["version"].toString(), "3.1.9");
    network.addResponse(url, "[]");
    service.loadRecentVersions();
    QTRY_COMPARE(service.historyStatus(), "empty");
    network.addErrorResponse(url, "offline");
    service.loadRecentVersions();
    QTRY_COMPARE(service.historyStatus(), "failed");
    QVERIFY(service.recentVersions().isEmpty());
    QCOMPARE(service.status(), previous);
}

/**
 * @brief 不依赖宿主平台验证 Windows 安装包匹配及失败回退。
 */
void TestUpdateCheckerService::windowsDistributionSelection() {
    // 同一发布中同时包含多个架构和安装方式。
    auto candidate = release("v3.1.17");
    QJsonArray assets;  ///< 构造顺序与选择优先级无关。
    for (const QString& arch : QStringList{"arm64", "x86_64"}) {
        for (const QString& suffix : QStringList{"portable.zip", "installer.exe"}) {
            const QString name = "EasyKiConverter-3.1.17-windows-" + arch + "-" + suffix;  ///< 标准文件名。
            assets.append(
                QJsonObject{{"name", name},
                            {"browser_download_url",
                             "https://github.com/EasyKiconverter/EasyKiConverter/releases/download/v3.1.17/" + name}});
        }
    }
    candidate["assets"] = assets;
    // 仅稳定通道、版本和编译架构均一致的直接分发包可提供链接。
    QJsonObject identity{{"schemaVersion", 1},
                         {"applicationId", "EasyKiConverter"},
                         {"platform", "windows"},
                         {"version", "3.1.16"},
                         {"channel", "stable"},
                         {"architecture", "x86_64"},
                         {"distribution", "installer"}};
    // 使用固定版本和架构验证多种身份。
    const auto selectPackage = [&]() { return windowsUpdatePackage(identity, "x86_64", "3.1.16", candidate); };
    QVERIFY(selectPackage().endsWith("x86_64-installer.exe"));
    QVERIFY(windowsUpdatePackage(identity, "arm64", "3.1.16", candidate).isEmpty());
    QVERIFY(windowsUpdatePackage(identity, "x86_64", "3.1.15", candidate).isEmpty());
    identity["distribution"] = "msix";
    QVERIFY(selectPackage().isEmpty());
    identity["distribution"] = "portable";
    QVERIFY(selectPackage().endsWith("x86_64-portable.zip"));
    identity["channel"] = "nightly";
    QVERIFY(selectPackage().isEmpty());
    identity["channel"] = "stable";
    identity["architecture"] = "arm64";
    QVERIFY(windowsUpdatePackage(identity, "arm64", "3.1.16", candidate).endsWith("arm64-portable.zip"));
    identity["architecture"] = "x86_64";
    auto duplicate = assets.at(2).toObject();  ///< 模拟重名或地址不符的制品。
    assets.append(duplicate);
    candidate["assets"] = assets;
    QVERIFY(selectPackage().isEmpty());
    duplicate["browser_download_url"] = "https://example.com/portable.zip";
    candidate["assets"] = QJsonArray{duplicate};
    QVERIFY(selectPackage().isEmpty());
}

/**
 * @brief 通道切换必须隔离正式版、候选版与夜间事务，不复用其他通道的更新权限。
 */
void TestUpdateCheckerService::releaseChannels() {
    MockNetworkClient network;  ///< 模拟同一仓库中混合发布的不同通道。
    const QString url =
        "https://api.github.com/repos/EasyKiconverter/EasyKiConverter/releases?per_page=30";  ///< 列表入口。
    auto nightly = release("nightly", false, true);  ///< 固定标签对应唯一的已提交记录。
    const QString version = "3.2.0-dev.20261224.101+git.abcdef012345";  ///< 提交短标识是版本的一部分。
    const QJsonObject build{{"version", version},
                            {"sha", "abcdef0123456789abcdef0123456789abcdef01"}};  ///< 按发布脚本构造。
    QJsonObject transaction{{"current", QJsonObject{{"build", build}}},
                            {"pending", QJsonValue::Null},
                            {"retired", QJsonValue::Null}};  ///< 已完成切换。
    const auto notes = [&]() {
        return "notes\n<!-- easyki-nightly-v2 " +
               QString::fromUtf8(QJsonDocument(transaction).toJson(QJsonDocument::Compact)) + " -->";
    };  ///< 发行说明及隐藏的发布记录。
    nightly["body"] = notes();
    const auto items = [&]() {
        return QJsonDocument(
                   QJsonArray{
                       release("v4.0.0"), release("v3.2-rc1", false, true), release("v3.2-rc2", true, true), nightly})
            .toJson();
    };  ///< 草稿始终不可见。
    network.addResponse(url, items());
    UpdateCheckerService service(network);  ///< 与外网隔离。
    QCOMPARE(service.channel(), "stable");
    service.setChannel("unknown");
    QCOMPARE(service.channel(), "stable");
    service.setChannel("beta");
    QTRY_COMPARE(service.historyStatus(), "ready");
    QCOMPARE(service.recentVersions().size(), 1);
    QCOMPARE(service.recentVersions().first().toMap()["version"].toString(), "3.2-rc1");
    QVERIFY(service.recentVersions().first().toMap()["channelChange"].toBool());
    service.checkForUpdates();
    QTRY_VERIFY(!service.checking());
    QCOMPARE(service.latestVersion(), "3.2-rc1");
    const QString nightlyUrl =
        "https://api.github.com/repos/EasyKiconverter/EasyKiConverter/releases/tags/nightly";  ///< 固定标签不依赖发布列表分页。
    network.addResponse(nightlyUrl, QJsonDocument(nightly).toJson());
    service.setChannel("nightly");
    QTRY_COMPARE(service.historyStatus(), "ready");
    QCOMPARE(service.recentVersions().size(), 1);
    QCOMPARE(service.recentVersions().first().toMap()["version"].toString(), version);
    QCOMPARE(service.recentVersions().first().toMap()["notes"].toString(), "notes");
    QVERIFY(service.recentVersions().first().toMap()["assetUrl"].toString().isEmpty());
    // 切换通道的主动刷新会把会话推进到“发现更新”；未匹配制品的下载请求不得再改变会话。
    const auto settled = service.session()->state();  ///< 刷新结束后的稳定状态。
    service.downloadVersion(version);
    QCOMPARE(service.session()->state(), settled);
    QCOMPARE(service.installVersion(version), "invalid");
    transaction["pending"] = QJsonObject{{"build", build}};
    nightly["body"] = notes();
    network.addResponse(nightlyUrl, QJsonDocument(nightly).toJson());
    service.loadRecentVersions();
    QTRY_COMPARE(service.historyStatus(), "empty");
    service.setAutoDownload(true);
    service.setInstallOnExit(true);
    UpdateCheckerService restored(network);  ///< 仅偏好可持久化，不能恢复未确认的授权。
    QCOMPARE(restored.channel(), "nightly");
    QVERIFY(restored.autoDownload());
    QVERIFY(restored.installOnExit());
    QVERIFY(!restored.session()->waiting());
    // 缓存只恢复展示信息（含 hasUpdate），安装授权必须重新验证，不得随偏好恢复。
    QCOMPARE(restored.installVersion(version), "invalid");
    auto* config = ConfigService::instance();  ///< 重置通道偏好不能清除防回放下限。
    auto prefs = config->updatePreferences();  ///< 模拟已认证的发布序列。
    prefs["sequence-stable"] = 103;
    prefs["floorVersion-stable"] = "3.2.0";
    config->setUpdatePreferences(prefs);
    config->resetToDefaults();
    UpdateCheckerService defaults(network);  ///< 下次启动不应沿用夜间更新策略。
    QCOMPARE(defaults.channel(), "stable");
    QVERIFY(!defaults.autoDownload());
    QVERIFY(!defaults.installOnExit());
    QCOMPARE(config->updatePreferences()["sequence-stable"].toInteger(), 103);
    QCOMPARE(config->updatePreferences()["floorVersion-stable"].toString(), "3.2.0");
}

/**
 * @brief 终态快照有界保留，未完成、额外文件及用户修改过的目录不清理。
 */
void TestUpdateCheckerService::transactionBackups() {
    QTemporaryDir root;  ///< 每次测试专用的备份根目录。
    QVERIFY(root.isValid());
    QStringList ids;  ///< 只检查本次生成的 UUID。
    QVERIFY(!UpdateBackup::create(root.path(), "../escape", "1", "2", "{}", "[]"));
    for (int i = 0; i < 9; ++i) {
        const auto id = QUuid::createUuid().toString(QUuid::WithoutBraces);  ///< 每次安装有独立身份。
        ids.append(id);
        QVERIFY(UpdateBackup::create(root.path(), id, "3.1.15", "3.1.16", "{}", "[]"));
        QVERIFY(!UpdateBackup::create(root.path(), id, "1", "2", "modified", "[]"));
        QFile marker(root.filePath(id + "/transaction.json"));  ///< 记录版本及助手使用的标识。
        QVERIFY(marker.open(QIODevice::ReadOnly));
        const auto record = QJsonDocument::fromJson(marker.readAll()).object();  ///< 先验证提交标志。
        marker.close();
        QCOMPARE(record["id"].toString(), id);
        QCOMPARE(record["target"].toString(), "3.1.16");
        if (i == 0)
            continue;
        if (i == 1)
            UpdateBackup::finish(root.path(), id, "recoveryRequired");
        else {
            UpdateBackup::finish(root.path(), id, "completed");
            if (i == 2 || i == 3) {
                QFile user(root.filePath(id + (i == 2 ? "/notes" : "/config.json")));  ///< 保护用户附加或修改的内容。
                QVERIFY(user.open(QIODevice::WriteOnly));
                QCOMPARE(user.write("user"), 4);
            }
        }
    }
    for (int i = 0; i < 4; ++i)
        QVERIFY(QFileInfo::exists(root.filePath(ids[i] + "/config.json")));
    QCOMPARE(QDir(root.path()).entryList(QDir::Dirs | QDir::NoDotAndDotDot).size(), 7);
    QVERIFY(QFileInfo::exists(root.filePath(ids.last() + "/transaction.json")));
}

/**
 * @brief 日志时间相同的不同事务各提示一次，同一事务的状态变化可再次提示。
 */
void TestUpdateCheckerService::resultIdentity() {
    QJsonObject prefs;  ///< 模拟启动时持久化偏好。
    QVERIFY(!UpdateBackup::remember(prefs, "one", "restarting"));
    QVERIFY(UpdateBackup::remember(prefs, "one", "recoveryRequired"));
    QVERIFY(UpdateBackup::remember(prefs, "one", "completed"));
    QVERIFY(UpdateBackup::remember(prefs, "two", "completed"));
    QVERIFY(!UpdateBackup::remember(prefs, "one", "completed"));
    QVERIFY(!UpdateBackup::remember(prefs, "two", "completed"));
    QVERIFY(!UpdateBackup::remember(prefs, "", "completed"));
    QVERIFY(UpdateBackup::remember(prefs, "", "recoveryRequired"));
}

/**
 * @brief 模拟同批次不同分支的签名候选，检查跨版本、同版本和旧配置迁移。
 */
void TestUpdateCheckerService::maintenanceReleaseFloor() {
    QJsonObject prefs;  ///< 隔离各通道的升级记录。
    UpdateCandidate mainline;  ///< 先发布的较高版本。
    mainline.channel = "stable";
    mainline.version = "3.2.0";
    mainline.sequence = 100;
    auto maintenance = mainline;  ///< 后发布的维护分支。
    maintenance.version = "3.1.17";
    maintenance.sequence = 110;
    prefs["sequence-stable"] = 110;
    UpdateCheckerService::advanceFloor(prefs, "stable", {{mainline.version, mainline}});
    QVERIFY(!mainline.meetsFloor(prefs));
    UpdateCheckerService::advanceFloor(
        prefs, "stable", {{mainline.version, mainline}, {maintenance.version, maintenance}});
    QVERIFY(mainline.meetsFloor(prefs));
    QVERIFY(!maintenance.meetsFloor(prefs));
    maintenance.sequence = 120;
    UpdateCheckerService::advanceFloor(prefs, "stable", {{maintenance.version, maintenance}});
    QVERIFY(mainline.meetsFloor(prefs));
    --mainline.sequence;
    QVERIFY(!mainline.meetsFloor(prefs));
    mainline.version = "3.3.0";
    UpdateCheckerService::advanceFloor(prefs, "stable", {{mainline.version, mainline}});
    QVERIFY(mainline.meetsFloor(prefs));
    mainline.channel = "nightly";
    prefs["sequence-nightly"] = 200;
    QVERIFY(!mainline.meetsFloor(prefs));
}

/**
 * @brief 文件名、通道、来源和成对的元数据必须同时匹配，匹配本身不构成授权。
 */
void TestUpdateCheckerService::signedAssetSelection() {
    UpdateCandidate candidate;  ///< 不依赖当前测试机的实际分发方式。
    candidate.host = {"windows", "arm64", "installer", "stable"};
    candidate.channel = "stable";
    candidate.version = "3.1.16";
    candidate.tag = "v3.1.16";
    const auto asset = [&](QString name, int size) {
        return QJsonObject{{"name", name},
                           {"state", "uploaded"},
                           {"size", size},
                           {"browser_download_url", QString::fromLatin1(candidate.url(name).toEncoded())}};
    };  ///< 规范链接。
    const auto package = asset("EasyKiConverter-3.1.16-windows-arm64-installer.exe", 1024);  ///< 目标安装包。
    const auto metadata = asset("update-3.1.16.json", 3000);  ///< 版本化清单。
    const auto signature = asset("update-3.1.16.json.sig", 88);  ///< 定长分离签名。
    QVERIFY(candidate.match({package, metadata, signature}));
    QVERIFY(!candidate.valid(0));
    QVERIFY(!candidate.match({package, metadata}));
    QVERIFY(!candidate.match({package, metadata, signature, package}));
    auto invalid = package;  ///< 同名的外部 URL 必须拒绝。
    invalid["browser_download_url"] = "https://example.org/installer.exe";
    QVERIFY(!candidate.match({invalid, metadata, signature}));
    invalid = package;
    invalid["state"] = "starter";
    QVERIFY(!candidate.match({invalid, metadata, signature}));
    candidate.host.architecture = "x86_64";
    QVERIFY(!candidate.match({package, metadata, signature}));
    candidate.host = {"windows", "arm64", "portable", "stable"};
    QVERIFY(!candidate.match({package, metadata, signature}));
}

/**
 * @brief 非法跳转不能绕过验证、准备或恢复环节。
 */
void TestUpdateCheckerService::lifecycleTransitions() {
    using P = UpdateSession::Phase;
    QVERIFY(!UpdateSession::allowed(P::Idle, P::Installing));
    QVERIFY(!UpdateSession::allowed(P::Downloading, P::Ready));
    QVERIFY(!UpdateSession::allowed(P::Paused, P::Preparing));
    QVERIFY(!UpdateSession::allowed(P::Failed, P::Completed));
    QVERIFY(!UpdateSession::allowed(P::Installing, P::Downloading));
    QVERIFY(!UpdateSession::allowed(P::Preparing, P::Preparing));
    QVERIFY(UpdateSession::allowed(P::Downloading, P::Paused));
    QVERIFY(UpdateSession::allowed(P::Paused, P::Downloading));
    QVERIFY(UpdateSession::allowed(P::Verifying, P::Invalidated));
    QVERIFY(UpdateSession::allowed(P::Invalidated, P::Downloading));
    QVERIFY(UpdateSession::allowed(P::WaitingForTasks, P::Cancelled));
    QVERIFY(UpdateSession::allowed(P::Restarting, P::Recovering));
    QVERIFY(UpdateSession::allowed(P::Recovering, P::RolledBack));
    QVERIFY(UpdateSession::allowed(P::Recovering, P::RecoveryRequired));
    UpdateDownloadService transfer;  ///< 无网络请求。
    UpdateSession session(transfer);  ///< 状态按实际生命周期顺序推进。
    for (auto next : {P::Checking,
                      P::Available,
                      P::Downloading,
                      P::Verifying,
                      P::Ready,
                      P::WaitingForTasks,
                      P::Preparing,
                      P::Installing,
                      P::Restarting,
                      P::Completed})
        QVERIFY(session.transition(next));
    QCOMPARE(session.state(), "Completed");
}

/**
 * @brief 统一匹配谓词必须同时约束版本、分发身份和制品三要素。
 */
void TestUpdateCheckerService::matchesDownloadIdentity() {
    UpdateCandidate candidate;  ///< 手工构造已认证候选，不依赖测试机分发方式。
    candidate.host = {"windows", "x86_64", "installer", "stable"};
    candidate.channel = "stable";
    candidate.version = "3.1.17";
    candidate.tag = "v3.1.17";
    candidate.asset = {QUrl("https://github.com/EasyKiconverter/EasyKiConverter/releases/download/v3.1.17/"
                            "EasyKiConverter-3.1.17-windows-x86_64-installer.exe"),
                       10,
                       QCryptographicHash::hash(QByteArray("0123456789"), QCryptographicHash::Sha256)};
    QVERIFY(candidate.matchesDownload(candidate.version, candidate.asset));
    QVERIFY(!candidate.matchesDownload("3.1.18", candidate.asset));
    auto rereleased = candidate.asset;  ///< 同版本重新发布：摘要与大小都可能变化。
    rereleased.digest = QCryptographicHash::hash(QByteArray("rebuilt-package"), QCryptographicHash::Sha256);
    rereleased.size = 16;
    QVERIFY(!candidate.matchesDownload(candidate.version, rereleased));
    auto foreign = candidate;  ///< 分发身份不同的候选不能认领同一制品。
    foreign.host.architecture = "arm64";
    QVERIFY(!foreign.matchesDownload(candidate.version, candidate.asset));
    foreign = candidate;
    foreign.host.type = "portable";
    QVERIFY(!foreign.matchesDownload(candidate.version, candidate.asset));
    foreign = candidate;
    foreign.host.platform = "linux";
    QVERIFY(!foreign.matchesDownload(candidate.version, candidate.asset));
    foreign = candidate;
    foreign.channel = "beta";
    QVERIFY(!foreign.matchesDownload(candidate.version, candidate.asset));
}

/**
 * @brief 同版本重新发布后旧下载不得再确认安装，失效后预约必须撤销。
 */
void TestUpdateCheckerService::staleArtifactBlocksInstallSchedule() {
    QTemporaryDir dir;  ///< 与用户下载目录隔离。
    QVERIFY(dir.isValid());
    PackageNetwork network;  ///< 仅使用模拟响应。
    UpdateDownloadService transfer(nullptr, &network, dir.path());  ///< 受测下载器。
    UpdateSession session(transfer);  ///< 受测安装协调器。
    session.setGuard([] { return true; });  ///< 测试期间没有业务任务。
    const QString name = "EasyKiConverter-3.1.17-windows-x86_64-installer.exe";  ///< 模拟文件名。
    const QString url = "https://github.com/EasyKiconverter/EasyKiConverter/releases/download/v3.1.17/" + name;
    const auto hash = QCryptographicHash::hash(network.body, QCryptographicHash::Sha256);  ///< 预期摘要。
    const QJsonObject record{{"name", name},
                             {"browser_download_url", url},
                             {"size", network.body.size()},
                             {"digest", "sha256:" + QString::fromLatin1(hash.toHex())}};
    const auto asset = UpdateAsset::fromRelease({{"assets", QJsonArray{record}}}, url);  ///< 已交付制品。
    QCOMPARE(asset.digest, hash);
    transfer.start("3.1.17", asset);
    QTRY_COMPARE(transfer.state(), "complete");
    UpdateCandidate candidate;  ///< 与下载记录完全一致的已认证候选。
    candidate.host = {"windows", "x86_64", "installer", "stable"};
    candidate.channel = "stable";
    candidate.version = "3.1.17";
    candidate.tag = "v3.1.17";
    candidate.asset = asset;
    candidate.signature = "test-signature";
    QCOMPARE(session.schedule(candidate, "exit", true), QString());
    QVERIFY(session.waiting());
    QCOMPARE(session.pendingVersion(), QString("3.1.17"));
    transfer.invalidate();  ///< 同版本制品重新发布后下载被标记失效。
    QTRY_COMPARE(transfer.state(), "invalidated");
    QVERIFY(!session.waiting());
    QCOMPARE(session.state(), "Invalidated");
    QCOMPARE(session.reason(), "Invalid");
    QVERIFY(session.pendingVersion().isEmpty());
    auto rebuilt = asset;  ///< 重新发布的同版本制品。
    rebuilt.digest = QCryptographicHash::hash(QByteArray("rebuilt"), QCryptographicHash::Sha256);
    rebuilt.size = 7;
    UpdateCandidate rereleased = candidate;  ///< 同版本重新发布的候选。
    rereleased.asset = rebuilt;
    QCOMPARE(session.schedule(rereleased, "tasks", true), "invalid");
    UpdateCandidate foreign = candidate;  ///< 分发身份不一致的候选即使三要素相同也拒绝。
    foreign.host.architecture = "arm64";
    QCOMPARE(session.schedule(foreign, "now", true), "invalid");
}

// 初始化测试使用的应用版本和临时配置文件路径。
/**
 * @brief 验证 initTestCase 测试场景。
 */
void TestUpdateCheckerService::initTestCase() {
    QCoreApplication::setApplicationVersion(QStringLiteral("3.1.12"));
    QVERIFY(m_configDirectory.isValid());
    m_configPath = QDir(m_configDirectory.path()).filePath(QStringLiteral("config.json"));
}

// 为每个用例恢复隔离的默认配置。
/**
 * @brief 为测试用例初始化隔离环境。
 */
void TestUpdateCheckerService::init() {
    prepareConfig();
}

// 清理单例配置，避免影响其他测试用例。
/**
 * @brief 清理测试用例使用的资源。
 */
void TestUpdateCheckerService::cleanup() {
    ConfigService::instance()->resetToDefaults();
}

// 将 ConfigService 重定向到本测试的临时文件。
/**
 * @brief 验证 prepareConfig 测试场景。
 */
void TestUpdateCheckerService::prepareConfig() {
    // config：测试用配置对象。
    ConfigService* config = ConfigService::instance();
    config->resetToDefaults();
    QVERIFY(config->saveConfig(m_configPath));
    QVERIFY(config->loadConfig(m_configPath));
}

// 验证稳定版、候选版和构建元数据的比较规则。
/**
 * @brief 验证 semVerComparisonSupportsReleaseCandidates 测试场景。
 */
void TestUpdateCheckerService::semVerComparisonSupportsReleaseCandidates() {
    QVERIFY(UpdateCheckerService::isRemoteVersionNewer(QStringLiteral("3.1.12"), QStringLiteral("v3.1.13-beta.1")));
    QVERIFY(UpdateCheckerService::isRemoteVersionNewer(QStringLiteral("3.1.13-beta.1"), QStringLiteral("3.1.13-rc.1")));
    QVERIFY(UpdateCheckerService::isRemoteVersionNewer(QStringLiteral("3.1.13-rc.1"), QStringLiteral("3.1.13")));
    QVERIFY(!UpdateCheckerService::isRemoteVersionNewer(QStringLiteral("3.1.13+build.1"),
                                                        QStringLiteral("3.1.13+build.2")));
    QCOMPARE(UpdateCheckerService::normalizeVersion(QStringLiteral("v3.1.13+build.123")),
             QStringLiteral("3.1.13+build.123"));
}

/**
 * @brief 使用构建工具的相同输入，验证比较、等价与非法版本。
 */
void TestUpdateCheckerService::sharedVersionVectors() {
    // 跨语言共享的版本数据。
    const auto data = QJsonDocument::fromJson(Test::TestPaths::readBytes(Test::TestPaths::testsRoot() +
                                                                         QStringLiteral("/version-vectors.json")))
                          .object();
    const auto ordered = data["ordered"].toArray();  ///< 按优先级排列的版本。
    QVERIFY(ordered.size() >= 14);
    // 对每个版本同时检查正反向关系。
    for (int i = 0; i < ordered.size(); ++i) {
        // 与当前版本比较的目标索引。
        for (int j = 0; j < ordered.size(); ++j)
            QCOMPARE(UpdateCheckerService::isRemoteVersionNewer(ordered[i].toString(), ordered[j].toString()), i < j);
    }
    QVERIFY(!data["equal"].toArray().isEmpty());
    // 等价版本包含历史标签和构建元数据。
    for (const auto& item : data["equal"].toArray()) {
        QVERIFY(!UpdateCheckerService::normalizeVersion(item.toString()).isEmpty());
        QVERIFY(!UpdateCheckerService::isRemoteVersionNewer("3.2", item.toString()));
        QVERIFY(!UpdateCheckerService::isRemoteVersionNewer(item.toString(), "3.2"));
    }
    QVERIFY(!data["invalid"].toArray().isEmpty());
    // 非法版本不能参与更新判断。
    for (const auto& item : data["invalid"].toArray())
        QVERIFY2(UpdateCheckerService::normalizeVersion(item.toString()).isEmpty(), qPrintable(item.toString()));
}

/**
 * @brief 验证标题栏和更新对话框读取完整应用版本。
 */
void TestUpdateCheckerService::displayVersion() {
    const auto previous = QCoreApplication::applicationVersion();  ///< 进入测试前的应用版本。
    const auto restore =
        qScopeGuard([previous] { QCoreApplication::setApplicationVersion(previous); });  ///< 退出时恢复版本。
    MockNetworkClient network;  ///< 离线服务依赖。
    // 对比正式、候选和携带提交信息的开发版。
    for (const auto& value : {"3.2", "3.2-rc10", "3.2-dev.20261212.2+git.abcdef0"}) {
        QCoreApplication::setApplicationVersion(value);
        UpdateCheckerService service(network);  ///< 标题栏绑定的数据源。
        QCOMPARE(service.currentVersion(), QString::fromLatin1(value));
    }
}

/**
 * @brief 验证历史三段式版本升级和提醒配置等价性。
 */
void TestUpdateCheckerService::legacyDismissal() {
    MockNetworkClient network;  ///< 隔离网络响应。
    network.addJsonResponse(QString::fromLatin1(RELEASES_URL), release("v3.2"));
    auto* config = ConfigService::instance();  ///< 测试配置。
    config->setUpdateIgnoredVersion("3.2.0");
    UpdateCheckerService service(network);  ///< 更新服务。
    service.checkForUpdates();
    QTRY_VERIFY(service.hasUpdate());
    QCOMPARE(service.latestVersion(), QStringLiteral("3.2"));
    QVERIFY(service.dismissed());
    config->setUpdateIgnoredVersion({});
    config->setUpdateRemindedVersion("v3.2.0+old");
    UpdateCheckerService restored(network);  ///< 从缓存恢复提醒状态。
    QVERIFY(restored.dismissed());
}

/**
 * @brief 验证 invalidVersionDoesNotReportUpdate 测试场景。
 */
void TestUpdateCheckerService::invalidVersionDoesNotReportUpdate() {
    QVERIFY(UpdateCheckerService::normalizeVersion(QStringLiteral("not-a-version")).isEmpty());
    QVERIFY(!UpdateCheckerService::isRemoteVersionNewer(QStringLiteral("3.1.12"), QStringLiteral("release-latest")));
}

// 验证新配置默认关闭启动时自动检查，但不影响手动检查入口。
/**
 * @brief 验证 startupAutoCheckIsDisabledByDefault 测试场景。
 */
void TestUpdateCheckerService::startupAutoCheckIsDisabledByDefault() {
    QCOMPARE(ConfigService::instance()->getUpdateAutoCheck(), false);
}

// 验证缺少必需字段的 Release 会进入失败状态。
/**
 * @brief 验证 invalidReleaseIsRejected 测试场景。
 */
void TestUpdateCheckerService::invalidReleaseIsRejected() {
    // network：测试用网络客户端或网络状态。
    MockNetworkClient network;
    // invalid：测试使用的元器件标识或名称。
    QJsonObject invalid = release(QStringLiteral("3.1.13"));
    invalid.remove(QStringLiteral("html_url"));
    network.addJsonResponse(QString::fromLatin1(RELEASES_URL), invalid);

    UpdateCheckerService service(network);
    service.checkForUpdates();
    QTRY_COMPARE(service.status(), UpdateCheckerService::Status::Failed);
    QVERIFY(!service.error().isEmpty());
}

// 验证 Draft 和 Pre-release 默认不会被接受。
/**
 * @brief 验证 draftAndPrereleaseAreRejected 测试场景。
 */
void TestUpdateCheckerService::draftAndPrereleaseAreRejected() {
    for (const QJsonObject& candidate : {release(QStringLiteral("3.2-rc1")),
                                         release(QStringLiteral("3.3-dev.20261212")),
                                         release(QStringLiteral("3.1.13"), true),
                                         release(QStringLiteral("3.1.13-beta.1"), false, true)}) {
        // network：测试用网络客户端或网络状态。
        MockNetworkClient network;
        network.addJsonResponse(QString::fromLatin1(RELEASES_URL), candidate);
        UpdateCheckerService service(network);
        service.checkForUpdates();
        QTRY_COMPARE(service.status(), UpdateCheckerService::Status::Failed);
    }
}

// 验证稍后提醒和忽略版本使用独立的持久化字段。
/**
 * @brief 验证 dismissAndIgnorePersistSeparately 测试场景。
 */
void TestUpdateCheckerService::dismissAndIgnorePersistSeparately() {
    // network：测试用网络客户端或网络状态。
    MockNetworkClient network;
    network.addJsonResponse(QString::fromLatin1(RELEASES_URL), release(QStringLiteral("3.1.13")));

    UpdateCheckerService service(network);
    service.checkForUpdates();
    QTRY_VERIFY(service.hasUpdate());
    service.dismissUpdate();
    QCOMPARE(ConfigService::instance()->getUpdateRemindedVersion(), QStringLiteral("3.1.13"));
    QCOMPARE(ConfigService::instance()->getUpdateIgnoredVersion(), QString());

    UpdateCheckerService restored(network);
    QVERIFY(restored.dismissed());
    restored.resetDismissed();
    restored.ignoreUpdate();
    QCOMPARE(ConfigService::instance()->getUpdateIgnoredVersion(), QStringLiteral("3.1.13"));
    QCOMPARE(ConfigService::instance()->getUpdateRemindedVersion(), QString());
}

// 验证出现更高版本后旧忽略记录会被清除。
/**
 * @brief 验证 newerReleaseClearsIgnoredVersion 测试场景。
 */
void TestUpdateCheckerService::newerReleaseClearsIgnoredVersion() {
    ConfigService::instance()->setUpdateIgnoredVersion(QStringLiteral("3.1.13"));
    // network：测试用网络客户端或网络状态。
    MockNetworkClient network;
    network.addJsonResponse(QString::fromLatin1(RELEASES_URL), release(QStringLiteral("3.1.14")));

    UpdateCheckerService service(network);
    service.checkForUpdates();
    QTRY_VERIFY(service.hasUpdate());
    QCOMPARE(ConfigService::instance()->getUpdateIgnoredVersion(), QString());
}

// 验证自动检查遵守间隔而手动检查可以强制执行。
/**
 * @brief 验证 automaticCheckHonorsIntervalAndManualCheckBypassesIt 测试场景。
 */
void TestUpdateCheckerService::automaticCheckHonorsIntervalAndManualCheckBypassesIt() {
    // config：测试用配置对象。
    ConfigService* config = ConfigService::instance();
    config->setUpdateAutoCheck(true);
    config->setUpdateLastCheckTime(QDateTime::currentSecsSinceEpoch());

    // network：测试用网络客户端或网络状态。
    MockNetworkClient network;
    network.addJsonResponse(QString::fromLatin1(RELEASES_URL), release(QStringLiteral("3.1.13")));
    UpdateCheckerService service(network);
    service.checkForUpdates(false);
    QCOMPARE(service.status(), UpdateCheckerService::Status::NotChecked);
    service.checkForUpdates(true);
    QTRY_COMPARE(service.status(), UpdateCheckerService::Status::UpdateAvailable);
}

// 验证网络失败时仍保留有效的本地 Release 缓存。
/**
 * @brief 验证 networkFailureFallsBackToCachedRelease 测试场景。
 */
void TestUpdateCheckerService::networkFailureFallsBackToCachedRelease() {
    // config：测试用配置对象。
    ConfigService* config = ConfigService::instance();
    config->setUpdateCachedRelease(release(QStringLiteral("3.1.13")));

    // network：测试用网络客户端或网络状态。
    MockNetworkClient network;
    network.addErrorResponse(QString::fromLatin1(RELEASES_URL), QStringLiteral("network unavailable"));
    UpdateCheckerService service(network);
    service.checkForUpdates();
    QTRY_COMPARE(service.status(), UpdateCheckerService::Status::Failed);
    QVERIFY(service.hasUpdate());
    QCOMPARE(service.latestVersion(), QStringLiteral("3.1.13"));
    QCOMPARE(service.assetUrl(), expectedAssetUrl());
}

// 验证 GitHub 限流响应会暴露专用状态，界面无需展示原始请求地址。
/**
 * @brief 验证 rateLimitFailureExposesFriendlyState 测试场景。
 */
void TestUpdateCheckerService::rateLimitFailureExposesFriendlyState() {
    // network：测试用网络客户端或网络状态。
    MockNetworkClient network;
    network.addErrorResponse(QString::fromLatin1(RELEASES_URL), QStringLiteral("HTTP 403"), 403);

    UpdateCheckerService service(network);
    service.checkForUpdates();
    QTRY_COMPARE(service.status(), UpdateCheckerService::Status::Failed);
    QVERIFY(service.rateLimited());
    QVERIFY(service.error().contains(QStringLiteral("HTTP 403")));
}

/**
 * @brief 两个查询均可在限流时读取官方标题，排除预发布和伪造正文链接。
 */
void TestUpdateCheckerService::rateLimitedPublicReleases() {
    const QString page = "https://github.com/EasyKiconverter/EasyKiConverter/releases";  ///< 官方公开页面。
    const QString api =
        "https://api.github.com/repos/EasyKiconverter/EasyKiConverter/releases?per_page=30";  ///< 列表接口。
    // 还原发布标题结构，普通历史版本没有徽标。
    const auto section = [](const QString& tag, const QString& badge) {
        return QStringLiteral(
                   R"(<section id="release-%1"><span><a href="/EasyKiconverter/EasyKiConverter/releases/tag/%1">Title</a></span>
        <span>%2<div class="actions"></div></span></section>)")
            .arg(tag, badge);
    };
    // 只有明确的官方最新标记可以用于检查更新。
    const QString latest = R"(<a href="/EasyKiconverter/EasyKiConverter/releases/latest"><span>Latest</span></a>)";
    // 同时包含夜间、预发布、最新及历史正式版本。
    const auto html = (section("nightly", "") + section("v3.1.16", "<span>Pre-release</span>") +
                       section("v3.1.15", latest) + section("v3.1.14", ""))
                          .toUtf8();
    for (bool historyFirst : {true, false}) {
        MockNetworkClient network;  ///< 离线模拟两种限流和页面加载。
        network.addErrorResponse(api, "HTTP 429", 429);
        network.addErrorResponse(QString::fromLatin1(RELEASES_URL), "HTTP 403", 403);
        network.addResponse(page, html);
        UpdateCheckerService service(network);  ///< 两个入口共用限流冷却时间。
        if (historyFirst) {
            service.loadRecentVersions();
            QTRY_COMPARE(service.historyStatus(), "ready");
        }
        service.checkForUpdates();
        QTRY_COMPARE(service.status(), UpdateCheckerService::Status::UpdateAvailable);
        QCOMPARE(service.latestVersion(), "3.1.15");
        QVERIFY(service.assetUrl().isEmpty());
        QVERIFY(!service.rateLimited());
        service.loadRecentVersions();
        QTRY_COMPARE(service.historyStatus(), "ready");
        QCOMPARE(service.recentVersions().size(), 2);
        QCOMPARE(service.recentVersions().first().toMap()["downloadReason"].toString(), "rateLimited");
        QCOMPARE(service.recentVersions().last().toMap()["version"].toString(), "3.1.14");
        QCOMPARE(network.lastUrl(), page);
        network.addResponse(page, section("v3.1.99", "").toUtf8());
        service.checkForUpdates();
        QTRY_COMPARE(service.status(), UpdateCheckerService::Status::Failed);
        QCOMPARE(service.latestVersion(), "3.1.15");
        QVERIFY(service.rateLimited());
    }
}

// 验证当前平台没有匹配资产时不会误打开其他平台的下载包。
/**
 * @brief 验证 unmatchedAssetFallsBackToReleasePage 测试场景。
 */
void TestUpdateCheckerService::unmatchedAssetFallsBackToReleasePage() {
    // candidate：测试使用的元器件标识或名称。
    QJsonObject candidate = release(QStringLiteral("3.1.13"));
    candidate[QStringLiteral("assets")] = QJsonArray{QJsonObject{
        {QStringLiteral("name"), QStringLiteral("EasyKiConverter-source.tar.gz")},
        {QStringLiteral("browser_download_url"), QStringLiteral("https://example.com/source.tar.gz")},
    }};

    // network：测试用网络客户端或网络状态。
    MockNetworkClient network;
    network.addJsonResponse(QString::fromLatin1(RELEASES_URL), candidate);
    UpdateCheckerService service(network);
    service.checkForUpdates();
    QTRY_COMPARE(service.status(), UpdateCheckerService::Status::UpdateAvailable);
    QVERIFY(service.assetUrl().isEmpty());
    QVERIFY(!service.releaseUrl().isEmpty());
}

/**
 * @brief 真实请求构造必须区分 GitHub 网页和 API，避免备用发布页返回 406。
 */
void TestUpdateCheckerService::releaseRequestHeaders() {
    PackageNetwork network;  ///< 模拟 Qt 传输层。
    const auto check = [&](const QUrl& url, ResourceType type, const QByteArray& accept) {
        // 经过实际的异步请求构造流程，仅替换最后一层传输。
        QScopedPointer<AsyncNetworkRequest> request(
            MockNetworkClient::startWithTransport(url, network.transport(), type));
        QCOMPARE(network.lastRequest.rawHeader("Accept"), accept);
        QCOMPARE(network.lastRequest.hasRawHeader("X-Requested-With"), type != ResourceType::UpdateCheck);
        QTRY_VERIFY(request->isFinished());
    };
    check(QUrl(QString::fromLatin1(RELEASES_URL)), ResourceType::UpdateCheck, "application/json");
    check(QUrl("https://github.com/EasyKiconverter/EasyKiConverter/releases"), ResourceType::UpdateCheck, "text/html");
    check(QUrl("https://easyeda.com/"), ResourceType::ComponentInfo, {});
}

/**
 * @brief 各通道独立保存最近一次发起与成功检查时间，互不覆盖节流状态。
 */
void TestUpdateCheckerService::channelScopedCheckTimes() {
    // network：测试用网络客户端或网络状态。
    MockNetworkClient network;
    network.addJsonResponse(QString::fromLatin1(RELEASES_URL), release(QStringLiteral("3.1.13")));
    UpdateCheckerService service(network);  ///< 默认稳定通道。
    service.checkForUpdates(true);
    QTRY_VERIFY(!service.checking());
    // config：测试用配置对象。
    ConfigService* config = ConfigService::instance();
    QVERIFY(config->getUpdateLastCheckTime(QStringLiteral("stable")) > 0);
    QVERIFY(config->getUpdateLastSuccessfulCheckTime(QStringLiteral("stable")) > 0);
    // 稳定通道的检查时间不得写入其他通道。
    QCOMPARE(config->getUpdateLastCheckTime(QStringLiteral("beta")), 0);
    QCOMPARE(config->getUpdateLastCheckTime(QStringLiteral("nightly")), 0);
    QCOMPARE(config->getUpdateLastSuccessfulCheckTime(QStringLiteral("beta")), 0);
    QCOMPARE(service.lastCheckTime(), config->getUpdateLastCheckTime(QStringLiteral("stable")));
    QCOMPARE(service.lastSuccessfulCheckTime(), config->getUpdateLastSuccessfulCheckTime(QStringLiteral("stable")));
    // 切换通道后绑定接口读取的是新通道自身的检查时间。
    service.setChannel(QStringLiteral("beta"));
    QCOMPARE(service.lastCheckTime(), config->getUpdateLastCheckTime(QStringLiteral("beta")));
    QVERIFY(service.lastCheckTime() > 0);
    // 稳定通道已有检查时间不被 beta 覆盖。
    QVERIFY(config->getUpdateLastCheckTime(QStringLiteral("stable")) > 0);
}

/**
 * @brief 旧全局检查时间在无通道记录时仍可作为节流来源，不重置已有状态。
 */
void TestUpdateCheckerService::legacyGlobalUpdateTimesRemainCompatible() {
    // config：测试用配置对象。
    ConfigService* config = ConfigService::instance();
    QTemporaryDir dir;  ///< 与用户配置目录隔离的旧配置文件目录。
    QVERIFY(dir.isValid());
    // path：旧版全局键配置文件路径。
    const QString path = QDir(dir.path()).filePath(QStringLiteral("legacy.json"));
    // legacy：仅含旧全局键的配置内容。
    QJsonObject legacy{{QStringLiteral("updateLastCheckTime"), 12345},
                       {QStringLiteral("updateLastSuccessfulCheckTime"), 23456},
                       {QStringLiteral("updateIgnoredVersion"), QStringLiteral("3.1.13")},
                       {QStringLiteral("updateRemindedVersion"), QStringLiteral("3.1.12")},
                       {QStringLiteral("updateCachedRelease"), release(QStringLiteral("3.1.13"))}};
    // bytes：序列化后的旧配置内容。
    const QByteArray bytes = QJsonDocument(legacy).toJson();
    // file：写入旧配置的文件句柄。
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(bytes), static_cast<qint64>(bytes.size()));
    file.close();
    QVERIFY(config->loadConfig(path));
    // 无通道专属记录时回退旧全局键，保持用户已有节流状态。
    QCOMPARE(config->getUpdateLastCheckTime(QStringLiteral("stable")), 12345);
    QCOMPARE(config->getUpdateLastCheckTime(QStringLiteral("beta")), 12345);
    QCOMPARE(config->getUpdateLastSuccessfulCheckTime(QStringLiteral("nightly")), 23456);
    QCOMPARE(config->getUpdateIgnoredVersion(QStringLiteral("stable")), QStringLiteral("3.1.13"));
    QCOMPARE(config->getUpdateRemindedVersion(QStringLiteral("beta")), QStringLiteral("3.1.12"));
    QCOMPARE(config->getUpdateCachedRelease(QStringLiteral("stable")).value(QStringLiteral("tag_name")).toString(),
             QStringLiteral("3.1.13"));
    // 写入通道专属值后不再回退旧全局键。
    config->setUpdateLastCheckTime(QStringLiteral("beta"), 999);
    QCOMPARE(config->getUpdateLastCheckTime(QStringLiteral("beta")), 999);
    QCOMPARE(config->getUpdateLastCheckTime(QStringLiteral("stable")), 12345);
}

/**
 * @brief 忽略与稍后提醒按通道隔离，防止跨通道误伤。
 */
void TestUpdateCheckerService::channelScopedDismissalState() {
    // network：测试用网络客户端或网络状态。
    MockNetworkClient network;
    network.addJsonResponse(QString::fromLatin1(RELEASES_URL), release(QStringLiteral("3.1.13")));
    UpdateCheckerService service(network);  ///< 默认稳定通道。
    service.checkForUpdates(true);
    QTRY_VERIFY(service.hasUpdate());
    service.dismissUpdate();
    // config：测试用配置对象。
    ConfigService* config = ConfigService::instance();
    QCOMPARE(config->getUpdateRemindedVersion(QStringLiteral("stable")), QStringLiteral("3.1.13"));
    QVERIFY(config->getUpdateRemindedVersion(QStringLiteral("beta")).isEmpty());
    QVERIFY(config->getUpdateRemindedVersion(QStringLiteral("nightly")).isEmpty());
    service.resetDismissed();
    service.ignoreUpdate();
    QCOMPARE(config->getUpdateIgnoredVersion(QStringLiteral("stable")), QStringLiteral("3.1.13"));
    QVERIFY(config->getUpdateIgnoredVersion(QStringLiteral("beta")).isEmpty());
    QVERIFY(config->getUpdateIgnoredVersion(QStringLiteral("nightly")).isEmpty());
    // 切换通道后不得沿用稳定通道的忽略或提醒状态。
    service.setChannel(QStringLiteral("beta"));
    QVERIFY(!service.dismissed());
}

/**
 * @brief 发布缓存按通道隔离，网络失败时不会串用其他通道的缓存。
 */
void TestUpdateCheckerService::channelScopedCachedRelease() {
    // config：测试用配置对象。
    ConfigService* config = ConfigService::instance();
    config->setUpdateCachedRelease(QStringLiteral("stable"), release(QStringLiteral("3.1.13")));
    config->setUpdateCachedRelease(QStringLiteral("beta"), release(QStringLiteral("3.2-rc1"), false, true));
    QCOMPARE(config->getUpdateCachedRelease(QStringLiteral("stable")).value(QStringLiteral("tag_name")).toString(),
             QStringLiteral("3.1.13"));
    QCOMPARE(config->getUpdateCachedRelease(QStringLiteral("beta")).value(QStringLiteral("tag_name")).toString(),
             QStringLiteral("3.2-rc1"));
    // network：测试用网络客户端或网络状态。
    MockNetworkClient network;
    network.addErrorResponse(QString::fromLatin1(RELEASES_URL), QStringLiteral("network unavailable"));
    UpdateCheckerService service(network);  ///< 默认稳定通道。
    service.checkForUpdates(true);
    QTRY_COMPARE(service.status(), UpdateCheckerService::Status::Failed);
    // 稳定通道只回放自己的缓存。
    QCOMPARE(service.latestVersion(), QStringLiteral("3.1.13"));
}

/**
 * @brief 切换通道后主动刷新最新版本信息，且与手动刷新去重不重复发请求。
 */
void TestUpdateCheckerService::channelSwitchRefreshesLatestAndDeduplicates() {
    // network：统计请求次数的模拟客户端。
    CountingNetwork network;  ///< 统计 GET 次数以验证去重。
    // listUrl：历史与最新查询共用的列表接口地址。
    const QString listUrl =
        QStringLiteral("https://api.github.com/repos/EasyKiconverter/EasyKiConverter/releases?per_page=30");
    network.addResponse(listUrl, QJsonDocument(QJsonArray{release(QStringLiteral("v3.2-rc1"), false, true)}).toJson());
    UpdateCheckerService service(network);  ///< 与外网隔离。
    service.setChannel(QStringLiteral("beta"));
    QTRY_VERIFY(!service.checking());
    QTRY_COMPARE(service.historyStatus(), QStringLiteral("ready"));
    // 切换后必须主动刷新最新版本，而不是只加载历史列表。
    QCOMPARE(service.latestVersion(), QStringLiteral("3.2-rc1"));
    QVERIFY(service.hasUpdate());
    QTRY_COMPARE(service.status(), UpdateCheckerService::Status::UpdateAvailable);
    // 飞行中的历史与最新查询被手动刷新去重。
    service.loadRecentVersions();
    service.checkForUpdates(true);
    // during：发起一次历史加最新后的请求总数。
    const int during = network.getRequests;
    QVERIFY(during > 0);
    service.loadRecentVersions();
    service.checkForUpdates(true);
    QCOMPARE(network.getRequests, during);
    QTRY_VERIFY(!service.checking());
    QTRY_COMPARE(service.historyStatus(), QStringLiteral("ready"));
}

/**
 * @brief 各通道更新记录可独立持久化，并在配置重载后保持。
 */
void TestUpdateCheckerService::channelScopedSettingsPersistAcrossReload() {
    // config：测试用配置对象。
    ConfigService* config = ConfigService::instance();
    config->setUpdateLastCheckTime(QStringLiteral("stable"), 111);
    config->setUpdateLastCheckTime(QStringLiteral("beta"), 222);
    config->setUpdateLastSuccessfulCheckTime(QStringLiteral("nightly"), 333);
    config->setUpdateIgnoredVersion(QStringLiteral("beta"), QStringLiteral("3.2.0"));
    config->setUpdateRemindedVersion(QStringLiteral("stable"), QStringLiteral("3.1.13"));
    config->setUpdateCachedRelease(QStringLiteral("nightly"), release(QStringLiteral("nightly"), false, true));
    QVERIFY(config->saveConfig(m_configPath));
    QVERIFY(config->loadConfig(m_configPath));
    QCOMPARE(config->getUpdateLastCheckTime(QStringLiteral("stable")), 111);
    QCOMPARE(config->getUpdateLastCheckTime(QStringLiteral("beta")), 222);
    QCOMPARE(config->getUpdateLastSuccessfulCheckTime(QStringLiteral("nightly")), 333);
    QCOMPARE(config->getUpdateIgnoredVersion(QStringLiteral("beta")), QStringLiteral("3.2.0"));
    QCOMPARE(config->getUpdateRemindedVersion(QStringLiteral("stable")), QStringLiteral("3.1.13"));
    QCOMPARE(config->getUpdateCachedRelease(QStringLiteral("nightly")).value(QStringLiteral("tag_name")).toString(),
             QStringLiteral("nightly"));
}

/**
 * @brief 清单获取必须经受控客户端，离线时不得放行。
 */
void TestUpdateCheckerService::catalogUsesNetworkClient() {
    UpdateCandidate candidate;  ///< 手工构造固定仓库候选。
    candidate.host = {"windows", "x86_64", "installer", "stable"};
    candidate.channel = "stable";
    candidate.version = "3.1.17";
    candidate.tag = "v3.1.17";
    candidate.asset = {QUrl("https://github.com/EasyKiconverter/EasyKiConverter/releases/download/v3.1.17/"
                            "EasyKiConverter-3.1.17-windows-x86_64-installer.exe"),
                       10,
                       QCryptographicHash::hash(QByteArray("0123456789"), QCryptographicHash::Sha256)};
    const QString manifestUrl = candidate.url("update-3.1.17.json").toString();  ///< 清单地址。

    {
        MockNetworkClient network;  ///< 仅使用模拟响应。
        network.addErrorResponse(manifestUrl, "denied", 404);
        UpdateCatalog catalog(&network);  ///< 受测清单服务。
        bool called = false;  ///< 是否已回调。
        UpdateCandidate received;  ///< 回调收到的候选。
        catalog.fetch(candidate, [&](UpdateCandidate result) {
            received = result;
            called = true;
        });
        QTRY_VERIFY(called);
        QVERIFY(received.version.isEmpty());
        QCOMPARE(network.lastUrl(), manifestUrl);
    }
    {
        MockNetworkClient network;  ///< 离线模拟。
        network.setOffline(true);
        UpdateCatalog catalog(&network);  ///< 受测清单服务。
        bool called = false;  ///< 是否已回调。
        catalog.fetch(candidate, [&](UpdateCandidate) { called = true; });
        QTRY_VERIFY(called);
        QCOMPARE(network.streamOpenCount(), 0);
    }
}

/**
 * @brief 自动更新目标必须取语义版本最高者，维护版晚发布不能抢占。
 */
void TestUpdateCheckerService::semanticMaxOutranksPublicationDate() {
    // network：测试用网络客户端或网络状态。
    MockNetworkClient network;
    const QString listUrl =
        "https://api.github.com/repos/EasyKiconverter/EasyKiConverter/releases?per_page=30";  ///< 列表接口。
    // maintenance：发布日期最新但语义较低的维护版。
    auto maintenance = release("v3.1.17");
    maintenance["published_at"] = "2026-12-01T00:00:00Z";
    // older：日期居中的历史正式版。
    auto older = release("v3.1.16");
    older["published_at"] = "2026-06-01T00:00:00Z";
    // mainline：发布日期较早但语义最高的主线版。
    auto mainline = release("v3.2.0");
    mainline["published_at"] = "2026-01-01T00:00:00Z";
    network.addResponse(listUrl, QJsonDocument(QJsonArray{maintenance, older, mainline}).toJson());
    UpdateCheckerService service(network);  ///< 与外网隔离。
    service.checkForUpdates(true);
    QTRY_VERIFY(!service.checking());
    QCOMPARE(service.status(), UpdateCheckerService::Status::UpdateAvailable);
    // 自动更新目标必须是语义最高的 3.2.0，而不是发布日期最新的 3.1.17。
    QCOMPARE(service.latestVersion(), QStringLiteral("3.2.0"));
}

/**
 * @brief 语义最高版本即使在日期序第 6 位也必须进入历史前五。
 */
void TestUpdateCheckerService::historyRetainsSemanticMaxBeyondDateOrder() {
    // network：测试用网络客户端或网络状态。
    MockNetworkClient network;
    const QString listUrl =
        "https://api.github.com/repos/EasyKiconverter/EasyKiConverter/releases?per_page=30";  ///< 列表接口。
    // items：日期降序排列，语义最高的 3.2.0 落在第 6 位。
    QJsonArray items;
    for (const QString& tag : {QStringLiteral("v3.1.20"),
                               QStringLiteral("v3.1.19"),
                               QStringLiteral("v3.1.18"),
                               QStringLiteral("v3.1.17"),
                               QStringLiteral("v3.1.16"),
                               QStringLiteral("v3.2.0")})
        items.append(release(tag));
    network.addResponse(listUrl, QJsonDocument(items).toJson());
    UpdateCheckerService service(network);  ///< 仅测试独立的版本列表。
    service.loadRecentVersions();
    QTRY_COMPARE(service.historyStatus(), QStringLiteral("ready"));
    const auto versions = service.recentVersions();  ///< 语义序筛选后的版本列表。
    QCOMPARE(versions.size(), 5);
    QStringList ordered;  ///< 界面展示顺序对应的版本号。
    for (const auto& value : versions)
        ordered.append(value.toMap()["version"].toString());
    // 语义最高必须入选，且按语义降序排在首位。
    QCOMPARE(ordered.first(), QStringLiteral("3.2.0"));
    QVERIFY(ordered.contains(QStringLiteral("3.2.0")));
    QCOMPARE(ordered.last(), QStringLiteral("3.1.17"));
}

/**
 * @brief 限流回退公开页时若维护版占 Latest 徽标，仍须选中语义更高的主线版。
 */
void TestUpdateCheckerService::rateLimitedPageKeepsSemanticMax() {
    const QString page = "https://github.com/EasyKiconverter/EasyKiConverter/releases";  ///< 官方公开页面。
    const QString api =
        "https://api.github.com/repos/EasyKiconverter/EasyKiConverter/releases?per_page=30";  ///< 列表接口。
    // section：还原发布标题结构，普通历史版本没有徽标。
    const auto section = [](const QString& tag, const QString& badge) {
        return QStringLiteral(
                   R"(<section id="release-%1"><span><a href="/EasyKiconverter/EasyKiConverter/releases/tag/%1">Title</a></span>
        <span>%2<div class="actions"></div></span></section>)")
            .arg(tag, badge);
    };
    // latest：官方 Latest 徽标被维护版占据。
    const QString latest = R"(<a href="/EasyKiconverter/EasyKiConverter/releases/latest"><span>Latest</span></a>)";
    // html：维护版带 Latest 徽标，语义更高的主线版仅为普通历史条目。
    const auto html = (section("v3.1.17", latest) + section("v3.2.0", "")).toUtf8();
    // network：测试用网络客户端或网络状态。
    MockNetworkClient network;
    network.addErrorResponse(api, "HTTP 429", 429);
    network.addErrorResponse(QString::fromLatin1(RELEASES_URL), "HTTP 403", 403);
    network.addResponse(page, html);
    UpdateCheckerService service(network);  ///< 两个入口共用限流冷却时间。
    service.checkForUpdates();
    QTRY_COMPARE(service.status(), UpdateCheckerService::Status::UpdateAvailable);
    QCOMPARE(service.latestVersion(), QStringLiteral("3.2.0"));
    QCOMPARE(network.lastUrl(), page);  ///< 证明结果来自限流后的公开页回退而非徽标版本。
}

/**
 * @brief 列表接口失败时 /releases/latest 仍可作为单条数据源回退。
 */
void TestUpdateCheckerService::latestEndpointFallbackWhenListUnavailable() {
    // network：测试用网络客户端或网络状态。
    MockNetworkClient network;
    const QString listUrl =
        "https://api.github.com/repos/EasyKiconverter/EasyKiConverter/releases?per_page=30";  ///< 列表接口。
    network.addErrorResponse(listUrl, QStringLiteral("network unavailable"));
    network.addJsonResponse(QString::fromLatin1(RELEASES_URL), release(QStringLiteral("v3.1.13")));
    UpdateCheckerService service(network);  ///< 与外网隔离。
    service.checkForUpdates(true);
    QTRY_VERIFY(!service.checking());
    QCOMPARE(service.status(), UpdateCheckerService::Status::UpdateAvailable);
    QCOMPARE(service.latestVersion(), QStringLiteral("3.1.13"));
}

QTEST_GUILESS_MAIN(TestUpdateCheckerService)
#include "test_update_checker_service.moc"
