/**
 * @file LinuxInstallStrategy.cpp
 * @brief 通过匿名套接字提交更新，镜像使用原子交换，系统包由 PackageKit 授权。
 */
#include "LinuxInstallStrategy.h"

#include "LinuxUpdateFiles.h"
#include "services/UpdateCheckerService.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QEventLoop>
#include <QFileSystemWatcher>
#include <QJsonDocument>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTemporaryFile>
#include <QThread>
#include <QTimer>
#include <QUuid>

#include <atomic>
#include <poll.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <utility>

namespace EasyKiConverter {
namespace {
using LinuxUpdate::Descriptor;
using LinuxUpdate::ImageExchange;
using LinuxUpdate::privatePath;

constexpr auto Installed = "/opt/easykiconverter/usr/bin/easykiconverter";  ///< 原生包内的安装路径。
constexpr auto Wrapper = "/usr/bin/easykiconverter";  ///< 仅通过系统包提供的启动器重新运行。
constexpr auto Pkcon = "/usr/bin/pkcon";  ///< 保留 PackageKit 和系统授权策略。
constexpr auto HealthKey = "EASYKI_HEALTH_TRANSACTION";  ///< 一次性启动关联值，不参与信任决策。
constexpr int MaxRequest = 96 * 1024;  ///< 限制清单和额外字段的总长度。
Descriptor instance;  ///< 普通进程全生命周期持有，只有升级助手显式继承。

/**
 * @brief 健康令牌和备份事务标识均要求规范的非空 UUID。
 */
bool validId(const QString& value) {
    const auto id = QUuid::fromString(value);  ///< 不接受路径、花括号或多余字符。
    return !id.isNull() && id.toString(QUuid::WithoutBraces) == value;
}

/**
 * @brief 不将旧 AppImage 的库搜索路径传给系统工具或目标版本。
 */
QProcessEnvironment cleanEnvironment() {
    auto env = QProcessEnvironment::systemEnvironment();  ///< 保留桌面会话、语言与授权代理信息。
    for (const auto name : {"LD_LIBRARY_PATH",
                            "LD_PRELOAD",
                            "QT_PLUGIN_PATH",
                            "QT_QPA_PLATFORM_PLUGIN_PATH",
                            "QML2_IMPORT_PATH",
                            "APPDIR",
                            "APPIMAGE",
                            "APPIMAGE_PATH",
                            "ARGV0",
                            HealthKey})
        env.remove(name);
    env.insert("PATH", "/usr/local/bin:/usr/bin:/bin");
    return env;
}

/**
 * @brief 系统工具只允许根用户所有且非组或其他用户可写的常规可执行文件。
 */
bool systemTool(const QString& path) {
    struct stat item{};  ///< 不接受可被普通用户重定向的工具。
    return ::lstat(QFile::encodeName(path).constData(), &item) == 0 && S_ISREG(item.st_mode) && item.st_uid == 0 &&
           (item.st_mode & S_IXUSR) && !(item.st_mode & (S_IWGRP | S_IWOTH | S_ISUID | S_ISGID));
}

/**
 * @brief 在后台确认当前文件归属，安装后还要核对系统包的版本。
 */
bool ownsApplication(const QString& type, const QString& version) {
    const bool deb = type == "deb";  ///< 仅使用真实包管理数据库。
    const QString executable = deb ? "/usr/bin/dpkg-query" : "/usr/bin/rpm";  ///< 固定系统程序。
    if (!systemTool(executable) || !systemTool(Installed) || !systemTool(Wrapper))
        return false;
    QProcess process;  ///< 查询不需要提权，也不经 shell。
    process.setProcessEnvironment(cleanEnvironment());
    const QStringList args =
        deb ? QStringList{"-W", "-f=${db:Status-Status} ${binary:Package} ${Version}", "easykiconverter"}
            : QStringList{"-qf", Installed, "--queryformat", "%{NAME} %{VERSION}-%{RELEASE}"};
    process.start(executable, args);
    if (!process.waitForFinished(10000) || process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0)
        return false;
    const auto info = QString::fromUtf8(process.readAllStandardOutput())
                          .trimmed()
                          .split(' ');  ///< 拒绝多个包共同声明同一可执行文件。
    if (deb) {
        if (info.size() != 3 || info[0] != "installed" || info[1].section(':', 0, 0) != "easykiconverter")
            return false;
        QFile list("/var/lib/dpkg/info/easykiconverter.list");  ///< nFPM 打包布局必须和数据库一致。
        if (!list.open(QIODevice::ReadOnly) || list.size() > 8 * 1024 * 1024 ||
            !list.readAll().split('\n').contains(Installed))
            return false;
    } else if (info.size() != 2 || info[0] != "easykiconverter")
        return false;
    return info.last() == version || info.last() == version + "-1";
}

/**
 * @brief 同一安装位置固定一个私有事务目录，绝不从事务反向读取安装目标。
 */
QString records(const QString& executable) {
    const auto id = QCryptographicHash::hash(QFile::encodeName(executable), QCryptographicHash::Sha256)
                        .toHex();  ///< 区分不同安装位置。
    const auto base = QStandardPaths::writableLocation(
        QStandardPaths::GenericDataLocation);  ///< 稳定版和夜间版共用相同安装位置的健康确认。
    if (base.isEmpty())
        return {};
    const auto path = base + "/easykiconverter-update-" + QString::fromLatin1(id);  ///< 只创建一层私有目录。
    if (!QDir().mkpath(base) || !privatePath(base, true))
        return {};
    if (::mkdir(QFile::encodeName(path).constData(), 0700) != 0 && errno != EEXIST)
        return {};
    return privatePath(path, true) ? path : QString();
}

/**
 * @brief 用原子替换记录阶段，通过目录同步降低断电时丢失记录的风险。
 */
bool writeState(const QString& path, const QJsonObject& state) {
    if (path.isEmpty() || QFileInfo(path).isSymLink())
        return false;
    QSaveFile file(path);  ///< 禁止直接覆盖历史事务。
    const auto bytes = QJsonDocument(state).toJson(QJsonDocument::Compact);  ///< 只记录固定字段，不写凭据和下载地址。
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
        return false;
    Descriptor directory(::open(QFile::encodeName(QFileInfo(path).path()).constData(),
                                O_DIRECTORY | O_RDONLY | O_CLOEXEC | O_NOFOLLOW));  ///< 同步父目录。
    return ::fsync(directory.value) == 0;
}

/**
 * @brief 记录只能用于提示与健康关联，不能作为可执行命令。
 */
QJsonObject readState(const QString& path) {
    QFile file(path);  ///< 不信任可被外部修改的本地记录。
    if (!privatePath(path, false) || !file.open(QIODevice::ReadOnly) || file.size() > 4096)
        return {};
    return QJsonDocument::fromJson(file.read(4097)).object();
}

/**
 * @brief 只记录阶段和时间，不记录清单原文及系统工具输出。
 */
bool record(const QString& root, QJsonObject& state, const QString& status) {
    state["stage"] = status;
    state["time"] = QDateTime::currentMSecsSinceEpoch();
    Descriptor log(::open(QFile::encodeName(root + "/update.log").constData(),
                          O_NOFOLLOW | O_APPEND | O_CREAT | O_WRONLY | O_NONBLOCK | O_CLOEXEC,
                          0600));  ///< 固定日志路径。
    struct stat entry{};  ///< 拒绝硬链接与特殊文件。
    if (::fstat(log.value, &entry) == 0 && S_ISREG(entry.st_mode) && entry.st_nlink == 1 &&
        entry.st_uid == ::geteuid()) {
        const auto line = QDateTime::currentDateTimeUtc().toString(Qt::ISODate).toLatin1() + " " + status.toLatin1() +
                          "\n";  ///< 单行状态。
        static_cast<void>(::write(log.value, line.constData(), line.size()));
    }
    return writeState(root + "/transaction.json", state);
}

/**
 * @brief 匿名 SOCK_SEQPACKET 每条消息保留边界，拒绝超长消息和等待超时。
 */
QByteArray receive(int fd, int milliseconds) {
    pollfd wait{fd, POLLIN, 0};  ///< 不读取未授权的命名端点。
    if (::poll(&wait, 1, milliseconds) != 1 || !(wait.revents & POLLIN))
        return {};
    QByteArray packet(MaxRequest, Qt::Uninitialized);  ///< 有界协议缓冲区。
    const auto length = ::recv(fd, packet.data(), packet.size(), MSG_TRUNC | MSG_DONTWAIT);  ///< 截断的消息整体丢弃。
    if (length < 1 || length > packet.size())
        return {};
    packet.truncate(length);
    return packet;
}

/**
 * @brief 对端异常退出时不产生 SIGPIPE。
 */
bool transmit(int fd, const QByteArray& data) {
    return data.size() <= MaxRequest &&
           ::send(fd, data.constData(), data.size(), MSG_NOSIGNAL | MSG_DONTWAIT) == data.size();
}

/**
 * @brief 通过私有套接字完成双向确认，未提交时销毁对象只会取消。
 */
class LinuxStrategy final : public InstallStrategy {
public:
    ~LinuxStrategy() override {
        if (m_reserved && !m_committed)
            LinuxUpdate::shareInstance(instance.value);
    }

