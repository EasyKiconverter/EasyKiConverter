/**
 * @file test_update_download.cpp
 * @brief 通过隔离下载目录和可控的 HTTP 响应验证下载恢复与文件安全。
 */
#include "../common/MockNetworkClient.hpp"
#include "services/UpdateDownloadService.h"

#include <QDirIterator>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QTemporaryDir>
#include <QtTest>

#include <cstring>
#include <filesystem>

using namespace EasyKiConverter;
using EasyKiConverter::Test::MockNetworkClient;

namespace {
const QByteArray Payload("abcdefghij");  ///< 固定的完整制品字节。
const QString Version("3.1.16");  ///< 测试发布版本。
const QByteArray Tag("\"immutable-1\"");  ///< 可用于断点的一致性标记。

/**
 * @brief 构造项目发布路径下的模拟安装包。
 */
UpdateAsset package() {
    return {QUrl("https://github.com/EasyKiconverter/EasyKiConverter/releases/download/v3.1.16/"
                 "EasyKiConverter-3.1.16-windows-x86_64-installer.exe"),
            Payload.size(),
            QCryptographicHash::hash(Payload, QCryptographicHash::Sha256)};
}

/**
 * @brief 单个模拟请求的响应脚本。
 */
struct Response {
    int status{200};  ///< 响应状态。
    QByteArray body{Payload};  ///< 本次返回的字节。
    QByteArray etag{Tag};  ///< 响应实体标记。
    QByteArray range;  ///< 响应范围。
    bool hold{false};  ///< 只发送首个分块。
    QNetworkReply::NetworkError error{QNetworkReply::NoError};  ///< 可控的连接故障。
    QUrl redirect;  ///< 重定向目标。
};

/**
 * @brief 保留部分连接在首块写入后等待暂停。
 */
class Reply final : public QNetworkReply {
public:
    /**
     * @brief 设置 HTTP 属性并异步交付分块。
     */
    Reply(const QNetworkRequest& request, const Response& script, QObject* parent)
        : QNetworkReply(parent), m_data(script.body) {
        setUrl(request.url());
        setRequest(request);
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, script.status);
        if (!script.etag.isEmpty())
            setRawHeader("ETag", script.etag);
        if (!script.range.isEmpty())
            setRawHeader("Content-Range", script.range);
        if (!script.redirect.isEmpty())
            setAttribute(QNetworkRequest::RedirectionTargetAttribute, script.redirect);
        open(QIODevice::ReadOnly | QIODevice::Unbuffered);
        QTimer::singleShot(0, this, [this, script]() {
            if (isFinished())
                return;
            if (script.error != QNetworkReply::NoError)
                setError(script.error, "simulated");
            if (!m_data.isEmpty())
                emit readyRead();
            if (!isFinished() && !script.hold) {
                setFinished(true);
                emit finished();
            }
        });
    }

    /**
     * @brief 中止后不再发送完成信号。
     */
    void abort() override {
        setFinished(true);
    }

    /**
     * @brief 待读字节数。
     */
    qint64 bytesAvailable() const override {
        return m_data.size() - m_offset;
    }

protected:
    /**
     * @brief 仅交付可用和请求范围的交集。
     */
    qint64 readData(char* buffer, qint64 maximum) override {
        const auto count = qMin(maximum, bytesAvailable());  ///< 本次分块大小。
        std::memcpy(buffer, m_data.constData() + m_offset, count);
        m_offset += count;
        return count;
    }

private:
    QByteArray m_data;  ///< 响应内容。
    qint64 m_offset{0};  ///< 读取位置。
};

/**
 * @brief 完全替代真实网络客户端，保留请求以检查续传头。
 */
class Network final : public MockNetworkClient {
public:
    QList<Response> scripts;  ///< 按请求顺序消费的响应。
    QList<QNetworkRequest> requests;  ///< 实际发出的请求。

    Network() {
        m_transport.owner = this;
        setStreamTransport(&m_transport);
    }

private:
    /**
     * @brief 捕获请求并返回脚本化回复的模拟传输层。
     */
    class Transport final : public QNetworkAccessManager {
    public:
        Network* owner{nullptr};  ///< 所属测试网络，用于记录请求和脚本。

