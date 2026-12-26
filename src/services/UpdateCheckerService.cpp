#include "UpdateCheckerService.h"

#include "ConfigService.h"
#include "InstallStrategy.h"
#include "core/network/INetworkClient.h"
#include "core/network/NetworkClient.h"
#include "core/update/ManifestTrust.h"
#ifdef Q_OS_MACOS
#    include "update/MacInstallStrategy.h"
#endif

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

#include <algorithm>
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
 * @param sawLatest 输出页面是否含官方 Latest 徽标，可为空。
 */
QJsonArray publicReleases(const QByteArray& html, bool* sawLatest = nullptr) {
    // 固定仓库、标签与标题链接必须完全对应，结构变化时不猜测版本。
    static const auto header = QRegularExpression(
        QStringLiteral(R"rx(<section\s+id="release-([vV]?[0-9.]{3,20})"[^>]{0,512}>.{0,2048}?)rx"
                       R"rx(<a href="/EasyKiconverter/EasyKiConverter/releases/tag/\1"[^>]*>[^<]*</a></span>\s*)rx"
                       R"rx(<span>\s*(.*?)<div\s)rx"),
        QRegularExpression::DotMatchesEverythingOption);
    const QString page = QString::fromUtf8(html);  ///< 仅处理网络层已限制大小的响应。
    auto matches = header.globalMatch(page);  ///< 按页面顺序扫描发布标题。
    QJsonArray records;  ///< 备用结果只含发布页，不提供资产下载授权。
    if (sawLatest)
        *sawLatest = false;  ///< 默认页面未出现官方最新标记。
    while (matches.hasNext()) {
        const auto match = matches.next();  ///< 当前标题区域。
        const auto tag = match.captured(1);  ///< 由固定格式提取的版本标签。
        const auto parsed = parseVersion(tag);  ///< 复用版本合法性及范围检查。
        if (!parsed.valid || parsed.key[3] != Stable)
            continue;
        const auto badge = match.captured(2).trimmed();  ///< 空标记代表普通历史正式版。
        // 只认官方最新版本徽标本身，不将其直接等同于语义最高版本。
        const bool latest =
            badge.startsWith(QStringLiteral("<a href=\"/EasyKiconverter/EasyKiConverter/releases/latest\"")) &&
            badge.endsWith(QStringLiteral(">Latest</span></a>"));
        if (!badge.isEmpty() && !latest)
            continue;
        if (latest && sawLatest)
            *sawLatest = true;
        records.append(
            QJsonObject{{"tag_name", tag},
                        {"name", "EasyKiConverter " + UpdateCheckerService::normalizeVersion(tag)},
                        {"draft", false},
                        {"prerelease", false},
                        {"assets", QJsonArray()},
                        {"html_url", "https://github.com/EasyKiconverter/EasyKiConverter/releases/tag/" + tag}});
    }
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
    initializeUpdates();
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
    initializeUpdates();
}

/**
 * @brief 释放正在进行的请求，避免服务销毁后继续回调。
 */