    QString prepare(const UpdateCandidate& item, const QString& path, quint64 minimum, bool explicitChoice) override {
        if (m_cancelled || !validId(item.transactionId) || linuxDistribution() != item.host.type ||
            !item.valid(minimum))
            return "trust";
        if (instance.value < 0)
            return "permission";
        int pair[2]{};  ///< 不具名套接字不暴露可猜测的就绪信号。
        if (::socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair) != 0)
            return "launch";
        Descriptor remote(pair[1]);  ///< 只传递此端给助手进程。
        m_socket.value = pair[0];
        m_pending.store(pair[0]);
        if (m_cancelled)
            return "cancelled";
        QProcess helper;  ///< 运行自己的可执行文件，继承原始分发环境。
        helper.setProgram(QCoreApplication::applicationFilePath());
        helper.setArguments({"--internal-linux-update-worker", QString::number(remote.value)});
        helper.setWorkingDirectory("/");
        helper.setChildProcessModifier([fd = remote.value]() {
            if (::fcntl(fd, F_SETFD, 0) != 0 || ::fcntl(instance.value, F_SETFD, 0) != 0)
                ::_exit(125);
        });
        if (!helper.startDetached())
            return "launch";
        ::close(remote.value);
        remote.value = -1;
        // 不传递安装目录和执行命令，助手按本地布局再次识别。
        const QJsonObject request{{"channel", item.channel},
                                  {"transactionId", item.transactionId},
                                  {"instance", instance.value},
                                  {"version", item.version},
                                  {"tag", item.tag},
                                  {"manifest", QString::fromLatin1(item.manifest.toBase64())},
                                  {"signature", QString::fromLatin1(item.signature)},
                                  {"package", path},
                                  {"minimum", static_cast<qint64>(minimum)},
                                  {"explicit", explicitChoice}};
        if (!transmit(m_socket.value, QJsonDocument(request).toJson(QJsonDocument::Compact)))
            return "launch";
        const auto answer = receive(m_socket.value, 120000);  ///< 包括助手复核文件所需的时间。
        if (m_cancelled)
            return "cancelled";
        if (answer == "ready") {
            const auto target = item.host.type == "appimage" ? qEnvironmentVariable("APPIMAGE")
                                                             : QString::fromLatin1(Installed);  ///< 当前安装。
            m_reserved = LinuxUpdate::reserveInstance(instance.value, target);
            if (!m_reserved)
                return "busy";
            return {};
        }
        if (answer == "busy" || answer == "permission" || answer == "storage" || answer == "invalid" ||
            answer == "trust")
            return QString::fromLatin1(answer);
        return "timeout";
    }