    protected:
        /**
         * @brief 未预期的额外请求直接返回失败。
         */
        QNetworkReply* createRequest(Operation, const QNetworkRequest& request, QIODevice*) override {
            owner->requests.append(request);
            return new Reply(request, owner->scripts.isEmpty() ? Response{404, {}} : owner->scripts.takeFirst(), this);
        }
    };

    Transport m_transport;  ///< 提供模拟回复的传输管理器。
};

/**
 * @brief 返回首块，模拟用户在传输中暂停。
 */
Response first() {
    return {200, Payload.left(4), Tag, {}, true};
}

/**
 * @brief 返回与首块精确衔接的剩余字节。
 */
Response remaining() {
    return {206, Payload.mid(4), Tag, "bytes 4-9/10"};
}

/**
 * @brief 仅在测试专属目录中定位部分文件。
 */
QString partial(const QString& root) {
    QDirIterator it(root, {"*.part"}, QDir::Hidden | QDir::Files, QDirIterator::Subdirectories);  ///< 测试目录。
    return it.hasNext() ? it.next() : QString();
}

/**
 * @brief 完整读取模拟制品，用于最终断言。
 */
QByteArray delivered(const UpdateDownloadService& service) {
    QFile file(
        QDir(service.folder().toLocalFile()).filePath(service.downloadedAsset().url.fileName()));  ///< 交付文件。
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}
}  // namespace

/**
 * @brief 覆盖真实传输状态和磁盘记录，不启动安装程序。
 */
class TestUpdateDownload final : public QObject {
    Q_OBJECT
private slots:
    void packageIdentity();
    void pauseAndResume();
    void restartRecovery();
    void rejectPartial_data();
    void rejectPartial();
    void retryInterruptedConnection();
    void boundedRetries();
    void invalidateAndRedownload();
    void cancelPreservesUserFiles();
    void rejectRedirect();
    void rejectStorage();
#ifdef Q_OS_UNIX
    void rejectLinkedDownloadParent();
#endif
#ifdef Q_OS_MACOS
    void macSystemDownloadAlias();
#endif
    void rejectTamperedPrefix();
    void boundedStreaming();
    void expiredCleanup();
    void refuseConcurrentWriter();
    void ignoreForeignRecords();
    void rereleaseKeepsDeliveredFiles();
    void invalidatePausedRecord();
    void protectLinks();
    void usesClientStream();
    void offlineBlocksDownload();
};

/**
 * @brief 正式、候选和夜间包使用不同的标签及平台组合。
 */
void TestUpdateDownload::packageIdentity() {
    auto asset = package();  ///< 单独替换地址字段。
    QVERIFY(asset.validFor(Version));
    QVERIFY(!asset.validFor("3.1"));
    const auto base =
        QStringLiteral("https://github.com/EasyKiconverter/EasyKiConverter/releases/download/");  ///< 官方路径。
    for (const QString& suffix : {"windows-arm64-portable.zip",
                                  "linux-amd64.deb",
                                  "linux-aarch64.rpm",
                                  "linux-x86_64.AppImage",
                                  "macos-arm64.dmg",
                                  "windows-arm64.msix"}) {
        asset.url = QUrl(base + "v3.1.16/EasyKiConverter-3.1.16-" + suffix);
        QVERIFY(asset.validFor(Version));
    }
    asset.url = QUrl(base + "v3.2-rc1/EasyKiConverter-3.2-rc1-windows-arm64-portable.zip");
    QVERIFY(asset.validFor("3.2-rc1"));
    asset.url = QUrl(base + "v3.2-rc1/EasyKiConverter-3.2-rc1-windows-arm64-installer.exe");
    QVERIFY(!asset.validFor("3.2-rc1"));
    const auto nightly = QStringLiteral("3.1.16-dev.20261224.101+git.abcdef012345");  ///< 带提交标识的夜间版本。
    asset.url =
        QUrl(base + "nightly/EasyKiConverter-3.1.16-dev.20261224.101%2Bgit.abcdef012345-linux-aarch64.AppImage");
    QVERIFY(asset.validFor(nightly));
    QVERIFY(!asset.validFor(Version));
    asset.url = QUrl(base + "nightly/EasyKiConverter-3.1.16-windows-arm64-portable.zip");
    QVERIFY(!asset.validFor(Version));
    asset = package();
    asset.url.setQuery("token=invalid");
    QVERIFY(!asset.validFor(Version));
    asset = package();
    asset.size = 1024LL * 1024 * 1024 + 1;
    QVERIFY(!asset.validFor(Version));
}

