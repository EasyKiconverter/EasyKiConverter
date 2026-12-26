/**
 * @file UpdateCatalog.cpp
 * @brief 获取和校验仓库发布的签名元数据。
 */
#include "UpdateCatalog.h"

#include "core/network/INetworkClient.h"
#include "core/network/NetworkClient.h"
#include "core/update/ManifestTrust.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QSet>
#include <QSysInfo>
#ifdef Q_OS_WIN
#    include <windows.h>
#elif defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
#    include "update/LinuxInstallStrategy.h"
#endif

namespace EasyKiConverter {
/**
 * @brief 识别当前分发类型，打包身份优先于本地文件。
 */
UpdateDistribution UpdateDistribution::local() {
    UpdateDistribution host;  ///< 未识别的分发类型只提供手动入口。
    host.architecture = QSysInfo::buildCpuArchitecture();
    const auto version = QCoreApplication::applicationVersion();  ///< 编译生成的展示版本。
    host.channel = version.contains("-dev.") ? "nightly" : version.contains('-') ? "beta" : "stable";
#ifdef Q_OS_WIN
    host.platform = "windows";
    UINT32 count = 0;  ///< 查询系统打包身份优先于分发标记。
    using GetPackage = LONG(WINAPI*)(UINT32*, PWSTR);
    const auto identity = reinterpret_cast<GetPackage>(GetProcAddress(
        GetModuleHandleW(L"kernel32.dll"), "GetCurrentPackageFullName"));  ///< 兼容不提供打包接口的系统。
    if (identity && identity(&count, nullptr) == ERROR_INSUFFICIENT_BUFFER) {
        host.type = "msix";
        return host;
    }
    QFile marker(QCoreApplication::applicationDirPath() + "/distribution.json");  ///< 分发文件只用于识别，不提供授权。
    if (!marker.open(QIODevice::ReadOnly) || marker.size() > 4096)
        return host;
    const auto object = QJsonDocument::fromJson(marker.read(4097)).object();  ///< 有界读取身份信息。
    const auto type = object["distribution"].toString();  ///< 只允许已实现策略。
    const auto channel = object["channel"].toString();  ///< 兼容旧候选版标记。
    if (object["schemaVersion"].toInt() == 1 && object["applicationId"] == "EasyKiConverter" &&
        object["platform"] == host.platform && object["architecture"] == host.architecture && !version.isEmpty() &&
        object["version"] == version && (channel == host.channel || (channel == "preview" && host.channel == "beta")) &&
        (type == "portable" || (host.channel == "stable" && (type == "installer" || type == "msix"))))
        host.type = type;
#elif defined(Q_OS_MACOS)
    host.platform = "macos";
    if (QCoreApplication::applicationDirPath().endsWith(".app/Contents/MacOS"))
        host.type = "dmg";
#elif defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
    host.platform = "linux";
    host.type = linuxDistribution();
#endif
    return host;
}

/**
 * @brief 从固定仓库及目标标签生成下载链接。
 */
QUrl UpdateCandidate::url(const QString& name) const {
    return QUrl::fromEncoded("https://github.com/EasyKiconverter/EasyKiConverter/releases/download/" +
                                 QUrl::toPercentEncoding(tag) + "/" + QUrl::toPercentEncoding(name),
                             QUrl::StrictMode);
}

/**
 * @brief 无签名包只接受 GitHub 提供的完整摘要和固定仓库地址，禁止退回损坏的签名发布。
 */
UpdateAsset UpdateCandidate::manualAsset(const QJsonObject& release) const {
    if (host.type.isEmpty() || host.type == "msix" || release["tag_name"].toString() != tag ||
        release["draft"] != false || !release["assets"].isArray())
        return {};
    const auto name =
        QString::fromStdString(UpdateTrust::packageName(channel.toStdString(),
                                                        version.toStdString(),
                                                        host.platform.toStdString(),
                                                        host.architecture.toStdString(),
                                                        host.type.toStdString()));  ///< 与发布工具共享的文件名约束。
    if (name.isEmpty())
        return {};
    const auto metadata = "update-" + version + ".json";  ///< 即使缺少另一半也禁止普通下载。
    const auto assets = release["assets"].toArray();  ///< 只允许上传完成的制品。
    for (const auto& entry : assets) {
        const auto item = entry.toObject();  ///< 禁止将未完成的发布作为候选。
        const auto file = item["name"].toString();  ///< 要求明确文件名。
        if (file == metadata || file == metadata + ".sig" || (file == name && item["state"] != "uploaded"))
            return {};
    }
    const auto result =
        UpdateAsset::fromRelease(release, url(name).toString(QUrl::FullyEncoded));  ///< 拒绝重复或错误地址。
    return result.validFor(version) ? result : UpdateAsset{};
}

/**
 * @brief 拒绝同名或缺少任一认证资源的制品。
 */
bool UpdateCandidate::match(const QJsonArray& assets) {
    const auto name =
        QString::fromStdString(UpdateTrust::packageName(channel.toStdString(),
                                                        version.toStdString(),
                                                        host.platform.toStdString(),
                                                        host.architecture.toStdString(),
                                                        host.type.toStdString()));  ///< 与发布工具共享的文件名约束。
    if (name.isEmpty() || (channel == "nightly" ? tag != "nightly" : (tag != "v" + version && tag != "V" + version)))
        return false;
    const auto metadata = "update-" + version + ".json";  ///< 版本化元数据，不能混用其他构建。
    QSet<QString> seen;  ///< 重复目标即拒绝。
    for (const auto& entry : assets) {
        const auto item = entry.toObject();  ///< 官方接口中的单个资源。
        const auto file = item["name"].toString();  ///< 区分大小写。
        if (file != name && file != metadata && file != metadata + ".sig")
            continue;
        const auto bytes = item["size"].toInteger();  ///< 先检查声明大小，再限制实际响应。
        if (seen.contains(file) || item["state"] != "uploaded" || bytes <= 0 ||
            item["browser_download_url"].toString().toUtf8() != url(file).toEncoded() ||
            (file == name ? bytes > 1073741824 : (file == metadata ? bytes > 65536 : bytes != 88)))
            return false;
        seen.insert(file);
        if (file == name) {
            asset.url = url(file);
            asset.size = bytes;
        }
    }
    return seen.size() == 3;
}

/**
 * @brief 统一比较目标版本、更新通道、架构、分发类型与制品地址、SHA-256 和大小。
 * @param version 目标展示版本。
 * @param asset 待核对的本地制品身份。
 */
bool UpdateCandidate::matchesDownload(const QString& version, const UpdateAsset& asset) const {
    const auto name =
        QString::fromStdString(UpdateTrust::packageName(channel.toStdString(),
                                                        version.toStdString(),
                                                        host.platform.toStdString(),
                                                        host.architecture.toStdString(),
                                                        host.type.toStdString()));  ///< 文件名绑定通道与分发身份。
    return version == this->version && !name.isEmpty() && asset.url == url(name) && asset.validFor(version) &&
           asset.sameArtifact(this->asset);
}

/**
 * @brief 确认下载地址与签名覆盖的目标一致。
 */
bool UpdateCandidate::valid(quint64 minimum) const {
    return sequence > 0 && asset.validFor(version) && asset.url == url(asset.url.fileName()) &&
           UpdateTrust::verify(manifest.toStdString(),
                               signature.toStdString(),
                               channel.toStdString(),
                               version.toStdString(),
                               host.platform.toStdString(),
                               host.architecture.toStdString(),
                               host.type.toStdString(),
                               asset.url.fileName().toStdString(),
                               asset.size,
                               asset.digest.toHex().toStdString(),
                               minimum);
}

UpdateCatalog::UpdateCatalog(INetworkClient* network) : m_network(network) {}

/**
 * @brief 从同一发布记录获取分离签名及原文。
 */
void UpdateCatalog::fetch(UpdateCandidate candidate, std::function<void(UpdateCandidate)> done) {
    const auto name = "update-" + candidate.version + ".json";  ///< 同一代清单和签名。
    const auto endpoint = candidate.url(name);  ///< 固定仓库，禁止外部指令指定来源。
    read(endpoint, 65536, [this, candidate, name, done](const QByteArray& raw) mutable {
        if (raw.isEmpty())
            return done({});
        candidate.manifest = raw;
        read(candidate.url(name + ".sig"), 88, [candidate, done](const QByteArray& signature) mutable {
            candidate.signature = signature;
            const auto body = QJsonDocument::fromJson(candidate.manifest).object();  ///< 未通过认证前不能交给下载服务。
            const auto assets = body["assets"].toArray();  ///< 数据只用于构造待验目标。
            candidate.sequence = body["sequence"].toInteger();
            for (const auto& entry : assets) {
                const auto item = entry.toObject();  ///< 暂取摘要，后续验证完整原文。
                if (item["name"] == candidate.asset.url.fileName())
                    candidate.asset.digest = QByteArray::fromHex(item["sha256"].toString().toLatin1());
            }
            done(body["tag"] == candidate.tag && candidate.valid(0) ? candidate : UpdateCandidate{});
        });
    });
}

/**
 * @brief 限定元数据的网络请求和响应大小。
 */
void UpdateCatalog::read(const QUrl& url, int limit, std::function<void(QByteArray)> done, bool redirected) {
    if (url.scheme() != "https" || url.host() != (redirected ? "release-assets.githubusercontent.com" : "github.com") ||
        !url.userInfo().isEmpty() || url.port(-1) != -1 || url.hasFragment() ||
        (!redirected &&
         (!url.path().startsWith("/EasyKiconverter/EasyKiConverter/releases/download/") || url.hasQuery())))
        return done({});
    INetworkClient& client = m_network ? *m_network : NetworkClient::instance();  ///< 受控网络出口。
    RetryPolicy policy;  ///< 元数据请求使用清单资源的超时与重试。
    policy.maxRetries = 2;
    policy.baseTimeoutMs = 15000;
    auto* request = client.getAsync(url, ResourceType::UpdateManifest, policy);  ///< 有界异步 GET。
    QObject::connect(
        request,
        &AsyncNetworkRequest::finished,
        this,
        [this, request, limit, done, redirected](const NetworkResult& result) {
            request->deleteLater();
            const int status = result.statusCode;  ///< 只允许一次受控跳转。
            if (!redirected && (status == 302 || status == 307) && result.redirectUrl.isValid())
                return read(result.redirectUrl, limit, done, true);
            if (!result.success || status != 200 || result.data.size() > limit)
                return done({});
            done(result.data);
        },
        Qt::QueuedConnection);
}
}  // namespace EasyKiConverter
