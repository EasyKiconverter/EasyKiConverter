/**
 * @file InstallStrategy.cpp
 * @brief 按运行时分发身份将已验证目标交给平台实现。
 */
#include "InstallStrategy.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QThread>
#ifdef Q_OS_WIN
#    include "update/WindowsUpdateBridge.h"
#elif defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
#    include "update/LinuxInstallStrategy.h"
#elif defined(Q_OS_MACOS)
#    include "update/MacInstallStrategy.h"
#endif

namespace EasyKiConverter {
#ifdef Q_OS_WIN
namespace {
/**
 * @brief 普通用户进程只交接固定参数，助手自行复核安装目录、签名和锁。
 */
class WindowsStrategy final : public InstallStrategy {
public:
    /**
     * @brief 移交前检查安装程序证书和本目录的活动实例。
     */
    QString prepare(const UpdateCandidate& candidate,
                    const QString& path,
                    quint64 minimum,
                    bool explicitChoice) override {
        Install::Request request;  ///< 源自服务端已验签的内部记录。
        request.package = QDir::toNativeSeparators(path).toStdWString();
        request.current = QCoreApplication::applicationVersion().toStdString();
        request.target = candidate.version.toStdString();
        request.transactionId = candidate.transactionId.toStdString();
        request.channel = candidate.channel.toStdString();
        request.distribution = candidate.host.type.toStdString();
        request.architecture = candidate.host.architecture.toStdString();
        request.digest = candidate.asset.digest.toHex().toStdString();
        request.manifest = candidate.manifest.toStdString();
        request.signature = candidate.signature.toStdString();
        request.size = candidate.asset.size;
        request.minimumSequence = minimum;
        request.explicitChoice = explicitChoice;
        if (request.distribution == "installer" && !Install::verifyPublisher(request.package))
            return "trust";
        if (!Install::inspectInstances())
            return "busy";
        return QString::fromStdString(m_worker.prepare(request));
    }

    bool commit() override {
        return m_worker.commit();
    }

    void cancel() override {
        m_worker.cancel();
    }

private:
    Install::Handoff m_worker;  ///< 同一次握手的句柄与生命周期。
};
}  // namespace
#endif

/**
 * @brief 选择系统分发对应的安装策略。
 */
std::shared_ptr<InstallStrategy> InstallStrategy::create(const QString& type) {
#ifdef Q_OS_WIN
    if (type == "installer" || type == "portable")
        return std::make_shared<WindowsStrategy>();
#elif defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
    return linuxStrategy(type);

#else
    Q_UNUSED(type);
#endif
    return {};
}

QPair<QString, QString> InstallStrategy::recover() {
#ifdef Q_OS_WIN
    Install::reportHealthy();
    Install::cleanupWorkers();
    auto status = Install::lastResult();  ///< 等待助手持久化健康确认，禁止阻塞界面线程。
    if (status == "restarting") {
        QThread::sleep(3);
        status = Install::lastResult();
        Install::cleanupWorkers();
    }
    return {QString::fromStdString(status), QString::fromStdWString(Install::logPath())};
#elif defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
    return recoverLinux();
#elif defined(Q_OS_MACOS)
    prepareMacUpdater();
    return {};
#else
    return {};
#endif
}

/**
 * @brief 调用固定的系统更新入口。
 */
bool InstallStrategy::openSystemUpdate() {
#ifdef Q_OS_WIN
    return UpdateDistribution::local().type == "msix" &&
           QDesktopServices::openUrl(QUrl("ms-windows-store://downloadsandupdates"));
#elif defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
    return openLinuxUpdate();

#else
    return false;
#endif
}
}  // namespace EasyKiConverter