/**
 * @brief 暂停前后只创建一次网络请求，恢复后使用精确范围和强实体标记。
 */
void TestUpdateDownload::pauseAndResume() {
    QTemporaryDir root;  ///< 临时下载目录。
    Network network;  ///< 仅提供模拟响应。
    network.scripts = {first(), remaining()};
    UpdateDownloadService service(nullptr, &network, root.path());  ///< 受测对象。
    service.start(Version, package());
    QTRY_COMPARE(service.received(), 4);
    QVERIFY(service.active());
    service.pause();
    QCOMPARE(service.state(), "paused");
    QCOMPARE(service.bytesPerSecond(), 0);
    QCOMPARE(service.remainingSeconds(), -1);
    service.start(Version, package());
    QCOMPARE(network.requests.size(), 1);
    service.resume();
    QTRY_COMPARE(service.state(), "complete");
    QCOMPARE(network.requests.size(), 2);
    QCOMPARE(network.requests.last().rawHeader("Range"), "bytes=4-");
    QCOMPARE(network.requests.last().rawHeader("If-Range"), Tag);
    QCOMPARE(network.requests.last().rawHeader("Accept-Encoding"), "identity");
    QCOMPARE(delivered(service), Payload);
    QVERIFY(!service.active());
}

/**
 * @brief 跨服务重启保留进度和完整文件，发现记录本身不产生网络请求。
 */
void TestUpdateDownload::restartRecovery() {
    QTemporaryDir root;  ///< 隔离进度。
    Network network;  ///< 模拟重启前后的两段响应。
    network.scripts = {first(), remaining()};
    {
        UpdateDownloadService service(nullptr, &network, root.path());  ///< 传输中正常退出。
        service.start(Version, package());
        QTRY_COMPARE(service.received(), 4);
    }
    {
        UpdateDownloadService service(nullptr, &network, root.path());  ///< 根据可信记录发现断点。
        QVERIFY(service.restore(Version, package()));
        QTRY_COMPARE(service.state(), "paused");
        QCOMPARE(service.received(), 4);
        QCOMPARE(network.requests.size(), 1);
        service.resume();
        QTRY_COMPARE(service.state(), "complete");
        QCOMPARE(delivered(service), Payload);
    }
    UpdateDownloadService service(nullptr, &network, root.path());  ///< 完整记录必须复核后才显示。
    QVERIFY(service.restore(Version, package()));
    QTRY_COMPARE(service.state(), "complete");
    QCOMPARE(network.requests.size(), 2);
    QCOMPARE(delivered(service), Payload);
}

/**
 * @brief 并非所有服务器都支持字节范围和一致的实体标记。
 */
void TestUpdateDownload::rejectPartial_data() {
    QTest::addColumn<int>("status");
    QTest::addColumn<QByteArray>("tag");
    QTest::addColumn<QByteArray>("range");
    QTest::newRow("ignored") << 200 << Tag << QByteArray();
    QTest::newRow("range-not-satisfiable") << 416 << Tag << QByteArray();
    QTest::newRow("changed-etag") << 206 << QByteArray("\"different\"") << remaining().range;
    QTest::newRow("missing-etag") << 206 << QByteArray() << remaining().range;
    QTest::newRow("overlap") << 206 << Tag << QByteArray("bytes 3-9/10");
    QTest::newRow("wrong-total") << 206 << Tag << QByteArray("bytes 4-9/11");
}

