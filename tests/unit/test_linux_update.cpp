/**
 * @file test_linux_update.cpp
 * @brief 在临时目录验证镜像切换、回滚、误匹配和本地文件保护。
 */
#include "services/UpdateBackup.h"
#include "update/LinuxInstallStrategy.h"
#include "update/LinuxUpdateFiles.h"

#include <QJsonDocument>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest>

using namespace EasyKiConverter;
using namespace EasyKiConverter::LinuxUpdate;

namespace {
/**
 * @brief 构造不可运行的最小 ELF 头和版本数据，不使用真实系统安装包。
 * @param version 测试数据的最后一个字节。
 */
QByteArray image(char version) {
    QByteArray bytes(64 * 1024 + 43, '\0');  ///< 覆盖跨块读取。
    bytes.replace(0, 6, QByteArray::fromHex("7f454c460201"));
    bytes.replace(8, 3, QByteArray::fromHex("414902"));
    bytes[18] = 62;
    bytes.back() = version;
    return bytes;
}

/**
 * @brief 建立仅属测试进程的可执行镜像。
 */
bool writeFile(const QString& path, const QByteArray& bytes) {
    QFile file(path);  ///< 不修改临时目录外文件。
    return file.open(QIODevice::NewOnly | QIODevice::WriteOnly) && file.write(bytes) == bytes.size() &&
           file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
}

/**
 * @brief 读取临时镜像内容，用于独立验证交换结果。
 */
QByteArray contents(const QString& path) {
    QFile file(path);  ///< 只读检查。
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

/**
 * @brief 模拟助手在收到健康回执后原子提交最终阶段。
 */
bool saveTransaction(const QString& root, const QJsonObject& state) {
    QSaveFile file(root + "/transaction.json");  ///< 与实际事务相同的提交方式。
    const auto bytes = QJsonDocument(state).toJson();  ///< 临时目录中的测试记录。
    return file.open(QIODevice::WriteOnly) && file.setPermissions(QFile::ReadOwner | QFile::WriteOwner) &&
           file.write(bytes) == bytes.size() && file.commit();
}

/**
 * @brief 同一版本的两次安装使用不同的事务标识和一次性启动令牌。
 */
QJsonObject restarting() {
    return {{"schema", 1},
            {"transactionId", QUuid::createUuid().toString(QUuid::WithoutBraces)},
            {"nonce", QUuid::createUuid().toString(QUuid::WithoutBraces)},
            {"type", "appimage"},
            {"target", "3.1.16"},
            {"stage", "restarting"}};
}
}  // namespace

class TestLinuxUpdate final : public QObject {
    Q_OBJECT
private slots:

    /**
     * @brief 主窗口可用只代表健康回执，清理备份失败时必须展示助手最终的恢复提示。
     */
    void waitForFinalRecord() {
        for (const auto stage : {"completed", "recoveryRequired", "failed", "rolledBack"}) {
            QTemporaryDir temp;  ///< 每次安装均使用独立目录。
            QVERIFY(temp.isValid());
            auto state = restarting();  ///< 先发布等待启动的阶段。
            const auto nonce = state["nonce"].toString();  ///< 由助手传给新程序的令牌。
            QVERIFY(saveTransaction(temp.path(), state));
            bool saved = false;  ///< 防止错误地把等待超时当作故障模拟成功。
            QObject scope;  ///< 未执行的回调在退出当前用例时释放。
            QTimer::singleShot(0, &scope, [&]() {
                const auto health =
                    QJsonDocument::fromJson(contents(temp.filePath("healthy.json"))).object();  ///< 读取回执。
                QCOMPARE(health["nonce"].toString(), nonce);
                QCOMPARE(health["target"].toString(), "3.1.16");
                state["stage"] = stage;
                saved = saveTransaction(temp.path(), state);
            });
            const auto result =
                recoverTransaction(temp.path(), "appimage", "3.1.16", nonce, 2000);  ///< 由目录变化唤醒。
            QVERIFY(saved);
            QCOMPARE(std::get<0>(result), QString::fromLatin1(stage));
            QCOMPARE(std::get<2>(result), state["transactionId"].toString());
        }
    }

