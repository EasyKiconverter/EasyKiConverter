#include "services/export/TempFileManager.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QScopeGuard>
#include <QSemaphore>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>

#include <future>

using namespace EasyKiConverter;

class TestTempFileManager : public QObject {
    Q_OBJECT

private slots:

    /**
     * @brief 在全新应用目录下同时提交符号和封装，核对两个独立备份事务。
     */
    void concurrentFirstBackup() {
        const QString previous = QCoreApplication::applicationName();  ///< 原始测试身份。
        const QString isolated = "easyki-test-" + QUuid::createUuid().toString(QUuid::Id128);  ///< 独立应用子目录。
        QCoreApplication::setApplicationName(isolated);
        const QString root = backupRootPath();  ///< 本轮私有备份目录。
        const auto restore = qScopeGuard([&] {
            QCoreApplication::setApplicationName(previous);
            // 仅清理本次随机命名的测试目录。
            QDir parent = QFileInfo(root).absoluteDir();  ///< 独立应用目录。
            if (parent.dirName() == isolated)
                parent.removeRecursively();
        });  ///< 恢复应用身份并回收测试备份。
        QVERIFY(!QFileInfo::exists(root));
        QTemporaryDir output;  ///< 两个并行阶段的输出目录。
        QVERIFY(output.isValid());
        QSemaphore ready;  ///< 两个阶段准备就绪的计数。
        QSemaphore start;  ///< 同步开始创建备份。
        // name 为独立的目标文件名，分别模拟两个阶段。
        const auto commit = [&](const QString& name) {
            TempFileManager manager;  ///< 每个阶段持有各自的管理器。
            manager.setOutputPath(output.path());
            const QString path = output.filePath(name);  ///< 已有输出文件。
            const QString source = path + ".new";  ///< 待提交的新文件。
            const bool prepared = writeFile(path, "before") && writeFile(source, "after");  ///< 准备结果。
            ready.release();
            if (!start.tryAcquire(1, 10000))
                return false;
            return prepared && manager.commitWithBackup(source, path);
        };
        auto symbol = std::async(std::launch::async, commit, QStringLiteral("symbol"));  ///< 符号提交结果。
        auto footprint = std::async(std::launch::async, commit, QStringLiteral("footprint"));  ///< 封装提交结果。
        const bool bothReady = ready.tryAcquire(2, 10000);  ///< 两个阶段是否均按时就绪。
        start.release(2);
        QVERIFY(bothReady);
        QVERIFY(symbol.get());
        QVERIFY(footprint.get());
        for (const auto& name : QStringList{"symbol", "footprint"}) {  ///< 本轮检查的文件名。
            const QString path = output.filePath(name);  ///< 最终输出路径。
            QCOMPARE(readFile(path), QByteArray("after"));
            QCOMPARE(readFile(committedBackupPathFor(path)), QByteArray("before"));
        }
    }

    // 验证符号临时文件提交后会移动到目标位置并注销临时文件。
    /**
     * @brief 验证 symbolTempFileCommitMovesFileAndUnregistersIt 测试场景。
     */
    void symbolTempFileCommitMovesFileAndUnregistersIt() {
        // tempDir：测试使用的文件系统路径。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        // manager：被测管理器实例。
        TempFileManager manager;
        manager.setOutputPath(tempDir.path());
        QSignalSpy commitSpy(&manager, &TempFileManager::commitCompleted);

        const QString tempPath =
            manager.createSymbolTempPath(QStringLiteral("FixtureLib"), QStringLiteral(".kicad_sym"));
        QVERIFY(!tempPath.isEmpty());
        QVERIFY(writeFile(tempPath, QByteArrayLiteral("symbol library")));

        // finalPath：测试使用的文件系统路径。
        const QString finalPath = QDir(tempDir.path()).filePath(QStringLiteral("FixtureLib.kicad_sym"));
        QVERIFY(manager.commit(finalPath));

        QCOMPARE(commitSpy.count(), 1);
        QCOMPARE(commitSpy.at(0).at(0).toString(), finalPath);
        QCOMPARE(commitSpy.at(0).at(1).toBool(), true);
        QCOMPARE(readFile(finalPath), QByteArrayLiteral("symbol library"));
        QVERIFY(!QFile::exists(tempPath));
        QVERIFY(!QDir(QDir(tempDir.path()).filePath(QStringLiteral(".tmp"))).exists());
        QVERIFY(manager.registeredTempFiles().isEmpty());
    }

