#include "UpdateCheckerService.h"

#include "ConfigService.h"
#include "core/network/INetworkClient.h"
#include "core/network/NetworkClient.h"
#include "core/update/WindowsUpdatePackage.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QSysInfo>
#include <QUrl>

#include <array>

namespace EasyKiConverter {

namespace {

constexpr auto RELEASES_URL =
    "https://api.github.com/repos/EasyKiconverter/EasyKiConverter/releases/latest";  ///< GitHub 最新 Release 接口地址。

enum VersionStage {
    Development = 0,  ///< 夜间构建。
    LegacyBeta,  ///< 历史测试版。
    Candidate,  ///< 候选版。
    Stable  ///< 正式版或维护版。
};

struct SemanticVersion {
    std::array<int, 6> key{};  ///< 主版本、功能版本、补丁、阶段、日期和序号。
    bool valid = false;  ///< 是否通过语法和范围检查。
};

/**
 * @brief 构造数字优先级，兼容历史三段式 beta 和 rc 标记。
 * @param value 待校验的完整版本。
 */
SemanticVersion parseVersion(const QString& value) {
    if (value.size() > 128)
        return {};
    // 捕获组与工具 versioning.py 的字段顺序一致。
    static const auto expression = QRegularExpression(QStringLiteral(
        R"(\A[vV]?(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)(?:\.(0|[1-9][0-9]*)(?:-(beta|rc)\.([1-9][0-9]*))?)"
        R"(|-rc([1-9][0-9]*))?(?:-dev\.([0-9]{8})(?:\.([1-9][0-9]*))?)?(?:\+[A-Za-z0-9-]+(?:\.[A-Za-z0-9-]+)*)?\z)"));
    const auto match = expression.match(value);  ///< 版本组成。
    if (!match.hasMatch() ||
        (!match.captured(7).isEmpty() && (!match.captured(4).isEmpty() || !match.captured(6).isEmpty())))
        return {};
    SemanticVersion result;  ///< 解析结果。
    // 校验每个数字字段，避免转换失败时隐式使用零。
    for (int index : {1, 2, 3, 5, 6, 7, 8}) {
        if (match.captured(index).isEmpty())
            continue;
        bool ok = false;  ///< 数值是否在有符号整数范围内。
        const int number = match.captured(index).toInt(&ok);  ///< 当前字段数值。
        if (!ok || (index <= 3 && number > 65535))
            return {};
        result.key[index <= 3 ? index - 1 : index == 7 ? 4 : 5] = number;
    }
    if (!match.captured(7).isEmpty() && !QDate::fromString(match.captured(7), "yyyyMMdd").isValid())
        return {};
    if (!match.captured(7).isEmpty())
        result.key[3] = Development;
    else if (match.captured(4) == "beta")
        result.key[3] = LegacyBeta;
    else
        result.key[3] = result.key[5] ? Candidate : Stable;
    result.valid = true;
    return result;
}

/**
 * @brief 从官方发布页的标题区提取版本，忽略正文链接和所有不认识的徽标。
 * @param html 仓库公开发布页。
 * @param latestOnly 仅返回带有官方最新标记的一条记录。
 */
QJsonArray publicReleases(const QByteArray& html, bool latestOnly) {
    // 固定仓库、标签与标题链接必须完全对应，结构变化时不猜测版本。
    static const auto header = QRegularExpression(
        QStringLiteral(R"rx(<section\s+id="release-([vV]?[0-9.]{3,20})"[^>]{0,512}>.{0,2048}?)rx"
                       R"rx(<a href="/EasyKiconverter/EasyKiConverter/releases/tag/\1"[^>]*>[^<]*</a></span>\s*)rx"
                       R"rx(<span>\s*(.*?)<div\s)rx"),
        QRegularExpression::DotMatchesEverythingOption);
    const QString page = QString::fromUtf8(html);  ///< 仅处理网络层已限制大小的响应。
    auto matches = header.globalMatch(page);  ///< 按页面顺序扫描发布标题。
    QJsonArray records;  ///< 备用结果只含发布页，不提供资产下载授权。
    while (matches.hasNext()) {
        const auto match = matches.next();  ///< 当前标题区域。
        const auto tag = match.captured(1);  ///< 由固定格式提取的版本标签。
        const auto parsed = parseVersion(tag);  ///< 复用版本合法性及范围检查。
        if (!parsed.valid || parsed.key[3] != Stable)
            continue;
        const auto badge = match.captured(2).trimmed();  ///< 空标记代表普通历史正式版。
        // 只有官方最新版本徽标可以决定自动检查的结果。
        const bool latest =
            badge.startsWith(QStringLiteral("<a href=\"/EasyKiconverter/EasyKiConverter/releases/latest\"")) &&
            badge.endsWith(QStringLiteral(">Latest</span></a>"));
        if (!latest && (latestOnly || !badge.isEmpty()))
            continue;
        records.append(
            QJsonObject{{"tag_name", tag},
                        {"name", "EasyKiConverter " + UpdateCheckerService::normalizeVersion(tag)},
                        {"draft", false},
                        {"prerelease", false},
                        {"assets", QJsonArray()},
                        {"html_url", "https://github.com/EasyKiconverter/EasyKiConverter/releases/tag/" + tag}});
    }
    if (latestOnly && records.size() != 1)
        return {};
    return records;
}

/**
 * @brief 判断是否应停止使用匿名接口并改查公开发布页。
 * @param result 网络请求结果。
 */
bool isLimited(const NetworkResult& result) {
    return result.statusCode == 403 || result.statusCode == 429 ||
           result.diagnostic.errorType == NetworkErrorType::Forbidden ||
           result.diagnostic.errorType == NetworkErrorType::RateLimited || result.diagnostic.wasRateLimited;
}

/**
 * @brief 判断保存的忽略或提醒记录是否匹配目标版本。
 * @param saved 持久化版本。
 * @param target 当前发布版本。
 */
bool sameVersion(const QString& saved, const QString& target) {
    const auto left = parseVersion(saved);  ///< 保存的版本。
    const auto right = parseVersion(target);  ///< 待比较的版本。
    return left.valid && right.valid && left.key == right.key;
}

#if defined(Q_OS_WIN)
/**
 * @brief 从程序目录读取有大小限制的分发标记，旧版本和开发构建回退到发布页。
 */
QJsonObject windowsIdentity() {
    // 标记仅用于选择浏览器下载链接，不能指定可执行命令。
    QFile file(QCoreApplication::applicationDirPath() + QStringLiteral("/distribution.json"));
    constexpr qint64 limit = 4096;  ///< 身份文件字节上限。
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const auto bytes = file.read(limit + 1);  ///< 有界读取的身份数据。
    if (bytes.size() > limit || file.error() != QFileDevice::NoError)
        return {};
    return QJsonDocument::fromJson(bytes).object();
}

/**
 * @brief 根据当前程序架构和版本选择浏览器下载地址。
 * @param release 稳定版发布记录。
 * @param identity 同一批查询共享的本机分发信息。
 */
QString chooseAsset(const QJsonObject& release, const QJsonObject& identity = windowsIdentity()) {
    return windowsUpdatePackage(
        identity, QSysInfo::buildCpuArchitecture(), QCoreApplication::applicationVersion(), release);
}
#else
/**
 * @brief 返回当前平台支持的资产架构名称候选。
 */
QStringList assetArchitectureTokens() {
    QStringList preferred;  ///< 首选架构标记列表。
#    if defined(Q_OS_MACOS)
    preferred << (QSysInfo::currentCpuArchitecture().contains(QStringLiteral("arm"), Qt::CaseInsensitive)
                      ? QStringList{QStringLiteral("arm64")}
                      : QStringList{QStringLiteral("intel"), QStringLiteral("x64")});
#    elif defined(Q_OS_LINUX)
    preferred << (QSysInfo::currentCpuArchitecture().contains(QStringLiteral("arm"), Qt::CaseInsensitive)
                      ? QStringList{QStringLiteral("aarch64"), QStringLiteral("arm64")}
                      : QStringList{QStringLiteral("x86_64"), QStringLiteral("amd64")});
#    endif
    return preferred;
}

/**
 * @brief 判断资产扩展名是否属于当前平台的可分发格式。
 * @param name 名称。
 */
bool isPlatformAssetName(const QString& name) {
#    if defined(Q_OS_MACOS)
    return name.endsWith(QStringLiteral(".dmg"));
#    elif defined(Q_OS_LINUX)
    return name.endsWith(QStringLiteral(".appimage"));
#    else
    Q_UNUSED(name);
    return false;
#    endif
}

/**
 * @brief 从 Release 资产中选择当前平台和架构的下载地址。
 * @param release 发布资产列表。
 */
QString chooseAsset(const QJsonObject& release) {
    const auto assets = release["assets"].toArray();  ///< 非 Windows 平台发布资产。
    const QStringList preferred = assetArchitectureTokens();  ///< 首选架构标记列表。

    for (const QJsonValue& value : assets) {
        const QJsonObject asset = value.toObject();  ///< 发布资产 JSON 对象。
        const QString name = asset.value(QStringLiteral("name")).toString().toLower();  ///< 名称。
        const QString url = asset.value(QStringLiteral("browser_download_url")).toString();  ///< URL。
        if (url.isEmpty() || !isPlatformAssetName(name))
            continue;
        for (const QString& token : preferred) {
            if (name.contains(token))
                return url;
        }
    }
    return QString();
}

#endif

}  // namespace

/**
 * @brief 创建更新服务并载入最近一次有效的本地缓存。
 */
UpdateCheckerService::UpdateCheckerService(QObject* parent)
    /**
     * @brief 使用项目默认网络客户端保持原有构造方式兼容。
     * @param instance 服务实例。
     */
    : QObject(parent), m_networkClient(&NetworkClient::instance()) {
    loadCachedRelease();
}

/**
 * @brief 创建更新服务并载入最近一次有效的本地缓存。
 */
UpdateCheckerService::UpdateCheckerService(INetworkClient& networkClient, QObject* parent)
    /**
     * @brief 初始化网络客户端并保持可测试的依赖注入边界。
     * @param networkClient 网络客户端。
     */
    : QObject(parent), m_networkClient(&networkClient) {
    loadCachedRelease();
}

/**
 * @brief 释放正在进行的请求，避免服务销毁后继续回调。
 */
UpdateCheckerService::~UpdateCheckerService() {
    if (m_historyRequest) {
        m_historyRequest->disconnect(this);
        m_historyRequest->cancel();
        m_historyRequest->deleteLater();
    }
    if (m_activeRequest) {
        m_activeRequest->disconnect(this);
        m_activeRequest->cancel();
        m_activeRequest->deleteLater();
        m_activeRequest = nullptr;
    }
}

/**
 * @brief 返回由应用元数据提供并经过规范化的当前版本。
 */
QString UpdateCheckerService::currentVersion() const {
    return normalizeVersion(QCoreApplication::applicationVersion());
}

/**
 * @brief 返回供 QML 稳定判断的状态键。
 */
QString UpdateCheckerService::statusText() const {
    // 将内部枚举映射为不会随语言变化的 QML 状态键。
    switch (m_status) {
        case Status::Checking:
            return QStringLiteral("checking");
        case Status::UpdateAvailable:
            return QStringLiteral("update_available");
        case Status::UpToDate:
            return QStringLiteral("up_to_date");
        case Status::Failed:
            return QStringLiteral("failed");
        case Status::Ignored:
            return QStringLiteral("ignored");
        case Status::NotChecked:
        default:
            return QStringLiteral("not_checked");
    }
}

/**
 * @brief 读取启动自动检查开关。
 */
bool UpdateCheckerService::autoCheckEnabled() const {
    return ConfigService::instance()->getUpdateAutoCheck();
}

/**
 * @brief 读取最近一次检查开始时间。
 */
qint64 UpdateCheckerService::lastCheckTime() const {
    return ConfigService::instance()->getUpdateLastCheckTime();
}

/**
 * @brief 读取最近一次成功检查时间。
 */
qint64 UpdateCheckerService::lastSuccessfulCheckTime() const {
    return ConfigService::instance()->getUpdateLastSuccessfulCheckTime();
}

/**
 * @brief 查询最近发布的正式版本，仅提供用户主动打开的浏览器链接。
 */
void UpdateCheckerService::loadRecentVersions() {
    if (m_historyRequest || m_download.state() == "downloading")
        return;
    m_historyStatus = QStringLiteral("loading");
    m_recentVersions.clear();
    m_packages.clear();
    requestReleases(true, false);
    emit historyChanged();
}

/**
 * @brief 构造两个入口共用的请求，匿名接口限流后短暂改用公开页面。
 * @param history 是否读取历史列表。
 * @param fallback 本轮是否已从接口切换到公开页面。
 */
void UpdateCheckerService::requestReleases(bool history, bool fallback) {
    const bool web = fallback || (m_limitTimer.isValid() && m_limitTimer.elapsed() < 60000);  ///< 限流冷却期。
    // 固定地址，不接受服务端下发的查询端点。
    const QUrl url(
        web       ? QStringLiteral("https://github.com/EasyKiconverter/EasyKiConverter/releases")
        : history ? QStringLiteral("https://api.github.com/repos/EasyKiconverter/EasyKiConverter/releases?per_page=30")
                  : QString::fromLatin1(RELEASES_URL));
    // 使用相同的超时、调度和域名限制。
    const auto policy =
        RetryPolicy::fromProfile(RequestProfiles::updateCheck(), ConfigService::instance()->getWeakNetworkSupport());
    auto*& pending = history ? m_historyRequest : m_activeRequest;  ///< 两个查询各自维护请求。
    pending = m_networkClient->getAsync(url, ResourceType::UpdateCheck, policy);
    connect(pending, &AsyncNetworkRequest::finished, this, [this, history, web](const NetworkResult& result) {
        auto*& active = history ? m_historyRequest : m_activeRequest;  ///< 释放本轮请求再处理备用查询。
        active->deleteLater();
        active = nullptr;
        if (!web && !result.wasCancelled && !result.success && isLimited(result)) {
            m_limitTimer.start();
            m_limitError = result.error.isEmpty() ? QStringLiteral("GitHub API rate limited") : result.error;
            requestReleases(history, true);
            return;
        }

        QJsonDocument document;  ///< 统一两种数据源，异常页面不作为空列表或最新版本。
        if (result.success) {
            if (web) {
                const auto releases = publicReleases(result.data, !history);  ///< 只用可信仓库的发布标题。
                if (!releases.isEmpty())
                    document = history ? QJsonDocument(releases) : QJsonDocument(releases.first().toObject());
            } else {
                document = QJsonDocument::fromJson(result.data);
            }
        }
        if (history) {
            applyHistory(document, web);
            return;
        }
        setChecking(false);
        if (result.wasCancelled) {
            m_rateLimited = false;
            setError(QStringLiteral("Update check was cancelled"));
            setStatus(Status::NotChecked);
            return;
        }
        if (!document.isObject()) {
            loadCachedRelease();
            m_rateLimited = web;
            setError(web                      ? m_limitError
                     : result.error.isEmpty() ? QStringLiteral("Invalid release response")
                                              : result.error);
            setStatus(Status::Failed);
            return;
        }
        m_rateLimited = false;
        auto release = document.object();  ///< 同一版本的缓存可能含有网页未提供的完整资产。
        if (web) {
            const auto cached = ConfigService::instance()->getUpdateCachedRelease();  ///< 同标签的已校验缓存。
            if (cached["tag_name"] == release["tag_name"] && cached["html_url"] == release["html_url"] &&
                validateRelease(cached, nullptr))
                release = cached;
        }
        applyRelease(release, false);
    });
}

/**
 * @brief 根据最新查询结果更新版本选择列表。
 * @param document 正式发布数组或空文档。
 * @param web 是否来自限流后的公开页面。
 */
void UpdateCheckerService::applyHistory(const QJsonDocument& document, bool web) {
    // 失败和空列表需要提供不同的提示。
    if (!document.isArray()) {
        m_historyStatus = QStringLiteral("failed");
        emit historyChanged();
        return;
    }
    QSet<QString> seen;  ///< 去除带或不带标签前缀的重复版本。
    const auto current = currentVersion();  ///< 当前版本，用于区分升级、重装和回退。
    const auto items = document.array();  ///< 按发布接口返回的顺序展示。
#if defined(Q_OS_WIN)
    const auto identity = windowsIdentity();  ///< 每次刷新仅读取一次分发信息。
#endif
    for (const auto& item : items) {
        const auto release = item.toObject();  ///< 当前候选发布。
        if (release["draft"].toBool(true) || release["prerelease"].toBool(true) || !validateRelease(release, nullptr))
            continue;
        const auto tag = release["tag_name"].toString();  ///< 保留标签原文构造官方地址。
        const auto version = normalizeVersion(tag);  ///< 展示版本。
        // 禁止从发布记录跳转至其他仓库或域名。
        const auto page = QStringLiteral("https://github.com/EasyKiconverter/EasyKiConverter/releases/tag/") + tag;
        if (release["html_url"].toString() != page || seen.contains(version))
            continue;
        seen.insert(version);
        QString package;  ///< 只有分发类型可确认时才提供直接下载。
#if defined(Q_OS_WIN)
        package = chooseAsset(release, identity);
#endif
        const auto asset = UpdateAsset::fromRelease(release, package);  ///< 有摘要且大小合理才允许应用内下载。
        if (asset.size > 0)
            m_packages.insert(version, asset);
        // 区分网页回退、缺少安装身份和只能通过浏览器下载的情况。
        QString reason;  ///< 仅描述下载限制，不参与下载授权。
        if (web)
            reason = "rateLimited";
#if defined(Q_OS_WIN)
        else if (identity.isEmpty())
            reason = "identity";
        else if (package.isEmpty())
            reason = "unmatched";
        else if (asset.size <= 0)
            reason = "metadata";
#else
        else
            reason = "platform";
#endif
        m_recentVersions.append(QVariantMap{{"version", version},
                                            {"downloadReason", reason},
                                            {"published", release["published_at"].toString().left(10)},
                                            {"fileName", QUrl(package).fileName()},
                                            {"size", asset.size},
                                            {"releaseUrl", page},
                                            {"assetUrl", package},
                                            {"older", isRemoteVersionNewer(version, current)},
                                            {"current", sameVersion(version, current)}});
        if (m_recentVersions.size() == 5)
            break;
    }
    m_historyStatus = m_recentVersions.isEmpty() ? QStringLiteral("empty") : QStringLiteral("ready");
    emit historyChanged();
}

/**
 * @brief 通过内部版本索引启动下载，忽略过期或伪造的界面选择。
 * @param version 已展示的正式版本号。
 */
void UpdateCheckerService::downloadVersion(const QString& version) {
    if (m_packages.contains(version))
        m_download.start(version, m_packages.value(version));
}

/**
 * @brief 使用内部下载记录启动独立安装助手，不接受界面提供的外部路径。
 * @param version 用户确认安装的正式版本。
 */
QString UpdateCheckerService::installVersion(const QString& version) {
    if (!m_download.installerReady() || m_download.version() != version || !m_packages.contains(version))
        return "invalid";
#if defined(Q_OS_WIN)
    const auto identity = windowsIdentity();  ///< 确认当前仍为原架构的正式安装版。
    const auto& asset = m_download.downloadedAsset();  ///< 已完成下载时保存的摘要和地址。
    const auto expected = m_packages.value(version);  ///< 最新列表中该版本的可信记录。
    const auto tag = asset.url.path().section('/', -2, -2);  ///< 对应的正式发布标签。
    const QJsonObject item{{"name", asset.url.fileName()},
                           {"browser_download_url", asset.url.toString()}};  ///< 复用精确匹配规则。
    if (asset.url != expected.url || asset.digest != expected.digest || asset.size != expected.size ||
        chooseAsset({{"tag_name", tag}, {"assets", QJsonArray{item}}}, identity) != asset.url.toString())
        return "invalid";
    if (!m_installGuard || !m_installGuard())
        return "busy";
    const auto package =
        QDir(m_download.folder().toLocalFile()).filePath(asset.url.fileName());  ///< 仅使用已校验文件名。
    const QFileInfo file(package);  ///< 正式交接前拒绝已删除或替换的文件。
    if (!file.isFile() || file.isSymLink() || file.size() != asset.size)
        return "invalid";
    // 从临时目录运行，避免助手锁定自身所在的安装目录。
    QTemporaryDir staging(QDir::tempPath() + "/EasyKiConverter-install-XXXXXX");
    const QString worker = "/easyki-update-worker.exe";  ///< 随应用部署的独立助手。
    const auto executable = staging.path() + worker;  ///< 本次安装独占的助手副本。
    if (!staging.isValid() || !QFile::copy(QCoreApplication::applicationDirPath() + worker, executable))
        return "launch";
    // 仅传递内部路径和目标摘要，不使用命令解释器。
    const QStringList args{QString::number(QCoreApplication::applicationPid()),
                           QDir::toNativeSeparators(QCoreApplication::applicationFilePath()),
                           QDir::toNativeSeparators(package),
                           QString::fromLatin1(asset.digest.toHex()),
                           version};
    if (!QProcess::startDetached(executable, args, staging.path()))
        return "launch";
    staging.setAutoRemove(false);
    m_installGuard = {};
    QCoreApplication::exit(0);
    return {};
#else
    return "invalid";
#endif
}

/**
 * @brief 按自动检查策略发起一次不会重复并发的 Release 请求。
 * @param force 是否强制执行。
 */
void UpdateCheckerService::checkForUpdates(bool force) {
    if (m_checking)
        return;

    ConfigService* config = ConfigService::instance();  ///< 配置服务实例。
    const qint64 now = QDateTime::currentSecsSinceEpoch();  ///< 当前 Unix 时间。
    const qint64 interval = static_cast<qint64>(config->getUpdateCheckIntervalHours()) * 3600;  ///< 更新检查间隔。
    if (!force && !config->getUpdateAutoCheck())
        return;
    if (!force && config->getUpdateLastCheckTime() > 0 && now - config->getUpdateLastCheckTime() < interval)
        return;

    config->setUpdateLastCheckTime(now);
    emit metadataChanged();
    setError(QString());
    setStatus(Status::Checking);
    setChecking(true);

    requestReleases(false, false);
}

/**
 * @brief 持久化当前版本的稍后提醒选择。
 */
void UpdateCheckerService::dismissUpdate() {
    if (!m_hasUpdate)
        return;
    ConfigService::instance()->setUpdateRemindedVersion(m_latestVersion);
    m_dismissed = true;
    setStatus(Status::Ignored);
    emit updateStateChanged();
}

/**
 * @brief 持久化忽略当前版本的选择，并清除稍后提醒标记。
 */
void UpdateCheckerService::ignoreUpdate() {
    if (m_latestVersion.isEmpty())
        return;
    ConfigService::instance()->setUpdateIgnoredVersion(m_latestVersion);
    dismissUpdate();
    ConfigService::instance()->setUpdateRemindedVersion(QString());
}

/**
 * @brief 清除当前运行实例中的提示关闭状态。
 */
void UpdateCheckerService::resetDismissed() {
    if (!m_dismissed)
        return;
    m_dismissed = false;
    setStatus(m_hasUpdate ? Status::UpdateAvailable : Status::UpToDate);
    emit updateStateChanged();
}

/**
 * @brief 保存启动自动检查开关并通知界面。
 * @param enabled 是否启用。
 */
void UpdateCheckerService::setAutoCheckEnabled(bool enabled) {
    if (autoCheckEnabled() == enabled)
        return;
    ConfigService::instance()->setUpdateAutoCheck(enabled);
    emit autoCheckEnabledChanged();
}

/**
 * @brief 从 ConfigService 读取并应用最近一次有效 Release 缓存。
 */
void UpdateCheckerService::loadCachedRelease() {
    const QJsonObject cached = ConfigService::instance()->getUpdateCachedRelease();  ///< 缓存的发布信息。
    if (!cached.isEmpty())
        applyRelease(cached, true);
}

/**
 * @brief 校验项目版本并仅去掉标签前缀，保留展示精度和构建信息。
 * @param version 版本号。
 */
QString UpdateCheckerService::normalizeVersion(const QString& version) {
    const SemanticVersion parsed = parseVersion(version);  ///< 解析后的版本。
    if (!parsed.valid)
        return QString();
    return version.startsWith('v', Qt::CaseInsensitive) ? version.mid(1) : version;
}

/**
 * @brief 判断远程版本是否严格高于当前版本。
 * @param current 当前版本号。
 * @param latest 最新版本号。
 */
bool UpdateCheckerService::isRemoteVersionNewer(const QString& current, const QString& latest) {
    const SemanticVersion currentVersion = parseVersion(current);  ///< 当前版本。
    const SemanticVersion latestVersion = parseVersion(latest);  ///< 最新版本。
    return currentVersion.valid && latestVersion.valid && currentVersion.key < latestVersion.key;
}

/**
 * @brief 校验 GitHub Release 的稳定性、版本和下载元数据。
 * @param release 发布信息 JSON 对象。
 * @param reason 失败原因。
 */
bool UpdateCheckerService::validateRelease(const QJsonObject& release, QString* reason) const {
    const QString tag = release.value(QStringLiteral("tag_name")).toString();  ///< 发布标签。
    const QString name = release.value(QStringLiteral("name")).toString();  ///< 名称。
    const QUrl url(release.value(QStringLiteral("html_url")).toString());
    if (release.value(QStringLiteral("draft")).toBool(false) ||
        release.value(QStringLiteral("prerelease")).toBool(false)) {
        if (reason)
            *reason = QStringLiteral("Release is not a stable published release");
        return false;
    }
    const auto parsed = parseVersion(tag);  ///< 同时验证标签，避免上游漏标候选版本。
    if (!parsed.valid || parsed.key[3] != Stable || name.isEmpty() || !url.isValid() ||
        url.scheme() != QStringLiteral("https")) {
        if (reason)
            *reason = QStringLiteral("Incomplete release metadata");
        return false;
    }
    if (!release.value(QStringLiteral("assets")).isArray()) {
        if (reason)
            *reason = QStringLiteral("Release assets are missing");
        return false;
    }
    return true;
}

/**
 * @brief 应用远程或缓存 Release，并同步持久化检查结果。
 * @param release 发布信息 JSON 对象。
 * @param fromCache 是否来自缓存。
 */
bool UpdateCheckerService::applyRelease(const QJsonObject& release, bool fromCache) {
    QString reason;  ///< 失败原因。
    if (!validateRelease(release, &reason)) {
        setError(reason);
        setStatus(Status::Failed);
        return false;
    }
    const QString version = normalizeVersion(release.value(QStringLiteral("tag_name")).toString());  ///< 规范化版本号。
    ConfigService* config = ConfigService::instance();  ///< 配置服务实例。
    const QString ignored = config->getUpdateIgnoredVersion();  ///< 被忽略的版本号。
    const QString reminded = config->getUpdateRemindedVersion();  ///< 已提醒的版本号。
    config->beginBatchUpdate();
    if (!fromCache) {
        config->setUpdateCachedRelease(release);
        config->setUpdateLastSuccessfulCheckTime(QDateTime::currentSecsSinceEpoch());
    }
    if (!ignored.isEmpty() && isRemoteVersionNewer(ignored, version))
        config->setUpdateIgnoredVersion(QString());
    if (!reminded.isEmpty() && isRemoteVersionNewer(reminded, version))
        config->setUpdateRemindedVersion(QString());
    config->endBatchUpdate();

    applyUpdateInfo(version,
                    release.value(QStringLiteral("name")).toString(),
                    release.value(QStringLiteral("html_url")).toString(),
                    chooseAsset(release));
    setError(QString());
    setStatus(m_hasUpdate ? (m_dismissed ? Status::Ignored : Status::UpdateAvailable) : Status::UpToDate);
    emit metadataChanged();
    return true;
}

/**
 * @brief 更新检查中标志并发出对应通知。
 * @param checking 是否正在检查。
 */
void UpdateCheckerService::setChecking(bool checking) {
    if (m_checking == checking)
        return;
    m_checking = checking;
    emit checkingChanged();
}

/**
 * @brief 更新状态枚举并通知 QML。
 * @param status 状态值。
 */
void UpdateCheckerService::setStatus(Status status) {
    if (m_status == status)
        return;
    m_status = status;
    emit statusChanged();
}

/**
 * @brief 将 Release 元数据映射到公开属性和用户提醒策略。
 * @param version 版本号。
 * @param name 名称。
 * @param url 资源 URL。
 * @param asset 发布资产 JSON 对象。
 */
void UpdateCheckerService::applyUpdateInfo(const QString& version,
                                           const QString& name,
                                           const QString& url,
                                           const QString& asset) {
    const QString ignoredVersion = ConfigService::instance()->getUpdateIgnoredVersion();  ///< 被忽略的版本号。
    const QString remindedVersion = ConfigService::instance()->getUpdateRemindedVersion();  ///< 被提醒的版本号。
    const bool oldState = m_hasUpdate;  ///< 旧的更新状态。
    const QString oldVersion = m_latestVersion;  ///< 旧的最新版本号。
    const bool oldDismissed = m_dismissed;  ///< 旧的忽略状态。
    m_latestVersion = version;
    m_releaseName = name;
    m_releaseUrl = url;
    m_assetUrl = asset;
    m_hasUpdate = isRemoteVersionNewer(currentVersion(), version);
    m_dismissed = m_hasUpdate && ((!ignoredVersion.isEmpty() && sameVersion(ignoredVersion, version)) ||
                                  (!remindedVersion.isEmpty() && sameVersion(remindedVersion, version)));
    if (oldState != m_hasUpdate || oldVersion != m_latestVersion || oldDismissed != m_dismissed)
        emit updateStateChanged();
}

/**
 * @brief 保存诊断信息并触发状态刷新。
 * @param error 错误信息。
 */
void UpdateCheckerService::setError(const QString& error) {
    if (m_error == error)
        return;
    m_error = error;
    emit updateStateChanged();
}

}  // namespace EasyKiConverter