    /**
     * @brief 超时、令牌错误、其他事务或不兼容的版本不得产生成功提示。
     */
    void rejectUnconfirmedHealth() {
        QTemporaryDir temp;  ///< 没有真实安装或用户数据。
        QVERIFY(temp.isValid());
        auto state = restarting();  ///< 尚未完成的目标。
        const auto id = state["transactionId"].toString();  ///< 本次安装标识。
        const auto nonce = state["nonce"].toString();  ///< 本次启动令牌。
        QVERIFY(saveTransaction(temp.path(), state));
        QCOMPARE(std::get<0>(recoverTransaction(temp.path(), "appimage", "3.1.16", id, 1)), "recoveryRequired");
        QCOMPARE(std::get<0>(recoverTransaction(temp.path(), "appimage", "3.1.15", nonce, 1)), "recoveryRequired");
        QVERIFY(!QFileInfo::exists(temp.filePath("healthy.json")));
        QCOMPARE(std::get<0>(recoverTransaction(temp.path(), "appimage", "3.1.16", nonce, 1)), "recoveryRequired");
        QVERIFY(QFileInfo::exists(temp.filePath("healthy.json")));
        QObject scope;  ///< 模拟同版本的下一次更新替换记录。
        QTimer::singleShot(0, &scope, [&]() {
            state["transactionId"] = QUuid::createUuid().toString(QUuid::WithoutBraces);
            state["stage"] = "completed";
            QVERIFY(saveTransaction(temp.path(), state));
        });
        const auto result = recoverTransaction(temp.path(), "appimage", "3.1.16", nonce, 2000);  ///< 不接管新事务结果。
        QVERIFY(state["transactionId"].toString() != id);
        QCOMPARE(std::get<0>(result), "recoveryRequired");
        QCOMPARE(std::get<2>(result), id);
        state.remove("transactionId");
        QVERIFY(saveTransaction(temp.path(), state));
        const auto legacy = recoverTransaction(temp.path(), "appimage", "3.1.16", {}, 1);  ///< 兼容原有健康记录。
        QCOMPARE(std::get<0>(legacy), "completed");
        QCOMPARE(std::get<2>(legacy), nonce);
    }

    /**
     * @brief 异常退出后状态稳定为 recoveryRequired，同一结果不重复提示，结果变化后重新提示。
     */
    void abnormalExitIsRecoverableWithoutRepeat() {
        QTemporaryDir temp;  ///< 隔离事务目录。
        QVERIFY(temp.isValid());
        auto state = restarting();  ///< 崩溃前的同一笔安装。
        const auto id = state["transactionId"].toString();  ///< 本次事务标识。
        state["stage"] = "installing";  ///< 模拟助手在安装中异常退出。
        QVERIFY(saveTransaction(temp.path(), state));
        const auto first = recoverTransaction(temp.path(), "appimage", "3.1.16", {}, 1);  ///< 无健康回执。
        QCOMPARE(std::get<0>(first), QString("recoveryRequired"));
        QCOMPARE(std::get<2>(first), id);
        QJsonObject prefs;  ///< 启动时持久化的已提示结果。
        QVERIFY(UpdateBackup::remember(prefs, id, std::get<0>(first)));  ///< 首次提示恢复事项。
        const auto again = recoverTransaction(temp.path(), "appimage", "3.1.16", {}, 1);  ///< 再次启动读取同一事务。
        QCOMPARE(std::get<0>(again), QString("recoveryRequired"));
        QCOMPARE(std::get<2>(again), id);
        QVERIFY(!UpdateBackup::remember(prefs, id, std::get<0>(again)));  ///< 同一结果不重复提示。
        state["stage"] = "completed";  ///< 助手或人工处理后落入终态。
        QVERIFY(saveTransaction(temp.path(), state));
        const auto settled = recoverTransaction(temp.path(), "appimage", "3.1.16", {}, 1);  ///< 终态后的恢复读取。
        QCOMPARE(std::get<0>(settled), QString("completed"));
        QCOMPARE(std::get<2>(settled), id);
        QVERIFY(UpdateBackup::remember(prefs, id, std::get<0>(settled)));  ///< 结果变化后重新提示。
    }