/**
 * @brief 不一致时不写入任何响应字节，从首跳重新请求完整文件。
 */
void TestUpdateDownload::rejectPartial() {
    QFETCH(int, status);
    QFETCH(QByteArray, tag);
    QFETCH(QByteArray, range);
    QTemporaryDir root;  ///< 隔离前缀。
    Network network;  ///< 错误的第二段后提供全量数据。
    network.scripts = {first(), Response{status, "broken", tag, range}, Response{}};
    UpdateDownloadService service(nullptr, &network, root.path());  ///< 受测下载服务。
    service.start(Version, package());
    QTRY_COMPARE(service.received(), 4);
    service.pause();
    service.resume();
    QTRY_COMPARE(service.state(), "complete");
    QCOMPARE(network.requests.size(), 3);
    QVERIFY(!network.requests.last().hasRawHeader("Range"));
    QCOMPARE(delivered(service), Payload);
}

/**
 * @brief 连接中断时按强标记恢复，弱标记必须从头下载。
 */
void TestUpdateDownload::retryInterruptedConnection() {
    for (const bool resumable : {false, true}) {
        QTemporaryDir root;  ///< 每次使用独立目录。
        Network network;  ///< 模拟收到四个字节后连接断开。
        auto broken = first();  ///< 模拟首个响应。
        broken.error = QNetworkReply::RemoteHostClosedError;
        broken.hold = false;
        if (!resumable)
            broken.etag = "W/\"weak\"";
        network.scripts = {broken, resumable ? remaining() : Response{}};
        UpdateDownloadService service(nullptr, &network, root.path());  ///< 分别验证两种策略。
        service.start(Version, package());
        QTRY_COMPARE(service.state(), "complete");
        QCOMPARE(network.requests.size(), 2);
        QCOMPARE(network.requests.last().hasRawHeader("Range"), resumable);
        QCOMPARE(delivered(service), Payload);
    }
}

/**
 * @brief 超时后有限退避，不创建无限后台请求。
 */
void TestUpdateDownload::boundedRetries() {
    QTemporaryDir root;  ///< 临时存储。
    Network network;  ///< 三次超时后不得消费额外响应。
    const Response timeout{0, {}, {}, {}, false, QNetworkReply::TimeoutError};  ///< 模拟连接超时。
    network.scripts = {timeout, timeout, timeout, Response{}};
    UpdateDownloadService service(nullptr, &network, root.path());  ///< 受测对象。
    service.start(Version, package());
    QTRY_COMPARE(service.state(), "network");
    QCOMPARE(network.requests.size(), 3);
    QCOMPARE(network.requests.first().transferTimeout(), 30000);
    QVERIFY(QDir(root.path()).isEmpty());
}

/**
 * @brief 删除、移动或同长度修改后应撤销旧记录，保留用户变动，支持再次下载。
 */
void TestUpdateDownload::invalidateAndRedownload() {
    QTemporaryDir root;  ///< 临时目录。
    Network network;  ///< 每次重试提供新的完整文件。
    network.scripts = {Response{}, Response{}, Response{}, Response{}};
    UpdateDownloadService service(nullptr, &network, root.path());  ///< 整个测试不重启服务。
    for (int action = 0; action < 3; ++action) {
        service.start(Version, package());
        QTRY_COMPARE(service.state(), "complete");
        QFile file(QDir(service.folder().toLocalFile()).filePath(package().url.fileName()));  ///< 用户操作的下载文件。
        if (action == 0) {
            QVERIFY(file.remove());
        } else if (action == 1) {
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write("0123456789"), 10);
            file.close();
        } else {
            QVERIFY(file.rename(root.filePath("moved.exe")));
        }
        service.revalidate();
        QTRY_COMPARE(service.state(), "invalidated");
        QVERIFY(service.folder().isEmpty());
        QVERIFY(!service.installerReady());
        if (action != 0)
            QVERIFY(file.exists());
    }
    service.start(Version, package());
    QTRY_COMPARE(service.state(), "complete");
    QCOMPARE(network.requests.size(), 4);
    QCOMPARE(delivered(service), Payload);
}

