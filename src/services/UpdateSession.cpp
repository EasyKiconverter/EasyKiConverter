/**
 * @file UpdateSession.cpp
 * @brief 约束更新状态转换，将耗时验证和安装准备放在工作线程。
 */
#include "UpdateSession.h"

#include "ConfigService.h"
#include "InstallStrategy.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QJsonDocument>
#include <QMetaEnum>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>
#include <QtConcurrent/QtConcurrentRun>

namespace EasyKiConverter {
UpdateSession::UpdateSession(UpdateDownloadService& download) : m_download(download) {
    connect(&download, &UpdateDownloadService::changed, this, &UpdateSession::reflectDownload);
    m_poll.setInterval(750);
    connect(&m_poll, &QTimer::timeout, this, [this]() {
        if (waiting() && !m_onExit && m_guard && m_guard())
            prepare();
    });
}

UpdateSession::~UpdateSession() {
    if (m_strategy && m_phase != Phase::Installing)
        m_strategy->cancel();
}

/**
 * @brief 向界面提供枚举名称。
 */
QString UpdateSession::state() const {
    return QString::fromLatin1(QMetaEnum::fromType<Phase>().valueToKey(static_cast<int>(m_phase)));
}

/**
 * @brief 将错误映射为可翻译的稳定标识。
 */
QString UpdateSession::reason() const {
    return QString::fromLatin1(QMetaEnum::fromType<Error>().valueToKey(static_cast<int>(m_error)));
}

/**
 * @brief 限制每个阶段允许到达的后继阶段。
 */
bool UpdateSession::allowed(Phase from, Phase to) {
    using P = Phase;
    if (from == to)
        return false;
    /**
     * @brief 关键交接状态不能由普通查询覆盖。
     */
    switch (from) {
        case P::Preparing:
            return to == P::Installing || to == P::Cancelled || to == P::Failed || to == P::Invalidated;
        case P::WaitingForTasks:
            return to == P::Preparing || to == P::Cancelled || to == P::Failed || to == P::Invalidated;
        case P::Installing:
            return to == P::Restarting || to == P::Failed || to == P::RecoveryRequired;
        case P::Restarting:
            return to == P::Completed || to == P::Recovering || to == P::RecoveryRequired;
        case P::Recovering:
            return to == P::Completed || to == P::Failed || to == P::RolledBack || to == P::RecoveryRequired ||
                   to == P::Cancelled || to == P::Idle;
        case P::Downloading:
            return to == P::Paused || to == P::Verifying || to == P::Failed || to == P::Invalidated ||
                   to == P::Cancelled;
        case P::Paused:
            return to == P::Downloading || to == P::Verifying || to == P::Failed || to == P::Invalidated ||
                   to == P::Cancelled;
        case P::Verifying:
            return to == P::Paused || to == P::Ready || to == P::Invalidated || to == P::Failed || to == P::Cancelled ||
                   to == P::Downloading || to == P::Idle;
        default:
            if (to == P::Preparing || to == P::WaitingForTasks)
                return from == P::Ready || from == P::Failed || from == P::Cancelled;
            return to == P::Idle || to == P::Checking || to == P::UpToDate || to == P::Available ||
                   to == P::Downloading || to == P::Verifying || to == P::Failed || to == P::Invalidated ||
                   (to == P::Recovering && from == P::Idle);
    }
}

/**
 * @brief 拒绝非法状态跳转，允许更新同阶段的错误。
 */
bool UpdateSession::transition(Phase next, Error error) {
    if (!allowed(m_phase, next)) {
        if (next == m_phase && error != m_error) {
            m_error = error;
            emit changed();
        }
        return false;
    }
    m_phase = next;
    m_error = error;
    emit changed();
    return true;
}

/**
 * @brief 检查结果不能覆盖正在执行的工作。
 */
void UpdateSession::checked(Phase next) {
    if (!waiting() && !locked() && !m_download.active() && m_download.state() != "complete")
        transition(next, next == Phase::Failed ? Error::Network : Error::None);
}

/**
 * @brief 同步下载器状态并处理已交付文件失效。
 */
void UpdateSession::reflectDownload() {
    const auto state = m_download.state();  ///< 传输服务完成实际读写后才推进状态。
    if (locked() || waiting()) {
        if (state == "invalidated") {
            cancel();
            transition(Phase::Invalidated, Error::Invalid);
        }
        return;
    }
    if (state == "downloading")
        transition(Phase::Downloading);
    else if (state == "paused")
        transition(Phase::Paused);
    else if (state == "verifying")
        transition(Phase::Verifying);
    else if (state == "complete") {
        if (m_phase != Phase::Ready)
            transition(Phase::Verifying);
        transition(Phase::Ready);
    } else if (state == "invalidated")
        transition(Phase::Invalidated, Error::Invalid);
    else if (state == "network")
        transition(Phase::Failed, Error::Network);
    else if (state == "storage")
        transition(Phase::Failed, Error::Storage);
    else if (state == "invalid")
        transition(Phase::Failed, Error::Trust);
    else if (state == "cancelled")
        transition(Phase::Cancelled);
    else if (state == "idle")
        transition(Phase::Idle);
}

/**
 * @brief 后台读取上次结果，健康确认不等待网络。
 */
void UpdateSession::recover() {
    const bool started = transition(Phase::Recovering);  ///< 用户可能已经开始一次检查。
    auto* watcher = new QFutureWatcher<QPair<QString, QString>>(this);  ///< 日志及文件检查留在后台。
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, started]() {
        const auto outcome = watcher->result();  ///< 已验证的状态及日志位置。
        watcher->deleteLater();
        m_log = outcome.second;
        const QString key = "lastResult";  ///< 相同事务结果只提示一次。
        const auto fingerprint =
            outcome.first + ":" +
            QString::number(QFileInfo(m_log).lastModified().toSecsSinceEpoch());  ///< 日志更新时间区分不同事务。
        auto* config = ConfigService::instance();  ///< 记录已提示结果。
        auto options = config->updatePreferences();  ///< 只保存提示标识。
        if (!outcome.first.isEmpty() && options[key].toString() != fingerprint) {
            m_result = outcome.first;
            options[key] = fingerprint;
            config->setUpdatePreferences(options);
        }
        if (started && m_phase == Phase::Recovering) {
            if (m_result == "completed")
                transition(Phase::Completed);
            else if (m_result == "rolledBack")
                transition(Phase::RolledBack);
            else if (m_result == "cancelled")
                transition(Phase::Cancelled);
            else if (m_result == "failed")
                transition(Phase::Failed, Error::Installation);
            else if (!m_result.isEmpty())
                transition(Phase::RecoveryRequired, Error::Installation);
            else
                transition(Phase::Idle);
            if (m_download.state() != "idle")
                reflectDownload();
        }
        emit changed();
    });
    watcher->setFuture(QtConcurrent::run(&InstallStrategy::recover));
}