    // 验证一个管理器提交时不会删除其他管理器仍在使用的临时目录。
    /**
     * @brief 验证 sharedTempDirectorySurvivesOtherManagerCommit 测试场景。
     */
    void sharedTempDirectorySurvivesOtherManagerCommit() {
        // tempDir：测试使用的文件系统路径。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        // firstManager：被测管理器实例。
        TempFileManager firstManager;
        // secondManager：被测管理器实例。
        TempFileManager secondManager;
        firstManager.setOutputPath(tempDir.path());
        secondManager.setOutputPath(tempDir.path());

        const QString firstTempPath =
            firstManager.createSymbolTempPath(QStringLiteral("First"), QStringLiteral(".kicad_sym"));
        QVERIFY(writeFile(firstTempPath, QByteArrayLiteral("first")));
        // firstFinalPath：测试使用的文件系统路径。
        const QString firstFinalPath = QDir(tempDir.path()).filePath(QStringLiteral("First.kicad_sym"));
        QVERIFY(firstManager.commit(firstFinalPath));
        QVERIFY(QDir(firstManager.tempDirectory()).exists());

        const QString secondTempPath =
            secondManager.createSymbolTempPath(QStringLiteral("Second"), QStringLiteral(".kicad_sym"));
        QVERIFY(writeFile(secondTempPath, QByteArrayLiteral("second")));
        secondManager.rollbackAll();
        QVERIFY(QDir(firstManager.tempDirectory()).exists());
    }

    // 验证共享临时目录清理不会删除其他管理器仍在使用的文件。
    /**
     * @brief 验证 sharedTempDirectorySkipsCleanupWhileInUse 测试场景。
     */
    void sharedTempDirectorySkipsCleanupWhileInUse() {
        // tempDir：测试使用的文件系统路径。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        // firstManager：被测管理器实例。
        TempFileManager firstManager;
        // secondManager：被测管理器实例。
        TempFileManager secondManager;
        firstManager.setOutputPath(tempDir.path());
        secondManager.setOutputPath(tempDir.path());

        const QString tempPath =
            firstManager.createSymbolTempPath(QStringLiteral("Shared"), QStringLiteral(".kicad_sym"));
        QVERIFY(writeFile(tempPath, QByteArrayLiteral("shared")));

        secondManager.cleanupTempDirectory();
        QVERIFY(QFile::exists(tempPath));

        secondManager.cleanupOrphanedTempFiles();
        QVERIFY(QFile::exists(tempPath));
    }

    // 验证同一阶段的其余元器件尚未写入时，提交不会删除共享临时目录。
    /**
     * @brief 验证 commitKeepsTempDirectoryWhileOtherTempFilesPending 测试场景。
     */
    void commitKeepsTempDirectoryWhileOtherTempFilesPending() {
        // tempDir：测试使用的文件系统路径。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        // manager：被测管理器实例。
        TempFileManager manager;
        manager.setOutputPath(tempDir.path());

        // firstTempPath：首个元器件登记但尚未写入的临时路径。
        const QString firstTempPath = manager.createTempFilePath(QStringLiteral("C3014349"), QStringLiteral(".pdf"));
        // secondTempPath：第二个元器件登记但尚未写入的临时路径。
        const QString secondTempPath = manager.createTempFilePath(QStringLiteral("C3014350"), QStringLiteral(".pdf"));
        QVERIFY(!firstTempPath.isEmpty());
        QVERIFY(!secondTempPath.isEmpty());

        QVERIFY(writeFile(firstTempPath, QByteArrayLiteral("first datasheet")));
        QVERIFY(manager.commitWithBackup(firstTempPath, QDir(tempDir.path()).filePath(QStringLiteral("C3014349.pdf"))));

        // 第二个元器件随后才落盘，临时目录必须仍然存在。
        QVERIFY2(QDir(manager.tempDirectory()).exists(),
                 "Shared temp directory must survive while a registered temp file is still pending");
        QVERIFY2(writeFile(secondTempPath, QByteArrayLiteral("second datasheet")),
                 "Pending component must still be able to write its temp file");
        QVERIFY(
            manager.commitWithBackup(secondTempPath, QDir(tempDir.path()).filePath(QStringLiteral("C3014350.pdf"))));

        // 全部临时路径提交完成后才回收空目录。
        QVERIFY(!QDir(QDir(tempDir.path()).filePath(QStringLiteral(".tmp"))).exists());
        QVERIFY(manager.registeredTempFiles().isEmpty());
    }