    void cancel() override {
        m_cancelled = true;
        const int pending = m_pending.load();  ///< 可中断后台线程的等待，不跨线程关闭有复用风险的描述符。
        if (pending >= 0)
            ::shutdown(pending, SHUT_RDWR);
    }

    bool commit() override {
        m_committed =
            m_reserved && !m_cancelled && transmit(m_socket.value, "commit") && receive(m_socket.value, 1000) == "ack";
        return m_committed;
    }

private:
    Descriptor m_socket;  ///< 与助手之间的唯一通道。
    bool m_reserved = false;  ///< 已经阻止其他实例进入。
    bool m_committed = false;  ///< 助手确认后由其持有独占锁直至完成。
    std::atomic<int> m_pending{-1};  ///< 用于响应用户取消。
    std::atomic<bool> m_cancelled{false};  ///< 取消后不再接受提交。
};

/**
 * @brief 验证实际发起进程及同一二进制，持有 pidfd 避免进程号复用。
 */
int initiator(int socket) {
#ifdef SYS_pidfd_open
    ucred peer{};  ///< 套接字创建者的内核身份。
    socklen_t length = sizeof(peer);  ///< 不接收命令行中的进程号。
    if (::getsockopt(socket, SOL_SOCKET, SO_PEERCRED, &peer, &length) != 0 || peer.uid != ::geteuid() ||
        peer.pid <= 1 || peer.pid == ::getpid() || ::geteuid() == 0)
        return -1;
    Descriptor process(static_cast<int>(::syscall(SYS_pidfd_open, peer.pid, 0)));  ///< 绑定原进程。
    struct stat ours{}, other{};  ///< 拒绝由其他程序启动的伪造安装。
    if (process.value < 0 || ::stat("/proc/self/exe", &ours) != 0 ||
        ::stat(("/proc/" + QByteArray::number(peer.pid) + "/exe").constData(), &other) != 0 ||
        ours.st_dev != other.st_dev || ours.st_ino != other.st_ino)
        return -1;
    return std::exchange(process.value, -1);
#else
    Q_UNUSED(socket);
    return -1;
#endif
}

/**
 * @brief 根据签名原文重建本机目标，拒绝混入其他发布中的数据。
 */
bool authorize(const QJsonObject& request, UpdateCandidate& item) {
    item.host = UpdateDistribution::local();
    item.transactionId = request["transactionId"].toString();
    if (item.host.type.isEmpty() || !validId(item.transactionId))
        return false;
    item.channel = request["channel"].toString();
    item.version = request["version"].toString();
    item.tag = request["tag"].toString();
    item.manifest =
        QByteArray::fromBase64(request["manifest"].toString().toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
    item.signature = request["signature"].toString().toLatin1();
    const auto body = QJsonDocument::fromJson(item.manifest).object();  ///< 解析结果在完成验签前不能触发文件操作。
    const auto path = request["package"].toString();  ///< 仅按基本名查找签名条目。
    const auto name = QFileInfo(path).fileName();  ///< 拒绝路径替换。
    item.sequence = body["sequence"].toInteger();
    const auto minimum = request["minimum"].toInteger(-1);  ///< 自动安装的最低发布序列。
    if (!request["explicit"].isBool() || minimum < 0 || body["tag"] != item.tag || !QDir::isAbsolutePath(path))
        return false;
    if (!request["explicit"].toBool() &&
        (item.host.channel != item.channel ||
         !UpdateCheckerService::isRemoteVersionNewer(QCoreApplication::applicationVersion(), item.version)))
        return false;
    for (const auto& asset : body["assets"].toArray()) {
        const auto entry = asset.toObject();  ///< 只接受目标文件。
        if (entry["name"] != name)
            continue;
        item.asset.url = item.url(name);
        item.asset.digest = QByteArray::fromHex(entry["sha256"].toString().toLatin1());
        item.asset.size = entry["size"].toInteger();
        return item.valid(static_cast<quint64>(minimum));
    }
    return false;
}

/**
 * @brief 只在目标应用成功展示主窗口、版本及本次随机标识都匹配时确认启动。
 */
bool startTarget(const QString& root, const QString& executable, const QJsonObject& state) {
    const auto marker = root + "/healthy.json";  ///< 不使用全局文件名，按安装位置隔离。
    const auto ready = [&]() {
        const auto health = readState(marker);  ///< 要求随机标识和目标版本均匹配。
        return health["nonce"] == state["nonce"] && health["target"] == state["target"];
    };
    QFileSystemWatcher watcher;  ///< 不轮询或阻塞主程序。
    if (!watcher.addPath(root))
        return false;
    QEventLoop loop;  ///< 此处运行在独立助手进程。
    QObject::connect(&watcher, &QFileSystemWatcher::directoryChanged, &loop, [&]() {
        if (ready())
            loop.quit();
    });
    QProcess app;  ///< 使用应用启动器和普通用户身份。
    auto environment = cleanEnvironment();  ///< 使用新镜像自身的 Qt 库。
    environment.insert(HealthKey, state["nonce"].toString());
    app.setProcessEnvironment(environment);
    app.setProgram(executable);
    app.setWorkingDirectory(QDir::homePath());
    if (!app.startDetached())
        return false;
    QTimer::singleShot(60000, &loop, &QEventLoop::quit);
    if (!ready())
        loop.exec();
    return ready();
}

/**
 * @brief 使用系统用户授权，不向终端传入自动接受不可信包的参数。
 */
QString installSystemPackage(const QString& type, const QString& path, const QString& target) {
    QProcess process;  ///< PackageKit 处理依赖和系统权限，程序本身不提权。
    process.setProcessEnvironment(cleanEnvironment());
    process.setStandardOutputFile(QProcess::nullDevice());
    process.setStandardErrorFile(QProcess::nullDevice());
    process.start(Pkcon, {"-y", "install-local", path});
    if (!process.waitForStarted(10000))
        return "failed";
    // 系统包管理器可能在等待授权或安装依赖，不能强制终止。
    process.closeWriteChannel();
    if (!process.waitForFinished(-1) || process.exitStatus() != QProcess::NormalExit)
        return "recoveryRequired";
    if (process.exitCode() != 0)
        return "recoveryRequired";
    return ownsApplication(type, target) ? QStringLiteral("restarting") : QStringLiteral("recoveryRequired");
}

/**
 * @brief 只向仍持有原始会话的主程序发送错误分类。
 */
int reject(int socket, const QByteArray& reason) {
    transmit(socket, reason);
    return 1;
}

}  // namespace

/**
 * @brief GUI 和命令行共享安装文件，独立的安装助手通过继承完成锁交接。
 */
bool enterLinuxApplication() {
    // 此时尚未创建 Qt 应用，通过内核提供的路径识别可升级的安装布局。
    const auto binary = QFileInfo("/proc/self/exe").canonicalFilePath();  ///< 真实进程映像。
    const auto mount = qEnvironmentVariable("APPDIR");  ///< AppImage 各次运行的挂载目录可能不同。
    QString target;  ///< 同一镜像的不同挂载点共享外层文件锁。
    if (binary == Installed)
        target = QString::fromLatin1(Installed);
    else if (!mount.isEmpty() && binary == mount + "/usr/bin/easykiconverter")
        target = QFileInfo(qEnvironmentVariable("APPIMAGE")).canonicalFilePath();
    if (target.isEmpty())
        return true;
    instance.value = LinuxUpdate::openInstance(target);
    return instance.value >= 0;
}

/**
 * @brief 当前分发方式须与真实安装位置及包类型一致。
 */
QString linuxDistribution() {
    const auto binary =
        QFileInfo(QCoreApplication::applicationFilePath()).canonicalFilePath();  ///< 不根据文件名猜测安装类型。
    if (binary == Installed && systemTool(Installed) && systemTool(Wrapper)) {
        // 这里只初筛，安装前在工作进程中查询软件包数据库核实归属。
        if (QFileInfo::exists("/var/lib/dpkg/info/easykiconverter.list"))
            return "deb";
        if (QFileInfo::exists("/usr/lib/sysimage/rpm") || QFileInfo::exists("/var/lib/rpm"))
            return "rpm";
        return {};
    }
    const auto path = qEnvironmentVariable("APPIMAGE");  ///< 路径本身不足以证明是可升级镜像。
    const auto mount = qEnvironmentVariable("APPDIR");  ///< 要求与当前进程的实际路径精确匹配。
    if (path.isEmpty() || mount.isEmpty() || binary != mount + "/usr/bin/easykiconverter" ||
        !QDir::isAbsolutePath(mount) || QFileInfo(mount).canonicalFilePath() != mount || !privatePath(path, false) ||
        !QFileInfo(path).isExecutable())
        return {};
    Descriptor file(::open(QFile::encodeName(path).constData(),
                           O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC));  ///< 不跟随软链接。
    return LinuxUpdate::imageHeader(file.value, QSysInfo::buildCpuArchitecture()) ? QStringLiteral("appimage")
                                                                                  : QString();
}

/**
 * @brief 仅为受支持的分发形式建立 Linux 策略。
 */
std::shared_ptr<InstallStrategy> linuxStrategy(const QString& type) {
    if (type == "appimage" || type == "deb" || type == "rpm")
        return std::make_shared<LinuxStrategy>();
    return {};
}

/**
 * @brief 通过桌面环境的协议处理器展示系统包管理入口。
 */
bool openLinuxUpdate() {
    return QDesktopServices::openUrl(QUrl("appstream://io.github.tangsangsimida.easykiconverter"));
}

/**
 * @brief 在主窗口成功启动后确认当前事务的版本及随机标记。
 */
LinuxUpdate::RecoveryResult recoverLinux() {
    const auto type = linuxDistribution();  ///< 当前安装策略。
    if (type.isEmpty())
        return {};
    const auto root =
        records(type == "appimage" ? qEnvironmentVariable("APPIMAGE") : QString::fromLatin1(Wrapper));  ///< 固定位置。
    return LinuxUpdate::recoverTransaction(
        root, type, QCoreApplication::applicationVersion(), qEnvironmentVariable(HealthKey), 15000);
}

/**
 * @brief 健康标记只证明窗口已启动，必须等到助手完成备份清理并提交最终状态。
 */
LinuxUpdate::RecoveryResult LinuxUpdate::recoverTransaction(const QString& root,
                                                            const QString& type,
                                                            const QString& current,
                                                            const QString& nonce,
                                                            int timeoutMs) {
    if (!privatePath(root, true))
        return {};
    const auto path = root + "/transaction.json";  ///< 固定记录位置，不能通过记录指定命令。
    const auto state = readState(path);  ///< 首次读取固定当前事务身份。
    if (state.isEmpty())
        return {};
    const auto log = root + "/update.log";  ///< 只允许打开本程序写入的常规文件。
    const auto logPath = privatePath(log, false) ? log : QString();  ///< 拒绝被替换成符号链接的日志。
    const auto token = state["nonce"].toString();  ///< 旧版事务只有启动令牌。
    const auto id = state.contains("transactionId") ? state["transactionId"].toString() : token;  ///< 不混用两代记录。
    if (!validId(id) || !validId(token) || state["schema"].toInt() != 1)
        return {"recoveryRequired", logPath, QString()};
    auto stage = state["stage"].toString();  ///< 只有助手提交的终态可以显示成功。
    if (stage == "restarting" && token == nonce && state["target"] == current && state["type"] == type) {
        QEventLoop loop;  ///< 仅运行在恢复工作线程，不阻塞界面。
        QFileSystemWatcher watcher;  ///< 原子替换会改变文件标识，因此监听目录。
        const auto refresh = [&]() {
            const auto latest = readState(path);  ///< 不能把后续事务或不完整记录的结果返回给当前会话。
            if (latest["schema"] != state["schema"] || latest["nonce"] != state["nonce"] ||
                latest["transactionId"] != state["transactionId"] || latest["type"] != state["type"] ||
                latest["target"] != state["target"])
                stage = "recoveryRequired";
            else
                stage = latest["stage"].toString();
        };
        QObject::connect(&watcher, &QFileSystemWatcher::directoryChanged, &loop, [&]() {
            refresh();
            if (stage != "restarting")
                loop.quit();
        });
        // 先监听再写回执，无法注册监听时仍在超时后复核助手结果。
        watcher.addPath(root);
        refresh();
        if (stage == "restarting" && writeState(root + "/healthy.json", {{"nonce", nonce}, {"target", current}})) {
            refresh();
            if (stage == "restarting" && timeoutMs > 0) {
                QTimer::singleShot(timeoutMs, &loop, &QEventLoop::quit);
                loop.exec();
                refresh();
            }
        }
    }
    if (stage == "completed" || stage == "cancelled" || stage == "failed" || stage == "rolledBack")
        return {stage, logPath, id};
    // 同一用户自行启动另一实例不能制造健康确认；中断后由用户检查安装目录及备份。
    return {"recoveryRequired", logPath, id};
}

/**
 * @brief 准备及提交一次受限安装事务，执行前独立复核来源和原进程。
 */
int runLinuxUpdateWorker(const QString& arg) {
    bool ok = false;  ///< 只接收通过启动通道继承的合法描述符。
    const int fd = arg.toInt(&ok);
    if (!ok || fd < 3)
        return 1;
    Descriptor parent(initiator(fd));  ///< 无法绑定原进程时不执行任何安装。
    if (parent.value < 0)
        return 1;
    Descriptor channel(fd);  ///< 关闭主程序握手通道。
    if (::fcntl(fd, F_SETFD, FD_CLOEXEC) != 0)
        return 1;
    const auto request = QJsonDocument::fromJson(receive(fd, 10000)).object();  ///< 不使用用户目录中的待执行指令。
    UpdateCandidate item;  ///< 在助手内重新判断适用性。
    if (!authorize(request, item))
        return reject(fd, "trust");
    const auto current = QCoreApplication::applicationVersion();  ///< 旧版本。
    const auto type = item.host.type;  ///< 安装策略。
    const bool image = type == "appimage";  ///< 系统包禁止直接替换安装文件。
    const auto executable =
        image ? qEnvironmentVariable("APPIMAGE") : QString::fromLatin1(Wrapper);  ///< 重启路径由本机决定。
    const auto target = image ? executable : QString::fromLatin1(Installed);  ///< 原生包锁定实际二进制。
    const int inherited = request["instance"].toInt(-1);  ///< 发起端显式传递的安装锁。
    if (inherited < 3 || inherited == fd || !LinuxUpdate::sameFile(AT_FDCWD, QFile::encodeName(target), inherited) ||
        ::fcntl(inherited, F_SETFD, FD_CLOEXEC) != 0)
        return reject(fd, "trust");
    Descriptor lifetime(inherited);  ///< 始终与原进程共用同一把锁，重启时不泄漏。
    const auto root = records(executable);  ///< 私有事务目录。
    if (root.isEmpty())
        return reject(fd, "storage");
    Descriptor lock(::open(QFile::encodeName(root + "/lock").constData(),
                           O_NOFOLLOW | O_CREAT | O_RDWR | O_CLOEXEC | O_NONBLOCK,
                           0600));  ///< 同一目标只能存在一个事务。
    if (lock.value < 0 || ::flock(lock.value, LOCK_EX | LOCK_NB) != 0)
        return reject(fd, "busy");
    const auto package = request["package"].toString();  ///< 文件名已与签名核对。
    if (!privatePath(package, false))
        return reject(fd, "invalid");
    ImageExchange swap;  ///< 未提交时仅回收受控的暂存文件。
    QTemporaryFile local(root + "/package-XXXXXX." + type);  ///< 系统工具只接收事务目录中的私有副本。
    if (image) {
        if (!privatePath(QFileInfo(executable).path(), true) || !QFileInfo(QFileInfo(executable).path()).isWritable())
            return reject(fd, "permission");
        if (!swap.stage(executable, package, item.host.architecture, item.asset.size, item.asset.digest))
            return reject(fd, "storage");
    } else {
        if (!systemTool(Pkcon) || !ownsApplication(type, current))
            return reject(fd, "permission");
        Descriptor original(::open(QFile::encodeName(package).constData(),
                                   O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK));  ///< 限制读取范围。
        if (!local.open())
            return reject(fd, "storage");
        if (LinuxUpdate::digestFile(original.value, local.handle(), item.asset.size) != item.asset.digest)
            return reject(fd, "invalid");
        if (::fsync(local.handle()) != 0)
            return reject(fd, "storage");
    }
    const auto nonce = QUuid::createUuid().toString(QUuid::WithoutBraces);  ///< 关联健康确认，不用于放宽信任检查。
    QJsonObject state{{"schema", 1},
                      {"transactionId", item.transactionId},
                      {"nonce", nonce},
                      {"from", current},
                      {"target", item.version},
                      {"type", type},
                      {"backup", swap.backup()},
                      {"digest", QString::fromLatin1(item.asset.digest.toHex())}};  ///< 原子事务摘要。
    if (!record(root, state, "preparing"))
        return reject(fd, "storage");
    if (!transmit(fd, "ready") || receive(fd, 30000) != "commit" || !transmit(fd, "ack")) {
        record(root, state, "cancelled");
        return 1;
    }
    pollfd wait{parent.value, POLLIN, 0};  ///< 等待主程序释放配置文件和业务资源。
    if (::poll(&wait, 1, 120000) != 1 || !(wait.revents & POLLIN)) {
        LinuxUpdate::shareInstance(lifetime.value);
        record(root, state, "failed");
        return 1;
    }
    if (!LinuxUpdate::reserveInstance(lifetime.value, target) || !item.valid(request["minimum"].toInteger()) ||
        !record(root, state, "installing")) {
        record(root, state, "failed");
        return 1;
    }
    if (image) {
        if (!swap.exchange()) {
            record(root, state, swap.installed() ? "recoveryRequired" : "failed");
            return 1;
        }
    } else {
        if (!privatePath(local.fileName(), false) ||
            LinuxUpdate::digestFile(local.handle(), -1, item.asset.size) != item.asset.digest ||
            !ownsApplication(type, current)) {
            record(root, state, "failed");
            return 1;
        }
        const auto status = installSystemPackage(
            type, local.fileName(), item.version);  ///< 系统安装可能已经改变文件，绝不盲目启动旧版。
        if (status != "restarting") {
            record(root, state, status);
            return 1;
        }
        // 包管理器可能保留原文件，安装结束后允许目标版本重新登记。
        if (!LinuxUpdate::shareInstance(lifetime.value)) {
            record(root, state, "recoveryRequired");
            return 1;
        }
    }
    if (record(root, state, "restarting") && startTarget(root, executable, state)) {
        if (image && !swap.complete()) {
            record(root, state, "recoveryRequired");
            return 1;
        }
        return record(root, state, "completed") ? 0 : 1;
    }
    // 回退只允许完整的旧镜像仍在位且两份文件摘要均未变化。
    const bool rolledBack = image && swap.exchange();
    record(root, state, rolledBack ? "rolledBack" : "recoveryRequired");
    return 1;
}
}  // namespace EasyKiConverter