/**
 * @brief 在系统查看器打开策略给出的日志。
 */
void UpdateSession::openLog() const {
    if (!m_log.isEmpty())
        QDesktopServices::openUrl(QUrl::fromLocalFile(m_log));
}

/**
 * @brief 关闭结果提示但不改写事务记录。
 */
void UpdateSession::acknowledge() {
    m_result.clear();
    emit changed();
}

/**
 * @brief 锁定已确认制品及执行时机。
 */
QString UpdateSession::schedule(const UpdateCandidate& candidate, const QString& when, bool explicitChoice) {
    if (!m_guard || waiting() || locked() || m_download.active())
        return "busy";
    if (m_download.state() != "complete" || candidate.version != m_download.version() ||
        candidate.signature.isEmpty() || candidate.asset.digest != m_download.downloadedAsset().digest ||
        candidate.asset.url != m_download.downloadedAsset().url ||
        candidate.asset.size != m_download.downloadedAsset().size)
        return "invalid";
    if (when != "now" && when != "exit" && when != "tasks")
        return "invalid";
    if (when == "now" && !m_guard())
        return "busy";
    m_pending = candidate;
    m_pending.transactionId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    m_explicit = explicitChoice;
    m_onExit = when == "exit";
    if (!transition(Phase::WaitingForTasks))
        return "busy";
    if (when == "tasks")
        m_poll.start();
    if (when == "now")
        prepare();
    return {};
}

/**
 * @brief 正常退出时等待助手握手，避免最小化到托盘。
 */
bool UpdateSession::interceptExit() {
    if (locked())
        return m_phase != Phase::Installing;
    if (!waiting())
        return false;
    if (!m_guard || !m_guard()) {
        m_onExit = false;
        m_poll.start();
    } else
        prepare();
    return true;
}

/**
 * @brief 只允许在最终提交前撤销请求。
 */
void UpdateSession::cancel() {
    if (m_committing || (!waiting() && m_phase != Phase::Preparing))
        return;
    m_poll.stop();
    if (m_strategy)
        m_strategy->cancel();
    m_strategy.reset();
    m_pending = {};
    transition(Phase::Cancelled);
}

/**
 * @brief 异步检查制品和安装助手，失败时保留主进程。
 */
