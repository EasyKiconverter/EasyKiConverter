/**
 * @file test_linux_update.cpp
 * @brief 在临时目录验证镜像切换、回滚、误匹配和本地文件保护。
 */
#include "update/LinuxInstallStrategy.h"
#include "update/LinuxUpdateFiles.h"

#include <QTemporaryDir>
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
}  // namespace

class TestLinuxUpdate final : public QObject {
    Q_OBJECT
private slots:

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