    /**
     * @brief 同一镜像允许并行使用，助手继承独占锁直到安装结束，另一安装互不影响。
     */
    void instanceHandoff() {
        QTemporaryDir temp;  ///< 两个镜像放在同一目录，锁不能按父目录划分。
        QVERIFY(temp.isValid());
        const auto app = temp.filePath("first");  ///< 当前升级目标。
        const auto other = temp.filePath("second");  ///< 独立安装。
        QVERIFY(writeFile(app, image('1')));
        QVERIFY(writeFile(other, image('2')));
        {
            Descriptor worker;  ///< 模拟助手继承同一个打开文件描述。
            {
                Descriptor gui(openInstance(app));  ///< 发起升级的窗口。
                QVERIFY(gui.value >= 0);
                QVERIFY(::fcntl(gui.value, F_GETFD) & FD_CLOEXEC);
                {
                    Descriptor cli(openInstance(app));  ///< 同一安装的命令行。
                    QVERIFY(cli.value >= 0);
                    QVERIFY(!reserveInstance(gui.value, app));
                    QVERIFY(!reserveInstance(cli.value, app));
                }
                QVERIFY(!reserveInstance(gui.value, other));
                worker.value = ::dup(gui.value);
                QVERIFY(worker.value >= 0);
                QVERIFY(reserveInstance(gui.value, app));
                QCOMPARE(openInstance(app), -1);
                QVERIFY(shareInstance(gui.value));
                {
                    Descriptor additional(openInstance(app));  ///< 取消交接后恢复正常启动。
                    QVERIFY(additional.value >= 0);
                    QVERIFY(!reserveInstance(gui.value, app));
                }
                QVERIFY(reserveInstance(gui.value, app));
            }
            QCOMPARE(openInstance(app), -1);
            QVERIFY(reserveInstance(worker.value, app));
            Descriptor independent(openInstance(other));  ///< 另一安装仍可使用。
            QVERIFY(independent.value >= 0);
            QVERIFY(reserveInstance(independent.value, other));
        }
        Descriptor restarted(openInstance(app));  ///< 助手退出后锁自动释放。
        QVERIFY(restarted.value >= 0);
        QVERIFY(QFile::rename(app, temp.filePath("moved")));
        QVERIFY(writeFile(app, image('3')));
        QVERIFY(!reserveInstance(restarted.value, app));
    }

    /**
     * @brief 分发类型不能误选其他平台的策略。
     */
    void strategySelection() {
        for (const auto kind : {"appimage", "deb", "rpm"})
            QVERIFY(linuxStrategy(kind));
        for (const auto kind : {"installer", "portable", "msix", "dmg", "", "arch"})
            QVERIFY(!linuxStrategy(kind));
        QVERIFY(runLinuxUpdateWorker("invalid") != 0);
        QVERIFY(runLinuxUpdateWorker("0") != 0);
    }

    /**
     * @brief 测试升级、回退、重装以及多次连续切换。
     */
    void consecutiveSwitches() {
        QTemporaryDir temp;  ///< 独立的临时安装位置。
        QVERIFY(temp.isValid());
        const auto current = temp.filePath("My Application.AppImage");  ///< 带空格的路径。
        const auto note = temp.filePath("用户导出数据");  ///< 目录内非应用文件。
        QVERIFY(writeFile(current, image('1')));
        QVERIFY(writeFile(note, "untouched"));
        for (const auto revision : {'2', '2', '1', '3'}) {
            const auto file = temp.filePath(QUuid::createUuid().toString());  ///< 每次构建独立下载文件。
            const auto body = image(revision);  ///< 本次目标内容。
            QVERIFY(writeFile(file, body));
            ImageExchange swap;  ///< 当前事务。
            QVERIFY(swap.stage(
                current, file, "x86_64", body.size(), QCryptographicHash::hash(body, QCryptographicHash::Sha256)));
            QVERIFY(swap.exchange());
            QVERIFY(swap.installed());
            QCOMPARE(contents(current), body);
            struct stat info{};  ///< 更新后保持原有执行权限。
            QCOMPARE(::stat(QFile::encodeName(current).constData(), &info), 0);
            QCOMPARE(static_cast<int>(info.st_mode & 0777), 0700);
            QVERIFY(swap.complete());
            QVERIFY(!QFileInfo::exists(temp.filePath(swap.backup())));
            QCOMPARE(contents(note), "untouched");
        }
    }