    // 验证临时目录提交会替换已有目标目录。
    /**
     * @brief 验证 tempDirectoryCommitMovesDirectoryAndReplacesExistingTarget 测试场景。
     */
    void tempDirectoryCommitMovesDirectoryAndReplacesExistingTarget() {
        // tempDir：测试使用的文件系统路径。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        // manager：被测管理器实例。
        TempFileManager manager;
        manager.setOutputPath(tempDir.path());

        // finalDirPath：测试使用的文件系统路径。
        const QString finalDirPath = QDir(tempDir.path()).filePath(QStringLiteral("Fixture.pretty"));
        QVERIFY(QDir().mkpath(finalDirPath));
        QVERIFY(writeFile(QDir(finalDirPath).filePath(QStringLiteral("old.kicad_mod")), QByteArrayLiteral("old")));

        // tempDirPath：测试使用的文件系统路径。
        const QString tempDirPath = manager.createTempDirectoryPath(QStringLiteral("Fixture.pretty"));
        QVERIFY(!tempDirPath.isEmpty());
        QVERIFY(QDir().mkpath(tempDirPath));
        QVERIFY(writeFile(QDir(tempDirPath).filePath(QStringLiteral("new.kicad_mod")), QByteArrayLiteral("new")));

        QVERIFY(manager.commitDirectory(finalDirPath));

        QVERIFY(!QDir(tempDirPath).exists());
        QVERIFY(!QDir(QDir(tempDir.path()).filePath(QStringLiteral(".tmp"))).exists());
        QVERIFY(!QFile::exists(QDir(finalDirPath).filePath(QStringLiteral("old.kicad_mod"))));
        QCOMPARE(readFile(QDir(finalDirPath).filePath(QStringLiteral("new.kicad_mod"))), QByteArrayLiteral("new"));
        QVERIFY(manager.registeredTempFiles().isEmpty());
    }

    // 验证文件提交会备份已有目标文件。
    /**
     * @brief 验证 fileCommitBacksUpExistingTarget 测试场景。
     */
    void fileCommitBacksUpExistingTarget() {
        // tempDir：测试使用的文件系统路径。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        // manager：被测管理器实例。
        TempFileManager manager;
        manager.setOutputPath(tempDir.path());

        // finalPath：测试使用的文件系统路径。
        const QString finalPath = QDir(tempDir.path()).filePath(QStringLiteral("FixtureLib.kicad_sym"));
        QVERIFY(writeFile(finalPath, QByteArrayLiteral("old symbol library")));

        const QString tempPath =
            manager.createSymbolTempPath(QStringLiteral("FixtureLib"), QStringLiteral(".kicad_sym"));
        QVERIFY(writeFile(tempPath, QByteArrayLiteral("new symbol library")));

        QVERIFY(manager.commit(finalPath));

        QCOMPARE(readFile(finalPath), QByteArrayLiteral("new symbol library"));
        // backupPath：测试使用的文件系统路径。
        const QString backupPath = committedBackupPathFor(finalPath);
        QVERIFY2(!backupPath.isEmpty(), "Committed manifest should retain the old file backup");
        QCOMPARE(readFile(backupPath), QByteArrayLiteral("old symbol library"));
        QDir(QFileInfo(backupPath).absoluteDir().absolutePath()).removeRecursively();
    }

    // 验证目录提交会备份已有目标目录。
    /**
     * @brief 验证 directoryCommitBacksUpExistingTarget 测试场景。
     */
    void directoryCommitBacksUpExistingTarget() {
        // tempDir：测试使用的文件系统路径。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        // manager：被测管理器实例。
        TempFileManager manager;
        manager.setOutputPath(tempDir.path());

        // finalDirPath：测试使用的文件系统路径。
        const QString finalDirPath = QDir(tempDir.path()).filePath(QStringLiteral("Fixture.pretty"));
        QVERIFY(QDir().mkpath(finalDirPath));
        QVERIFY(writeFile(QDir(finalDirPath).filePath(QStringLiteral("old.kicad_mod")), QByteArrayLiteral("old")));

        // tempDirPath：测试使用的文件系统路径。
        const QString tempDirPath = manager.createTempDirectoryPath(QStringLiteral("Fixture.pretty"));
        QVERIFY(QDir().mkpath(tempDirPath));
        QVERIFY(writeFile(QDir(tempDirPath).filePath(QStringLiteral("new.kicad_mod")), QByteArrayLiteral("new")));

        QVERIFY(manager.commitDirectory(finalDirPath));

        QCOMPARE(readFile(QDir(finalDirPath).filePath(QStringLiteral("new.kicad_mod"))), QByteArrayLiteral("new"));
        // backupPath：测试使用的文件系统路径。
        const QString backupPath = committedBackupPathFor(finalDirPath);
        QVERIFY2(!backupPath.isEmpty(), "Committed manifest should retain the old directory backup");
        QCOMPARE(readFile(QDir(backupPath).filePath(QStringLiteral("old.kicad_mod"))), QByteArrayLiteral("old"));
        QDir(QFileInfo(backupPath).absoluteDir().absolutePath()).removeRecursively();
    }