/**
 * @brief 取消只删除本任务的文件，用户额外放入的数据保持不变。
 */
void TestUpdateDownload::cancelPreservesUserFiles() {
    QTemporaryDir root;  ///< 临时目录。
    Network network;  ///< 保持首块请求。
    network.scripts = {first()};
    UpdateDownloadService service(nullptr, &network, root.path());  ///< 受测对象。
    service.start(Version, package());
    QTRY_COMPARE(service.received(), 4);
    const auto path = partial(root.path());  ///< 任务独占的部分文件。
    QVERIFY(!path.isEmpty());
    QFile extra(QFileInfo(path).dir().filePath("user.txt"));  ///< 模拟用户自己的文件。
    QVERIFY(extra.open(QIODevice::WriteOnly));
    QCOMPARE(extra.write("retain"), 6);
    extra.close();
    service.cancel();
    QCOMPARE(service.state(), "cancelled");
    QTRY_VERIFY(!QFileInfo::exists(path));
    QVERIFY(extra.open(QIODevice::ReadOnly));
    QCOMPARE(extra.readAll(), "retain");
}

/**
 * @brief 外部域名、明文链路、认证信息及非默认端口均禁止。
 */
void TestUpdateDownload::rejectRedirect() {
    QTemporaryDir root;  ///< 测试隔离目录。
    Network network;  ///< 首跳响应不可访问真实网络。
    UpdateDownloadService service(nullptr, &network, root.path());  ///< 受测对象。
    for (const auto target : {"https://example.com/a",
                              "http://release-assets.githubusercontent.com/a",
                              "https://name@release-assets.githubusercontent.com/a",
                              "https://release-assets.githubusercontent.com:444/a"}) {
        network.scripts = {Response{302, {}, {}, {}, false, QNetworkReply::NoError, QUrl(target)}};
        service.start(Version, package());
        QTRY_COMPARE(service.state(), "invalid");
    }
    QCOMPARE(network.requests.size(), 4);
    QVERIFY(QDir(root.path()).isEmpty());
}

#ifdef Q_OS_UNIX
/**
 * @brief 下载前拒绝用户目录链接，不能在链接目标创建任何子目录。
 */
void TestUpdateDownload::rejectLinkedDownloadParent() {
    QTemporaryDir root;  ///< 与真实下载目录隔离。
    QVERIFY(root.isValid());
    const auto outside = root.filePath("outside");  ///< 链接指向的外部目录。
    const auto alias = root.filePath("var");  ///< 同名用户链接不能冒充系统别名。
    QVERIFY(QDir().mkdir(outside));
    QVERIFY(QFile::link(outside, alias));
    Network network;  ///< 检查失败不得发出网络请求。
    UpdateDownloadService service(nullptr, &network, alias + "/new");
    service.start(Version, package());
    QTRY_COMPARE(service.state(), "storage");
    QVERIFY(network.requests.isEmpty());
    QVERIFY(QDir(outside).isEmpty());
}
#endif

#ifdef Q_OS_MACOS
/**
 * @brief 系统临时目录别名应允许下载，最终文件必须位于对应的真实目录。
 */
void TestUpdateDownload::macSystemDownloadAlias() {
    QTemporaryDir root("/tmp/easyki-download-XXXXXX");  ///< 显式覆盖系统别名，不依赖运行器的 TMPDIR。
    QVERIFY(root.isValid());
    const auto alias = "/tmp/" + QFileInfo(root.path()).fileName();  ///< 恢复 Qt 可能已解析的前缀。
    Network network;  ///< 提供完整的模拟响应。
    network.scripts = {Response{}};
    UpdateDownloadService service(nullptr, &network, alias + "/nested");
    service.start(Version, package());
    QTRY_COMPARE(service.state(), "complete");
    QCOMPARE(delivered(service), Payload);
    QCOMPARE(QFileInfo(service.folder().toLocalFile()).absolutePath(),
             QFileInfo(alias + "/nested").canonicalFilePath());
}
#endif