UpdateCheckerService::~UpdateCheckerService() {
    if (m_historyRequest && m_historyRequest != m_activeRequest) {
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
    return ConfigService::instance()->getUpdateLastCheckTime(m_channel);
}

/**
 * @brief 读取最近一次成功检查时间。
 */
qint64 UpdateCheckerService::lastSuccessfulCheckTime() const {
    return ConfigService::instance()->getUpdateLastSuccessfulCheckTime(m_channel);
}

/**
 * @brief 查询最近发布的正式版本，仅提供用户主动打开的浏览器链接。
 */
void UpdateCheckerService::loadRecentVersions() {
    if (m_historyStatus == "loading" || m_download.active() || m_session.locked() || m_session.waiting())
        return;
    m_historyStatus = QStringLiteral("loading");
    m_recentVersions.clear();
    m_packages.clear();
    m_manualPackages.clear();
    m_verified.clear();
    m_queue.clear();
    requestReleases(true, false);
    emit historyChanged();
}

/**
 * @brief 构造两个入口共用的请求，匿名接口限流后短暂改用公开页面，列表失败可回退 latest 端点。
 * @param history 是否读取历史列表。
 * @param fallback 本轮是否已从接口切换到公开页面。
 * @param latestFallback 是否改用 /releases/latest 单条端点。
 */
void UpdateCheckerService::requestReleases(bool history, bool fallback, bool latestFallback) {
    // 限流冷却期内稳定通道改用公开页面；latest 回退请求不被冷却期劫持。
    const bool web = !latestFallback && m_channel == "stable" &&
                     (fallback || (m_limitTimer.isValid() && m_limitTimer.elapsed() < 60000));  ///< 限流冷却期。
    // 固定地址，不接受服务端下发的查询端点。
    const QUrl url(
        web              ? QStringLiteral("https://github.com/EasyKiconverter/EasyKiConverter/releases")
        : latestFallback ? QString::fromLatin1(RELEASES_URL)
        : m_channel == "nightly"
            ? QStringLiteral("https://api.github.com/repos/EasyKiconverter/EasyKiConverter/releases/tags/nightly")
            : QStringLiteral("https://api.github.com/repos/EasyKiconverter/EasyKiConverter/releases?per_page=30"));
    // 使用相同的超时、调度和域名限制。
    const auto policy =
        RetryPolicy::fromProfile(RequestProfiles::updateCheck(), ConfigService::instance()->getWeakNetworkSupport());
    auto*& pending = history ? m_historyRequest : m_activeRequest;  ///< 两个查询各自维护请求。
    auto*& sibling = history ? m_activeRequest : m_historyRequest;  ///< 另一条流水线的在途查询。
    // 相同接口的在途查询共享同一次响应，避免通道切换时历史与最新查询重复出网。
    if (sibling && sibling->url() == url) {
        pending = sibling;
        return;
    }
    pending = m_networkClient->getAsync(url, ResourceType::UpdateCheck, policy);
    connect(pending,
            &AsyncNetworkRequest::finished,
            this,
            [this, request = pending, web, latestFallback](const NetworkResult& result) {
                // 先解绑两个旧引用，避免回退请求被原响应的第二个回调误清理。
                const bool latest = request == m_activeRequest;  ///< 此次响应需要计算最新目标。
                const bool history = request == m_historyRequest;  ///< 此次响应需要校验历史制品。
                if (latest)
                    m_activeRequest = nullptr;
                if (history)
                    m_historyRequest = nullptr;
                request->deleteLater();
                // 历史批次可能同步完成，必须先登记自动下载意图。
                if (latest)
                    finishReleases(false, web, latestFallback, result);
                if (history)
                    finishReleases(true, web, latestFallback, result);
            });
}

/**
 * @brief 消费发布查询结果并驱动各流水线的重试与展示更新，支持共享在途请求。
 * @param history 是否为历史列表流水线。
 * @param web 本次是否来自限流后的公开页面。
 * @param latestFallback 本次是否为 /releases/latest 单条端点。
 * @param result 网络结果。
 */
void UpdateCheckerService::finishReleases(bool history, bool web, bool latestFallback, const NetworkResult& result) {
    if (m_channel == "stable" && !web && !result.wasCancelled && !result.success && isLimited(result)) {
        m_limitTimer.start();
        m_limitError = result.error.isEmpty() ? QStringLiteral("GitHub API rate limited") : result.error;
        requestReleases(history, true);
        return;
    }
    // 列表接口失败且未限流时，稳定通道自动检查回退 /releases/latest 单条数据源。
    if (!history && m_channel == "stable" && !web && !latestFallback && !result.wasCancelled && !result.success) {
        requestReleases(false, false, true);
        return;
    }

    QJsonDocument document;  ///< 统一两种数据源，异常页面不作为空列表或最新版本。
    if (result.success) {
        if (web) {
            bool sawLatest = false;  ///< 页面是否出现官方 Latest 徽标，仅作结构可信证明。
            const auto releases = publicReleases(result.data, &sawLatest);  ///< 只用可信仓库的发布标题。
            // 自动检查仍要求官方 Latest 徽标证明页面结构，再在全部候选中取语义最高。
            if (!releases.isEmpty() && (history || sawLatest))
                document = QJsonDocument(releases);
        } else {
            document = QJsonDocument::fromJson(result.data);
            if (history && m_channel == "nightly" && document.isObject())
                document = QJsonDocument(QJsonArray{document.object()});
        }
    }
    if (history) {
        applyHistory(document, web);
        return;
    }
    if (document.isArray()) {
        const auto selected = selectHighestRelease(document.array());  ///< 从同一批记录中选择目标通道最高版本。
        document = selected.isEmpty() ? QJsonDocument() : QJsonDocument(selected);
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
    // 回退成功即恢复正常状态；限流事实由 m_limitError 与历史行的 rateLimited 原因保留。
    m_rateLimited = false;
    auto release = document.object();  ///< 同一版本的缓存可能含有网页未提供的完整资产。
    if (web) {
        const auto cached =
            ConfigService::instance()->getUpdateCachedRelease(m_channel);  ///< 同通道同标签的已校验缓存。
        if (cached["tag_name"] == release["tag_name"] && cached["html_url"] == release["html_url"] &&
            validateRelease(cached, nullptr))
            release = cached;
    }
    if (applyRelease(release, false) && m_autoDownload && m_hasUpdate && !m_dismissed && !m_download.active() &&
        !m_session.locked() && !m_session.waiting()) {
        m_automatic = true;
        if (m_historyStatus != "loading")
            loadRecentVersions();
    }
}

/**
 * @brief 初始化用户偏好，自动安装只适用于可信的常规升级。
 */
void UpdateCheckerService::initializeUpdates() {
    const auto preferences = ConfigService::instance()->updatePreferences();  ///< 未设置时保持原有默认行为。
    const auto channel = preferences["channel"].toString();  ///< 只允许明确通道。
    if (channel == "beta" || channel == "nightly")
        m_channel = channel;
    m_autoDownload = preferences["autoDownload"].toBool();
    m_installOnExit = preferences["installOnExit"].toBool();
    connect(&m_download, &UpdateDownloadService::changed, this, [this]() {
        if (m_download.state() == "downloading")
            m_freshTransfer = true;
        if (m_download.active())
            return;
        const bool fresh = m_freshTransfer;  ///< 恢复记录或手动复核不得再次触发已取消预约。
        m_freshTransfer = false;
        if (!fresh || m_download.state() != "complete" || !m_installOnExit || !canAutoInstall() ||
            m_session.waiting() || m_session.locked())
            return;
        const auto version = m_download.version();  ///< 不为手动降级、重装或跨通道切换自动授权。
        const auto candidate = m_verified.value(version);  ///< 需要当前批次存在且完整签名。
        if (version == m_latestVersion && m_host.channel == m_channel &&
            isRemoteVersionNewer(currentVersion(), version) &&
            candidate.meetsFloor(ConfigService::instance()->updatePreferences()))
            m_session.schedule(candidate, "exit", false);
    });
    loadCachedRelease();
}

/**
 * @brief 仅保存检查与调度偏好。
 */
void UpdateCheckerService::persistPreferences() {
    auto* config = ConfigService::instance();  ///< 保留既有检查间隔及忽略记录。
    auto prefs = config->updatePreferences();  ///< 不接受任何可执行路径或信任开关。
    prefs["channel"] = m_channel;
    prefs["autoDownload"] = m_autoDownload;
    prefs["installOnExit"] = m_installOnExit;
    config->setUpdatePreferences(prefs);
    emit preferencesChanged();
}

/**
 * @brief 查询当前通道是否具备编译时信任锚。
 */
bool UpdateCheckerService::trustedChannel() const {
    return UpdateTrust::configured(m_channel.toStdString());
}

/**
 * @brief 同时要求系统策略可用和发布凭据齐全。
 */
bool UpdateCheckerService::canAutoInstall() const {
    return trustedChannel() && (m_host.platform != "windows" || UpdateTrust::publisherConfigured()) &&
           static_cast<bool>(InstallStrategy::create(m_host.type));
}

/**
 * @brief 记录自动下载开关。
 */
void UpdateCheckerService::setAutoDownload(bool enabled) {
    m_autoDownload = enabled;
    persistPreferences();
}

/**
 * @brief 撤销退出安装时取消待执行预约。
 */
void UpdateCheckerService::setInstallOnExit(bool enabled) {
    m_installOnExit = enabled;
    if (!enabled && m_session.waiting())
        m_session.cancel();
    persistPreferences();
}

/**
 * @brief 清除上一通道的展示与授权，重新查询。
 */
void UpdateCheckerService::setChannel(const QString& channel) {
    if (m_checking || m_historyStatus == "loading" || m_download.active() || m_session.locked() ||
        m_session.waiting() || channel == m_channel ||
        (channel != "stable" && channel != "beta" && channel != "nightly"))
        return;
    m_channel = channel;
    m_limitTimer.invalidate();
    m_automatic = false;
    m_recentVersions.clear();
    m_packages.clear();
    m_manualPackages.clear();
    m_verified.clear();
    m_historyStatus = "idle";
    m_latestVersion.clear();
    m_releaseName.clear();
    m_releaseUrl.clear();
    m_assetUrl.clear();
    m_hasUpdate = false;
    m_dismissed = false;
    setError({});
    setStatus(Status::NotChecked);
    m_session.checked(UpdateSession::Phase::Idle);
    persistPreferences();
    emit historyChanged();
    emit updateStateChanged();
    emit metadataChanged();
    loadCachedRelease();
    loadRecentVersions();
    // 切换通道后主动刷新最新版本；与手动刷新共用 in-flight 去重，避免重复请求。
    checkForUpdates(true);
}

/**
 * @brief 夜间版仅选择事务中已提交的构建，禁止混入待发布资产。
 */
QString UpdateCheckerService::versionFor(const QJsonObject& release) const {
    if (m_channel != "nightly")
        return normalizeVersion(release["tag_name"].toString());
    if (release["tag_name"] != "nightly")
        return {};
    const auto body = release["body"].toString().trimmed();  ///< 仅解析官方固定格式。
    const QString marker = "<!-- easyki-nightly-v2 ";  ///< 标记与发布脚本一致。
    const auto pos = body.lastIndexOf(marker);  ///< 只允许末尾状态块。
    if (pos < 0 || !body.endsWith(" -->"))
        return {};
    const auto raw = body.mid(pos + marker.size(), body.size() - pos - marker.size() - 4);  ///< 受控状态对象。
    const auto state = QJsonDocument::fromJson(raw.toUtf8()).object();  ///< 拒绝半完成事务。
    if (!state["pending"].isNull())
        return {};
    const auto build = state["current"].toObject()["build"].toObject();  ///< 必须包含当前提交和完整构建号。
    const auto sha = build["sha"].toString();  ///< 提交必须与版本尾缀对应。
    const auto version = normalizeVersion(build["version"].toString());  ///< 时间和序列参与比较。
    if (sha.size() != 40 || !version.endsWith("+git." + sha.left(12)))
        return {};
    return version;
}

/**
 * @brief 从候选发布数组中选出语义版本最高的有效记录。
 * @param releases 候选发布数组。
 * @return 语义版本最高的有效记录，无有效候选时返回空对象。
 */
QJsonObject UpdateCheckerService::selectHighestRelease(const QJsonArray& releases) const {
    QJsonObject selected;  ///< 当前语义版本最高的有效候选。
    for (const auto& item : releases) {
        const auto candidate = item.toObject();  ///< 拒绝非目标通道及草稿。
        if (!validateRelease(candidate, nullptr))
            continue;
        if (selected.isEmpty() || isRemoteVersionNewer(versionFor(selected), versionFor(candidate)))
            selected = candidate;
    }
    return selected;
}

/**
 * @brief 选择历史记录时通过官方标签、制品名称和签名串联所有证据。
 */
void UpdateCheckerService::applyHistory(const QJsonDocument& document, bool web) {
    if (!document.isArray()) {
        m_historyStatus = "failed";
        m_automatic = false;
        emit historyChanged();
        return;
    }
    QSet<QString> seen;  ///< 不重复展示同一规范化版本。
    const auto current = currentVersion();  ///< 用于决定风险提示。
    const auto items = document.array();  ///< 接口或公开页给出的候选全集。
    QList<QJsonObject> accepted;  ///< 通过通道与元数据校验的唯一版本，待按语义排序。
    for (const auto& item : items) {
        const auto release = item.toObject();  ///< 当前候选记录。
        if (!validateRelease(release, nullptr))
            continue;
        const auto version = versionFor(release);  ///< 版本与通道已校验。
        if (seen.contains(version))
            continue;
        seen.insert(version);
        accepted.append(release);
    }
    // 按语义全序降序取前 5，保证语义最高必入选，不被日期序第 6 位之后挤出。
    std::sort(accepted.begin(), accepted.end(), [this](const QJsonObject& left, const QJsonObject& right) {
        return isRemoteVersionNewer(versionFor(right), versionFor(left));  ///< left 更新时排在前面。
    });
    for (const auto& release : accepted) {
        const auto tag = release["tag_name"].toString();  ///< 官方标签。
        const auto version = versionFor(release);  ///< 版本与通道已校验。
        UpdateCandidate candidate;  ///< 验签前没有安装权限。
        candidate.host = m_host;
        candidate.channel = m_channel;
        candidate.tag = tag;
        candidate.version = version;
        QString reason;  ///< 不提供未经证实的直接下载按钮。
        if (web)
            reason = "rateLimited";
        else if (m_host.type.isEmpty())
            reason = "identity";
        else if (m_host.type == "msix")
            reason = "platform";
        else if (!trustedChannel()) {
            if (UpdateTrust::allowsManualDownload(m_channel.toStdString()))
                candidate.asset = candidate.manualAsset(release);
            if (candidate.asset.validFor(version)) {
                m_manualPackages.insert(version, candidate.asset);
                reason = "downloadOnly";
            } else
                reason = "trust";
        } else if (!candidate.match(release["assets"].toArray()))
            reason = "unmatched";
        else
            m_queue.append(candidate);
        const auto notes = release["body"]
                               .toString()
                               .section("<!-- easyki-nightly-v2", 0, 0)
                               .trimmed()
                               .left(8192);  ///< 仅按纯文本显示。
        m_recentVersions.append(
            QVariantMap{{"version", version},
                        {"downloadReason", reason},
                        {"notes", notes},
                        {"published", release["published_at"].toString().left(10)},
                        {"downloadOnly", reason == "downloadOnly"},
                        {"size", reason == "downloadOnly" ? candidate.asset.size : 0},
                        {"assetUrl", QString()},
                        {"fileName", reason == "downloadOnly" ? candidate.asset.url.fileName() : QString()},
                        {"releaseUrl", release["html_url"].toString()},
                        {"older", isRemoteVersionNewer(version, current)},
                        {"current", version == current},
                        {"channelChange", m_host.channel != m_channel}});
        if (m_recentVersions.size() == 5)
            break;
    }
    verifyNext();
}

/**
 * @brief 串行获取清单，避免重复占用连接。
 */
void UpdateCheckerService::verifyNext() {
    if (m_queue.isEmpty())
        return finishHistory();
    const auto target = m_queue.takeFirst();  ///< 串行限制并发量，避免连续刷新放大匿名请求。
    m_catalog.fetch(target, [this, target](const UpdateCandidate& candidate) {
        for (auto& value : m_recentVersions) {
            auto row = value.toMap();  ///< 仅将展示字段传给 QML。
            if (row["version"].toString() != target.version)
                continue;
            if (candidate.sequence > 0) {
                m_packages.insert(candidate.version, candidate.asset);
                m_verified.insert(candidate.version, candidate);
                row["canInstall"] = canAutoInstall();
                row["size"] = candidate.asset.size;
                row["fileName"] = candidate.asset.url.fileName();
                row["assetUrl"] = candidate.asset.url.toString();
            } else
                row["downloadReason"] = "trust";
            value = row;
            break;
        }
        verifyNext();
    });
}

/**
 * @brief 防止自动任务被旧维护分支的新发布序号替换。
 */
bool UpdateCandidate::meetsFloor(const QJsonObject& prefs) const {
    const auto floor = prefs["sequence-" + channel].toInteger();  ///< 同一目标不能接受旧签名。
    return sequence > 0 && sequence >= floor &&
           (channel == "nightly" || (!version.isEmpty() && prefs["floorVersion-" + channel].toString() == version));
}

/**
 * @brief 正式和预览通道以最高语义版本为准，同一版本再比较序列。夜间版使用流水线序列。
 */
void UpdateCheckerService::advanceFloor(QJsonObject& prefs,
                                        const QString& channel,
                                        const QHash<QString, UpdateCandidate>& verified) {
    const auto key = "sequence-" + channel;  ///< 通道独立的防回放记录。
    const auto versionKey = "floorVersion-" + channel;  ///< 标明序列所属版本。
    const auto previous = prefs[key].toInteger();  ///< 旧版只记录序列。
    auto highest = previous;  ///< 在相同版本内单调增长。
    auto version = prefs[versionKey].toString();  ///< 只比较已验证的目标版本。
    bool bound = !version.isEmpty() || previous == 0;  ///< 旧记录需有同批签名证明达到原下限。
    for (const auto& item : verified) {
        if (item.channel != channel || item.sequence <= 0 || normalizeVersion(item.version).isEmpty())
            continue;
        if (channel == "nightly") {
            highest = qMax(highest, item.sequence);
            continue;
        }
        bound = bound || item.sequence == previous;
        if (version.isEmpty() || isRemoteVersionNewer(version, item.version)) {
            version = item.version;
            highest = item.sequence;
        } else if (version == item.version)
            highest = qMax(highest, item.sequence);
    }
    if (channel == "nightly" && highest > previous)
        prefs[key] = highest;
    else if (channel != "nightly" && (bound || highest >= previous) && !version.isEmpty()) {
        prefs[versionKey] = version;
        prefs[key] = highest;
    }
}

/**
 * @brief 完成全批认证后选择可信且没有回退的更新，并对账已有下载记录。
 */
void UpdateCheckerService::finishHistory() {
    auto* config = ConfigService::instance();  ///< 通道之间独立保存已接受序列。
    auto prefs = config->updatePreferences();  ///< 普通偏好不能替代验签。
    advanceFloor(prefs, m_channel, m_verified);
    if (prefs != config->updatePreferences())
        config->setUpdatePreferences(prefs);
    const bool automatic = m_automatic && m_autoDownload && m_hasUpdate && !m_dismissed &&
                           m_channel == m_host.channel && m_verified.contains(m_latestVersion) &&
                           m_verified.value(m_latestVersion).meetsFloor(prefs) &&
                           isRemoteVersionNewer(currentVersion(), m_latestVersion);  ///< 不自动跨通道、重装或降级。
    m_automatic = false;
    m_historyStatus = m_recentVersions.isEmpty() ? "empty" : "ready";
    const auto version = m_download.version();  ///< 当前下载记录的目标版本。
    const auto& downloaded = m_download.downloadedAsset();  ///< 当前下载记录的制品身份。
    const auto candidate = m_verified.constFind(version);  ///< 本次刷新后的同版本候选。
    // 版本串相同但 URL、SHA-256 或大小不一致即视为同版本重新发布。
    const bool stale =
        (candidate != m_verified.constEnd() && !candidate->matchesDownload(version, downloaded)) ||
        (m_manualPackages.contains(version) && !m_manualPackages.value(version).sameArtifact(downloaded));
    if (stale)
        m_download.invalidate();
    const auto latest = m_verified.constFind(m_latestVersion);  ///< 自动下载所需的最新候选。
    // 最新制品已完整交付时才不需要重新触发自动下载。
    const bool latestReady = m_download.state() == "complete" && m_download.version() == m_latestVersion &&
                             latest != m_verified.constEnd() && latest->matchesDownload(m_latestVersion, downloaded);
    if (automatic && !latestReady)
        downloadVersion(m_latestVersion);
    else if (!stale && m_download.state() == "complete")
        m_download.revalidate();
    else if (!stale && !m_packages.isEmpty())
        m_download.restore(m_packages);
    emit historyChanged();
}

/**
 * @brief 普通发布只能手动保存，既不接受外部 URL 也不进入已验签候选列表。
 */
void UpdateCheckerService::downloadOnly(const QString& version) {
    if (m_historyStatus == "ready" && !m_checking && !m_session.locked() && !m_session.waiting() &&
        !m_download.active() && UpdateTrust::allowsManualDownload(m_channel.toStdString()) &&
        m_manualPackages.contains(version) && m_manualPackages.value(version).validFor(version))
        m_download.start(version, m_manualPackages.value(version));
}

/**
 * @brief 重新验证目标仍在有效期内再下载。
 */
void UpdateCheckerService::downloadVersion(const QString& version) {
    if (!m_session.locked() && !m_session.waiting() && !m_download.active() && m_verified.contains(version) &&
        m_verified.value(version).valid(0))
        m_download.start(version, m_packages.value(version));
}

/**
 * @brief 将当前确认目标交给安装协调器。
 */
QString UpdateCheckerService::installVersion(const QString& version) {
    return scheduleInstall(version, "now");
}

/**
 * @brief 限制调度请求只能引用当前批次的验证结果。
 */
QString UpdateCheckerService::scheduleInstall(const QString& version, const QString& when) {
    if (!canAutoInstall() || !m_verified.contains(version) || m_historyStatus != "ready")
        return "invalid";
    return m_session.schedule(m_verified.value(version), when, true);
}

/**
 * @brief 仅委托已识别平台的系统入口。
 */
bool UpdateCheckerService::openSystemUpdate() {
#ifdef Q_OS_MACOS
    // 系统更新入口不允许把用户选择的历史版变成一次未经确认的自动降级。
    const auto target = m_verified.value(m_latestVersion);  ///< 需要独立签名和最新通道序列。
    return m_hasUpdate && m_channel == "stable" && m_host.channel == "stable" &&
           target.meetsFloor(ConfigService::instance()->updatePreferences()) && openMacUpdate(target, &m_session);
#else
    return m_session.mayExit() && InstallStrategy::openSystemUpdate();
#endif
}

/**
 * @brief 按自动检查策略发起一次不会重复并发的 Release 请求。
 * @param force 是否强制执行。
 */
void UpdateCheckerService::checkForUpdates(bool force) {
    if (m_checking || m_session.locked())
        return;

    ConfigService* config = ConfigService::instance();  ///< 配置服务实例。
    const qint64 now = QDateTime::currentSecsSinceEpoch();  ///< 当前 Unix 时间。
    const qint64 interval = static_cast<qint64>(config->getUpdateCheckIntervalHours()) * 3600;  ///< 更新检查间隔。
    if (!force && !config->getUpdateAutoCheck())
        return;
    if (!force && config->getUpdateLastCheckTime(m_channel) > 0 &&
        now - config->getUpdateLastCheckTime(m_channel) < interval)
        return;

    config->setUpdateLastCheckTime(m_channel, now);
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
    ConfigService::instance()->setUpdateRemindedVersion(m_channel, m_latestVersion);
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
    ConfigService::instance()->setUpdateIgnoredVersion(m_channel, m_latestVersion);
    dismissUpdate();
    ConfigService::instance()->setUpdateRemindedVersion(m_channel, QString());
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
    const QJsonObject cached =
        ConfigService::instance()->getUpdateCachedRelease(m_channel);  ///< 当前通道缓存的发布信息。
    if (!cached.isEmpty() && validateRelease(cached, nullptr))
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
    if (!release["draft"].isBool() || release["draft"].toBool() || !release["prerelease"].isBool() ||
        release["prerelease"].toBool() != (m_channel != "stable")) {
        if (reason)
            *reason = QStringLiteral("Release does not match the selected channel");
        return false;
    }
    const auto parsed = parseVersion(versionFor(release));  ///< 标签格式与通道必须同时匹配。
    const bool matches = m_channel == "stable" ? parsed.key[3] == Stable
                         : m_channel == "beta" ? (parsed.key[3] == Candidate || parsed.key[3] == LegacyBeta)
                                               : parsed.key[3] == Development;
    if (!parsed.valid || !matches || name.isEmpty() || !url.isValid() ||
        release["html_url"].toString() != "https://github.com/EasyKiconverter/EasyKiConverter/releases/tag/" + tag) {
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
    const QString version = versionFor(release);  ///< 规范化版本号。
    ConfigService* config = ConfigService::instance();  ///< 配置服务实例。
    const QString ignored = config->getUpdateIgnoredVersion(m_channel);  ///< 当前通道被忽略的版本号。
    const QString reminded = config->getUpdateRemindedVersion(m_channel);  ///< 当前通道已提醒的版本号。
    config->beginBatchUpdate();
    if (!fromCache) {
        config->setUpdateCachedRelease(m_channel, release);
        config->setUpdateLastSuccessfulCheckTime(m_channel, QDateTime::currentSecsSinceEpoch());
    }
    if (!ignored.isEmpty() && isRemoteVersionNewer(ignored, version))
        config->setUpdateIgnoredVersion(m_channel, QString());
    if (!reminded.isEmpty() && isRemoteVersionNewer(reminded, version))
        config->setUpdateRemindedVersion(m_channel, QString());
    config->endBatchUpdate();

    applyUpdateInfo(version,
                    release.value(QStringLiteral("name")).toString(),
                    release.value(QStringLiteral("html_url")).toString(),
                    QString());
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
    using Phase = UpdateSession::Phase;
    if (status == Status::Checking)
        m_session.checked(Phase::Checking);
    else if (status == Status::UpToDate)
        m_session.checked(Phase::UpToDate);
    else if (status == Status::UpdateAvailable || status == Status::Ignored)
        m_session.checked(Phase::Available);
    else if (status == Status::Failed)
        m_session.checked(Phase::Failed);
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
    const QString ignoredVersion =
        ConfigService::instance()->getUpdateIgnoredVersion(m_channel);  ///< 当前通道被忽略的版本号。
    const QString remindedVersion =
        ConfigService::instance()->getUpdateRemindedVersion(m_channel);  ///< 当前通道被提醒的版本号。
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