    // 验证未完成事务恢复时会还原缺失的最终文件。
    /**
     * @brief 验证 recoverIncompleteTransactionRestoresMissingFinalFile 测试场景。
     */
    void recoverIncompleteTransactionRestoresMissingFinalFile() {
        // tempDir：测试使用的文件系统路径。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        // backupDir：测试使用的文件系统路径。
        const QString backupDir = backupRootPath() + QDir::separator() + QStringLiteral("unit_recovery_tx");
        QDir(backupDir).removeRecursively();
        QVERIFY(QDir().mkpath(backupDir));

        // finalPath：测试使用的文件系统路径。
        const QString finalPath = QDir(tempDir.path()).filePath(QStringLiteral("recover.kicad_sym"));
        // backupPath：测试使用的文件系统路径。
        const QString backupPath = QDir(backupDir).filePath(QStringLiteral("recover.kicad_sym"));
        // tempPath：测试使用的文件系统路径。
        const QString tempPath = QDir(tempDir.path()).filePath(QStringLiteral("recover.tmp"));
        QVERIFY(writeFile(backupPath, QByteArrayLiteral("old")));
        QVERIFY(writeFile(tempPath, QByteArrayLiteral("new")));

        // entry：测试使用的缓存或元器件对象。
        QJsonObject entry;
        entry.insert(QStringLiteral("finalPath"), finalPath);
        entry.insert(QStringLiteral("backupPath"), backupPath);
        entry.insert(QStringLiteral("tempPath"), tempPath);
        entry.insert(QStringLiteral("isDirectory"), false);
        entry.insert(QStringLiteral("existedBefore"), true);

        // manifest：导出清单对象。
        QJsonObject manifest;
        manifest.insert(QStringLiteral("transactionId"), QStringLiteral("unit_recovery_tx"));
        manifest.insert(QStringLiteral("outputRoot"), tempDir.path());
        manifest.insert(QStringLiteral("committed"), false);
        manifest.insert(QStringLiteral("entries"), QJsonArray{entry});
        QVERIFY(writeFile(QDir(backupDir).filePath(QStringLiteral("manifest.json")),
                          QJsonDocument(manifest).toJson(QJsonDocument::Indented)));

        QVERIFY(TempFileManager::recoverIncompleteTransactions());

        QCOMPARE(readFile(finalPath), QByteArrayLiteral("old"));
        QVERIFY(!QFile::exists(tempPath));
        QDir(backupDir).removeRecursively();
    }

    // 验证回滚会删除已登记的文件、目录和临时目录。
    /**
     * @brief 验证 rollbackAllDeletesRegisteredFilesAndDirectories 测试场景。
     */
    void rollbackAllDeletesRegisteredFilesAndDirectories() {
        // tempDir：测试使用的文件系统路径。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        // manager：被测管理器实例。
        TempFileManager manager;
        manager.setOutputPath(tempDir.path());
        QSignalSpy cleanupSpy(&manager, &TempFileManager::cleanupCompleted);

        const QString tempFilePath =
            manager.createSymbolTempPath(QStringLiteral("RollbackLib"), QStringLiteral(".kicad_sym"));
        QVERIFY(writeFile(tempFilePath, QByteArrayLiteral("temp")));

        // tempDirPath：测试使用的文件系统路径。
        const QString tempDirPath = manager.createTempDirectoryPath(QStringLiteral("Rollback.pretty"));
        QVERIFY(QDir().mkpath(tempDirPath));
        QVERIFY(writeFile(QDir(tempDirPath).filePath(QStringLiteral("temp.kicad_mod")), QByteArrayLiteral("temp")));

        manager.rollbackAll();

        QCOMPARE(cleanupSpy.count(), 1);
        QCOMPARE(cleanupSpy.at(0).at(0).toInt(), 2);
        QVERIFY(!QFile::exists(tempFilePath));
        QVERIFY(!QDir(tempDirPath).exists());
        QVERIFY(!QDir(QDir(tempDir.path()).filePath(QStringLiteral(".tmp"))).exists());
        QVERIFY(manager.registeredTempFiles().isEmpty());
    }

