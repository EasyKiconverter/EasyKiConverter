/**
 * @file UpdateDownloadService.cpp
 * @brief 处理发布制品的请求、有限重试、断点恢复及文件复核。
 */
#include "UpdateDownloadService.h"

#include "UpdateTransferStorage.h"

#include <QJsonArray>
#include <QNetworkReply>
#include <QRegularExpression>

namespace EasyKiConverter {
namespace {
using Code = TransferResult::Code;
constexpr qint64 MaxSize = 1024LL * 1024 * 1024;  ///< 单个制品的大小上限。
constexpr qint64 BufferSize = 256 * 1024;  ///< 响应缓存与单次写入上限。
constexpr int MaxRetries = 2;  ///< 每个请求最多额外重试次数。

/**
 * @brief 仅从官方发布路径解析项目已知的稳定版、候选版和夜间制品。
 * @param url 通过严格模式解析的首跳地址。
 */
QString packageVersion(const QUrl& url) {
    const auto encoded = url.toString(QUrl::FullyEncoded);  ///< 地址不允许携带授权信息、参数或片段。
    if (encoded.size() > 512 ||
        !encoded.startsWith("https://github.com/EasyKiconverter/EasyKiConverter/releases/download/"))
        return {};
    // 每个平台只允许现有打包脚本产出的制品名与架构组合。
    static const auto filePattern = QRegularExpression(
        QStringLiteral(R"(\AEasyKiConverter-([0-9]+\.[0-9]+(?:\.[0-9]+(?:-(?:beta|rc)\.[1-9][0-9]*)?|-rc[1-9][0-9]*)?)"
                       R"((?:-dev\.[0-9]{8}\.[1-9][0-9]*\+git\.[a-f0-9]{12})?)-)"
                       R"((windows-(?:x86_64|arm64)(?:-installer\.exe|-portable\.zip|\.msix)|)"
                       R"(linux-(?:(?:x86_64|aarch64)\.(?:AppImage|rpm|pkg\.tar\.zst)|(?:amd64|arm64)\.deb)|)"
                       R"(macos-(?:x86_64|arm64)\.dmg)\z)"));
    const auto match = filePattern.match(url.fileName());  ///< 捕获版本和制品后缀。
    if (!match.hasMatch())
        return {};
    const auto version = match.captured(1);  ///< 保留夜间构建提交标识。
    const auto encodedName = QString::fromLatin1(QUrl::toPercentEncoding(url.fileName()));  ///< 只允许标准路径编码。
    const auto tag = encoded.section('/', -2, -2);  ///< 发布标签。
    if (encoded != "https://github.com/EasyKiconverter/EasyKiConverter/releases/download/" + tag + "/" + encodedName)
        return {};
    const bool nightly = version.contains("-dev.");  ///< 固定标签不得与普通版本混用。
    if (nightly ? tag != "nightly" : (tag != version && tag != "v" + version && tag != "V" + version))
        return {};
    if (version.contains('-') && !url.fileName().endsWith("-portable.zip") && !url.fileName().endsWith(".AppImage") &&
        !(nightly && url.fileName().endsWith(".dmg")))
        return {};
    return version;
}

/**
 * @brief 原始请求只对可重试的网络故障执行有限退避。
 */
bool transient(int status, QNetworkReply::NetworkError error) {
    if (status == 408 || status == 429 || status == 500 || status == 502 || status == 503 || status == 504)
        return true;
    return error == QNetworkReply::RemoteHostClosedError || error == QNetworkReply::TimeoutError ||
           error == QNetworkReply::HostNotFoundError || error == QNetworkReply::ConnectionRefusedError ||
           error == QNetworkReply::TemporaryNetworkFailureError || error == QNetworkReply::NetworkSessionFailedError ||
           error == QNetworkReply::ProxyConnectionClosedError || error == QNetworkReply::ProxyTimeoutError;
}
}  // namespace

/**
 * @brief 校验外部发布服务提供的制品描述和版本绑定。
 */
bool UpdateAsset::validFor(const QString& version) const {
    return !version.isEmpty() && size > 0 && size <= MaxSize && digest.size() == 32 && packageVersion(url) == version;
}

/**
 * @brief 从唯一的官方资产提取下载长度和完整性摘要。
 */
UpdateAsset UpdateAsset::fromRelease(const QJsonObject& release, const QString& selected) {
    const QUrl url(selected, QUrl::StrictMode);  ///< 客户端按本机身份选出的链接。
    if (packageVersion(url).isEmpty() || release["draft"].toBool() ||
        (release.contains("tag_name") && release["tag_name"].toString() != url.path().section('/', -2, -2)))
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
    : QObject(parent), m_network(network), m_directory(directory) {
    m_monitor.setInterval(3000);
    connect(&m_monitor, &QTimer::timeout, this, [this]() {
        if (!m_busy && m_state == State::Ready)
            verifyLocal(false);
    });
    m_backoff.setSingleShot(true);
    connect(&m_backoff, &QTimer::timeout, this, [this]() {
        if (m_state == State::Downloading)
            dispatch([version = m_version, asset = m_asset](
                         UpdateTransferStorage& worker) { return worker.prepare({{version, asset}}, false); },
                     [this](const TransferResult& result) { prepared(result, false); });
    });
}

UpdateDownloadService::~UpdateDownloadService() {
    ++m_epoch;
    stopRequest();
    // 程序退出时结束当前分块后保存续传进度，工作线程不等待界面回调。
    if (m_ioThread.isRunning()) {
        m_ioThread.requestInterruption();
        m_ioThread.quit();
        m_ioThread.wait();
    }
}

/**
 * @brief 保持既有界面使用的状态名称。
 */
QString UpdateDownloadService::state() const {
    // 保留旧界面使用的键值，避免显示枚举整数。
    switch (m_state) {
        case State::Idle:
            return "idle";
        case State::Downloading:
            return "downloading";
        case State::Paused:
            return "paused";
        case State::Verifying:
            return "verifying";
        case State::Ready:
            return "complete";
        case State::Invalidated:
            return "invalidated";
        case State::Cancelled:
            return "cancelled";
        case State::Network:
            return "network";
        case State::Storage:
            return "storage";
        case State::Invalid:
            return "invalid";
    }
    return "invalid";
}

/**
 * @brief 串行执行磁盘操作；旧任务的回调不能覆盖新任务。
 */
void UpdateDownloadService::dispatch(Operation work, Completion done) {
    if (!m_storage) {
        m_storage = new UpdateTransferStorage(m_directory, m_epoch);
        m_storage->moveToThread(&m_ioThread);
        connect(&m_ioThread, &QThread::finished, m_storage, &QObject::deleteLater);
        m_ioThread.start();
    }
    m_busy = true;
    const auto epoch = m_epoch.load();  ///< 本操作对应的任务批次。
    QMetaObject::invokeMethod(
        m_storage,
        [this, epoch, work = std::move(work), done = std::move(done)]() {
            m_storage->begin(epoch);
            const auto result = work(*m_storage);  ///< 值传递，不向界面传递文件指针。
            QMetaObject::invokeMethod(
                this,
                [this, epoch, result, done]() {
                    if (epoch != m_epoch.load())
                        return;
                    m_busy = false;
                    done(result);
                },
                Qt::QueuedConnection);
        },
        Qt::QueuedConnection);
}

/**
 * @brief 断开当前网络信号，防止中止时再次发出失败回调。
 */
void UpdateDownloadService::stopRequest() {
    m_backoff.stop();
    if (!m_reply)
        return;
    m_reply->disconnect(this);
    if (!m_reply->isFinished())
        m_reply->abort();
    m_reply->deleteLater();
    m_reply = nullptr;
}

/**
 * @brief 发布状态并保持进度、速率和监控定时器一致。
 */
void UpdateDownloadService::transition(State next) {
    m_state = next;
    if (next != State::Downloading)
        m_speed = 0;
    if (next == State::Ready)
        m_monitor.start();
    else
        m_monitor.stop();
    emit changed();
}

/**
 * @brief 校验目标和请求去重，延迟创建暂存目录以支持立即取消。
 */
void UpdateDownloadService::start(const QString& version, const UpdateAsset& asset) {
    if (active())
        return;
    const auto epoch = ++m_epoch;  ///< 使旧的目录监控和任务回调失效。
    m_version = version;
    m_asset = asset;
    m_received = 0;
    m_speed = 0;
    m_folder.clear();
    m_retries = 0;
    if (!asset.validFor(version))
        return transition(State::Invalid);
    transition(State::Downloading);
    QTimer::singleShot(0, this, [this, epoch]() {
        if (epoch != m_epoch.load())
            return;
        dispatch([version = m_version,
                  asset = m_asset](UpdateTransferStorage& worker) { return worker.prepare({{version, asset}}, false); },
                 [this](const TransferResult& result) { prepared(result, false); });
    });
}

/**
 * @brief 恢复已匹配的最近进度；程序启动后不会因发现断点而擅自联网。
 */
bool UpdateDownloadService::restore(const QHash<QString, UpdateAsset>& available) {
    if (active() || available.isEmpty())
        return false;
    for (auto it = available.cbegin(); it != available.cend(); ++it) {
        if (!it.value().validFor(it.key()))
            return false;
    }
    ++m_epoch;
    m_version.clear();
    m_asset = {};
    m_folder.clear();
    m_received = 0;
    m_retries = 0;
    dispatch([available](UpdateTransferStorage& worker) { return worker.prepare(available, true); },
             [this](const TransferResult& result) { prepared(result, true); });
    transition(State::Verifying);
    return true;
}

/**
 * @brief 存储准备完成后启动传输、恢复暂停或交付完成记录。
 */
void UpdateDownloadService::prepared(const TransferResult& result, bool discovery) {
    if (result.code == Code::Missing)
        return transition(State::Idle);
    if (result.code == Code::Storage || result.code == Code::Interrupted)
        return transition(State::Storage);
    m_version = result.version;
    m_asset = result.asset;
    m_received = result.bytes;
    m_etag = result.etag;
    if (result.code == Code::Complete) {
        m_folder = QUrl::fromLocalFile(result.directory);
        return transition(State::Ready);
    }
    if (result.code != Code::Writable)
        return transition(State::Invalidated);
    if (discovery)
        return transition(State::Paused);
    m_sampleBytes = m_received;
    m_sample.restart();
    m_redirects = 0;
    request(m_asset.url);
    transition(State::Downloading);
}

/**
 * @brief 显式暂停后释放连接，保留经过验证的断点。
 */
void UpdateDownloadService::pause() {
    if (m_state != State::Downloading)
        return;
    ++m_epoch;
    stopRequest();
    if (m_storage)
        dispatch([](UpdateTransferStorage& worker) { return worker.suspend(); },
                 [this](const TransferResult& result) {
                     if (result.asset.url == m_asset.url && result.asset.digest == m_asset.digest)
                         m_received = result.bytes;
                     emit changed();
                 });
    transition(State::Paused);
}

/**
 * @brief 恢复时复核本地前缀，不复用可能过期的临时下载地址。
 */
void UpdateDownloadService::resume() {
    if (m_state != State::Paused && m_state != State::Network)
        return;
    ++m_epoch;
    m_retries = 0;
    dispatch([version = m_version,
              asset = m_asset](UpdateTransferStorage& worker) { return worker.prepare({{version, asset}}, false); },
             [this](const TransferResult& result) { prepared(result, false); });
    transition(State::Downloading);
}

/**
 * @brief 主动放弃未完成的任务，已发布的完整文件始终由用户管理。
 */
void UpdateDownloadService::cancel() {
    if (!active())
        return;
    ++m_epoch;
    stopRequest();
    if (m_storage)
        dispatch([asset = m_asset](UpdateTransferStorage& worker) { return worker.release(asset); },
                 [](const TransferResult&) {});
    m_folder.clear();
    m_received = 0;
    transition(State::Cancelled);
}

/**
 * @brief 安装前发现损坏或文件缺失，撤销可用状态。
 */
void UpdateDownloadService::invalidate() {
    if (m_state != State::Ready && m_state != State::Verifying)
        return;
    ++m_epoch;
    stopRequest();
    m_folder.clear();
    m_received = 0;
    if (m_storage)
        dispatch([asset = m_asset](UpdateTransferStorage& worker) { return worker.release(asset); },
                 [](const TransferResult&) {});
    transition(State::Invalidated);
}

/**
 * @brief 用户重新打开对话框或申请安装时重新核对完整文件。
 */
void UpdateDownloadService::revalidate() {
    if (m_state == State::Ready)
        verifyLocal(true);
}

/**
 * @brief 后台检查文件移除和替换；显式检查必须重新计算摘要。
 */
void UpdateDownloadService::verifyLocal(bool force) {
    if (force)
        ++m_epoch;
    dispatch([force](UpdateTransferStorage& worker) { return worker.verify(force); },
             [this, force](const TransferResult& result) {
                 if (result.code == Code::Unchanged)
                     return;
                 if (result.code != Code::Complete) {
                     m_folder.clear();
                     m_received = 0;
                     transition(State::Invalidated);
                 } else if (force) {
                     transition(State::Ready);
                 }
             });
    if (force)
        transition(State::Verifying);
}

/**
 * @brief 手动核对重定向，沿用系统代理和证书策略，不共享业务认证或写入缓存。
 */
void UpdateDownloadService::request(const QUrl& url) {
    if (!m_network)
        m_network = new QNetworkAccessManager(this);
    QNetworkRequest requestData(url);  ///< 首跳和重定向均禁用自动凭证和压缩。
    requestData.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    requestData.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    requestData.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
    requestData.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    requestData.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    requestData.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
    requestData.setTransferTimeout(30000);
    requestData.setRawHeader("Accept-Encoding", "identity");
    if (m_received > 0) {
        requestData.setRawHeader("Range", "bytes=" + QByteArray::number(m_received) + "-");
        requestData.setRawHeader("If-Range", m_etag);
    }
    m_headers = false;
    m_reply = m_network->get(requestData);
    m_reply->setReadBufferSize(BufferSize);
    connect(m_reply, &QNetworkReply::readyRead, this, &UpdateDownloadService::pump);
    connect(m_reply, &QNetworkReply::finished, this, &UpdateDownloadService::pump);
    if (m_reply->isFinished())
        QTimer::singleShot(0, this, &UpdateDownloadService::pump);
}

/**
 * @brief 中断重试前保存安全断点；仅重试有限次，不拼接无强标记的数据。
 */
void UpdateDownloadService::retry() {
    if (m_retries >= MaxRetries)
        return fail(State::Network);
    stopRequest();
    m_speed = 0;
    ++m_retries;
    dispatch([](UpdateTransferStorage& worker) { return worker.suspend(); },
             [this](const TransferResult& result) {
                 m_received = result.bytes;
                 m_etag = result.etag;
                 m_backoff.start(250 << (m_retries - 1));
                 emit changed();
             });
}

/**
 * @brief 服务器无法确认断点身份，丢弃前缀后重新发起无范围请求。
 */
void UpdateDownloadService::restart() {
    stopRequest();
    m_speed = 0;
    m_received = 0;
    m_etag.clear();
    dispatch([version = m_version, asset = m_asset](
                 UpdateTransferStorage& worker) { return worker.prepare({{version, asset}}, false, true); },
             [this](const TransferResult& result) { prepared(result, false); });
    emit changed();
}

/**
 * @brief 网络故障保留合法断点，其他错误不保留缺少可信依据的暂存文件。
 */
void UpdateDownloadService::fail(State state) {
    stopRequest();
    dispatch(
        [state](UpdateTransferStorage& worker) {
            return state == State::Network ? worker.suspend() : worker.discard();
        },
        [this, state](const TransferResult& result) {
            m_received = result.bytes;
            m_folder.clear();
            transition(state);
        });
}

/**
 * @brief 只接收完整响应或与强实体标记、字节范围精确匹配的续传响应。
 */
bool UpdateDownloadService::acceptHeaders() {
    const int status = m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();  ///< HTTP 状态码。
    if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
        const auto next =
            m_reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();  ///< 仅在内存中保留。
        if (++m_redirects > 3 || !next.isValid() || next.scheme() != "https" || next.port(443) != 443 ||
            !next.userInfo().isEmpty() || next.host() != "release-assets.githubusercontent.com" || next.hasFragment()) {
            fail(State::Invalid);
        } else {
            stopRequest();
            request(next);
        }
        return false;
    }
    if (m_received && (status == 200 || status == 416)) {
        restart();
        return false;
    }
    if (status != 200 && status != 206) {
        if (transient(status, m_reply->error()))
            retry();
        else
            fail(status >= 300 && status < 400 ? State::Invalid : State::Network);
        return false;
    }
    const QByteArray encoding = m_reply->rawHeader("Content-Encoding").toLower();  ///< 文件字节必须与签名一致。
    const QByteArray length = m_reply->rawHeader("Content-Length");  ///< 不接受声明的越界长度。
    if ((!encoding.isEmpty() && encoding != "identity") ||
        (!length.isEmpty() && length != QByteArray::number(m_asset.size - m_received))) {
        if (m_received)
            restart();
        else
            fail(State::Invalid);
        return false;
    }
    const QByteArray tag = m_reply->rawHeader("ETag");  ///< 最终资产响应中的标记。
    if (m_received) {
        // 必须精确覆盖上次断点到文件末尾；不接受多段、重叠或缺失的字节区间。
        const QByteArray range = "bytes " + QByteArray::number(m_received) + "-" +
                                 QByteArray::number(m_asset.size - 1) + "/" + QByteArray::number(m_asset.size);
        if (status != 206 || tag != m_etag || m_etag.isEmpty() || m_reply->rawHeader("Content-Range") != range) {
            restart();
            return false;
        }
    } else {
        if (status != 200 || m_reply->hasRawHeader("Content-Range")) {
            fail(State::Invalid);
            return false;
        }
        m_etag = tag.size() <= 258 ? tag : QByteArray();
    }
    m_headers = true;
    return true;
}

/**
 * @brief 最多一块待写数据；磁盘写入完成后再读取下一块，避免事件队列堆积数据。
 */
void UpdateDownloadService::pump() {
    if (!m_reply || m_busy || m_state != State::Downloading)
        return;
    if (!m_headers && !acceptHeaders())
        return;
    if (m_reply->bytesAvailable() > 0) {
        const QByteArray block = m_reply->read(BufferSize);  ///< 限制单次读取量。
        if (block.isEmpty() || block.size() > m_asset.size - m_received)
            return fail(State::Invalid);
        dispatch([block, tag = m_etag](UpdateTransferStorage& worker) { return worker.append(block, tag); },
                 [this](const TransferResult& result) {
                     if (result.code != Code::Writable)
                         return fail(result.code == Code::Invalid ? State::Invalid : State::Storage);
                     m_received = result.bytes;
                     const auto elapsed = m_sample.elapsed();  ///< 最近统计窗口的毫秒数。
                     if (elapsed >= 250) {
                         m_speed = (m_received - m_sampleBytes) * 1000 / elapsed;
                         m_sampleBytes = m_received;
                         m_sample.restart();
                     }
                     emit changed();
                     pump();
                 });
        return;
    }
    if (!m_reply->isFinished())
        return;
    if (m_reply->error() != QNetworkReply::NoError) {
        if (transient(0, m_reply->error()))
            return retry();
        return fail(State::Network);
    }
    if (m_received != m_asset.size)
        return fail(State::Invalid);
    stopRequest();
    dispatch([](UpdateTransferStorage& worker) { return worker.commit(); },
             [this](const TransferResult& result) {
                 if (result.code != Code::Complete)
                     return fail(result.code == Code::Invalid ? State::Invalid : State::Storage);
                 m_folder = QUrl::fromLocalFile(result.directory);
                 transition(State::Ready);
             });
    transition(State::Verifying);
}
}  // namespace EasyKiConverter