    /**
     * @brief 新镜像未能报告健康时恢复原内容并安全回收文件。
     */
    void failedHealthRollback() {
        QTemporaryDir temp;  ///< 隔离的安装和下载目录。
        QVERIFY(temp.isValid());
        const auto current = temp.filePath("current");  ///< 旧版。
        const auto package = temp.filePath("new");  ///< 新版。
        const auto target = image('2');  ///< 新版内容。
        QVERIFY(writeFile(current, image('1')));
        QVERIFY(writeFile(package, target));
        QString backup;  ///< 暂存路径。
        {
            ImageExchange swap;  ///< 恢复过程。
            QVERIFY(swap.stage(current,
                               package,
                               "x86_64",
                               target.size(),
                               QCryptographicHash::hash(target, QCryptographicHash::Sha256)));
            backup = temp.filePath(swap.backup());
            QVERIFY(swap.exchange());
            QCOMPARE(contents(backup), image('1'));
            {
                Descriptor running(openInstance(current));  ///< 尚未确认健康的进程仍在使用新镜像。
                QVERIFY(running.value >= 0);
                QVERIFY(!swap.exchange());
                QVERIFY(swap.installed());
                QCOMPARE(contents(current), target);
                QCOMPARE(contents(backup), image('1'));
            }
            QVERIFY(swap.exchange());
            QVERIFY(!swap.installed());
            QCOMPARE(contents(current), image('1'));
        }
        QVERIFY(!QFileInfo::exists(backup));
        QCOMPARE(contents(package), target);
    }

    /**
     * @brief 备份被替换或改写后不得回滚或清理用户额外文件。
     */
    void changedBackup() {
        QTemporaryDir temp;  ///< 受控安装位置。
        QVERIFY(temp.isValid());
        const auto current = temp.filePath("current");  ///< 输入镜像。
        const auto package = temp.filePath("download");  ///< 目标文件。
        const auto body = image('2');  ///< 目标内容。
        QVERIFY(writeFile(current, image('1')));
        QVERIFY(writeFile(package, body));
        ImageExchange swap;  ///< 本次交换。
        QVERIFY(swap.stage(
            current, package, "x86_64", body.size(), QCryptographicHash::hash(body, QCryptographicHash::Sha256)));
        QVERIFY(swap.exchange());
        const auto backup = temp.filePath(swap.backup());  ///< 用户修改的备份文件名。
        QVERIFY(QFile::rename(backup, temp.filePath("original")));
        QVERIFY(writeFile(backup, "user data"));
        QVERIFY(!swap.exchange());
        QVERIFY(!swap.complete());
        QCOMPARE(contents(backup), "user data");
        QCOMPARE(contents(current), body);
    }

    /**
     * @brief 错误架构、摘要或长度不生成可用暂存文件，链接不被跟随。
     */
    void rejectMismatch() {
        QTemporaryDir temp;  ///< 隔离夹具。
        QVERIFY(temp.isValid());
        const auto current = temp.filePath("current");  ///< 原始文件。
        const auto package = temp.filePath("download");  ///< 下载的独立副本。
        const auto link = temp.filePath("alias");  ///< 不可信链接。
        const auto body = image('2');  ///< 待测内容。
        const auto digest = QCryptographicHash::hash(body, QCryptographicHash::Sha256);  ///< 预期摘要。
        QVERIFY(writeFile(current, image('1')));
        QVERIFY(writeFile(package, body));
        QVERIFY(QFile::link(package, link));
        QVERIFY(!ImageExchange().stage(current, link, "x86_64", body.size(), digest));
        QVERIFY(!ImageExchange().stage(current, package, "arm64", body.size(), digest));
        QVERIFY(!ImageExchange().stage(current, package, "x86_64", body.size() - 1, digest));
        QVERIFY(!ImageExchange().stage(current, package, "x86_64", body.size(), QByteArray(32, 'x')));
        QCOMPARE(contents(current), image('1'));
        QCOMPARE(contents(package), body);
        QVERIFY(QFileInfo(link).isSymLink());
    }
};

QTEST_GUILESS_MAIN(TestLinuxUpdate)
#include "test_linux_update.moc"