/**
 * @brief 不可用目录必须在请求发出前报告存储错误。
 */
void TestUpdateDownload::rejectStorage() {
    QTemporaryDir root;  ///< 与用户目录隔离。
    QFile blocker(root.filePath("directory"));  ///< 用普通文件占用目录路径。
    QVERIFY(blocker.open(QIODevice::WriteOnly));
    blocker.close();
    Network network;  ///< 不允许创建网络请求。
    UpdateDownloadService service(nullptr, &network, blocker.fileName());  ///< 无法用作目录。
    service.start(Version, package());
    QTRY_COMPARE(service.state(), "storage");
    QVERIFY(network.requests.isEmpty());
}

/**
 * @brief 被篡改的本地前缀不能复用。
 */
void TestUpdateDownload::rejectTamperedPrefix() {
    QTemporaryDir root;  ///< 隔离断点。
    Network network;  ///< 模拟首次下载和全量重试。
    network.scripts = {first(), Response{}};
    {
        UpdateDownloadService service(nullptr, &network, root.path());  ///< 持久化可续传前缀。
        service.start(Version, package());
        QTRY_COMPARE(service.received(), 4);
    }
    QFile file(partial(root.path()));  ///< 篡改长度相同的内容。
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::ExistingOnly));
    QCOMPARE(file.write("1234"), 4);
    file.close();
    UpdateDownloadService service(nullptr, &network, root.path());  ///< 新实例不得直接续传。
    service.start(Version, package());
    QTRY_COMPARE(service.state(), "complete");
    QVERIFY(!network.requests.last().hasRawHeader("Range"));
    QCOMPARE(delivered(service), Payload);
}

/**
 * @brief 超过多个缓冲区的响应必须逐块交付且进度单调。
 */
void TestUpdateDownload::boundedStreaming() {
    QTemporaryDir root;  ///< 临时目录。
    Network network;  ///< 大于单块上限的模拟响应。
    const QByteArray bytes(1024 * 1024 + 73, 'x');  ///< 覆盖至少五个不同数据块。
    network.scripts = {Response{200, bytes}};
    auto asset = package();  ///< 扩大模拟制品。
    asset.size = bytes.size();
    asset.digest = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
    UpdateDownloadService service(nullptr, &network, root.path());  ///< 服务。
    qint64 previous = 0;  ///< 最近一次进度。
    bool verifying = false;  ///< 确认下载结束后再复核磁盘。
    connect(&service, &UpdateDownloadService::changed, &service, [&]() {
        QVERIFY(service.received() >= previous);
        QVERIFY(service.received() - previous <= 256 * 1024);
        previous = service.received();
        verifying |= service.state() == "verifying";
    });
    service.start(Version, asset);
    QTRY_COMPARE(service.state(), "complete");
    QVERIFY(verifying);
    QCOMPARE(delivered(service), bytes);
}

/**
 * @brief 失效断点清理不递归删除用户文件。
 */
void TestUpdateDownload::expiredCleanup() {
    QTemporaryDir root;  ///< 测试专属根目录。
    Network network;  ///< 产生可恢复断点。
    network.scripts = {first()};
    {
        UpdateDownloadService service(nullptr, &network, root.path());  ///< 建立记录。
        service.start(Version, package());
        QTRY_COMPARE(service.received(), 4);
    }
    const auto file = partial(root.path());  ///< 目标暂存文件。
    const auto folder = QFileInfo(file).dir();  ///< 独立任务目录。
    QFile record(folder.filePath(".easyki-transfer-v1.json"));  ///< 调整进度时间。
    QVERIFY(record.open(QIODevice::ReadOnly));
    auto data = QJsonDocument::fromJson(record.readAll()).object();  ///< 原始任务元数据。
    record.close();
    data["updated"] = 1;
    QVERIFY(record.open(QIODevice::WriteOnly));
    QVERIFY(record.write(QJsonDocument(data).toJson()) > 0);
    record.close();
    QVERIFY(folder.mkdir("user"));
    UpdateDownloadService service(nullptr, &network, root.path());  ///< 扫描触发失效清理。
    QVERIFY(service.restore(Version, package()));
    QTRY_COMPARE(service.state(), "idle");
    QVERIFY(!record.exists());
    QVERIFY(!QFileInfo::exists(file));
    QVERIFY(folder.exists("user"));
}