    // 验证清理临时目录会删除未登记文件并移除空目录。
    /**
     * @brief 清理测试用例使用的资源。
     */
    void cleanupTempDirectoryDeletesUntrackedFilesAndRemovesEmptyDirectory() {
        // tempDir：测试使用的文件系统路径。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        // manager：被测管理器实例。
        TempFileManager manager;
        manager.setOutputPath(tempDir.path());
        QSignalSpy cleanupSpy(&manager, &TempFileManager::cleanupCompleted);

        // tempDirectory：测试使用的文件系统路径。
        const QString tempDirectory = manager.tempDirectory();
        QVERIFY(QDir().mkpath(tempDirectory));
        QVERIFY(writeFile(QDir(tempDirectory).filePath(QStringLiteral("leftover.tmp")), QByteArrayLiteral("temp")));

        manager.cleanupTempDirectory();

        QCOMPARE(cleanupSpy.count(), 1);
        QCOMPARE(cleanupSpy.at(0).at(0).toInt(), 1);
        QVERIFY(!QDir(tempDirectory).exists());
    }

    // 验证孤立临时文件清理会保留隐藏文件。
    /**
     * @brief 清理测试用例使用的资源。
     * @param argv 进程命令行参数列表。
     */
    void cleanupOrphanedTempFilesKeepsHiddenFiles() {
        // tempDir：测试使用的文件系统路径。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        // manager：被测管理器实例。
        TempFileManager manager;
        manager.setOutputPath(tempDir.path());

        // tempDirectory：测试使用的文件系统路径。
        const QString tempDirectory = manager.tempDirectory();
        QVERIFY(QDir().mkpath(tempDirectory));
        // visibleFile：测试使用的文件系统路径。
        const QString visibleFile = QDir(tempDirectory).filePath(QStringLiteral("orphan.tmp"));
        // hiddenFile：测试使用的文件系统路径。
        const QString hiddenFile = QDir(tempDirectory).filePath(QStringLiteral(".keep"));
        QVERIFY(writeFile(visibleFile, QByteArrayLiteral("orphan")));
        QVERIFY(writeFile(hiddenFile, QByteArrayLiteral("hidden")));

        manager.cleanupOrphanedTempFiles();

        QVERIFY(!QFile::exists(visibleFile));
        QCOMPARE(readFile(hiddenFile), QByteArrayLiteral("hidden"));
        QVERIFY(QDir(tempDirectory).exists());
    }

private:
    static bool writeFile(const QString& path, const QByteArray& data) {
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly)) {
            return false;
        }
        return file.write(data) == data.size();
    }

    static QByteArray readFile(const QString& path) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            QTest::qFail(qPrintable(QStringLiteral("Unable to open file '%1': %2").arg(path, file.errorString())),
                         __FILE__,
                         __LINE__);
            return {};
        }
        return file.readAll();
    }

    static QString backupRootPath() {
        // appDataPath：测试使用的文件系统路径。
        QString appDataPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
        if (appDataPath.isEmpty()) {
            appDataPath = QDir::homePath() + QDir::separator() + QStringLiteral(".easykiconverter");
        }
        return QDir(appDataPath).filePath(QStringLiteral("backups"));
    }

    static QString committedBackupPathFor(const QString& finalPath) {
        QDir backupRoot(backupRootPath());
        // transactionDirs：测试使用的文件系统路径。
        const QFileInfoList transactionDirs = backupRoot.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Time);
        for (const QFileInfo& transactionDir : transactionDirs) {
            QFile manifestFile(QDir(transactionDir.absoluteFilePath()).filePath(QStringLiteral("manifest.json")));
            if (!manifestFile.open(QIODevice::ReadOnly)) {
                continue;
            }
            // manifest：导出清单对象。
            const QJsonObject manifest = QJsonDocument::fromJson(manifestFile.readAll()).object();
            if (!manifest.value(QStringLiteral("committed")).toBool(false)) {
                continue;
            }
            // entries：测试用条目集合。
            const QJsonArray entries = manifest.value(QStringLiteral("entries")).toArray();
            for (const QJsonValue& value : entries) {
                // entry：测试使用的缓存或元器件对象。
                const QJsonObject entry = value.toObject();
                if (entry.value(QStringLiteral("finalPath")).toString() == finalPath) {
                    return entry.value(QStringLiteral("backupPath")).toString();
                }
            }
        }
        return QString();
    }
};

// 在创建 QCoreApplication 前启用测试路径，避免 Windows 测试读取真实用户数据目录。
/**
 * @brief 验证 main 测试场景。
 * @param argc 进程参数数量。
 * @param argv 进程命令行参数列表。
 */
int main(int argc, char* argv[]) {
    QStandardPaths::setTestModeEnabled(true);
    QCoreApplication app(argc, argv);
    // testObject：测试构造的 JSON 数据对象。
    TestTempFileManager testObject;
    return QTest::qExec(&testObject, argc, argv);
}

#include "test_temp_file_manager.moc"
