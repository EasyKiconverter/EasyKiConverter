#include "../common/MockNetworkClient.hpp"
#include "../common/TestPaths.hpp"
#include "core/update/WindowsUpdatePackage.h"
#include "services/ConfigService.h"
#include "services/UpdateCheckerService.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QScopeGuard>
#include <QSysInfo>
#include <QTemporaryDir>
#include <QtTest>

using namespace EasyKiConverter;
using EasyKiConverter::Test::MockNetworkClient;

namespace {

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
#if defined(Q_OS_WIN)
    // 未打包的测试程序没有可信分发身份。
    return {};
#elif defined(Q_OS_MACOS)
    if (QSysInfo::currentCpuArchitecture().contains(QStringLiteral("arm"), Qt::CaseInsensitive))
        return QStringLiteral("https://example.com/EasyKiConverter-macos-arm64.dmg");
    return QStringLiteral("https://example.com/EasyKiConverter-macos-intel.dmg");
#elif defined(Q_OS_LINUX)
    if (QSysInfo::currentCpuArchitecture().contains(QStringLiteral("arm"), Qt::CaseInsensitive))
        return QStringLiteral("https://example.com/EasyKiConverter-linux-arm64.AppImage");
    return QStringLiteral("https://example.com/EasyKiConverter-linux.AppImage");
#else
    return QString();
#endif
}

}  // namespace

class TestUpdateCheckerService : public QObject {
    Q_OBJECT

private slots:
    void windowsDistributionSelection();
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
    void unmatchedAssetFallsBackToReleasePage();

private:
    void prepareConfig();

    // m_configDirectory：测试使用的文件系统路径。
    QTemporaryDir m_configDirectory;
    // m_configPath：测试使用的文件系统路径。
    QString m_configPath;
};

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

QTEST_GUILESS_MAIN(TestUpdateCheckerService)
#include "test_update_checker_service.moc"