/**
 * @brief 第二个应用实例不得同时续写正在传输的文件。
 */
void TestUpdateDownload::refuseConcurrentWriter() {
    QTemporaryDir root;  ///< 共享的下载目录。
    Network network;  ///< 只有一个请求被允许创建。
    network.scripts = {first()};
    UpdateDownloadService owner(nullptr, &network, root.path());  ///< 第一个活动实例。
    owner.start(Version, package());
    QTRY_COMPARE(owner.received(), 4);
    UpdateDownloadService contender(nullptr, &network, root.path());  ///< 同时启动的另一个实例。
    contender.start(Version, package());
    QTRY_COMPARE(contender.state(), "storage");
    QCOMPARE(network.requests.size(), 1);
    owner.cancel();
    QTRY_VERIFY(QDir(root.path()).isEmpty());
}

/**
 * @brief 同版本不同摘要视为重新发布：旧断点记录标记失效并清理，不从旧记录恢复。
 */
void TestUpdateDownload::ignoreForeignRecords() {
    QTemporaryDir root;  ///< 下载目录。
    Network network;  ///< 模拟相同版本不同构建。
    network.scripts = {first(), Response{200, "0123456789"}};
    {
        UpdateDownloadService service(nullptr, &network, root.path());  ///< 原始构建。
        service.start(Version, package());
        QTRY_COMPARE(service.received(), 4);
    }
    const auto stale = partial(root.path());  ///< 原始构建留下的暂存文件。
    QVERIFY(!stale.isEmpty());
    auto other = package();  ///< 不同构建具有独立摘要。
    other.digest = QCryptographicHash::hash("0123456789", QCryptographicHash::Sha256);
    UpdateDownloadService service(nullptr, &network, root.path());  ///< 新构建。
    QVERIFY(service.restore(Version, other));
    QTRY_COMPARE(service.state(), "invalidated");
    QVERIFY(!QFileInfo::exists(stale));
    service.start(Version, other);
    QTRY_COMPARE(service.state(), "complete");
    QVERIFY(!network.requests.last().hasRawHeader("Range"));
    QCOMPARE(delivered(service), "0123456789");
}

/**
 * @brief 同版本重新发布后旧记录失效，但用户已接收的完整文件必须保留。
 */
void TestUpdateDownload::rereleaseKeepsDeliveredFiles() {
    QTemporaryDir root;  ///< 下载目录。
    Network network;  ///< 多次完整响应对应多个构建。
    network.scripts = {Response{}, Response{200, "0123456789"}, Response{}};
    QString deliveredPath;  ///< 先发布构建的交付文件路径。
    {
        UpdateDownloadService service(nullptr, &network, root.path());  ///< 完成先发布构建。
        service.start(Version, package());
        QTRY_COMPARE(service.state(), "complete");
        deliveredPath = QDir(service.folder().toLocalFile()).filePath(package().url.fileName());
        QVERIFY(QFileInfo::exists(deliveredPath));
    }
    auto rebuilt = package();  ///< 重新发布的同版本构建。
    rebuilt.digest = QCryptographicHash::hash("0123456789", QCryptographicHash::Sha256);
    UpdateDownloadService service(nullptr, &network, root.path());  ///< 新构建发现旧完整记录。
    QVERIFY(service.restore(Version, rebuilt));
    QTRY_COMPARE(service.state(), "invalidated");
    QVERIFY(QFileInfo::exists(deliveredPath));
    service.start(Version, rebuilt);
    QTRY_COMPARE(service.state(), "complete");
    QCOMPARE(delivered(service), "0123456789");
    QVERIFY(QFileInfo::exists(deliveredPath));
    service.start(Version, package());  ///< 完整状态下收到同版本新制品必须能直接重新下载。
    QTRY_COMPARE(service.state(), "complete");
    QCOMPARE(delivered(service), Payload);
    QVERIFY(QFileInfo::exists(deliveredPath));
}

