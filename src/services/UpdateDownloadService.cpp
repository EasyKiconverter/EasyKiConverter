#include "UpdateDownloadService.h"

#include <QDir>
#include <QJsonArray>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QStandardPaths>

namespace EasyKiConverter {
namespace {
constexpr qint64 MaxSize = 1024LL * 1024 * 1024;  ///< 单个更新包最大允许大小。

/**
 * @brief 限制首个请求和本地保存文件名为当前仓库的 Windows 正式制品。
 * @param url 当前制品地址。
 */
bool isPackage(const QUrl& url) {
    // 版本标签和文件名必须一致，拒绝额外路径、参数及不支持的分发类型。
    static const QRegularExpression pattern(QStringLiteral(
        R"(\Ahttps://github\.com/EasyKiconverter/EasyKiConverter/releases/download/[vV]?([0-9]+\.[0-9]+(?:\.[0-9]+)?)/EasyKiConverter-\1-windows-(?:x86_64|arm64)-(?:installer\.exe|portable\.zip)\z)"));
    return pattern.match(url.toString(QUrl::FullyEncoded)).hasMatch();
}
}  // namespace

/**
 * @brief 从唯一的官方资产提取下载长度和完整性摘要。
 */
UpdateAsset UpdateAsset::fromRelease(const QJsonObject& release, const QString& selected) {
    const QUrl url(selected, QUrl::StrictMode);  ///< 客户端按本机身份选出的链接。
    if (!isPackage(url))
        return {};
    UpdateAsset result;  ///< 仅接受一个与链接和文件名都匹配的资产。
    const auto assets = release["assets"].toArray();  ///< 当前发布中的制品。
    for (const auto& entry : assets) {
        const auto asset = entry.toObject();  ///< 当前资产记录。
        if (asset["name"].toString() != url.fileName())
            continue;
        const auto size = asset["size"].toInteger();  ///< 预期完整长度。
        const auto digest = asset["digest"].toString();  ///< GitHub 返回的带算法前缀的摘要。
        // 仅解析固定长度的十六进制摘要。
        static const auto format = QRegularExpression(QStringLiteral(R"(\Asha256:[a-fA-F0-9]{64}\z)"));
        if (result.size || asset["browser_download_url"].toString() != selected || size <= 0 || size > MaxSize ||
            !format.match(digest).hasMatch())
            return {};
        result = {url, size, QByteArray::fromHex(digest.mid(7).toLatin1())};
    }
    return result;
}

UpdateDownloadService::UpdateDownloadService(QObject* parent, QNetworkAccessManager* network, const QString& directory)
    : QObject(parent), m_network(network), m_directory(directory) {}

UpdateDownloadService::~UpdateDownloadService() {
    if (m_reply) {
        blockSignals(true);
        finish("cancelled");
    }
}

/**
 * @brief 校验输入并创建隔离的保存目录，不覆盖用户原有下载。
 */
void UpdateDownloadService::start(const QString& version, const UpdateAsset& asset) {
    if (m_reply)
        return;
    m_folder.clear();
    m_version = version;
    m_received = 0;
    m_redirects = 0;
    m_hash.reset();
    m_asset = asset;
    if (!isPackage(asset.url) || !asset.url.fileName().startsWith("EasyKiConverter-" + version + "-windows-") ||
        asset.size <= 0 || asset.size > MaxSize || asset.digest.size() != 32)
        return finish("invalid");
    if (m_directory.isEmpty())
        m_directory = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    if (!QDir::isAbsolutePath(m_directory) || !QDir().mkpath(m_directory))
        return finish("storage");
    m_staging = std::make_unique<QTemporaryDir>(QDir(m_directory).filePath("EasyKiConverter-XXXXXX"));
    if (!m_staging->isValid())
        return finish("storage");
    // 用户有可能在下载过程中向该目录添加文件，清理时只能删除空目录。
    m_staging->setAutoRemove(false);
    m_file = std::make_unique<QSaveFile>(m_staging->filePath(asset.url.fileName()));
    if (!m_file->open(QIODevice::WriteOnly))
        return finish("storage");
    if (!m_network)
        m_network = new QNetworkAccessManager(this);
    m_state = "downloading";
    request(asset.url);
    emit changed();
}

/**
 * @brief 分块接收数据，只跟随允许的制品域名。
 */
void UpdateDownloadService::request(const QUrl& url) {
    QNetworkRequest requestData(url);  ///< 手动校验每一次跳转，不复用业务请求的认证信息。
    requestData.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    requestData.setTransferTimeout(30000);
    requestData.setRawHeader("Accept-Encoding", "identity");
    m_reply = m_network->get(requestData);
    m_reply->setReadBufferSize(256 * 1024);
    connect(m_reply, &QNetworkReply::readyRead, this, [this]() {
        if (m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200) {
            // 不写入重定向响应或错误页，也不让其占满接收缓冲区。
            m_reply->readAll();
            return;
        }
        if (drain())
            emit changed();
    });
    connect(m_reply, &QNetworkReply::finished, this, [this]() {
        if (m_reply->error() != QNetworkReply::NoError)
            return finish("network");
        const int status = m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();  ///< HTTP 状态码。
        if (status >= 300 && status < 400) {
            // 只跟随 GitHub 制品存储域名的加密跳转。
            const QUrl next = m_reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
            if (++m_redirects > 3 || !next.isValid() || next.scheme() != "https" || next.port(443) != 443 ||
                !next.userInfo().isEmpty() || next.host() != "release-assets.githubusercontent.com")
                return finish("invalid");
            m_reply->disconnect(this);
            m_reply->deleteLater();
            request(next);
            return;
        }
        if (status != 200)
            return finish("network");
        if (!drain())
            return;
        if (m_received != m_asset.size || m_hash.result() != m_asset.digest)
            return finish("invalid");
        if (!m_file->commit())
            return finish("storage");
        m_folder = QUrl::fromLocalFile(m_staging->path());
        finish("complete");
    });
}

/**
 * @brief 按声明的长度限制写入并计算摘要。
 */
bool UpdateDownloadService::drain() {
    while (m_reply->bytesAvailable() > 0) {
        const QByteArray block = m_reply->read(64 * 1024);  ///< 以固定大小分块，避免整个安装包驻留内存。
        if (block.isEmpty() || block.size() > m_asset.size - m_received) {
            finish("invalid");
            return false;
        }
        if (m_file->write(block) != block.size()) {
            finish("storage");
            return false;
        }
        m_hash.addData(block);
        m_received += block.size();
    }
    return true;
}

/**
 * @brief 主动取消下载并丢弃暂存文件。
 */
void UpdateDownloadService::cancel() {
    if (m_reply)
        finish("cancelled");
}

/**
 * @brief 断开信号并统一释放请求和未提交的文件。
 */
void UpdateDownloadService::finish(const QString& state) {
    if (m_reply) {
        m_reply->disconnect(this);
        if (!m_reply->isFinished())
            m_reply->abort();
        m_reply->deleteLater();
        m_reply = nullptr;
    }
    m_file.reset();
    if (m_staging && m_staging->isValid() && state != "complete")
        QDir().rmdir(m_staging->path());
    m_staging.reset();
    m_state = state;
    emit changed();
}
}  // namespace EasyKiConverter