void UpdateSession::prepare() {
    if (!waiting() || !m_guard || !m_guard())
        return;
    m_poll.stop();
    m_strategy = InstallStrategy::create(m_pending.host.type);
    if (!m_strategy) {
        transition(Phase::Failed, Error::Compatibility);
        return;
    }
    if (!transition(Phase::Preparing))
        return;
    const auto strategy = m_strategy;  ///< 回调只接受当前握手。
    const auto file =
        QDir(m_download.folder().toLocalFile()).filePath(m_pending.asset.url.fileName());  ///< 已认证的文件名。
    const auto prefs = ConfigService::instance()->updatePreferences();  ///< 自动安装不得倒退。
    if (!m_explicit && !m_pending.meetsFloor(prefs)) {
        m_strategy.reset();
        transition(Phase::Failed, Error::Trust);
        return;
    }
    const quint64 minimum =
        m_explicit ? 0 : prefs["sequence-" + m_pending.channel].toInteger();  ///< 仅用户明确选择的版本允许回退。
    auto* watcher = new QFutureWatcher<QString>(this);  ///< 后台握手的完成通知。
    connect(watcher, &QFutureWatcherBase::finished, this, [this, strategy, watcher]() {
        const auto result = watcher->result();  ///< 受限的状态码，不携带外部可执行文本。
        watcher->deleteLater();
        if (strategy != m_strategy || m_phase != Phase::Preparing)
            return;
        Error failure = Error::None;  ///< 任何失败都保留当前运行实例。
        if (result == "invalid")
            failure = Error::Invalid;
        else if (result == "trust")
            failure = Error::Trust;
        else if (result == "timeout")
            failure = Error::Timeout;
        else if (result == "permission")
            failure = Error::Permission;
        else if (result == "storage")
            failure = Error::Storage;
        else if (result == "busy" || !m_guard || !m_guard() || m_download.active())
            failure = Error::Busy;
        else if (!result.isEmpty())
            failure = Error::Launch;

        if (failure != Error::None) {
            strategy->cancel();
            m_strategy.reset();
            if (failure == Error::Invalid)
                m_download.invalidate();
            else
                transition(Phase::Failed, failure);
            return;
        }
        commitPrepared();
    });
    watcher->setFuture(QtConcurrent::run([strategy, file, minimum, candidate = m_pending, choice = m_explicit]() {
        if (!candidate.valid(minimum) || UpdateDistribution::local().type != candidate.host.type)
            return QStringLiteral("trust");
        QFile package(file);  ///< 最终交接前再次检查实际文件，不能仅依赖下载时状态。
        QCryptographicHash hash(QCryptographicHash::Sha256);  ///< 对已打开的文件进行分块校验。
        if (QFileInfo(file).isSymLink() || !package.open(QIODevice::ReadOnly) ||
            package.size() != candidate.asset.size || !hash.addData(&package) ||
            hash.result() != candidate.asset.digest)
            return QStringLiteral("invalid");
        package.close();
        return strategy->prepare(candidate, file, minimum, choice);
    }));
}

/**
 * @brief 将配置和工作列表保存到独立恢复点，收到提交确认才允许退出。
 */
void UpdateSession::commitPrepared() {
    const auto strategy = m_strategy;  ///< 保持助手和握手通道存活。
    const auto snapshot = ConfigService::instance()->updateSnapshot();  ///< 不覆盖便携目录的用户配置。
    const auto components = m_workspace ? m_workspace() : QStringList();  ///< 支持未导出的元件列表。
    m_committing = true;
    emit changed();
    auto* watcher = new QFutureWatcher<Error>(this);  ///< 完成信号在主线程执行。
    connect(watcher, &QFutureWatcherBase::finished, this, [this, strategy, watcher]() {
        const auto result = watcher->result();  ///< 存储故障与提交失败需区分。
        watcher->deleteLater();
        m_committing = false;
        if (result != Error::None) {
            strategy->cancel();
            m_strategy.reset();
            transition(Phase::Failed, result);
            return;
        }
        transition(Phase::Installing);
        emit exitApproved();
    });
    watcher->setFuture(QtConcurrent::run([strategy, snapshot, components]() {
        const auto root =
            QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);  ///< 独立于程序替换目录。
        const auto dir =
            root + "/update-backups/" + QUuid::createUuid().toString(QUuid::WithoutBraces);  ///< 不覆盖已有恢复点。
        if (root.isEmpty() || !QDir().mkpath(dir))
            return Error::Storage;
        // 不使用普通截断写入，拒绝写入不完整的恢复点。
        const auto save = [&](const QString& name, const QByteArray& bytes) {
            QSaveFile file(dir + "/" + name);  ///< 保存权限限制为当前用户。
            return file.open(QIODevice::WriteOnly) &&
                   file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner) &&
                   file.write(bytes) == bytes.size() && file.commit();
        };
        if (!save("config.json", snapshot) ||
            !save("components.json", QJsonDocument(QJsonArray::fromStringList(components)).toJson()))
            return Error::Storage;
        return strategy->commit() ? Error::None : Error::Launch;
    }));
}

}  // namespace EasyKiConverter