/**
 * @brief 暂停中的旧构建断点也必须能标记失效，并允许新构建立即重新下载。
 */
void TestUpdateDownload::invalidatePausedRecord() {
    QTemporaryDir root;  ///< 隔离断点。
    Network network;  ///< 旧构建保持首块，新构建返回完整响应。
    network.scripts = {first(), Response{200, "0123456789"}};
    UpdateDownloadService service(nullptr, &network, root.path());  ///< 受测对象。
    service.start(Version, package());
    QTRY_COMPARE(service.received(), 4);
    service.pause();
    QCOMPARE(service.state(), "paused");
    service.invalidate();  ///< 暂停中的失效记录同样必须标记失效。
    QCOMPARE(service.state(), "invalidated");
    QTRY_VERIFY(QDir(root.path()).isEmpty());
    auto rebuilt = package();  ///< 重新发布的同版本构建。
    rebuilt.digest = QCryptographicHash::hash("0123456789", QCryptographicHash::Sha256);
    service.start(Version, rebuilt);
    QTRY_COMPARE(service.state(), "complete");
    QCOMPARE(delivered(service), "0123456789");
}

/**
 * @brief 不删除用户额外创建硬链接的暂存文件，避免触及未知文件。
 */
void TestUpdateDownload::protectLinks() {
    QTemporaryDir root;  ///< 测试目录。
    Network network;  ///< 首次部分下载。
    network.scripts = {first(), Response{}};
    {
        UpdateDownloadService service(nullptr, &network, root.path());  ///< 保存断点。
        service.start(Version, package());
        QTRY_COMPARE(service.received(), 4);
    }
    const QFileInfo path(partial(root.path()));  ///< 部分文件。
    const QFileInfo alias(root.filePath("user-data"));  ///< 用户持有的额外硬链接。
    std::error_code error;  ///< 不支持硬链接时记录原因。
    std::filesystem::create_hard_link(path.filesystemFilePath(), alias.filesystemFilePath(), error);
    if (error)
        QSKIP("临时文件系统不支持硬链接");
    UpdateDownloadService service(nullptr, &network, root.path());  ///< 不允许关联到原来的断点。
    service.start(Version, package());
    QTRY_COMPARE(service.state(), "complete");
    QVERIFY(!network.requests.last().hasRawHeader("Range"));
    QFile input(alias.filePath());  ///< 验证链接目标未被修改。
    QVERIFY(input.open(QIODevice::ReadOnly));
    QCOMPARE(input.readAll(), Payload.left(4));
    QVERIFY(QFileInfo::exists(path.filePath()));
}

/**
 * @brief 下载必须经受控流式入口发起，不得自建网络管理器。
 */
void TestUpdateDownload::usesClientStream() {
    QTemporaryDir root;  ///< 临时下载目录。
    Network network;  ///< 受控模拟客户端。
    network.scripts = {Response{}};
    UpdateDownloadService service(nullptr, &network, root.path());  ///< 受测对象。
    service.start(Version, package());
    QTRY_COMPARE(service.state(), "complete");
    QCOMPARE(network.streamOpenCount(), 1);
    QCOMPARE(network.requests.size(), 1);
}

/**
 * @brief 离线开关必须对下载流量生效，不发起真实连接。
 */
void TestUpdateDownload::offlineBlocksDownload() {
    QTemporaryDir root;  ///< 临时下载目录。
    Network network;  ///< 受控模拟客户端。
    network.setOffline(true);
    UpdateDownloadService service(nullptr, &network, root.path());  ///< 受测对象。
    service.start(Version, package());
    QTRY_COMPARE(service.state(), "network");
    QVERIFY(network.requests.isEmpty());
    QCOMPARE(network.streamOpenCount(), 1);
}

QTEST_GUILESS_MAIN(TestUpdateDownload)
#include "test_update_download.moc"
