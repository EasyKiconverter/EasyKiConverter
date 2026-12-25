/**
 * @file UpdateCatalog.cpp
 * @brief 获取和校验仓库发布的签名元数据。
 */
#include "UpdateCatalog.h"

#include "core/update/ManifestTrust.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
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

UpdateCatalog::UpdateCatalog(QNetworkAccessManager* network) : m_network(network) {}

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
    if (!m_network)
        m_network = new QNetworkAccessManager(this);
    if (url.scheme() != "https" || url.host() != (redirected ? "release-assets.githubusercontent.com" : "github.com") ||
        !url.userInfo().isEmpty() || url.port(-1) != -1 || url.hasFragment() ||
        (!redirected &&
         (!url.path().startsWith("/EasyKiconverter/EasyKiConverter/releases/download/") || url.hasQuery())))
        return done({});
    QNetworkRequest request(url);  ///< 不转发认证头，绝不自动跟随跳转。
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setTransferTimeout(15000);
    auto* reply = m_network->get(request);  ///< 接收缓存只需要容纳最大长度及一个溢出字节。
    reply->setReadBufferSize(limit + 1);
    connect(reply, &QNetworkReply::readyRead, reply, [reply, limit]() {
        if (reply->bytesAvailable() > limit)
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, limit, done, redirected]() {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError)
            return done({});
        const int status =
            reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();  ///< 只允许一次受控跳转。
        if (!redirected && (status == 302 || status == 307))
            return read(reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl(), limit, done, true);
        if (status != 200 || reply->bytesAvailable() > limit)
            return done({});
        done(reply->read(limit + 1));
    });
}
}  // namespace EasyKiConverter
