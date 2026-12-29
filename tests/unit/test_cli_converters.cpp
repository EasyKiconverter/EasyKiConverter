#include "../common/TestPaths.hpp"
#include "Version.h"
#include "core/ExporterFactory.h"
#include "core/altium/ExporterAltiumFootprint.h"
#include "core/altium/compound/OLECompoundReader.h"
#include "core/altium/readers/AltiumPcbLibReader.h"
#include "core/altium/readers/AltiumSchLibReader.h"
#include "core/network/INetworkClient.h"
#include "services/ConfigService.h"
#include "services/LibraryImportService.h"
#include "services/export/ExportRunPlan.h"
#include "services/export/ParallelExportService.h"
#include "services/export/TempFileManager.h"
#include "ui/viewmodels/LibraryImportViewModel.h"
#include "utils/CommandLineParser.h"
#include "utils/TargetCapabilities.h"
#include "utils/cli/BatchConverter.h"
#include "utils/cli/BomConverter.h"
#include "utils/cli/CliContext.h"
#include "utils/cli/CliConverter.h"
#include "utils/cli/CliExportWaiter.h"
#include "utils/cli/CliMachine.h"
#include "utils/cli/ComponentConverter.h"
#include "utils/cli/FileReader.h"
#include "utils/cli/LibraryConverter.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QScopeGuard>
#include <QSet>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#ifdef Q_OS_LINUX
#    include <QTcpServer>

#    include <csignal>
#    include <sys/stat.h>
#    include <unistd.h>
#endif

#include <memory>

using namespace EasyKiConverter;

/**
 * @brief 在真实临时目录下生成测试目录模板，避开系统路径中的符号链接。
 * @return 临时目录模板路径。
 */
static QString canonicalTempTemplate() {
    const QString root = QFileInfo(QDir::tempPath()).canonicalFilePath();  ///< 临时目录的实际路径。
    return QDir(root).filePath(QStringLiteral("easyki-cli-test-XXXXXX"));
}

/**
 * @brief 按编译版本生成子进程预期路径，独立于生产路径解析。
 * @param stable 正式版路径。
 */
static QString channelPath(QString stable) {
    if (QString::fromLatin1(APP_VERSION).section('+', 0, 0).contains("-dev.")) {
        stable.replace("EasyKiConverter/EasyKiConverter", "EasyKiConverter/EasyKiConverter Nightly");
        stable.replace("easykiconverter_config.json", "easykiconverter_nightly_config.json");
    }
    return stable;
}

/**
 * @brief 将仅含指定符号名的最小 KiCad 符号库写入指定路径。
 * @param outputPath 输出文件路径。
 * @param symbolNames 符号名列表（可含混合大小写与重名）。
 * @return 写出的文件内容字节数。
 */
static qint64 writeSymbolLibraryFile(const QString& outputPath, const QStringList& symbolNames) {
    QByteArray content("(kicad_symbol_lib\n  (version 20211014)\n  (generator EasyKiConverter)\n");
    for (const QString& symbolName : symbolNames) {  // 当前待写入的符号名。
        const QByteArray name = symbolName.toUtf8();  ///< 符号名的 UTF-8 字节。
        content += "  (symbol \"" + name + "\"\n";
        content += "    (in_bom yes)\n    (on_board yes)\n";
        content +=
            "    (property \"Reference\" \"U\" (id 0) (at 0.00 -5.08 0) "
            "(effects (font (size 1.27 1.27) (thickness 0) ) ))\n";
        content += "    (property \"Value\" \"" + name +
                   "\" (id 1) (at 0.00 -7.62 0) "
                   "(effects (font (size 1.27 1.27) (thickness 0) ) ))\n";
        content += "  )\n";
    }
    content += ")\n";
    QFile outputFile(outputPath);  ///< 待写出的符号库文件。
    if (!outputFile.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return -1;
    const qint64 written = outputFile.write(content);  ///< 写出字节数。
    outputFile.close();
    return written;
}

class TestCliConverters : public QObject {
    Q_OBJECT

private:
    // m_argStorage：命令行参数字符串存储。
    QList<QByteArray> m_argStorage;
    // m_argvPtrs：命令行参数指针数组。
    QList<char*> m_argvPtrs;
    int m_argc{0};
    char** m_argv{nullptr};

    /**
     * @brief 验证 makeParser 测试场景。
     * @param args 命令行参数列表。
     */
    CommandLineParser* makeParser(const QStringList& args) {
        m_argStorage.clear();
        m_argvPtrs.clear();
        m_argc = args.size();

        for (const QString& arg : args) {
            m_argStorage.append(arg.toUtf8());
        }

        for (const QByteArray& a : m_argStorage) {
            m_argvPtrs.append(const_cast<char*>(a.constData()));
        }
        m_argv = m_argvPtrs.isEmpty() ? nullptr : m_argvPtrs.data();

        return new CommandLineParser(m_argc, m_argv);
    }

private slots:

    /**
     * @brief 在同一环境中切换应用身份，核对配置、缓存、日志和共享临时目录。
     */
    void nightlyPathsAreIndependent() {
        const QString original = QCoreApplication::applicationName();  ///< 测试进程原始名称。
        const auto restore =
            qScopeGuard([original] { QCoreApplication::setApplicationName(original); });  ///< 恢复测试环境。
        QCoreApplication::setApplicationName("EasyKiConverter");
        const QString config = ConfigService::defaultConfigPath();  ///< 正式配置。
        const QString cache = ConfigService::defaultCacheDir();  ///< 正式缓存。
        const QString logs = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);  ///< 日志根目录。
        QCOMPARE(QFileInfo(ConfigService::portableConfigPath()).fileName(), "easykiconverter_config.json");
        QCoreApplication::setApplicationName("EasyKiConverter Nightly");
        QVERIFY(config != ConfigService::defaultConfigPath());
        QVERIFY(cache != ConfigService::defaultCacheDir());
        QVERIFY(logs != QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation));
        QCOMPARE(QFileInfo(ConfigService::portableConfigPath()).fileName(), "easykiconverter_nightly_config.json");
        QTemporaryDir root(canonicalTempTemplate());  ///< 隔离的输出目录。
        QVERIFY(root.isValid());
        TempFileManager files;  ///< 夜间版临时文件管理器。
        files.setOutputPath(root.path());
        QCOMPARE(files.tempDirectory(), root.filePath(".tmp-nightly"));
    }

    /**
     * @brief 非普通配置文件不得阻塞预检或实际导出。
     */
    void specialConfigFilesAreRejectedWithoutBlocking() {
#ifdef Q_OS_LINUX
        QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离命名管道、日志和输出路径。
        QVERIFY(temp.isValid());
        const QString pipePath = temp.filePath(QStringLiteral("config.fifo"));  ///< 没有写入端的命名管道。
        const QByteArray nativePath = QFile::encodeName(pipePath);  ///< 创建管道所需的本地路径。
        QCOMPARE(::mkfifo(nativePath.constData(), 0600), 0);
        const QString alias = temp.filePath(QStringLiteral("config-link"));  ///< 指向管道的符号链接。
        QVERIFY(QFile::link(pipePath, alias));
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();  ///< 隔离应用数据的环境。
        environment.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
        environment.insert(QStringLiteral("XDG_DATA_HOME"), temp.filePath(QStringLiteral("data")));
        environment.insert(QStringLiteral("XDG_CONFIG_HOME"), temp.filePath(QStringLiteral("config")));
        // configPath：分别检查管道、指向管道的链接以及目录。
        for (const QString& configPath : {pipePath, alias, temp.path()}) {
            // dryRun：预检和实际执行都必须有界返回。
            for (bool dryRun : {true, false}) {
                // explicitCache：显式缓存不应绕过配置文件类型检查。
                for (bool explicitCache : {false, true}) {
                    const QString logPath = temp.filePath(QStringLiteral("explicit.log"));  ///< 独立日志路径。
                    QStringList args{QStringLiteral("convert"),
                                     QStringLiteral("component"),
                                     QStringLiteral("-c"),
                                     QStringLiteral("C2994781"),
                                     QStringLiteral("-o"),
                                     temp.filePath(QStringLiteral("out")),
                                     QStringLiteral("--config"),
                                     configPath,
                                     QStringLiteral("--log-file"),
                                     logPath,
                                     QStringLiteral("--offline"),
                                     QStringLiteral("--json")};  ///< 当前 CLI 请求。
                    if (dryRun)
                        args << QStringLiteral("--dry-run");
                    if (explicitCache)
                        args << QStringLiteral("--cache-dir") << temp.filePath(QStringLiteral("cache"));
                    QProcess process;  ///< 验证未连接写入端时的真实 CLI 进程。
                    process.setProcessEnvironment(environment);
                    process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE), args);
                    const bool finished = process.waitForFinished(3000);  ///< 程序是否在限定时间内结束。
                    if (!finished) {
                        process.kill();
                        process.waitForFinished();
                    }
                    QVERIFY2(finished, "配置管道导致 CLI 阻塞");
                    QCOMPARE(process.exitCode(), 2);
                    const QJsonObject result = QJsonDocument::fromJson(process.readAllStandardOutput()).object();
                    ///< 包含明确失败原因的 JSON 结果。
                    QCOMPARE(result.value(QStringLiteral("reason_code")).toString(),
                             QStringLiteral("preflight_failed"));
                    QVERIFY(result.value(QStringLiteral("message")).toString().contains(configPath));
                    QVERIFY(!QFileInfo::exists(logPath));
                    QVERIFY(!QFileInfo::exists(temp.filePath(QStringLiteral("out"))));
                }
            }
        }
#else
        QSKIP("命名管道回归测试仅支持 Linux");
#endif
    }

    /**
     * @brief 默认、便携及配置指定的路径不得被显式日志改写，预检保持只读。
     */
    void effectiveConfigAndCacheLogConflictsAreRejected() {
#ifdef Q_OS_LINUX
        // scenario：依次覆盖默认配置、默认缓存、配置缓存、指定配置及便携配置与缓存。
        for (int scenario = 0; scenario < 6; ++scenario) {
            QTemporaryDir temp(canonicalTempTemplate());  ///< 当前场景的隔离目录。
            QVERIFY(temp.isValid());
            const QString data = temp.filePath(QStringLiteral("data"));  ///< 隔离的应用数据根目录。
            const QString config =
                temp.filePath(channelPath(QStringLiteral("config/EasyKiConverter/EasyKiConverter/config.json")));
            ///< 默认配置文件路径。
            const QString defaultCache =
                QDir(data).filePath(channelPath(QStringLiteral("EasyKiConverter/EasyKiConverter/cache")));
            ///< 默认缓存根目录。
            const QString customCache = temp.filePath(QStringLiteral("custom-cache"));  ///< 配置指定的缓存根目录。
            QString executable = QString::fromUtf8(EASYKI_CLI_EXECUTABLE);  ///< 本场景使用的程序路径。
            QString selectedConfig = config;  ///< 本场景实际加载的配置文件。
            if (scenario == 3)
                selectedConfig = temp.filePath(QStringLiteral("chosen.json"));
            if (scenario >= 4) {
                const QString bin = temp.filePath(QStringLiteral("bin"));  ///< 隔离的便携程序目录。
                QVERIFY(QDir().mkpath(bin));
                executable = QDir(bin).filePath(QStringLiteral("easykiconverter"));
                QVERIFY(QFile::copy(QString::fromUtf8(EASYKI_CLI_EXECUTABLE), executable));
                selectedConfig = QDir(bin).filePath(channelPath(QStringLiteral("easykiconverter_config.json")));
            }
            QVERIFY(QDir().mkpath(QFileInfo(selectedConfig).absolutePath()));
            const QJsonObject configObject = scenario == 1 ? QJsonObject()
                                                           : QJsonObject{
                                                                 { QStringLiteral("cacheDir"),
                                                                   customCache }};
            ///< 默认缓存场景省略缓存字段，其余场景使用自定义缓存。
            const QByteArray configBytes = QJsonDocument(configObject).toJson(QJsonDocument::Compact);
            ///< 预检前配置文件的原始字节。
            QFile configFile(selectedConfig);  ///< 用于写入受保护配置的文件。
            QVERIFY(configFile.open(QIODevice::WriteOnly));
            QCOMPARE(configFile.write(configBytes), qint64(configBytes.size()));
            configFile.close();
            const QString cached = QDir(scenario == 1 ? defaultCache : customCache)
                                       .filePath(QStringLiteral("C2994781/component.json"));  ///< 受保护的缓存文件。
            QVERIFY(QDir().mkpath(QFileInfo(cached).absolutePath()));
            const QByteArray cacheBytes("{\"cached\":true}");  ///< 缓存文件原始字节。
            QFile cacheFile(cached);  ///< 用于创建缓存文件的句柄。
            QVERIFY(cacheFile.open(QIODevice::WriteOnly));
            QCOMPARE(cacheFile.write(cacheBytes), qint64(cacheBytes.size()));
            cacheFile.close();
            const QString logPath = scenario == 0 || scenario == 4 ? selectedConfig : cached;  ///< 冲突的日志路径。
            QStringList args{QStringLiteral("convert"),
                             QStringLiteral("component"),
                             QStringLiteral("-c"),
                             QStringLiteral("C2994781"),
                             QStringLiteral("-o"),
                             temp.filePath(QStringLiteral("out")),
                             QStringLiteral("--offline"),
                             QStringLiteral("--json"),
                             QStringLiteral("--log-file"),
                             logPath};  ///< 真实 CLI 与预检共用的参数。
            if (scenario == 3)
                args << QStringLiteral("--config") << selectedConfig;
            if (scenario >= 4)
                args << QStringLiteral("--portable");
            QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();  ///< 隔离应用路径的环境。
            environment.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
            environment.insert(QStringLiteral("XDG_DATA_HOME"), data);
            environment.insert(QStringLiteral("XDG_CONFIG_HOME"), temp.filePath(QStringLiteral("config")));
            // dryRun：同时核验只读预检和实际运行均在打开日志前拒绝。
            for (bool dryRun : {true, false}) {
                QProcess process;  ///< 当前校验模式下的 CLI 进程。
                process.setProcessEnvironment(environment);
                process.start(executable, dryRun ? args + QStringList{QStringLiteral("--dry-run")} : args);
                QVERIFY(process.waitForFinished(30000));
                QCOMPARE(process.exitCode(), 2);
                const QJsonObject result = QJsonDocument::fromJson(process.readAllStandardOutput()).object();
                ///< 机器可读的预检失败结果。
                QCOMPARE(result.value(QStringLiteral("reason_code")).toString(), QStringLiteral("preflight_failed"));
                QCOMPARE(Test::TestPaths::readBytes(selectedConfig), configBytes);
                QCOMPARE(Test::TestPaths::readBytes(cached), cacheBytes);
                QVERIFY(!QFileInfo::exists(temp.filePath(QStringLiteral("out"))));
            }
        }
#else
        QSKIP("该测试使用 Linux 的 XDG 应用数据路径");
#endif
    }

    /**
     * @brief 预览图和数据手册阶段无法创建目录时保留完整诊断上下文。
     */
    void defaultErrorLogRecordsStageStartFailure() {
#ifdef Q_OS_LINUX
        // item：分别检查预览图与数据手册的阶段启动失败。
        for (const auto& item : {qMakePair(QStringLiteral("preview"), QStringLiteral("PreviewImages")),
                                 qMakePair(QStringLiteral("datasheet"), QStringLiteral("Datasheet"))}) {
            QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离本轮任务的数据和日志。
            QVERIFY(temp.isValid());
            const QString cache = temp.filePath(QStringLiteral("cache/C2994781"));  ///< 离线器件缓存。
            QVERIFY(QDir().mkpath(cache));
            // file：需要复制到离线缓存的器件数据文件。
            for (const auto& file :
                 {qMakePair(QStringLiteral("c2994781_api.json"), QStringLiteral("cad_data.json")),
                  qMakePair(QStringLiteral("c2994781_cache.json"), QStringLiteral("component.json"))})
                QVERIFY(QFile::copy(Test::TestPaths::fixturePath(QStringLiteral("easyeda/") + file.first),
                                    QDir(cache).filePath(file.second)));
            const QString output = temp.filePath(QStringLiteral("out"));  ///< 导出根目录。
            QVERIFY(QDir().mkpath(output));
            const QString blocked = QDir(output).filePath(QStringLiteral("EasyKiConverter.") + item.first);
            ///< 阻止目标目录创建的原有文件。
            QFile file(blocked);  ///< 保存不可覆盖的原始内容。
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write("preserve"), qint64(8));
            file.close();
            QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();  ///< 隔离的 CLI 环境。
            environment.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
            environment.insert(QStringLiteral("XDG_DATA_HOME"), temp.filePath(QStringLiteral("data")));
            environment.insert(QStringLiteral("XDG_CONFIG_HOME"), temp.filePath(QStringLiteral("config")));
            QProcess process;  ///< 执行真实的离线导出。
            process.setProcessEnvironment(environment);
            process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE),
                          {QStringLiteral("convert"),
                           QStringLiteral("component"),
                           QStringLiteral("-c"),
                           QStringLiteral("C2994781"),
                           QStringLiteral("--offline"),
                           QStringLiteral("--json"),
                           QStringLiteral("--cache-dir"),
                           temp.filePath(QStringLiteral("cache")),
                           QStringLiteral("-o"),
                           output,
                           QStringLiteral("--") + item.first,
                           QStringLiteral("--no-symbol"),
                           QStringLiteral("--no-footprint")});
            QVERIFY(process.waitForFinished(30000));
            const QString path =
                temp.filePath(channelPath(QStringLiteral("data/EasyKiConverter/EasyKiConverter/logs/error.log")));
            ///< 默认错误日志路径。
            QFile log(path);  ///< 读取持久化的失败记录。
            QVERIFY(log.open(QIODevice::ReadOnly));
            const QByteArray contents = log.readAll();  ///< 当前阶段的错误日志。
            QCOMPARE(contents.count("[ERROR]"), 1);
            QVERIFY(contents.contains(QStringLiteral("任务=").toUtf8()));
            QVERIFY(contents.contains(QStringLiteral("目标=kicad").toUtf8()));
            QVERIFY(contents.contains((QStringLiteral("阶段=") + item.second).toUtf8()));
            QVERIFY(contents.contains(QStringLiteral("器件=C2994781").toUtf8()));
            QVERIFY(contents.contains("Failed to create output directory"));
            QCOMPARE(Test::TestPaths::readBytes(blocked), QByteArray("preserve"));
        }
#else
        QSKIP("该测试使用 Linux 的 XDG 应用数据路径");
#endif
    }

    /**
     * @brief 实际模型导出失败应记录一次含任务、阶段和器件的错误。
     */
    void defaultErrorLogRecordsExportStageFailure() {
#ifdef Q_OS_LINUX
        QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离缓存、输出和默认错误日志。
        QVERIFY(temp.isValid());
        const QString cache = temp.filePath(QStringLiteral("cache/C2040"));  ///< 带三维模型的离线器件缓存。
        QVERIFY(QDir().mkpath(cache));
        QVERIFY(QFile::copy(Test::TestPaths::fixturePath(QStringLiteral("easyeda/c2040_api.json")),
                            cache + QStringLiteral("/cad_data.json")));
        QVERIFY(QFile::copy(Test::TestPaths::fixturePath(QStringLiteral("easyeda/c2040_cache.json")),
                            cache + QStringLiteral("/component.json")));
        const QString output = temp.filePath(QStringLiteral("out"));  ///< 导出根目录。
        QVERIFY(QDir().mkpath(output));
        const QString blocked = QDir(output).filePath(QStringLiteral("EasyKiConverter.3dmodels"));
        ///< 阻止创建三维模型目录的现有文件。
        QFile file(blocked);  ///< 被保留的已有文件。
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write("preserve"), qint64(8));
        file.close();
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();  ///< CLI 隔离环境。
        environment.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
        environment.insert(QStringLiteral("XDG_DATA_HOME"), temp.filePath(QStringLiteral("data")));
        environment.insert(QStringLiteral("XDG_CONFIG_HOME"), temp.filePath(QStringLiteral("config")));
        QProcess process;  ///< 运行真实模型导出失败的进程。
        process.setProcessEnvironment(environment);
        process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE),
                      {QStringLiteral("convert"),
                       QStringLiteral("component"),
                       QStringLiteral("-c"),
                       QStringLiteral("C2040"),
                       QStringLiteral("--offline"),
                       QStringLiteral("--json"),
                       QStringLiteral("--cache-dir"),
                       temp.filePath(QStringLiteral("cache")),
                       QStringLiteral("-o"),
                       output,
                       QStringLiteral("--3d-model"),
                       QStringLiteral("--no-symbol"),
                       QStringLiteral("--no-footprint")});
        QVERIFY(process.waitForFinished(30000));
        QCOMPARE(process.exitCode(), 4);
        QJsonParseError parseError;  ///< 标准输出的 JSON 解析状态。
        const QJsonObject result = QJsonDocument::fromJson(process.readAllStandardOutput(), &parseError).object();
        QCOMPARE(parseError.error, QJsonParseError::NoError);
        QCOMPARE(result.value(QStringLiteral("status")).toString(), QStringLiteral("failed"));
        const QString logPath =
            temp.filePath(channelPath(QStringLiteral("data/EasyKiConverter/EasyKiConverter/logs/error.log")));
        ///< 默认错误文件路径。
        QFile log(logPath);  ///< 读取真实失败记录。
        QVERIFY(log.open(QIODevice::ReadOnly));
        const QByteArray contents = log.readAll();  ///< 持久化的错误文本。
        QCOMPARE(contents.count("[ERROR]"), 1);
        QVERIFY(contents.contains(QStringLiteral("目标=kicad").toUtf8()));
        QVERIFY(contents.contains(QStringLiteral("阶段=Model3D").toUtf8()));
        QVERIFY(contents.contains(QStringLiteral("器件=C2040").toUtf8()));
        QVERIFY(contents.contains("Failed to create 3D model temporary path"));
        QCOMPARE(Test::TestPaths::readBytes(blocked), QByteArray("preserve"));
#else
        QSKIP("该测试使用 Linux 的 XDG 应用数据路径");
#endif
    }

    /**
     * @brief 显式日志路径不得改写输入、报告或已有导出产物。
     */
    void logFilePathConflictsAreRejected() {
        QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离输入、报告和导出文件。
        QVERIFY(temp.isValid());
        const QString input = temp.filePath(QStringLiteral("bom.csv"));  ///< 已存在的 BOM 输入。
        const QByteArray bom("Reference,LCSC Part Number\nU1,C2994781\n");  ///< 原始 BOM 内容。
        QFile bomFile(input);  ///< 用于创建输入的文件句柄。
        QVERIFY(bomFile.open(QIODevice::WriteOnly));
        QCOMPARE(bomFile.write(bom), qint64(bom.size()));
        bomFile.close();
        const QString output = temp.filePath(QStringLiteral("out"));  ///< 导出目录。
        QVERIFY(QDir().mkpath(output));
        const QString symbol = QDir(output).filePath(QStringLiteral("existing.kicad_sym"));  ///< 已有符号库。
        const QByteArray original("(kicad_symbol_lib (version 20231120))\n");  ///< 原始符号库内容。
        QFile library(symbol);  ///< 用于创建符号库的文件句柄。
        QVERIFY(library.open(QIODevice::WriteOnly));
        QCOMPARE(library.write(original), qint64(original.size()));
        library.close();
        const QString report = temp.filePath(QStringLiteral("report.json"));  ///< 已存在的 JSON 报告。
        QFile reportFile(report);  ///< 报告文件句柄。
        QVERIFY(reportFile.open(QIODevice::WriteOnly));
        QCOMPARE(reportFile.write("original report"), qint64(15));
        reportFile.close();
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();  ///< 隔离的 CLI 环境。
        environment.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
        environment.insert(QStringLiteral("XDG_DATA_HOME"), temp.filePath(QStringLiteral("data")));
        environment.insert(QStringLiteral("XDG_CONFIG_HOME"), temp.filePath(QStringLiteral("config")));
        const auto reject = [&](const QStringList& args) {  ///< 验证进程级 JSON 拒绝结果。
            QProcess process;  ///< 当前冲突场景的 CLI 进程。
            process.setWorkingDirectory(temp.path());
            process.setProcessEnvironment(environment);
            process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE), args);
            if (!process.waitForFinished(10000) || process.exitCode() != 2)
                return false;
            QJsonParseError parseError;  ///< 标准输出 JSON 解析结果。
            const QJsonObject result = QJsonDocument::fromJson(process.readAllStandardOutput(), &parseError).object();
            return parseError.error == QJsonParseError::NoError &&
                   result.value(QStringLiteral("reason_code")).toString() == QStringLiteral("preflight_failed");
        };
        const QStringList common{QStringLiteral("-o"), output, QStringLiteral("--offline"), QStringLiteral("--json")};
        ///< 不允许日志改写的导出目标和机器输出选项。
        QVERIFY(reject(QStringList{QStringLiteral("convert"), QStringLiteral("bom"), QStringLiteral("-i"), input} +
                       common + QStringList{QStringLiteral("--log-file"), input}));
        QCOMPARE(Test::TestPaths::readBytes(input), bom);
        QVERIFY(reject(QStringList{QStringLiteral("convert"),
                                   QStringLiteral("component"),
                                   QStringLiteral("-c"),
                                   QStringLiteral("C2994781")} +
                       common + QStringList{QStringLiteral("--no-overwrite"), QStringLiteral("--log-file"), symbol}));
        QCOMPARE(Test::TestPaths::readBytes(symbol), original);
        QVERIFY(reject(QStringList{QStringLiteral("convert"),
                                   QStringLiteral("component"),
                                   QStringLiteral("-c"),
                                   QStringLiteral("C2994781")} +
                       common +
                       QStringList{QStringLiteral("--json-report"), report, QStringLiteral("--log-file"), report}));
        QCOMPARE(Test::TestPaths::readBytes(report), QByteArray("original report"));
        const QString futureReport = temp.filePath("future.json");  ///< 尚未创建的报告目标。
        const QStringList component = QStringList{"convert", "component", "-c", "C2994781"} + common;
        ///< 用于检查日志和报告的离线参数。
        // dry：真实执行和只读预检均须拒绝重叠路径。
        for (bool dry : {false, true}) {
            QStringList args = component;  ///< 当前模式的参数。
            if (dry)
                args << "--dry-run";
            QVERIFY(reject(args + QStringList{"--json-report", futureReport, "--log-file", futureReport + "/run.log"}));
            QVERIFY(reject(args + QStringList{"--json-report", futureReport, "--log-file", "./future.json/run.log"}));
            QVERIFY(
                reject(args + QStringList{"--json-report", futureReport + "/report.json", "--log-file", futureReport}));
            QVERIFY(reject(args + QStringList{"--json-report",
                                              temp.filePath("future_20261212_123456_0001.json"),
                                              "--log-file",
                                              futureReport}));
            QVERIFY(!QFileInfo::exists(futureReport));
#ifdef Q_OS_LINUX
            const QString errorLog =
                temp.filePath(channelPath(QStringLiteral("data/EasyKiConverter/EasyKiConverter/logs/error.log")));
            ///< 尚不存在的默认错误日志及其辅助文件。
            QVERIFY(reject(args + QStringList{"--log-file", errorLog + ".lock"}));
            QVERIFY(reject(args + QStringList{"--log-file", errorLog, "--json-report", errorLog + ".lock"}));
            QVERIFY(reject(args + QStringList{"--debug",
                                              "--json-report",
                                              temp.filePath(channelPath(
                                                  QStringLiteral("data/EasyKiConverter/EasyKiConverter/debug")))}));
            QVERIFY(!QFileInfo::exists(
                temp.filePath(channelPath(QStringLiteral("data/EasyKiConverter/EasyKiConverter/debug")))));
            QVERIFY(reject(args + QStringList{"--log-file", errorLog + "/child"}));
            QVERIFY(reject(args + QStringList{"--log-file", QFileInfo(errorLog).absolutePath()}));
            QVERIFY(!QFileInfo::exists(QFileInfo(errorLog).absolutePath()));
#endif
        }
#ifdef Q_OS_LINUX
        const QString aliasDir = temp.filePath("alias");  ///< 通过目录别名访问尚未创建的子路径。
        QVERIFY(QFile::link(temp.path(), aliasDir));
        QVERIFY(reject(component +
                       QStringList{"--json-report", futureReport, "--log-file", aliasDir + "/future.json/run.log"}));
        QVERIFY(!QFileInfo::exists(futureReport));
#endif
        const QString parentLog = temp.filePath(QStringLiteral("future-parent"));  ///< 尚不存在的输出目录祖先。
        QVERIFY(reject({QStringLiteral("convert"),
                        QStringLiteral("component"),
                        QStringLiteral("-c"),
                        QStringLiteral("C2994781"),
                        QStringLiteral("-o"),
                        parentLog + QStringLiteral("/out"),
                        QStringLiteral("--offline"),
                        QStringLiteral("--json"),
                        QStringLiteral("--log-file"),
                        parentLog}));
        QVERIFY(!QFileInfo::exists(parentLog));
        const QString cache = temp.filePath(QStringLiteral("cache"));  ///< 用户指定的离线缓存目录。
        QVERIFY(QDir().mkpath(cache));
        const QString cacheFile = QDir(cache).filePath(QStringLiteral("component.json"));  ///< 已有缓存数据。
        QFile cached(cacheFile);  ///< 用于创建缓存数据的文件句柄。
        QVERIFY(cached.open(QIODevice::WriteOnly));
        QCOMPARE(cached.write("cached"), qint64(6));
        cached.close();
        QVERIFY(reject(QStringList{QStringLiteral("convert"),
                                   QStringLiteral("component"),
                                   QStringLiteral("-c"),
                                   QStringLiteral("C2994781")} +
                       common +
                       QStringList{QStringLiteral("--cache-dir"), cache, QStringLiteral("--log-file"), cacheFile}));
        QCOMPARE(Test::TestPaths::readBytes(cacheFile), QByteArray("cached"));
        const QString config = temp.filePath(QStringLiteral("config.json"));  ///< 用户指定的配置文件。
        QFile configFile(config);  ///< 用于创建配置文件的句柄。
        QVERIFY(configFile.open(QIODevice::WriteOnly));
        QCOMPARE(configFile.write("{}"), qint64(2));
        configFile.close();
        QVERIFY(reject(QStringList{QStringLiteral("convert"),
                                   QStringLiteral("component"),
                                   QStringLiteral("-c"),
                                   QStringLiteral("C2994781")} +
                       common + QStringList{QStringLiteral("--config"), config, QStringLiteral("--log-file"), config}));
        QCOMPARE(Test::TestPaths::readBytes(config), QByteArray("{}"));
#ifdef Q_OS_LINUX
        const QString symlink = temp.filePath(QStringLiteral("bom-symlink.csv"));  ///< 输入文件的符号链接别名。
        QVERIFY(QFile::link(input, symlink));
        QVERIFY(reject(QStringList{QStringLiteral("convert"), QStringLiteral("bom"), QStringLiteral("-i"), input} +
                       common + QStringList{QStringLiteral("--log-file"), symlink}));
        QCOMPARE(Test::TestPaths::readBytes(input), bom);
        const QString future = QDir(output).filePath(QStringLiteral("future.kicad_sym"));  ///< 尚不存在的目标库。
        const QString dangling = temp.filePath(QStringLiteral("future-symlink"));  ///< 指向未来目标的悬空链接。
        QCOMPARE(::symlink(QFile::encodeName(future).constData(), QFile::encodeName(dangling).constData()), 0);
        QVERIFY(reject(QStringList{QStringLiteral("convert"),
                                   QStringLiteral("component"),
                                   QStringLiteral("-c"),
                                   QStringLiteral("C2994781")} +
                       common + QStringList{QStringLiteral("--log-file"), dangling}));
        QVERIFY(!QFileInfo::exists(future));
        const QString hardlink = temp.filePath(QStringLiteral("bom-hardlink.csv"));  ///< 输入文件的硬链接别名。
        QCOMPARE(::link(QFile::encodeName(input).constData(), QFile::encodeName(hardlink).constData()), 0);
        QVERIFY(reject(QStringList{QStringLiteral("convert"), QStringLiteral("bom"), QStringLiteral("-i"), input} +
                       common + QStringList{QStringLiteral("--log-file"), hardlink}));
        QCOMPARE(Test::TestPaths::readBytes(input), bom);
#endif
    }

#ifdef Q_OS_LINUX
    /**
     * @brief 当报告使用默认锁文件或滚动名称时只停用默认日志，保留真实导出结果。
     */
    void defaultLogAuxiliaryReportConflict() {
        QTemporaryDir temp(canonicalTempTemplate());  ///< 独立的应用数据目录。
        QVERIFY(temp.isValid());
        const QString logs = temp.filePath(
            channelPath(QStringLiteral("data/EasyKiConverter/EasyKiConverter/logs")));  ///< 默认日志目录。
        QVERIFY(QDir().mkpath(logs));
        auto env = QProcessEnvironment::systemEnvironment();  ///< 隔离配置和应用数据。
        env.insert("XDG_DATA_HOME", temp.filePath("data"));
        env.insert("XDG_CONFIG_HOME", temp.filePath("config"));
        // name：默认日志的锁和历史文件以及主文件。
        for (const QString& name : QStringList{"error.log.lock", "error_20261212_123456_1.log", "error.log"}) {
            const QString report = QDir(logs).filePath(name);  ///< 受保护的机器报告。
            QProcess process;  ///< 触发离线错误的实际进程。
            process.setProcessEnvironment(env);
            process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE),
                          {"convert",
                           "component",
                           "-c",
                           "C999999999",
                           "--offline",
                           "--cache-dir",
                           temp.filePath("cache"),
                           "-o",
                           temp.filePath("out"),
                           "--json",
                           "--json-report",
                           report});
            QVERIFY(process.waitForFinished(15000));
            QCOMPARE(process.exitCode(), 4);
            const auto result = QJsonDocument::fromJson(process.readAllStandardOutput()).object();  ///< 原始导出结果。
            QCOMPARE(result.value("status").toString(), QStringLiteral("failed"));
            QVERIFY(result.value("components").toObject().contains("C999999999"));
            QCOMPARE(QJsonDocument::fromJson(Test::TestPaths::readBytes(report)).object(), result);
            QVERIFY(process.readAllStandardError().contains(QStringLiteral("默认错误日志已停用").toUtf8()));
        }
    }

    /**
     * @brief 默认文件写入永久阻塞时仍在有限时间内返回原始业务 JSON。
     */
    void defaultLogBlockedWrite() {
        QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离故障注入标记与应用数据。
        QVERIFY(temp.isValid());
        auto env = QProcessEnvironment::systemEnvironment();  ///< 只阻塞默认日志写操作。
        env.insert("XDG_DATA_HOME", temp.filePath("data"));
        env.insert("XDG_CONFIG_HOME", temp.filePath("config"));
        env.insert("LD_PRELOAD", QString::fromUtf8(EASYKI_TEST_LOG_INTERCEPT));
        env.insert("EASYKI_TEST_BLOCK_LOG",
                   temp.filePath(channelPath(QStringLiteral("data/EasyKiConverter/EasyKiConverter/logs/error.log"))));
        env.insert("EASYKI_TEST_BLOCK_NOTIFY", temp.filePath("blocked"));
        env.insert("EASYKI_TEST_RELEASE_FILE", temp.filePath("release"));
        QProcess process;  ///< 使用离线缺失器件触发首次写入。
        process.setProcessEnvironment(env);
        process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE),
                      {"convert",
                       "component",
                       "-c",
                       "C999999999",
                       "--offline",
                       "--cache-dir",
                       temp.filePath("cache"),
                       "-o",
                       temp.filePath("out"),
                       "--json"});
        QVERIFY(process.waitForFinished(8000));
        QVERIFY(QFileInfo::exists(temp.filePath("blocked")));
        QCOMPARE(process.exitCode(), 4);
        const auto result = QJsonDocument::fromJson(process.readAllStandardOutput()).object();  ///< 完整的导出结果。
        QVERIFY(result.value("components").toObject().contains("C999999999"));
        QVERIFY(process.readAllStandardError().contains(QStringLiteral("默认错误日志不可用").toUtf8()));
    }

    /**
     * @brief GUI 显式日志打开失败后仍持久化启动早期的 QML 错误。
     */
    void guiExplicitFailureKeepsDefaultLog() {
        QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离 GUI 配置、数据和日志。
        QVERIFY(temp.isValid());
        auto env = QProcessEnvironment::systemEnvironment();  ///< 对无界面 GUI 注入加载失败。
        env.insert("QT_QPA_PLATFORM", "offscreen");
        env.insert("XDG_DATA_HOME", temp.filePath("data"));
        env.insert("XDG_CONFIG_HOME", temp.filePath("config"));
        env.insert("LD_PRELOAD", QString::fromUtf8(EASYKI_TEST_LOG_INTERCEPT));
        env.insert("EASYKI_TEST_EMPTY_QML", "1");
        QProcess process;  ///< 显式日志路径是目录的 GUI 启动进程。
        process.setProcessEnvironment(env);
        process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE), {"--log-file", temp.path()});
        QVERIFY(process.waitForFinished(15000));
        QCOMPARE(process.exitStatus(), QProcess::NormalExit);
        QCOMPARE(process.exitCode(), 255);
        QVERIFY(process.readAllStandardError().contains(temp.path().toUtf8()));
        const auto data = Test::TestPaths::readBytes(
            temp.filePath(channelPath(QStringLiteral("data/EasyKiConverter/EasyKiConverter/logs/error.log"))));
        ///< 初始化失败时仍可用的默认日志。
        QVERIFY(data.contains(QStringLiteral("QML引擎根对象加载后为空").toUtf8()));
    }
#endif

    /**
     * @brief 默认错误文件恰好是批量输入时应停用该输出，不能追加到输入。
     */
    void defaultErrorLogDoesNotOverwriteInput() {
#ifdef Q_OS_LINUX
        QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离默认数据目录和输入。
        QVERIFY(temp.isValid());
        const QString directory =
            temp.filePath(channelPath(QStringLiteral("data/EasyKiConverter/EasyKiConverter/logs")));
        ///< 模拟包含默认日志路径的输入目录。
        QVERIFY(QDir().mkpath(directory));
        const QString input = QDir(directory).filePath(QStringLiteral("error.log"));  ///< 与默认日志重叠的输入。
        const QByteArray contents("C999999999\n");  ///< 需要完整保留的输入。
        QFile file(input);  ///< 用于写入测试输入的文件句柄。
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(contents), qint64(contents.size()));
        file.close();
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();  ///< CLI 的隔离环境。
        environment.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
        environment.insert(QStringLiteral("XDG_DATA_HOME"), temp.filePath(QStringLiteral("data")));
        environment.insert(QStringLiteral("XDG_CONFIG_HOME"), temp.filePath(QStringLiteral("config")));
        QProcess process;  ///< 运行真实离线失败导出的进程。
        process.setProcessEnvironment(environment);
        process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE),
                      {QStringLiteral("convert"),
                       QStringLiteral("batch"),
                       QStringLiteral("-i"),
                       input,
                       QStringLiteral("-o"),
                       temp.filePath(QStringLiteral("out")),
                       QStringLiteral("--offline"),
                       QStringLiteral("--cache-dir"),
                       temp.filePath(QStringLiteral("cache")),
                       QStringLiteral("--json")});
        QVERIFY(process.waitForFinished(30000));
        QCOMPARE(process.exitCode(), 4);
        QJsonParseError parseError;  ///< 检查标准输出仍是单个 JSON 对象。
        QVERIFY(QJsonDocument::fromJson(process.readAllStandardOutput(), &parseError).isObject());
        QCOMPARE(parseError.error, QJsonParseError::NoError);
        QVERIFY(process.readAllStandardError().contains(QStringLiteral("默认错误日志已停用").toUtf8()));
        QCOMPARE(Test::TestPaths::readBytes(input), contents);
#else
        QSKIP("该测试使用 Linux 的 XDG 应用数据路径");
#endif
    }

    /**
     * @brief 阻断实际事务备份目录，两次独立导出失败均保留分类和任务编号。
     */
    void defaultErrorLogRecordsCommitRetry() {
#ifdef Q_OS_LINUX
        QTemporaryDir temp(canonicalTempTemplate());  ///< 独立事务和应用数据目录。
        QVERIFY(temp.isValid());
        const QString data = temp.filePath(
            channelPath(QStringLiteral("data/EasyKiConverter/EasyKiConverter")));  ///< 测试应用的事务根目录。
        const QString cache = temp.filePath("cache/C2994781");  ///< 离线符号缓存。
        QVERIFY(QDir().mkpath(data) && QDir().mkpath(cache));
        QVERIFY(QFile::copy(Test::TestPaths::fixturePath("easyeda/c2994781_api.json"), cache + "/cad_data.json"));
        QVERIFY(QFile::copy(Test::TestPaths::fixturePath("easyeda/c2994781_cache.json"), cache + "/component.json"));
        QFile blocker(data + "/backups");  ///< 普通文件使提交事务不能创建备份目录。
        QVERIFY(blocker.open(QIODevice::WriteOnly));
        QCOMPARE(blocker.write("keep"), 4);
        blocker.close();
        auto env = QProcessEnvironment::systemEnvironment();  ///< 子进程仅访问本次测试数据。
        env.insert("XDG_DATA_HOME", temp.filePath("data"));
        env.insert("XDG_CONFIG_HOME", temp.filePath("config"));
        env.insert("QT_QPA_PLATFORM", "offscreen");
        // attempt：第一次失败后按同一选项再次执行真实导出。
        for (int attempt = 0; attempt < 2; ++attempt) {
            QProcess process;  ///< 独立的导出进程。
            process.setProcessEnvironment(env);
            process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE),
                          {"convert",
                           "component",
                           "-c",
                           "C2994781",
                           "--offline",
                           "--json",
                           "--cache-dir",
                           temp.filePath("cache"),
                           "-o",
                           temp.filePath("out"),
                           "--no-footprint"});
            QVERIFY(process.waitForFinished(30000));
            const auto json = process.readAllStandardOutput();  ///< 原始 CLI 错误应继续写入 JSON。
            QVERIFY2(QJsonDocument::fromJson(json).isObject(), json.constData());
            QVERIFY2(json.contains("Failed to commit symbol library files"), json.constData());
            QCOMPARE(process.exitCode(), 4);
        }
        const auto records = Test::TestPaths::readBytes(data + "/logs/error.log");  ///< 实际事务失败记录。
        QCOMPARE(records.count(QStringLiteral("原因=导出事务提交失败").toUtf8()), 2);
        QCOMPARE(records.count("C2994781"), 2);
        QVERIFY(!records.contains(temp.path().toUtf8()));
        QCOMPARE(Test::TestPaths::readBytes(blocker.fileName()), QByteArray("keep"));
        QVERIFY(!QFileInfo::exists(temp.filePath("out/EasyKiConverter.kicad_sym")));
#else
        QSKIP("隔离事务目录需要 Linux 的 XDG 路径");
#endif
    }

    /**
     * @brief 离线预加载失败应写入默认错误日志，重启后继续追加。
     */
    void defaultErrorLogRecordsOfflineFailure() {
#ifdef Q_OS_LINUX
        QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离应用数据、缓存和导出目录。
        QVERIFY(temp.isValid());
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();  ///< 真实 CLI 的隔离环境。
        environment.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
        environment.insert(QStringLiteral("XDG_DATA_HOME"), temp.filePath(QStringLiteral("data")));
        environment.insert(QStringLiteral("XDG_CONFIG_HOME"), temp.filePath(QStringLiteral("config")));
        const QString errorPath =
            temp.filePath(channelPath(QStringLiteral("data/EasyKiConverter/EasyKiConverter/logs/error.log")));
        ///< Linux 下的默认错误文件。
        const QStringList arguments{QStringLiteral("convert"),
                                    QStringLiteral("component"),
                                    QStringLiteral("-c"),
                                    QStringLiteral("C999999999"),
                                    QStringLiteral("--offline"),
                                    QStringLiteral("--json"),
                                    QStringLiteral("--cache-dir"),
                                    temp.filePath(QStringLiteral("cache")),
                                    QStringLiteral("-o"),
                                    temp.filePath(QStringLiteral("out")),
                                    QStringLiteral("--log-level"),
                                    QStringLiteral("fatal")};
        ///< 保证常规过滤比默认错误日志更严格的离线导出参数。
        // run：模拟应用的两次独立启动。
        for (int run = 0; run < 2; ++run) {
            QProcess process;  ///< 当前离线导出进程。
            process.setProcessEnvironment(environment);
            process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE), arguments);
            QVERIFY(process.waitForFinished(30000));
            QCOMPARE(process.exitCode(), 4);
            QJsonParseError parseError;  ///< 标准输出的 JSON 解析状态。
            QVERIFY(QJsonDocument::fromJson(process.readAllStandardOutput(), &parseError).isObject());
            QCOMPARE(parseError.error, QJsonParseError::NoError);
        }
        QFile file(errorPath);  ///< 两次运行共享的默认错误日志。
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray contents = file.readAll();  ///< 已刷新到磁盘的全部错误记录。
        QCOMPARE(contents.count("C999999999"), 2);
        QCOMPARE(contents.count("[ERROR]"), 2);
        QVERIFY(contents.contains("preload"));
        QVERIFY(contents.contains("kicad"));
        QVERIFY(contents.contains("Network disabled by offline mode"));
        QCOMPARE(contents.count(QStringLiteral("错误类型=Offline").toUtf8()), 2);
        QCOMPARE(contents.count(QStringLiteral("版本=").toUtf8() + APP_VERSION + " "), 2);
        QVERIFY(!contents.contains("https://"));
        QVERIFY(!contents.contains("[INFO]"));
        QVERIFY(!contents.contains("[WARN]"));
#else
        QSKIP("该测试使用 Linux 的 XDG 应用数据路径");
#endif
    }

    /**
     * @brief 默认日志目录不可创建时，成功的离线导出仍应正常完成。
     */
    void defaultErrorLogFailureDoesNotFailExport() {
#ifdef Q_OS_LINUX
        QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离配置、缓存和输出。
        QVERIFY(temp.isValid());
        const QString cache = temp.filePath(QStringLiteral("cache"));  ///< 真实器件离线缓存。
        QVERIFY(QDir().mkpath(cache + QStringLiteral("/C2994781")));
        QVERIFY(QFile::copy(Test::TestPaths::fixturePath(QStringLiteral("easyeda/c2994781_api.json")),
                            cache + QStringLiteral("/C2994781/cad_data.json")));
        QVERIFY(QFile::copy(Test::TestPaths::fixturePath(QStringLiteral("easyeda/c2994781_cache.json")),
                            cache + QStringLiteral("/C2994781/component.json")));
        const QString data = temp.filePath(QStringLiteral("data"));  ///< 应用可正常使用的数据根目录。
        QVERIFY(QDir().mkpath(data + channelPath(QStringLiteral("/EasyKiConverter/EasyKiConverter"))));
        QFile blocked(
            data + channelPath(QStringLiteral("/EasyKiConverter/EasyKiConverter/logs")));  ///< 占据日志目录的普通文件。
        QVERIFY(blocked.open(QIODevice::WriteOnly));
        blocked.close();
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();  ///< 受控的 CLI 环境。
        environment.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
        environment.insert(QStringLiteral("XDG_DATA_HOME"), data);
        environment.insert(QStringLiteral("XDG_CONFIG_HOME"), temp.filePath(QStringLiteral("config")));
        QProcess process;  ///< 默认日志初始化失败但导出应成功的进程。
        process.setProcessEnvironment(environment);
        process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE),
                      {QStringLiteral("convert"),
                       QStringLiteral("component"),
                       QStringLiteral("-c"),
                       QStringLiteral("C2994781"),
                       QStringLiteral("--offline"),
                       QStringLiteral("--json"),
                       QStringLiteral("--cache-dir"),
                       cache,
                       QStringLiteral("-o"),
                       temp.filePath(QStringLiteral("out"))});
        QVERIFY(process.waitForFinished(30000));
        QCOMPARE(process.exitCode(), 0);
        QJsonParseError parseError;  ///< JSON 结果的解析状态。
        const QJsonObject result = QJsonDocument::fromJson(process.readAllStandardOutput(), &parseError).object();
        QCOMPARE(parseError.error, QJsonParseError::NoError);
        QCOMPARE(result.value(QStringLiteral("status")).toString(), QStringLiteral("success"));
        QVERIFY(process.readAllStandardError().contains(QStringLiteral("无法初始化默认错误日志").toUtf8()));
#else
        QSKIP("该测试使用 Linux 的 XDG 应用数据路径");
#endif
    }

    /**
     * @brief 显式文件与默认错误文件相同时，不得重复记录同一错误。
     */
    void explicitDefaultErrorLogIsNotDuplicated() {
#ifdef Q_OS_LINUX
        QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离应用数据及离线缓存。
        QVERIFY(temp.isValid());
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();  ///< CLI 隔离环境。
        environment.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
        environment.insert(QStringLiteral("XDG_DATA_HOME"), temp.filePath(QStringLiteral("data")));
        environment.insert(QStringLiteral("XDG_CONFIG_HOME"), temp.filePath(QStringLiteral("config")));
        const QString path =
            temp.filePath(channelPath(QStringLiteral("data/EasyKiConverter/EasyKiConverter/logs/error.log")));
        ///< 与默认错误日志一致的显式路径。
        QProcess process;  ///< 运行真实离线失败导出的 CLI 进程。
        process.setProcessEnvironment(environment);
        process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE),
                      {QStringLiteral("convert"),
                       QStringLiteral("component"),
                       QStringLiteral("-c"),
                       QStringLiteral("C999999999"),
                       QStringLiteral("--offline"),
                       QStringLiteral("--json"),
                       QStringLiteral("--cache-dir"),
                       temp.filePath(QStringLiteral("cache")),
                       QStringLiteral("-o"),
                       temp.filePath(QStringLiteral("out")),
                       QStringLiteral("--log-level"),
                       QStringLiteral("debug"),
                       QStringLiteral("--log-file"),
                       path});
        QVERIFY(process.waitForFinished(30000));
        QCOMPARE(process.exitCode(), 4);
        QJsonParseError parseError;  ///< JSON 结果的解析状态。
        QVERIFY(QJsonDocument::fromJson(process.readAllStandardOutput(), &parseError).isObject());
        QCOMPARE(parseError.error, QJsonParseError::NoError);
        QFile file(path);  ///< 唯一的共享日志文件。
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray contents = file.readAll();  ///< 显式调试日志和默认错误日志的合并内容。
        QCOMPARE(contents.count(QStringLiteral("阶段=preload 器件=C999999999").toUtf8()), 1);
        QVERIFY(contents.contains("[DEBUG]"));
        QCOMPARE(contents.count("[ERROR]"), 1);
#else
        QSKIP("该测试使用 Linux 的 XDG 应用数据路径");
#endif
    }

    /**
     * @brief 默认目录尚不存在时，通过父目录符号链接指定同一文件也不能重复写入。
     */
    void explicitDefaultErrorLogViaSymlinkIsNotDuplicated() {
#ifdef Q_OS_LINUX
        QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离应用数据和路径别名。
        QVERIFY(temp.isValid());
        const QString data = temp.filePath(QStringLiteral("data"));  ///< 应用数据根目录。
        QVERIFY(QDir().mkpath(data));
        const QString alias = temp.filePath(QStringLiteral("data-alias"));  ///< 数据根目录的符号链接。
        QCOMPARE(::symlink(QFile::encodeName(data).constData(), QFile::encodeName(alias).constData()), 0);
        const QString suffix = channelPath(QStringLiteral("/EasyKiConverter/EasyKiConverter/logs/error.log"));
        ///< 默认错误日志相对于应用数据根目录的路径。
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();  ///< CLI 隔离环境。
        environment.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
        environment.insert(QStringLiteral("XDG_DATA_HOME"), data);
        environment.insert(QStringLiteral("XDG_CONFIG_HOME"), temp.filePath(QStringLiteral("config")));
        QProcess process;  ///< 显式日志通过父目录别名指向默认路径的进程。
        process.setProcessEnvironment(environment);
        process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE),
                      {QStringLiteral("convert"),
                       QStringLiteral("component"),
                       QStringLiteral("-c"),
                       QStringLiteral("C999999999"),
                       QStringLiteral("--offline"),
                       QStringLiteral("--json"),
                       QStringLiteral("--cache-dir"),
                       temp.filePath(QStringLiteral("cache")),
                       QStringLiteral("-o"),
                       temp.filePath(QStringLiteral("out")),
                       QStringLiteral("--log-level"),
                       QStringLiteral("debug"),
                       QStringLiteral("--log-file"),
                       alias + suffix});
        QVERIFY(process.waitForFinished(30000));
        QCOMPARE(process.exitCode(), 4);
        QJsonParseError parseError;  ///< 标准输出 JSON 解析状态。
        QVERIFY(QJsonDocument::fromJson(process.readAllStandardOutput(), &parseError).isObject());
        QCOMPARE(parseError.error, QJsonParseError::NoError);
        QFile file(data + suffix);  ///< 真实默认错误日志。
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray contents = file.readAll();  ///< 合并后的显式日志和错误日志。
        QCOMPARE(contents.count(QStringLiteral("阶段=preload 器件=C999999999").toUtf8()), 1);
        QVERIFY(contents.contains("[DEBUG]"));
#else
        QSKIP("该测试使用 Linux 的符号链接和 XDG 数据目录");
#endif
    }

    /**
     * @brief 默认错误文件写入失败时，JSON 应保留原始导出失败结果。
     */
    void defaultErrorWriteFailurePreservesExportResult() {
#ifdef Q_OS_LINUX
        QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离应用数据、缓存和输出。
        QVERIFY(temp.isValid());
        const QString path =
            temp.filePath(channelPath(QStringLiteral("data/EasyKiConverter/EasyKiConverter/logs/error.log")));
        ///< 需要模拟写入失败的默认错误文件。
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();  ///< 注入文件错误的 CLI 环境。
        environment.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
        environment.insert(QStringLiteral("XDG_DATA_HOME"), temp.filePath(QStringLiteral("data")));
        environment.insert(QStringLiteral("XDG_CONFIG_HOME"), temp.filePath(QStringLiteral("config")));
        environment.insert(QStringLiteral("LD_PRELOAD"), QString::fromUtf8(EASYKI_TEST_LOG_INTERCEPT));
        environment.insert(QStringLiteral("EASYKI_TEST_FAIL_LOG"), path);
        QProcess process;  ///< 真实离线导出和错误文件写入失败进程。
        process.setProcessEnvironment(environment);
        process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE),
                      {QStringLiteral("convert"),
                       QStringLiteral("component"),
                       QStringLiteral("-c"),
                       QStringLiteral("C999999999"),
                       QStringLiteral("--offline"),
                       QStringLiteral("--json"),
                       QStringLiteral("--cache-dir"),
                       temp.filePath(QStringLiteral("cache")),
                       QStringLiteral("-o"),
                       temp.filePath(QStringLiteral("out"))});
        QVERIFY(process.waitForFinished(30000));
        QCOMPARE(process.exitCode(), 4);
        QJsonParseError parseError;  ///< 标准输出的 JSON 解析结果。
        const QJsonObject result = QJsonDocument::fromJson(process.readAllStandardOutput(), &parseError).object();
        QCOMPARE(parseError.error, QJsonParseError::NoError);
        QCOMPARE(result.value(QStringLiteral("status")).toString(), QStringLiteral("failed"));
        QVERIFY(result.value(QStringLiteral("components")).toObject().contains(QStringLiteral("C999999999")));
        QVERIFY(process.readAllStandardError().contains(QStringLiteral("默认错误日志不可用").toUtf8()));
#else
        QSKIP("受控文件写入错误测试当前仅支持 Linux");
#endif
    }

    /**
     * @brief 显式路径为默认日志硬链接时应拒绝，避免滚动后写入旧文件。
     */
    void explicitErrorLogHardLinkIsRejected() {
#ifdef Q_OS_LINUX
        QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离应用数据和硬链接。
        QVERIFY(temp.isValid());
        const QString directory =
            temp.filePath(channelPath(QStringLiteral("data/EasyKiConverter/EasyKiConverter/logs")));
        ///< 默认错误日志目录。
        QVERIFY(QDir().mkpath(directory));
        const QString path = directory + QStringLiteral("/error.log");  ///< 默认错误日志路径。
        QFile file(path);  ///< 预先创建的默认错误日志。
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.close();
        const QString alias = temp.filePath(QStringLiteral("alias.log"));  ///< 指向相同文件的硬链接。
        QCOMPARE(::link(QFile::encodeName(path).constData(), QFile::encodeName(alias).constData()), 0);
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();  ///< 隔离的 CLI 环境。
        environment.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
        environment.insert(QStringLiteral("XDG_DATA_HOME"), temp.filePath(QStringLiteral("data")));
        environment.insert(QStringLiteral("XDG_CONFIG_HOME"), temp.filePath(QStringLiteral("config")));
        QProcess process;  ///< 指定硬链接作为显式日志文件的进程。
        process.setProcessEnvironment(environment);
        process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE),
                      {QStringLiteral("convert"),
                       QStringLiteral("component"),
                       QStringLiteral("-c"),
                       QStringLiteral("C999999999"),
                       QStringLiteral("--offline"),
                       QStringLiteral("--json"),
                       QStringLiteral("--cache-dir"),
                       temp.filePath(QStringLiteral("cache")),
                       QStringLiteral("-o"),
                       temp.filePath(QStringLiteral("out")),
                       QStringLiteral("--log-file"),
                       alias});
        QVERIFY(process.waitForFinished(10000));
        QCOMPARE(process.exitCode(), 2);
        QJsonParseError parseError;  ///< JSON 错误对象的解析结果。
        const QJsonObject result = QJsonDocument::fromJson(process.readAllStandardOutput(), &parseError).object();
        QCOMPARE(parseError.error, QJsonParseError::NoError);
        QCOMPARE(result.value(QStringLiteral("reason_code")).toString(), QStringLiteral("preflight_failed"));
        QVERIFY(result.value(QStringLiteral("message")).toString().contains(QStringLiteral("硬链接")));
#else
        QSKIP("硬链接进程测试当前仅支持 Linux");
#endif
    }

    /**
     * @brief 验证 JSON 离线导出会应用日志级别和日志文件选项。
     */
    void jsonLoggingOptionsAndFailures() {
        QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离缓存和日志的临时目录。
        QVERIFY(temp.isValid());
        const QString cache = temp.path() + QStringLiteral("/cache");  ///< 离线器件缓存根目录。
        QVERIFY(QDir().mkpath(cache + QStringLiteral("/C2994781")));
        QVERIFY(QFile::copy(Test::TestPaths::fixturePath(QStringLiteral("easyeda/c2994781_api.json")),
                            cache + QStringLiteral("/C2994781/cad_data.json")));
        QVERIFY(QFile::copy(Test::TestPaths::fixturePath(QStringLiteral("easyeda/c2994781_cache.json")),
                            cache + QStringLiteral("/C2994781/component.json")));
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();  ///< 隔离 CLI 配置的环境。
        environment.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
        environment.insert(QStringLiteral("XDG_CONFIG_HOME"), temp.path() + QStringLiteral("/config"));
        environment.insert(QStringLiteral("XDG_DATA_HOME"), temp.path() + QStringLiteral("/data"));
#ifdef Q_OS_LINUX
        // 模拟 macOS 临时目录别名，日志使用已解析的真实路径。
        QTemporaryDir links;  ///< 将临时目录链接与真实目录分开存放。
        QVERIFY(links.isValid());
        const QString tempAlias = links.filePath(QStringLiteral("temp-alias"));  ///< 子进程使用的临时目录链接。
        QVERIFY(QFile::link(temp.path(), tempAlias));
        environment.insert(QStringLiteral("TMPDIR"), tempAlias);
#endif
        const QStringList baseArgs = {QStringLiteral("convert"),
                                      QStringLiteral("component"),
                                      QStringLiteral("-c"),
                                      QStringLiteral("C2994781"),
                                      QStringLiteral("-o"),
                                      temp.path() + "/out",
                                      QStringLiteral("--cache-dir"),
                                      cache,
                                      QStringLiteral("--offline"),
                                      QStringLiteral("--json")};  ///< 离线导出的公共参数。
        // sync：分别验证同步与异步日志选项。
        for (const bool sync : {false, true}) {
            // level：本轮验证的日志过滤级别。
            for (const QString& level : {QStringLiteral("debug"), QStringLiteral("error")}) {
                const QString logPath =
                    temp.path() + QLatin1Char('/') + level +
                    (sync ? QStringLiteral("-sync.log") : QStringLiteral("-async.log"));  ///< 日志文件。
                QStringList arguments = baseArgs + QStringList{QStringLiteral("--log-level"),
                                                               level,
                                                               QStringLiteral("--log-file"),
                                                               logPath};  ///< 本次导出参数。
                if (sync)
                    arguments.append(QStringLiteral("--sync-logging"));
                QProcess process;  ///< 真实 CLI 导出进程。
                process.setProcessEnvironment(environment);
                process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE), arguments);
                QVERIFY(process.waitForFinished(30000));
                const QByteArray standardOutput = process.readAllStandardOutput();  ///< 导出进程的机器可读结果。
                const QByteArray standardError = process.readAllStandardError();  ///< 导出进程的诊断输出。
                if (process.exitCode() != 0) {
                    // QtTest 会截断长断言消息，单独保留末尾的提交失败与回滚日志。
                    const QList<QByteArray> errorLines = standardError.split('\n');  ///< 子进程的诊断行。
                    for (const QByteArray& line : errorLines) {  // 当前待筛选的子进程诊断。
                        if (line.contains("[WARN]") || line.contains("[ERROR]"))
                            qWarning().noquote() << QString::fromUtf8(line.trimmed());
                    }
                }
                const QString diagnostic =
                    QStringLiteral("exit=%1 level=%2 sync=%3 stdout=%4 stderr=%5")
                        .arg(process.exitCode())
                        .arg(level)
                        .arg(sync)
                        .arg(QString::fromUtf8(standardOutput), QString::fromUtf8(standardError.right(1800)));
                ///< 首轮失败时保留日志选项和实际错误原因。
                QVERIFY2(process.exitCode() == 0, qPrintable(diagnostic));
                QJsonParseError parseError;  ///< 标准输出的 JSON 解析状态。
                QVERIFY(QJsonDocument::fromJson(standardOutput, &parseError).isObject());
                QCOMPARE(parseError.error, QJsonParseError::NoError);
                QFile file(logPath);  ///< 待核验的日志文件。
                QVERIFY(file.open(QIODevice::ReadOnly));
                const QByteArray data = file.readAll();  ///< 已刷新的日志字节。
                if (level == QStringLiteral("debug"))
                    QVERIFY(data.contains(QStringLiteral("日志调试级别已启用").toUtf8()));
                else
                    QVERIFY(!data.contains(QStringLiteral("日志系统已初始化").toUtf8()));
            }
        }
        // sync：检查同步与异步初始化失败的 JSON 契约。
        for (const bool sync : {false, true}) {
            QStringList arguments = baseArgs + QStringList{QStringLiteral("--log-file"), temp.path()};  ///< 导出参数。
            if (sync)
                arguments.append(QStringLiteral("--sync-logging"));
            QProcess invalid;  ///< 日志路径不可打开的导出进程。
            invalid.setProcessEnvironment(environment);
            invalid.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE), arguments);
            QVERIFY(invalid.waitForFinished(10000));
            const QByteArray invalidOut = invalid.readAllStandardOutput();  ///< 失败进程的标准输出。
            const QByteArray invalidErr = invalid.readAllStandardError();  ///< 失败进程的标准错误。
            // 区分正常退出与崩溃退出，避免把信号编号误认为业务退出码。
            const QString invalidDiag =
                QStringLiteral("sync=%1 exitStatus=%2 exitCode=%3 error=%4 errorString=%5 stdout=%6 stderr=%7")
                    .arg(sync)
                    .arg(static_cast<int>(invalid.exitStatus()))
                    .arg(invalid.exitCode())
                    .arg(static_cast<int>(invalid.error()))
                    .arg(invalid.errorString(),
                         QString::fromUtf8(invalidOut),
                         QString::fromUtf8(invalidErr.right(1200)));
            QVERIFY2(invalid.exitStatus() == QProcess::NormalExit, qPrintable(invalidDiag));
            QVERIFY2(invalid.exitCode() == 4, qPrintable(invalidDiag));
            QJsonParseError parseError;  ///< 初始化错误的 JSON 解析状态。
            const QJsonObject result = QJsonDocument::fromJson(invalidOut, &parseError).object();
            QCOMPARE(parseError.error, QJsonParseError::NoError);
            QCOMPARE(result.value(QStringLiteral("reason_code")).toString(), QStringLiteral("log_file_error"));
            QVERIFY(result.value(QStringLiteral("message")).toString().contains(temp.path()));
        }
#ifdef Q_OS_LINUX
        const QString pipePath = temp.filePath(QStringLiteral("blocked.fifo"));  ///< 没有接收端的命名管道。
        const QByteArray nativePipePath = QFile::encodeName(pipePath);  ///< 创建命名管道使用的本地路径。
        QCOMPARE(::mkfifo(nativePipePath.constData(), 0600), 0);
        QProcess pipe;  ///< 指定命名管道作为日志文件的进程。
        pipe.setProcessEnvironment(environment);
        pipe.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE),
                   baseArgs + QStringList{QStringLiteral("--log-file"), pipePath});
        QVERIFY(pipe.waitForFinished(10000));
        QCOMPARE(pipe.exitCode(), 4);
        QJsonParseError pipeError;  ///< 命名管道初始化错误的 JSON 解析状态。
        const QJsonObject pipeResult =
            QJsonDocument::fromJson(pipe.readAllStandardOutput(), &pipeError).object();  ///< 命名管道错误对象。
        QCOMPARE(pipeError.error, QJsonParseError::NoError);
        QCOMPARE(pipeResult.value(QStringLiteral("reason_code")).toString(), QStringLiteral("log_file_error"));
        QVERIFY(pipeResult.value(QStringLiteral("message")).toString().contains(pipePath));
        const QString fullPath = temp.filePath(QStringLiteral("full.log"));  ///< 模拟设备写入失败的日志路径。
        QVERIFY(QFile::link(QStringLiteral("/dev/full"), fullPath));
        QProcess full;  ///< 输出日志时设备返回错误的离线导出进程。
        full.setProcessEnvironment(environment);
        full.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE),
                   baseArgs + QStringList{QStringLiteral("--log-file"), fullPath});
        QVERIFY(full.waitForFinished(30000));
        QCOMPARE(full.exitCode(), 4);
        QJsonParseError fullError;  ///< 日志写入失败时的 JSON 解析状态。
        const QJsonObject fullResult =
            QJsonDocument::fromJson(full.readAllStandardOutput(), &fullError).object();  ///< 包含原始导出结果的诊断。
        QCOMPARE(fullError.error, QJsonParseError::NoError);
        QCOMPARE(fullResult.value(QStringLiteral("reason_code")).toString(), QStringLiteral("log_write_error"));
        const QJsonObject exportResult = fullResult.value(QStringLiteral("export_result")).toObject();  ///< 原始结果。
        QCOMPARE(exportResult.value(QStringLiteral("status")).toString(), QStringLiteral("success"));
        QVERIFY(exportResult.value(QStringLiteral("components")).toObject().contains(QStringLiteral("C2994781")));
        const QString blockedPath = temp.filePath(QStringLiteral("blocked.log"));  ///< 永久阻塞的日志文件。
        const QString releasePath = temp.filePath(QStringLiteral("release"));  ///< 失败时用于清理的释放标记。
        QProcessEnvironment blockedEnvironment = environment;  ///< 模拟文件设备阻塞的进程环境。
        blockedEnvironment.insert(QStringLiteral("LD_PRELOAD"), QString::fromUtf8(EASYKI_TEST_LOG_INTERCEPT));
        blockedEnvironment.insert(QStringLiteral("EASYKI_TEST_BLOCK_LOG"), blockedPath);
        blockedEnvironment.insert(QStringLiteral("EASYKI_TEST_RELEASE_FILE"), releasePath);
        QProcess blocked;  ///< 日志文件永久阻塞的真实离线导出进程。
        blocked.setProcessEnvironment(blockedEnvironment);
        blocked.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE),
                      baseArgs + QStringList{QStringLiteral("--log-level"),
                                             QStringLiteral("debug"),
                                             QStringLiteral("--log-file"),
                                             blockedPath});
        const bool finished = blocked.waitForFinished(25000);  ///< 不解除阻塞时 CLI 是否在时限内退出。
        if (!finished) {
            QFile release(releasePath);  ///< 失败时释放辅助进程，避免遗留受阻进程。
            if (release.open(QIODevice::WriteOnly))
                release.close();
            blocked.kill();
            blocked.waitForFinished();
        }
        QVERIFY(finished);
        QCOMPARE(blocked.exitCode(), 4);
        QJsonParseError blockedError;  ///< 永久阻塞时标准输出的解析结果。
        const QJsonObject blockedResult =
            QJsonDocument::fromJson(blocked.readAllStandardOutput(), &blockedError).object();  ///< 日志错误和导出结果。
        QCOMPARE(blockedError.error, QJsonParseError::NoError);
        QCOMPARE(blockedResult.value(QStringLiteral("reason_code")).toString(), QStringLiteral("log_write_error"));
        QCOMPARE(
            blockedResult.value(QStringLiteral("export_result")).toObject().value(QStringLiteral("status")).toString(),
            QStringLiteral("success"));
#endif
    }

    /**
     * @brief JSON 进度的标准错误持续阻塞时，导出结果仍能返回且进程能够退出。
     */
    void jsonProgressBlockedStderr() {
#ifdef Q_OS_LINUX
        QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离缓存、输出和受阻标准错误的目录。
        QVERIFY(temp.isValid());
        const QString cache = temp.path() + QStringLiteral("/cache/C2994781");  ///< 离线器件缓存目录。
        QVERIFY(QDir().mkpath(cache));
        QVERIFY(QFile::copy(Test::TestPaths::fixturePath(QStringLiteral("easyeda/c2994781_api.json")),
                            cache + QStringLiteral("/cad_data.json")));
        QVERIFY(QFile::copy(Test::TestPaths::fixturePath(QStringLiteral("easyeda/c2994781_cache.json")),
                            cache + QStringLiteral("/component.json")));
        const QString stderrPath = temp.filePath(QStringLiteral("stderr.log"));  ///< 模拟阻塞的标准错误文件。
        const QString releasePath = temp.filePath(QStringLiteral("release"));  ///< 失败时释放设备的标记。
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();  ///< 故障注入与配置环境。
        environment.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
        environment.insert(QStringLiteral("XDG_CONFIG_HOME"), temp.filePath(QStringLiteral("config")));
        environment.insert(QStringLiteral("XDG_DATA_HOME"), temp.filePath(QStringLiteral("data")));
        environment.insert(QStringLiteral("LD_PRELOAD"), QString::fromUtf8(EASYKI_TEST_LOG_INTERCEPT));
        environment.insert(QStringLiteral("EASYKI_TEST_BLOCK_LOG"), stderrPath);
        environment.insert(QStringLiteral("EASYKI_TEST_RELEASE_FILE"), releasePath);
        QProcess process;  ///< JSON 进度被定向到受阻标准错误的真实 CLI 进程。
        process.setProcessEnvironment(environment);
        process.setStandardErrorFile(stderrPath);
        process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE),
                      {QStringLiteral("convert"),
                       QStringLiteral("component"),
                       QStringLiteral("-c"),
                       QStringLiteral("C2994781"),
                       QStringLiteral("-o"),
                       temp.filePath(QStringLiteral("out")),
                       QStringLiteral("--cache-dir"),
                       temp.filePath(QStringLiteral("cache")),
                       QStringLiteral("--offline"),
                       QStringLiteral("--json"),
                       QStringLiteral("--log-level"),
                       QStringLiteral("error"),
                       QStringLiteral("--progress")});
        const bool finished = process.waitForFinished(25000);  ///< 标准错误始终阻塞时的退出结果。
        if (!finished) {
            QFile release(releasePath);  ///< 测试失败时释放辅助进程。
            if (release.open(QIODevice::WriteOnly))
                release.close();
            process.kill();
            process.waitForFinished();
        }
        QVERIFY(finished);
        QCOMPARE(process.exitCode(), 4);
        QJsonParseError parseError;  ///< 标准输出 JSON 的解析状态。
        const QJsonObject result =
            QJsonDocument::fromJson(process.readAllStandardOutput(), &parseError).object();  ///< 导出和日志结果。
        QCOMPARE(parseError.error, QJsonParseError::NoError);
        QCOMPARE(result.value(QStringLiteral("reason_code")).toString(), QStringLiteral("log_write_error"));
        QCOMPARE(result.value(QStringLiteral("export_result")).toObject().value(QStringLiteral("status")).toString(),
                 QStringLiteral("success"));
#else
        QSKIP("受控标准错误阻塞测试当前仅支持 Linux");
#endif
    }

    /**
     * @brief 验证 Altium 嵌入真实 STEP 模型后报告已提交的封装库路径。
     */
    void altiumEmbeddedModelReportsContainer() {
        QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离缓存和输出的目录。
        QVERIFY(temp.isValid());
        const QString cache = temp.path() + QStringLiteral("/cache");  ///< 缓存根目录。
        const QString componentDir = cache + QStringLiteral("/C25804");  ///< 真实器件缓存目录。
        const QString modelDir = cache + QStringLiteral("/model3d");  ///< 三维模型缓存目录。
        QVERIFY(QDir().mkpath(componentDir));
        QVERIFY(QDir().mkpath(modelDir));
        QVERIFY(QFile::copy(Test::TestPaths::fixturePath(QStringLiteral("easyeda/c25804_api.json")),
                            componentDir + QStringLiteral("/cad_data.json")));
        QVERIFY(QFile::copy(Test::TestPaths::fixturePath(QStringLiteral("easyeda/c25804_cache.json")),
                            componentDir + QStringLiteral("/component.json")));
        QFile marker(modelDir + QStringLiteral("/.easykiconverter-model3d.json"));  ///< 测试缓存归属标记。
        QVERIFY(marker.open(QIODevice::WriteOnly));
        QVERIFY(marker.write(
                    QByteArrayLiteral("{\"format\":\"model3d\",\"owner\":\"EasyKiConverter\",\"version\":1}")) > 0);
        marker.close();
        // 无损解压真实器件的 STEP 缓存样本。
        const QByteArray step = qUncompress(Test::TestPaths::readBytes(Test::TestPaths::fixturePath(
            QStringLiteral("easyeda/c25804_model.step.qz"))));  ///< 无损解压的真实 STEP 数据。
        QVERIFY(step.startsWith("ISO-10303-21"));
        QFile model(modelDir + QStringLiteral("/6bd5cd867e9542ebae21caaf5d2d4c4d.step"));  ///< STEP 缓存文件。
        QVERIFY(model.open(QIODevice::WriteOnly));
        QCOMPARE(model.write(step), static_cast<qint64>(step.size()));
        model.close();
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();  ///< 子进程隔离环境。
        env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
        env.insert(QStringLiteral("XDG_CONFIG_HOME"), temp.path() + QStringLiteral("/config"));
        env.insert(QStringLiteral("XDG_DATA_HOME"), temp.path() + QStringLiteral("/data"));
        QProcess process;  ///< 实际离线导出进程。
        process.setProcessEnvironment(env);
        process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE),
                      {QStringLiteral("convert"),
                       QStringLiteral("component"),
                       QStringLiteral("-c"),
                       QStringLiteral("C25804"),
                       QStringLiteral("-o"),
                       temp.path() + QStringLiteral("/out"),
                       QStringLiteral("--cache-dir"),
                       cache,
                       QStringLiteral("--target-format"),
                       QStringLiteral("altium"),
                       QStringLiteral("--no-symbol"),
                       QStringLiteral("--3d-model"),
                       QStringLiteral("--offline"),
                       QStringLiteral("--json")});
        QVERIFY(process.waitForFinished(20000));
        QCOMPARE(process.exitCode(), 0);
        QJsonParseError error;  ///< JSON 解析错误。
        const QJsonObject result =
            QJsonDocument::fromJson(process.readAllStandardOutput(), &error).object();  ///< 导出结果。
        QCOMPARE(error.error, QJsonParseError::NoError);
        // 提取嵌入式三维模型的状态。
        const QJsonObject modelResult = result.value(QStringLiteral("components"))
                                            .toObject()
                                            .value(QStringLiteral("C25804"))
                                            .toObject()
                                            .value(QStringLiteral("Model3D"))
                                            .toObject();
        const QString libraryPath = temp.path() + QStringLiteral("/out/EasyKiConverter.PcbLib");  ///< 封装库最终路径。
        QCOMPARE(modelResult.value(QStringLiteral("status")).toString(), QStringLiteral("success"));
        QCOMPARE(QDir::fromNativeSeparators(modelResult.value(QStringLiteral("path")).toString()), libraryPath);
        QStringList generatedPaths;  ///< 使用统一分隔符比较实际生成的路径。
        for (const QJsonValue& path : modelResult.value(QStringLiteral("generated_paths")).toArray())
            generatedPaths.append(QDir::fromNativeSeparators(path.toString()));
        QVERIFY(generatedPaths.contains(libraryPath));
        QVERIFY(QFileInfo::exists(libraryPath));
        OLECompoundReader reader;  ///< 用于检查导出封装库模型目录的读取器。
        QVERIFY(reader.open(libraryPath));
        QByteArray modelIndex;  ///< 库中嵌入模型的索引内容。
        QVERIFY(reader.readStream(QStringLiteral("Library/Models/Data"), &modelIndex));
        QVERIFY(modelIndex.contains("EMBED=TRUE"));
        QVERIFY(modelIndex.contains("NAME=R0603.step"));
        QByteArray embeddedStep;  ///< PcbLib 中的压缩 STEP 数据。
        QVERIFY(reader.readStream(QStringLiteral("Library/Models/0"), &embeddedStep));
        const QByteArray expectedStep =
            ExporterAltiumFootprint::normalizeStepHeader(step);  ///< 导出时规范化的模型数据。
        QCOMPARE(qUncompress(qCompress(expectedStep).left(4) + embeddedStep), expectedStep);
    }

    /**
     * @brief 验证 PADS 符号结果包含主库和伴随文件的实际路径。
     */
    void padsSymbolResultIncludesCompanion() {
        QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离输入和导出文件的目录。
        QVERIFY(temp.isValid());
        const QString cache = temp.path() + QStringLiteral("/cache/C2040");  ///< 真实元件缓存目录。
        QVERIFY(QDir().mkpath(cache));
        QVERIFY(QFile::copy(Test::TestPaths::fixturePath(QStringLiteral("easyeda/c2040_api.json")),
                            cache + QStringLiteral("/cad_data.json")));
        QVERIFY(QFile::copy(Test::TestPaths::fixturePath(QStringLiteral("easyeda/c2040_cache.json")),
                            cache + QStringLiteral("/component.json")));
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();  ///< 离线进程的环境。
        env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
        env.insert(QStringLiteral("XDG_CONFIG_HOME"), temp.path() + QStringLiteral("/config"));
        env.insert(QStringLiteral("XDG_DATA_HOME"), temp.path() + QStringLiteral("/data"));
        QProcess process;  ///< 导出真实元件的 CLI 进程。
        process.setProcessEnvironment(env);
        process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE),
                      {QStringLiteral("convert"),
                       QStringLiteral("component"),
                       QStringLiteral("-c"),
                       QStringLiteral("C2040"),
                       QStringLiteral("-o"),
                       temp.path() + QStringLiteral("/out"),
                       QStringLiteral("--cache-dir"),
                       temp.path() + QStringLiteral("/cache"),
                       QStringLiteral("--target-format"),
                       QStringLiteral("pads"),
                       QStringLiteral("--no-footprint"),
                       QStringLiteral("--offline"),
                       QStringLiteral("--json")});
        QVERIFY(process.waitForFinished(20000));
        QCOMPARE(process.exitCode(), 0);
        QJsonParseError error;  ///< 标准输出 JSON 的解析错误。
        const QJsonObject result =
            QJsonDocument::fromJson(process.readAllStandardOutput(), &error).object();  ///< 导出结果。
        QCOMPARE(error.error, QJsonParseError::NoError);
        // 提取符号主库及伴随文件的输出路径。
        const QJsonArray paths = result.value(QStringLiteral("components"))
                                     .toObject()
                                     .value(QStringLiteral("C2040"))
                                     .toObject()
                                     .value(QStringLiteral("Symbol"))
                                     .toObject()
                                     .value(QStringLiteral("generated_paths"))
                                     .toArray();  ///< 符号生成路径。
        QCOMPARE(paths.size(), 2);
        QStringList normalizedPaths;  ///< 使用统一分隔符比较实际生成的路径。
        for (const QJsonValue& path : paths) {
            QVERIFY(QFileInfo::exists(path.toString()));
            normalizedPaths.append(QDir::fromNativeSeparators(path.toString()));
        }
        QVERIFY(normalizedPaths.contains(temp.path() + QStringLiteral("/out/EasyKiConverter_PADS.c")));
        QVERIFY(normalizedPaths.contains(temp.path() + QStringLiteral("/out/EasyKiConverter_PADS.p")));
    }

    /**
     * @brief 验证 PADS 孤立伴随文件在预检时阻止不覆盖模式。
     */
    void padsPreflightRejectsExistingCompanion() {
        QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离配置、缓存和输出的目录。
        QVERIFY(temp.isValid());
        const QString output = temp.path() + QStringLiteral("/out");  ///< 已有伴随文件的输出目录。
        QVERIFY(QDir().mkpath(output));
        const QString companionPath = output + QStringLiteral("/EasyKiConverter_PADS.p");  ///< 既有伴随文件路径。
        QFile companion(companionPath);  ///< 用于检查是否被覆盖的既有文件。
        QVERIFY(companion.open(QIODevice::WriteOnly));
        const QByteArray original = QByteArrayLiteral("existing library data");  ///< 不应发生变化的既有内容。
        QCOMPARE(companion.write(original), static_cast<qint64>(original.size()));
        companion.close();
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();  ///< 子进程的隔离环境。
        env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
        env.insert(QStringLiteral("XDG_CONFIG_HOME"), temp.path() + QStringLiteral("/config"));
        env.insert(QStringLiteral("XDG_DATA_HOME"), temp.path() + QStringLiteral("/data"));
        QProcess process;  ///< 只执行预检的 CLI 进程。
        process.setProcessEnvironment(env);
        process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE),
                      {QStringLiteral("convert"),
                       QStringLiteral("component"),
                       QStringLiteral("-c"),
                       QStringLiteral("C2994781"),
                       QStringLiteral("-o"),
                       output,
                       QStringLiteral("--target-format"),
                       QStringLiteral("pads"),
                       QStringLiteral("--no-footprint"),
                       QStringLiteral("--no-overwrite"),
                       QStringLiteral("--dry-run"),
                       QStringLiteral("--json")});
        QVERIFY(process.waitForFinished(10000));
        QCOMPARE(process.exitCode(), 2);
        QJsonParseError parseError;  ///< 机器可读结果的解析错误。
        const QJsonObject result =
            QJsonDocument::fromJson(process.readAllStandardOutput(), &parseError).object();  ///< 预检结果。
        QCOMPARE(parseError.error, QJsonParseError::NoError);
        QCOMPARE(result.value(QStringLiteral("reason_code")).toString(), QStringLiteral("preflight_failed"));
        QVERIFY(result.value(QStringLiteral("message")).toString().contains(companionPath));
        QCOMPARE(Test::TestPaths::readBytes(companionPath), original);
        QStringList overwriteArgs = process.arguments();  ///< 允许覆盖时使用的同一预检命令。
        QVERIFY(overwriteArgs.removeOne(QStringLiteral("--no-overwrite")));
        QProcess overwriteCheck;  ///< 验证覆盖模式仍允许规划的进程。
        overwriteCheck.setProcessEnvironment(env);
        overwriteCheck.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE), overwriteArgs);
        QVERIFY(overwriteCheck.waitForFinished(10000));
        QCOMPARE(overwriteCheck.exitCode(), 0);
        // 解析覆盖模式的预检计划。
        const QJsonObject plan = QJsonDocument::fromJson(overwriteCheck.readAllStandardOutput(), &parseError)
                                     .object();  ///< 覆盖模式预检结果。
        QCOMPARE(parseError.error, QJsonParseError::NoError);
        QCOMPARE(plan.value(QStringLiteral("status")).toString(), QStringLiteral("planned"));
        QCOMPARE(Test::TestPaths::readBytes(companionPath), original);
        QVERIFY(!QFileInfo::exists(temp.path() + QStringLiteral("/config")));
        QVERIFY(!QFileInfo::exists(temp.path() + QStringLiteral("/data")));
    }

    /**
     * @brief 验证库模式下全部输入文件都受报告与日志路径冲突保护。
     */
    void libraryModeProtectsAllInputFilesFromReportAndLog() {
        // outDir：测试使用的文件系统路径。
        QTemporaryDir outDir;
        QVERIFY(outDir.isValid());
        // firstPath：第一个输入文件。
        const QString firstPath = outDir.filePath(QStringLiteral("first.kicad_sym"));
        // secondPath：第二个输入文件，冲突检查针对它而不是仅检查第一个。
        const QString secondPath = outDir.filePath(QStringLiteral("second.kicad_sym"));
        for (const QString& path : {firstPath, secondPath}) {  // 两个输入文件内容相同即可。
            QFile input(path);  ///< 当前输入文件。
            QVERIFY(input.open(QIODevice::WriteOnly));
            input.write("(kicad_symbol_lib (version 20211014))");
            input.close();
        }

        // reportProcess：JSON 报告路径覆盖第二个输入文件。
        QProcess reportProcess;
        reportProcess.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE),
                            {"convert",
                             "library",
                             "-i",
                             firstPath,
                             "-i",
                             secondPath,
                             "-o",
                             outDir.path() + QStringLiteral("/out"),
                             "--lib-name",
                             "GuardLib",
                             "--target-format",
                             "kicad",
                             "--json",
                             "--json-report",
                             secondPath});
        QVERIFY(reportProcess.waitForFinished(30000));
        QVERIFY(reportProcess.exitCode() != 0);
        // reportOutput：报告路径冲突的机器可读输出。
        const QString reportOutput = QString::fromUtf8(reportProcess.readAllStandardOutput()) +
                                     QString::fromUtf8(reportProcess.readAllStandardError());
        QVERIFY(reportOutput.contains(QStringLiteral("JSON 报告不能覆盖输入文件")));

        // logProcess：日志文件路径覆盖第二个输入文件。
        QProcess logProcess;
        logProcess.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE),
                         {"convert",
                          "library",
                          "-i",
                          firstPath,
                          "-i",
                          secondPath,
                          "-o",
                          outDir.path() + QStringLiteral("/out"),
                          "--lib-name",
                          "GuardLib",
                          "--target-format",
                          "kicad",
                          "--json",
                          "--log-file",
                          secondPath});
        QVERIFY(logProcess.waitForFinished(30000));
        QVERIFY(logProcess.exitCode() != 0);
        // logOutput：日志路径冲突的机器可读输出。
        const QString logOutput = QString::fromUtf8(logProcess.readAllStandardOutput()) +
                                  QString::fromUtf8(logProcess.readAllStandardError());
        QVERIFY(logOutput.contains(QStringLiteral("日志文件或辅助文件与任务路径冲突")));
    }

    /**
     * @brief 验证机器可读能力清单与 convert 子命令注册保持一致。
     */
    void capabilitiesListAllConvertCommands() {
        // commands：机器可读能力返回的命令列表。
        const QJsonArray commands =
            CliMachine::capabilities(QStringLiteral("test")).value(QStringLiteral("commands")).toArray();
        for (const QString& command : {QStringLiteral("component"),
                                       QStringLiteral("bom"),
                                       QStringLiteral("batch"),
                                       QStringLiteral("library")}) {  // 与 CommandLineParser 注册的子命令一致。
            QVERIFY2(commands.contains(command), qPrintable(QStringLiteral("capabilities 缺少命令: %1").arg(command)));
        }
    }

    /**
     * @brief 验证能力查询与导出器工厂、三维阶段计划一致。
     */
    void capabilitiesMatchExporterAndRunPlan() {
        // 读取所有目标的机器可读能力。
        const QJsonArray targets = CliMachine::capabilities(QStringLiteral("test"))
                                       .value(QStringLiteral("targets"))
                                       .toArray();  ///< 能力查询的目标列表。
        QCOMPARE(targets.size(), targetCapabilities().size());
        QSet<QString> seen;  ///< 已核对的目标标识。
        for (const QJsonValue& entry : targets) {
            const QJsonObject target = entry.toObject();  ///< 当前目标的机器可读能力。
            const QString id = target.value(QStringLiteral("id")).toString();  ///< 稳定目标标识。
            QVERIFY(!seen.contains(id));
            seen.insert(id);
            TargetCapability capability;  ///< 对应的目标能力定义。
            QVERIFY(findTargetCapability(id, &capability));
            QVERIFY(ExporterFactory::createSymbolExporter(capability.format));
            const bool hasFootprint =
                bool(ExporterFactory::createFootprintExporter(capability.format));  ///< 工厂中的封装导出支持。
            QCOMPARE(target.value(QStringLiteral("outputs")).toArray().contains(QStringLiteral("footprint")),
                     hasFootprint);
            const auto local = target.value("library").toObject();  ///< 本地库能力与在线下载能力独立。
            QCOMPARE(local.value("footprint_only").toBool(), hasFootprint);
            QCOMPARE(local.value("combined").toBool(),
                     QStringList({"eagle", "cadstar", "allegro", "librepcb", "horizon"}).contains(id));
            QCOMPARE(local.value("model_mode").toString(),
                     id == "kicad"              ? QString("external_files")
                     : capability.embeddedModel ? QString("embedded_step")
                                                : QString("unsupported"));
            QCOMPARE(local.value("append").toBool(), id == "altium" || id == "kicad");
            QCOMPARE(local.value("update").toBool(), id == "kicad");
            if (id == "cadstar" || id == "librepcb")
                QCOMPARE(local.value("multipart").toString(), QString("unsupported"));
            ExportOptions options;  ///< 生成仅用于能力核对的导出阶段计划。
            options.targetFormat = capability.format;
            options.exportSymbol = false;
            options.exportFootprint = capability.embeddedModel;
            options.exportModel3D = true;
            const ExportRunPlan plan = buildExportRunPlan(options, {}, {});  ///< 实际服务计算的导出阶段。
            QVERIFY(plan.enableModel3D);
            QCOMPARE(plan.runExternalModel3DStage, !target.value(QStringLiteral("model_in_footprint")).toBool());
        }
    }

    /**
     * @brief 验证报告不会覆盖导出产物、输入或禁止覆盖的已有文件。
     */
    void jsonReportCannotOverwriteOutputsOrInputs() {
        QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离测试路径。
        QVERIFY(temp.isValid());
        const QString input = temp.path() + QStringLiteral("/input.txt");  ///< 已存在的输入文件。
        QFile inputFile(input);  ///< 用于创建输入文件。
        QVERIFY(inputFile.open(QIODevice::WriteOnly));
        QCOMPARE(inputFile.write("C2994781\n"), 9);
        inputFile.close();
        const QString existing = temp.path() + QStringLiteral("/existing.json");  ///< 已存在的报告。
        QFile existingFile(existing);  ///< 用于创建已有报告。
        QVERIFY(existingFile.open(QIODevice::WriteOnly));
        QCOMPARE(existingFile.write("original"), 8);
        existingFile.close();
        for (const QString& report : {temp.path() + QStringLiteral("/out/EasyKiConverter.kicad_sym"),
                                      temp.path() + QStringLiteral("/out/EasyKiConverter.pretty/part.kicad_mod"),
                                      input,
                                      existing}) {
            QProcess process;  ///< 预检失败的转换进程。
            process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE),
                          {QStringLiteral("convert"),
                           QStringLiteral("batch"),
                           QStringLiteral("-i"),
                           input,
                           QStringLiteral("-o"),
                           temp.path() + QStringLiteral("/out"),
                           QStringLiteral("--json"),
                           QStringLiteral("--no-overwrite"),
                           QStringLiteral("--json-report"),
                           report});
            QVERIFY(process.waitForFinished(10000));
            QCOMPARE(process.exitCode(), 2);
            const QJsonObject result =
                QJsonDocument::fromJson(process.readAllStandardOutput()).object();  ///< 错误结果。
            QCOMPARE(result.value(QStringLiteral("reason_code")).toString(), QStringLiteral("preflight_failed"));
            QVERIFY(!QFileInfo::exists(temp.path() + QStringLiteral("/out")));
        }
        QCOMPARE(Test::TestPaths::readBytes(input), QByteArray("C2994781\n"));
        QCOMPARE(Test::TestPaths::readBytes(existing), QByteArray("original"));
    }

    /**
     * @brief 验证无效报告路径在预检阶段被拒绝。
     */
    void unwritableJsonReportFailsConsistently() {
        QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离缓存与输出的目录。
        QVERIFY(temp.isValid());
        const QString cache = temp.path() + QStringLiteral("/cache/C2994781");  ///< 真实样本的缓存目录。
        QVERIFY(QDir().mkpath(cache));
        QVERIFY(QFile::copy(Test::TestPaths::fixturePath(QStringLiteral("easyeda/c2994781_api.json")),
                            cache + QStringLiteral("/cad_data.json")));
        QVERIFY(QFile::copy(Test::TestPaths::fixturePath(QStringLiteral("easyeda/c2994781_cache.json")),
                            cache + QStringLiteral("/component.json")));
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();  ///< 隔离子进程环境。
        env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
        env.insert(QStringLiteral("XDG_CONFIG_HOME"), temp.path() + QStringLiteral("/config"));
        env.insert(QStringLiteral("XDG_DATA_HOME"), temp.path() + QStringLiteral("/data"));
        for (const QString& report : {temp.path(), temp.path() + QStringLiteral("/missing/report.json")}) {
            for (bool dryRun : {false, true}) {
                QProcess process;  ///< 验证预检的进程。
                process.setProcessEnvironment(env);
                QStringList args = {QStringLiteral("convert"),
                                    QStringLiteral("component"),
                                    QStringLiteral("-c"),
                                    QStringLiteral("C2994781"),
                                    QStringLiteral("-o"),
                                    temp.path() + QStringLiteral("/out"),
                                    QStringLiteral("--cache-dir"),
                                    temp.path() + QStringLiteral("/cache"),
                                    QStringLiteral("--offline"),
                                    QStringLiteral("--json"),
                                    QStringLiteral("--3d-model"),
                                    QStringLiteral("--no-symbol"),
                                    QStringLiteral("--no-footprint"),
                                    QStringLiteral("--json-report"),
                                    report};  ///< 转换命令参数。
                if (dryRun)
                    args.append(QStringLiteral("--dry-run"));
                process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE), args);
                QVERIFY(process.waitForFinished(20000));
                QCOMPARE(process.exitCode(), 2);
                QJsonParseError parseError;  ///< 标准输出 JSON 的解析错误。
                const QJsonObject result =
                    QJsonDocument::fromJson(process.readAllStandardOutput(), &parseError).object();  ///< 进程返回结果。
                QCOMPARE(parseError.error, QJsonParseError::NoError);
                QCOMPARE(result.value(QStringLiteral("reason_code")).toString(), QStringLiteral("preflight_failed"));
                QVERIFY(!QFileInfo::exists(temp.path() + QStringLiteral("/out")));
            }
        }
    }

    /**
     * @brief 验证无效参数返回机器可读错误且不会创建输出目录。
     */
    void invalidJsonArgumentsHaveNoSideEffects() {
        QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离配置与输出的目录。
        QVERIFY(temp.isValid());
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();  ///< 子进程环境。
        env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
        env.insert(QStringLiteral("XDG_CONFIG_HOME"), temp.path() + QStringLiteral("/config"));
        env.insert(QStringLiteral("XDG_DATA_HOME"), temp.path() + QStringLiteral("/data"));
        const QString output = temp.path() + QStringLiteral("/out");  ///< 尚不存在的输出目录。
        const QList<QStringList> invalidOptions = {
            {QStringLiteral("--unknown")},
            {QStringLiteral("--target-format"), QStringLiteral("kicda")},
            {QStringLiteral("--component"), QStringLiteral("C2040")},
            {QStringLiteral("--target-format=kicad"), QStringLiteral("--target-format"), QStringLiteral("altium")},
            {QStringLiteral("--input"), QStringLiteral("ignored.csv")},
            {QStringLiteral("unexpected")},
            {QStringLiteral("--no-symbol"), QStringLiteral("--no-footprint")}};  ///< 无效参数组合。
        for (const QStringList& invalid : invalidOptions) {
            // 构造带有机器可读输出的公共转换参数。
            QStringList args = {QStringLiteral("convert"),
                                QStringLiteral("component"),
                                QStringLiteral("-c"),
                                QStringLiteral("C2994781"),
                                QStringLiteral("-o"),
                                output,
                                QStringLiteral("--json")};  ///< 公共命令行参数。
            args += invalid;
            QProcess process;  ///< 使用独立标准输出和错误流的进程。
            process.setProcessEnvironment(env);
            process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE), args);
            QVERIFY(process.waitForFinished(10000));
            QCOMPARE(process.exitCode(), 2);
            QJsonParseError parseError;  ///< 检查标准输出是否完整且只有一个 JSON 对象。
            const QJsonObject result =
                QJsonDocument::fromJson(process.readAllStandardOutput(), &parseError).object();  ///< 错误结果。
            QCOMPARE(parseError.error, QJsonParseError::NoError);
            QCOMPARE(result.value(QStringLiteral("status")).toString(), QStringLiteral("failed"));
            QCOMPARE(result.value(QStringLiteral("reason_code")).toString(), QStringLiteral("invalid_arguments"));
        }
        QVERIFY(!QFileInfo::exists(output));
        QVERIFY(!QFileInfo::exists(temp.path() + QStringLiteral("/config")));
        QVERIFY(!QFileInfo::exists(temp.path() + QStringLiteral("/data")));
        const QList<QStringList> queries = {
            {QStringLiteral("capabilities"), QStringLiteral("unexpected"), QStringLiteral("--json")},
            {QStringLiteral("capabilities"),
             QStringLiteral("--json"),
             QStringLiteral("--target-format"),
             QStringLiteral("kicda")},
            {QStringLiteral("capabilities"), QStringLiteral("--json"), QStringLiteral("--dry-run")}};  ///< 无效查询。
        for (const QStringList& query : queries) {
            QProcess capabilities;  ///< 输入参数无效的能力查询进程。
            capabilities.setProcessEnvironment(env);
            capabilities.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE), query);
            QVERIFY(capabilities.waitForFinished(10000));
            QCOMPARE(capabilities.exitCode(), 2);
            QJsonParseError parseError;  ///< 能力查询错误结果的解析状态。
            // 解析能力查询返回的机器可读错误。
            const QJsonObject error = QJsonDocument::fromJson(capabilities.readAllStandardOutput(), &parseError)
                                          .object();  ///< 机器可读错误。
            QCOMPARE(parseError.error, QJsonParseError::NoError);
            QCOMPARE(error.value(QStringLiteral("reason_code")).toString(), QStringLiteral("invalid_arguments"));
        }
    }

    /**
     * @brief 验证通用帮助列出机器能力查询和转换入口。
     */
    void helpListsCommands() {
        QProcess process;  ///< 查询帮助的 CLI 子进程。
        process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE), {QStringLiteral("--help")});
        QVERIFY(process.waitForFinished(10000));
        QCOMPARE(process.exitCode(), 0);
        const QByteArray output = process.readAllStandardOutput();  ///< 帮助文本。
        QVERIFY(output.contains("capabilities --json"));
        QVERIFY(output.contains("convert bom|component|batch|library"));
    }

    /**
     * @brief 验证查询版本时输出可重定向且不会初始化图形后端。
     */
    void versionQueryKeepsErrorStreamClean() {
        QProcess process;  ///< 查询版本的 CLI 子进程。
        process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE), {QStringLiteral("--version")});
        QVERIFY(process.waitForFinished(10000));
        QCOMPARE(process.exitCode(), 0);
        QVERIFY(process.readAllStandardOutput().contains("EasyKiConverter"));
        QVERIFY(process.readAllStandardError().isEmpty());
    }

    /**
     * @brief 验证实际导出时标准输出和错误流可以分别重定向到文件。
     */
    void conversionRedirectsStandardStreams() {
        QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离缓存、配置及输出文件的目录。
        QVERIFY(temp.isValid());
        const QString cache = temp.path() + QStringLiteral("/cache");  ///< 本次导出使用的缓存目录。
        const QString componentDir = cache + QStringLiteral("/C2994781");  ///< 真实器件缓存目录。
        QVERIFY(QDir().mkpath(componentDir));
        for (const auto& pair : {qMakePair(QStringLiteral("c2994781_api.json"), QStringLiteral("cad_data.json")),
                                 qMakePair(QStringLiteral("c2994781_cache.json"), QStringLiteral("component.json"))}) {
            QVERIFY(QFile::copy(Test::TestPaths::fixturePath(QStringLiteral("easyeda/") + pair.first),
                                componentDir + QLatin1Char('/') + pair.second));
        }
        const QString stdoutPath = temp.path() + QStringLiteral("/stdout.json");  ///< 重定向的标准输出文件。
        const QString stderrPath = temp.path() + QStringLiteral("/stderr.log");  ///< 重定向的标准错误文件。
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();  ///< 子进程隔离环境。
        env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
        env.insert(QStringLiteral("QT_LOGGING_RULES"), QStringLiteral("*.debug=true;*.info=true"));
        env.insert(QStringLiteral("XDG_CONFIG_HOME"), temp.path() + QStringLiteral("/config"));
        env.insert(QStringLiteral("XDG_DATA_HOME"), temp.path() + QStringLiteral("/data"));
        env.insert(QStringLiteral("APPDATA"), temp.path() + QStringLiteral("/config"));
        env.insert(QStringLiteral("LOCALAPPDATA"), temp.path() + QStringLiteral("/data"));
        QProcess process;  ///< 通过文件句柄接收两个输出流的 CLI 进程。
        process.setProcessEnvironment(env);
        process.setStandardOutputFile(stdoutPath);
        process.setStandardErrorFile(stderrPath);
        process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE),
                      {QStringLiteral("convert"),
                       QStringLiteral("component"),
                       QStringLiteral("-c"),
                       QStringLiteral("C2994781"),
                       QStringLiteral("-o"),
                       temp.path() + QStringLiteral("/out"),
                       QStringLiteral("--cache-dir"),
                       cache,
                       QStringLiteral("--offline"),
                       QStringLiteral("--json"),
                       QStringLiteral("--progress"),
                       QStringLiteral("--3d-model"),
                       QStringLiteral("--no-symbol"),
                       QStringLiteral("--no-footprint")});
        QVERIFY(process.waitForFinished(20000));
        QCOMPARE(process.exitCode(), 0);
        QJsonParseError parseError;  ///< 标准输出解析错误。
        const QJsonObject result =
            QJsonDocument::fromJson(Test::TestPaths::readBytes(stdoutPath), &parseError).object();  ///< 标准输出结果。
        QCOMPARE(parseError.error, QJsonParseError::NoError);
        QCOMPARE(result.value(QStringLiteral("status")).toString(), QStringLiteral("success"));
        QVERIFY(Test::TestPaths::readBytes(stderrPath).contains("Progress: "));
    }

#ifdef Q_OS_LINUX
    /**
     * @brief 验证悬空报告链接不能指向尚未生成的库。
     */
    void danglingReportLinkCannotOverwriteSymbolLibrary() {
        QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离缓存和导出目录。
        QVERIFY(temp.isValid());
        const QString cache = temp.path() + QStringLiteral("/cache/C2994781");  ///< 真实器件缓存目录。
        QVERIFY(QDir().mkpath(cache));
        QVERIFY(QFile::copy(Test::TestPaths::fixturePath(QStringLiteral("easyeda/c2994781_api.json")),
                            cache + QStringLiteral("/cad_data.json")));
        QVERIFY(QFile::copy(Test::TestPaths::fixturePath(QStringLiteral("easyeda/c2994781_cache.json")),
                            cache + QStringLiteral("/component.json")));
        const QString report = temp.path() + QStringLiteral("/report.json");  ///< 指向未生成库的悬空链接。
        QCOMPARE(::symlink("out/EasyKiConverter.kicad_sym", QFile::encodeName(report).constData()), 0);
        for (bool dryRun : {false, true}) {
            QProcessEnvironment env = QProcessEnvironment::systemEnvironment();  ///< 子进程隔离环境。
            env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
            env.insert(QStringLiteral("XDG_CONFIG_HOME"), temp.path() + QStringLiteral("/config"));
            env.insert(QStringLiteral("XDG_DATA_HOME"), temp.path() + QStringLiteral("/data"));
            QStringList args = {QStringLiteral("convert"),
                                QStringLiteral("component"),
                                QStringLiteral("-c"),
                                QStringLiteral("C2994781"),
                                QStringLiteral("-o"),
                                temp.path() + QStringLiteral("/out"),
                                QStringLiteral("--cache-dir"),
                                temp.path() + QStringLiteral("/cache"),
                                QStringLiteral("--offline"),
                                QStringLiteral("--json"),
                                QStringLiteral("--json-report"),
                                report};  ///< 离线导出参数。
            if (dryRun)
                args.append(QStringLiteral("--dry-run"));
            QProcess process;  ///< 预期被预检拒绝的导出进程。
            process.setProcessEnvironment(env);
            process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE), args);
            QVERIFY(process.waitForFinished(10000));
            QCOMPARE(process.exitCode(), 2);
            const QJsonObject result =
                QJsonDocument::fromJson(process.readAllStandardOutput()).object();  ///< 预检结果。
            QCOMPARE(result.value(QStringLiteral("reason_code")).toString(), QStringLiteral("preflight_failed"));
            QVERIFY(!QFileInfo::exists(temp.path() + QStringLiteral("/out")));
        }
    }

    /**
     * @brief 验证报告写入时发生竞争仍保留原始导出状态。
     */
    void reportWriteRacePreservesCancelledExportStatus() {
        QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离报告与导出目录。
        QVERIFY(temp.isValid());
        QTcpServer server;  ///< 用于挂起元器件请求的本地服务。
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        const QString report = temp.path() + QStringLiteral("/report.json");  ///< 稍后被其他进程占用的报告路径。
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();  ///< 子进程环境。
        env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
        env.insert(QStringLiteral("XDG_CONFIG_HOME"), temp.path() + QStringLiteral("/config"));
        env.insert(QStringLiteral("XDG_DATA_HOME"), temp.path() + QStringLiteral("/data"));
        env.insert(QStringLiteral("LD_PRELOAD"), QString::fromUtf8(EASYKI_CLI_LOOPBACK_INTERCEPT));
        env.insert(QStringLiteral("EASYKI_TEST_LOOPBACK_PORT"), QString::number(server.serverPort()));
        QProcess process;  ///< 正在等待网络的导出进程。
        process.setProcessEnvironment(env);
        process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE),
                      {QStringLiteral("convert"),
                       QStringLiteral("component"),
                       QStringLiteral("-c"),
                       QStringLiteral("C25804"),
                       QStringLiteral("-o"),
                       temp.path() + QStringLiteral("/out"),
                       QStringLiteral("--cache-dir"),
                       temp.path() + QStringLiteral("/cache"),
                       QStringLiteral("--json"),
                       QStringLiteral("--no-overwrite"),
                       QStringLiteral("--json-report"),
                       report});
        QVERIFY(process.waitForStarted(5000));
        QVERIFY(server.waitForNewConnection(8000));
        QFile competingReport(report);  ///< 模拟预检完成后出现的已有报告。
        QVERIFY(competingReport.open(QIODevice::WriteOnly));
        QCOMPARE(competingReport.write("original"), 8);
        competingReport.close();
        QCOMPARE(::kill(static_cast<pid_t>(process.processId()), SIGINT), 0);
        QVERIFY(process.waitForFinished(10000));
        QCOMPARE(process.exitCode(), 130);
        const QJsonObject result = QJsonDocument::fromJson(process.readAllStandardOutput()).object();  ///< 取消结果。
        QCOMPARE(result.value(QStringLiteral("status")).toString(), QStringLiteral("report_failed"));
        QCOMPARE(result.value(QStringLiteral("export_status")).toString(), QStringLiteral("cancelled"));
        QCOMPARE(result.value(QStringLiteral("report")).toObject().value(QStringLiteral("status")).toString(),
                 QStringLiteral("failed"));
        QCOMPARE(Test::TestPaths::readBytes(report), QByteArray("original"));
    }

    /**
     * @brief 验证网络请求挂起时，CLI 超时与 Ctrl+C 都能有界退出。
     */
    void pendingRequestStopsOnTimeoutAndInterrupt() {
        for (bool timeout : {true, false}) {
            QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离配置和输出的目录。
            QVERIFY(temp.isValid());
            QTcpServer server;  ///< 接受连接但不返回响应的本机服务。
            QVERIFY(server.listen(QHostAddress::LocalHost, 0));
            QProcessEnvironment env = QProcessEnvironment::systemEnvironment();  ///< 禁止真实联网的子进程环境。
            env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
            env.insert(QStringLiteral("XDG_CONFIG_HOME"), temp.path() + QStringLiteral("/config"));
            env.insert(QStringLiteral("XDG_DATA_HOME"), temp.path() + QStringLiteral("/data"));
            env.insert(QStringLiteral("LD_PRELOAD"), QString::fromUtf8(EASYKI_CLI_LOOPBACK_INTERCEPT));
            env.insert(QStringLiteral("EASYKI_TEST_LOOPBACK_PORT"), QString::number(server.serverPort()));
            // 使用真实器件编号启动待取消的请求。
            QStringList args = {QStringLiteral("convert"),
                                QStringLiteral("component"),
                                QStringLiteral("-c"),
                                QStringLiteral("C25804"),
                                QStringLiteral("-o"),
                                temp.path() + QStringLiteral("/out"),
                                QStringLiteral("--cache-dir"),
                                temp.path() + QStringLiteral("/cache"),
                                QStringLiteral("--json")};  ///< 使用真实器件编号的导出命令。
            if (timeout)
                args << QStringLiteral("--timeout") << QStringLiteral("1");
            QProcess process;  ///< 待测试的真实 CLI 子进程。
            process.setProcessEnvironment(env);
            process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE), args);
            QVERIFY(process.waitForStarted(5000));
            QVERIFY(server.waitForNewConnection(8000));
            if (!timeout)
                QCOMPARE(::kill(static_cast<pid_t>(process.processId()), SIGINT), 0);
            if (!process.waitForFinished(10000)) {
                process.kill();
                process.waitForFinished();
                QFAIL("请求未完成时 CLI 未能及时退出");
            }
            QCOMPARE(process.exitCode(), timeout ? 124 : 130);
            QJsonParseError parseError;  ///< 检查标准输出是否为单个 JSON 对象。
            const QJsonObject result =
                QJsonDocument::fromJson(process.readAllStandardOutput(), &parseError).object();  ///< 退出结果。
            QCOMPARE(parseError.error, QJsonParseError::NoError);
            QCOMPARE(result.value(QStringLiteral("status")).toString(),
                     timeout ? QStringLiteral("timeout") : QStringLiteral("cancelled"));
            // 提取尚未完成的器件请求结果。
            const QJsonObject component = result.value(QStringLiteral("components"))
                                              .toObject()
                                              .value(QStringLiteral("C25804"))
                                              .toObject()
                                              .value(QStringLiteral("component_data"))
                                              .toObject();  ///< 未完成的器件请求。
            QCOMPARE(component.value(QStringLiteral("reason_code")).toString(),
                     timeout ? QStringLiteral("timeout") : QStringLiteral("cancelled"));
            QVERIFY(!QFileInfo::exists(temp.path() + QStringLiteral("/out/EasyKiConverter.kicad_sym")));
            QVERIFY(!QFileInfo::exists(temp.path() + QStringLiteral("/out/EasyKiConverter.pretty")));
        }
    }
#endif

    /**
     * @brief 验证批量预加载期间取消能唤醒 CLI 等待循环。
     */
    void cancelledPreloadUnblocksWaiter() {
        ParallelExportService service;  ///< 使用本地缓存回退的导出服务。
        QString error;  ///< 读取真实 BOM 的错误信息。
        // 读取真实 BOM 中的元器件编号。
        const QStringList ids = FileReader::readBomFile(
            Test::TestPaths::fixturePath(QStringLiteral("bom/testbom.xlsx")), error);  ///< 真实 BOM 元器件列表。
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QVERIFY(ids.size() > 8);
        bool cancelled = false;  ///< 服务是否已经发送取消信号。
        connect(&service, &ParallelExportService::cancelled, &service, [&cancelled]() { cancelled = true; });
        QTimer::singleShot(0, &service, [&service]() { service.cancelExport(); });
        CliExportWaiter::waitForPreload(&service, ids);
        QVERIFY(cancelled);
        QCOMPARE(service.getProgress().currentStage, ExportOverallProgress::Stage::Cancelled);
    }

    /**
     * @brief 验证相同真实 BOM 的单件、列表和 BOM 模式返回一致的产物状态。
     */
    void offlineInputModesAgree() {
        QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离缓存、输入与输出的目录。
        QVERIFY(temp.isValid());
        const QString cache = temp.path() + QStringLiteral("/cache");  ///< 离线缓存根目录。
        const QString componentDir = cache + QStringLiteral("/C2994781");  ///< 真实样本缓存目录。
        QVERIFY(QDir().mkpath(componentDir));
        for (const auto& pair : {qMakePair(QStringLiteral("c2994781_api.json"), QStringLiteral("cad_data.json")),
                                 qMakePair(QStringLiteral("c2994781_cache.json"), QStringLiteral("component.json"))}) {
            QVERIFY(QFile::copy(Test::TestPaths::fixturePath(QStringLiteral("easyeda/") + pair.first),
                                componentDir + QLatin1Char('/') + pair.second));
        }
        const QString bom = Test::TestPaths::fixturePath(QStringLiteral("bom/testbom.xlsx"));  ///< 原始真实 BOM。
        QString readError;  ///< 读取 BOM 失败时的诊断。
        const QStringList ids = FileReader::readBomFile(bom, readError);  ///< 从真实 BOM 提取的编号。
        QVERIFY2(readError.isEmpty(), qPrintable(readError));
        QVERIFY(ids.contains(QStringLiteral("C2994781")));
        const QString listPath = temp.path() + QStringLiteral("/components.txt");  ///< 与 BOM 内容对应的列表文件。
        QFile list(listPath);  ///< 写入 BOM 提取结果的文件。
        QVERIFY(list.open(QIODevice::WriteOnly));
        QCOMPARE(list.write(ids.join(QLatin1Char('\n')).toUtf8()),
                 static_cast<qint64>(ids.join(QLatin1Char('\n')).toUtf8().size()));
        list.close();
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();  ///< 进程隔离环境。
        env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
        env.insert(QStringLiteral("XDG_CONFIG_HOME"), temp.path() + QStringLiteral("/config"));
        env.insert(QStringLiteral("XDG_DATA_HOME"), temp.path() + QStringLiteral("/data"));
        const QList<QStringList> inputs = {
            {QStringLiteral("component"), QStringLiteral("-c"), QStringLiteral("C2994781")},
            {QStringLiteral("batch"), QStringLiteral("-i"), listPath},
            {QStringLiteral("bom"), QStringLiteral("-i"), bom}};  ///< 三种输入方式。
        for (int i = 0; i < inputs.size(); ++i) {
            QStringList args = {QStringLiteral("convert")};  ///< 当前模式的命令行参数。
            args += inputs.at(i);
            args << QStringLiteral("-o") << temp.path() + QStringLiteral("/out%1").arg(i)
                 << QStringLiteral("--cache-dir") << cache << QStringLiteral("--offline") << QStringLiteral("--json")
                 << QStringLiteral("--3d-model");
            QProcess process;  ///< 当前输入模式的导出进程。
            process.setProcessEnvironment(env);
            process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE), args);
            QVERIFY(process.waitForFinished(20000));
            QCOMPARE(process.exitCode(), i == 0 ? 0 : 3);
            QJsonParseError error;  ///< JSON 解析错误。
            const QJsonObject result =
                QJsonDocument::fromJson(process.readAllStandardOutput(), &error).object();  ///< 导出结果。
            QCOMPARE(error.error, QJsonParseError::NoError);
            // 选取三种输入方式共用的真实器件。
            const QJsonObject item = result.value(QStringLiteral("components"))
                                         .toObject()
                                         .value(QStringLiteral("C2994781"))
                                         .toObject();  ///< 同一真实器件的产物。
            QCOMPARE(item.value(QStringLiteral("Symbol")).toObject().value(QStringLiteral("status")).toString(),
                     QStringLiteral("success"));
            QCOMPARE(item.value(QStringLiteral("Footprint")).toObject().value(QStringLiteral("status")).toString(),
                     QStringLiteral("success"));
            QCOMPARE(item.value(QStringLiteral("Model3D")).toObject().value(QStringLiteral("reason_code")).toString(),
                     QStringLiteral("no_model_uuid"));
        }
    }

    /**
     * @brief 验证真实数据手册的离线导出和已有文件复用。
     */
    void offlineDatasheetPreservesExistingFile() {
        QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离缓存与输出的目录。
        QVERIFY(temp.isValid());
        const QString cache = temp.path() + QStringLiteral("/cache");  ///< 缓存根目录。
        const QString componentDir = cache + QStringLiteral("/C2994781");  ///< 真实样本缓存目录。
        QVERIFY(QDir().mkpath(componentDir));
        for (const auto& pair :
             {qMakePair(QStringLiteral("c2994781_api.json"), QStringLiteral("cad_data.json")),
              qMakePair(QStringLiteral("c2994781_cache.json"), QStringLiteral("component.json")),
              qMakePair(QStringLiteral("c2994781_datasheet.pdf"), QStringLiteral("datasheet.pdf"))}) {
            QVERIFY(QFile::copy(Test::TestPaths::fixturePath(QStringLiteral("easyeda/") + pair.first),
                                componentDir + QLatin1Char('/') + pair.second));
        }
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();  ///< 子进程的隔离环境。
        env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
        env.insert(QStringLiteral("XDG_CONFIG_HOME"), temp.path() + QStringLiteral("/config"));
        env.insert(QStringLiteral("XDG_DATA_HOME"), temp.path() + QStringLiteral("/data"));
        const QString output = temp.path() + QStringLiteral("/out");  ///< 导出根目录。
        // 使用真实数据手册的离线导出命令参数。
        const QStringList args = {QStringLiteral("convert"),
                                  QStringLiteral("component"),
                                  QStringLiteral("-c"),
                                  QStringLiteral("C2994781"),
                                  QStringLiteral("-o"),
                                  output,
                                  QStringLiteral("--cache-dir"),
                                  cache,
                                  QStringLiteral("--offline"),
                                  QStringLiteral("--json"),
                                  QStringLiteral("--datasheet"),
                                  QStringLiteral("--no-symbol"),
                                  QStringLiteral("--no-footprint"),
                                  QStringLiteral("--no-overwrite")};
        const QString pdfPath = output + QStringLiteral("/EasyKiConverter.datasheet/C2994781.pdf");  ///< 预期输出文件。
        for (int attempt = 0; attempt < 2; ++attempt) {
            QProcess process;  ///< 本次离线导出进程。
            process.setProcessEnvironment(env);
            process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE), args);
            QVERIFY(process.waitForFinished(20000));
            QCOMPARE(process.exitCode(), 0);
            QJsonParseError error;  ///< JSON 解析错误。
            const QJsonObject result =
                QJsonDocument::fromJson(process.readAllStandardOutput(), &error).object();  ///< 导出结果。
            QCOMPARE(error.error, QJsonParseError::NoError);
            // 检查数据手册的状态和最终路径。
            const QJsonObject pdf = result.value(QStringLiteral("components"))
                                        .toObject()
                                        .value(QStringLiteral("C2994781"))
                                        .toObject()
                                        .value(QStringLiteral("Datasheet"))
                                        .toObject();
            QCOMPARE(QDir::fromNativeSeparators(pdf.value(QStringLiteral("path")).toString()), pdfPath);
            QCOMPARE(pdf.value(QStringLiteral("status")).toString(),
                     attempt == 0 ? QStringLiteral("success") : QStringLiteral("reused"));
            QCOMPARE(Test::TestPaths::readBytes(pdfPath),
                     Test::TestPaths::readBytes(
                         Test::TestPaths::fixturePath(QStringLiteral("easyeda/c2994781_datasheet.pdf"))));
        }
    }

    /**
     * @brief 验证真实缓存预览图的路径、部分复用与不覆盖行为。
     */
    void offlinePreviewsPreserveExistingFiles() {
        QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离导出和缓存的目录。
        QVERIFY(temp.isValid());
        const QString cache = temp.path() + QStringLiteral("/cache");  ///< 测试缓存根目录。
        const QString componentDir = cache + QStringLiteral("/C2994781");  ///< 样本元器件缓存目录。
        QVERIFY(QDir().mkpath(componentDir));
        for (const auto& pair : {qMakePair(QStringLiteral("c2994781_api.json"), QStringLiteral("cad_data.json")),
                                 qMakePair(QStringLiteral("c2994781_cache.json"), QStringLiteral("component.json"))}) {
            QVERIFY(QFile::copy(Test::TestPaths::fixturePath(QStringLiteral("easyeda/") + pair.first),
                                componentDir + QLatin1Char('/') + pair.second));
        }
        for (int i = 0; i < 3; ++i) {
            QVERIFY(QFile::copy(Test::TestPaths::fixturePath(QStringLiteral("easyeda/c2994781_preview_%1.jpg").arg(i)),
                                componentDir + QStringLiteral("/preview_%1.jpg").arg(i)));
        }
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();  ///< 子进程的隔离环境。
        env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
        env.insert(QStringLiteral("XDG_CONFIG_HOME"), temp.path() + QStringLiteral("/config"));
        env.insert(QStringLiteral("XDG_DATA_HOME"), temp.path() + QStringLiteral("/data"));
        const QString output = temp.path() + QStringLiteral("/out");  ///< 输出目录。
        // 使用真实缓存进行离线预览图导出的参数。
        const QStringList args = {QStringLiteral("convert"),
                                  QStringLiteral("component"),
                                  QStringLiteral("-c"),
                                  QStringLiteral("C2994781"),
                                  QStringLiteral("-o"),
                                  output,
                                  QStringLiteral("--cache-dir"),
                                  cache,
                                  QStringLiteral("--offline"),
                                  QStringLiteral("--json"),
                                  QStringLiteral("--preview"),
                                  QStringLiteral("--no-symbol"),
                                  QStringLiteral("--no-footprint"),
                                  QStringLiteral("--no-overwrite")};  ///< 导出参数。
        const QString imagePath =
            output + QStringLiteral("/EasyKiConverter.preview/C2994781_preview_1.png");  ///< 首张预览图。
        QByteArray original;  ///< 第一次导出的文件内容。
        for (int attempt = 0; attempt < 3; ++attempt) {
            QProcess process;  ///< 本次离线导出进程。
            process.setProcessEnvironment(env);
            process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE), args);
            QVERIFY(process.waitForFinished(20000));
            QCOMPARE(process.exitCode(), 0);
            QJsonParseError error;  ///< 输出解析错误。
            const QJsonObject result =
                QJsonDocument::fromJson(process.readAllStandardOutput(), &error).object();  ///< 导出结果。
            QCOMPARE(error.error, QJsonParseError::NoError);
            // 当前器件的预览图导出结果。
            const QJsonObject preview = result.value(QStringLiteral("components"))
                                            .toObject()
                                            .value(QStringLiteral("C2994781"))
                                            .toObject()
                                            .value(QStringLiteral("PreviewImages"))
                                            .toObject();  ///< 预览图状态。
            QVERIFY(QFileInfo::exists(imagePath));
            QFile image(imagePath);  ///< 首张预览图文件。
            QVERIFY(image.open(QIODevice::ReadOnly));
            if (attempt == 0) {
                original = image.readAll();
                QCOMPARE(preview.value(QStringLiteral("generated_paths")).toArray().size(), 3);
                QVERIFY(QFile::remove(output + QStringLiteral("/EasyKiConverter.preview/C2994781_preview_2.png")));
            } else if (attempt == 1) {
                QCOMPARE(image.readAll(), original);
                QCOMPARE(preview.value(QStringLiteral("generated_paths")).toArray().size(), 1);
                QCOMPARE(preview.value(QStringLiteral("reused_paths")).toArray().size(), 2);
            } else {
                QCOMPARE(image.readAll(), original);
                QCOMPARE(preview.value(QStringLiteral("status")).toString(), QStringLiteral("reused"));
                QCOMPARE(preview.value(QStringLiteral("generated_paths")).toArray().size(), 0);
                QCOMPARE(preview.value(QStringLiteral("reused_paths")).toArray().size(), 3);
            }
        }
    }

    /**
     * @brief 验证结构化网络诊断分类不受错误文案和语言影响。
     */
    void typedNetworkErrorsIgnoreMessageText() {
        NetworkDiagnostic diagnostic;  ///< 被测试的结构化网络诊断。
        bool retryable = false;  ///< 分类器返回的重试标记。
        diagnostic.errorType = NetworkErrorType::Timeout;
        for (const QString& message : {QStringLiteral("timeout"), QStringLiteral("请求超时"), QStringLiteral("404")}) {
            diagnostic.errorMessage = message;
            QCOMPARE(CliMachine::networkReason(diagnostic, &retryable), QStringLiteral("timeout"));
            QVERIFY(retryable);
        }
        diagnostic.errorType = NetworkErrorType::NotFound;
        QCOMPARE(CliMachine::networkReason(diagnostic, &retryable), QStringLiteral("http_not_found"));
        QVERIFY(!retryable);
        diagnostic.errorType = NetworkErrorType::Other;
        diagnostic.statusCode = 429;
        QCOMPARE(CliMachine::networkReason(diagnostic, &retryable), QStringLiteral("http_rate_limited"));
        QVERIFY(retryable);
        diagnostic.statusCode = 503;
        QCOMPARE(CliMachine::networkReason(diagnostic, &retryable), QStringLiteral("http_server_error"));
        QVERIFY(retryable);
        diagnostic.statusCode = 0;
        diagnostic.errorMessage = QStringLiteral("HTTP 503 timeout");
        QCOMPARE(CliMachine::networkReason(diagnostic, &retryable), QStringLiteral("export_failed"));
        QVERIFY(!retryable);
        diagnostic.wasCanceled = true;
        QCOMPARE(CliMachine::networkReason(diagnostic, &retryable), QStringLiteral("cancelled"));
        QVERIFY(!retryable);
        diagnostic.wasCanceled = false;
        diagnostic.errorType = NetworkErrorType::Offline;
        QCOMPARE(CliMachine::networkReason(diagnostic, &retryable), QStringLiteral("offline_cache_miss"));
        QVERIFY(!retryable);
    }

    /**
     * @brief 验证旧版下载错误中的 404 与超时具有不同的重试策略。
     */
    void downloadErrorsHaveDifferentRetryPolicies() {
        bool retryable = true;  ///< 分类器返回的重试标记。
        QCOMPARE(CliMachine::downloadReason(QStringLiteral("Download failed HTTP 404: Not Found"), &retryable),
                 QStringLiteral("http_not_found"));
        QVERIFY(!retryable);
        QCOMPARE(CliMachine::downloadReason(QStringLiteral("Download failed: timeout"), &retryable),
                 QStringLiteral("timeout"));
        QVERIFY(retryable);
    }

    /**
     * @brief 验证嵌入式模型目标在未指定格式时采用 STEP。
     */
    void embeddedTargetsDefaultToStep() {
        for (const QString& target : {QStringLiteral("altium"),
                                      QStringLiteral("allegro"),
                                      QStringLiteral("librepcb"),
                                      QStringLiteral("horizon")}) {
            std::unique_ptr<CommandLineParser> parser(makeParser({QStringLiteral("easykiconverter"),
                                                                  QStringLiteral("convert"),
                                                                  QStringLiteral("component"),
                                                                  QStringLiteral("-c"),
                                                                  QStringLiteral("C2994781"),
                                                                  QStringLiteral("-o"),
                                                                  QStringLiteral("out"),
                                                                  QStringLiteral("--target-format"),
                                                                  target,
                                                                  QStringLiteral("--3d-model")}));  ///< 目标导出参数。
            QVERIFY(parser->parse());
            QVERIFY(parser->validate());
            CliContext context(*parser);  ///< 使用目标参数创建共享导出配置。
            QCOMPARE(context.createExportOptions().exportModel3DFormat, ExportOptions::MODEL_3D_FORMAT_STEP);
        }
    }

    /**
     * @brief 验证预检拒绝与预期库目录类型冲突的路径。
     */
    void preflightRejectsLibraryPathTypeConflicts() {
        QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离测试目录。
        QVERIFY(temp.isValid());
        const QString output = temp.path() + QStringLiteral("/out");  ///< 已存在的导出目录。
        QVERIFY(QDir().mkpath(output));
        QFile wrongFootprint(output + QStringLiteral("/EasyKiConverter.pretty"));  ///< 与封装目录冲突的普通文件。
        QVERIFY(wrongFootprint.open(QIODevice::WriteOnly));
        wrongFootprint.close();
        for (const QString& option : {QStringLiteral("--dry-run"), QStringLiteral("--no-overwrite")}) {
            QProcess process;  ///< 只执行到预检的转换进程。
            process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE),
                          {QStringLiteral("convert"),
                           QStringLiteral("component"),
                           QStringLiteral("-c"),
                           QStringLiteral("C2994781"),
                           QStringLiteral("-o"),
                           output,
                           QStringLiteral("--json"),
                           option});
            QVERIFY(process.waitForFinished(10000));
            QCOMPARE(process.exitCode(), 2);
            const QJsonObject result =
                QJsonDocument::fromJson(process.readAllStandardOutput()).object();  ///< 预检错误。
            QCOMPARE(result.value(QStringLiteral("reason_code")).toString(), QStringLiteral("preflight_failed"));
            QVERIFY(!QFileInfo::exists(output + QStringLiteral("/EasyKiConverter.kicad_sym")));
        }
    }

    /**
     * @brief 以真实缓存验证 Altium 能力声明、已有库预检、追加和更新拒绝。
     */
    void altiumAppendFromOfflineCache() {
        QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离输出及配置目录。
        QVERIFY(temp.isValid());
        const auto targets = CliMachine::capabilities("test").value("targets").toArray();  ///< 机器可读能力。
        QJsonArray modes;  ///< Altium 允许的写入模式。
        for (const auto& target : targets) {  // 按目标标识匹配。
            if (target.toObject().value("id").toString() == "altium")
                modes = target.toObject().value("write_modes").toArray();
        }
        QCOMPARE(modes, QJsonArray({"overwrite", "append"}));
        const QString output = temp.filePath("out");  ///< 两轮导出共享路径。
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();  ///< 隔离用户配置。
        env.insert("XDG_CONFIG_HOME", temp.filePath("config"));
        env.insert("XDG_DATA_HOME", temp.filePath("data"));
        const QStringList ids = {"C2040", "C2994781"};  ///< 首次创建和追加使用的真实器件。
        for (const QString& id : ids) {  // 使用各自原始缓存文件。
            const QString dir = temp.filePath("cache/" + id);  ///< 元器件缓存目录。
            QVERIFY(QDir().mkpath(dir));
            const QString base = "easyeda/" + id.toLower();  ///< 样本前缀。
            QVERIFY(QFile::copy(Test::TestPaths::fixturePath(base + "_api.json"), dir + "/cad_data.json"));
            QVERIFY(QFile::copy(Test::TestPaths::fixturePath(base + "_cache.json"), dir + "/component.json"));
            QStringList args = {"convert",
                                "component",
                                "-c",
                                id,
                                "-o",
                                output,
                                "--target-format",
                                "altium",
                                "--offline",
                                "--json",
                                "--cache-dir",
                                temp.filePath("cache")};  ///< 实际命令行。
            QProcess process;  ///< 离线 CLI 子进程。
            process.setProcessEnvironment(env);
            const auto run = [&](const QStringList& flags, int expected) {  // 检查附加选项和预期退出码。
                process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE), args + flags);
                QVERIFY(process.waitForFinished(20000));
                QCOMPARE(process.exitStatus(), QProcess::NormalExit);
                QCOMPARE(process.exitCode(), expected);
            };
            if (id == ids.last()) {
                run({"--update-mode"}, 2);
                args << "--no-overwrite";
                run({"--dry-run"}, 0);
            }
            run({}, 0);
            AltiumSchLibReader sch;  ///< 回读符号库。
            AltiumPcbLibReader pcb;  ///< 回读封装库。
            QVERIFY(sch.open(output + "/EasyKiConverter.SchLib"));
            QVERIFY(pcb.open(output + "/EasyKiConverter.PcbLib"));
            QCOMPARE(sch.components().size(), ids.indexOf(id) + 1);
            QCOMPARE(pcb.components().size(), ids.indexOf(id) + 1);
        }
    }

    /**
     * @brief 验证成功导出仍保留器件级和阶段级的非致命诊断。
     */
    void successfulExportReportsItemAndStageDiagnostics() {
        QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离导出和缓存的目录。
        QVERIFY(temp.isValid());
        const QString cache = temp.path() + QStringLiteral("/cache/C2040");  ///< 真实器件缓存目录。
        QVERIFY(QDir().mkpath(cache));
        QVERIFY(QFile::copy(Test::TestPaths::fixturePath(QStringLiteral("easyeda/c2040_api.json")),
                            cache + QStringLiteral("/cad_data.json")));
        QVERIFY(QFile::copy(Test::TestPaths::fixturePath(QStringLiteral("easyeda/c2040_cache.json")),
                            cache + QStringLiteral("/component.json")));
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();  ///< 子进程隔离环境。
        env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
        env.insert(QStringLiteral("XDG_CONFIG_HOME"), temp.path() + QStringLiteral("/config"));
        env.insert(QStringLiteral("XDG_DATA_HOME"), temp.path() + QStringLiteral("/data"));
        QProcess process;  ///< 含非致命告警的导出进程。
        process.setProcessEnvironment(env);
        process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE),
                      {QStringLiteral("convert"),
                       QStringLiteral("component"),
                       QStringLiteral("-c"),
                       QStringLiteral("C2040"),
                       QStringLiteral("-o"),
                       temp.path() + QStringLiteral("/out"),
                       QStringLiteral("--cache-dir"),
                       temp.path() + QStringLiteral("/cache"),
                       QStringLiteral("--offline"),
                       QStringLiteral("--json"),
                       QStringLiteral("--target-format"),
                       QStringLiteral("altium")});
        QVERIFY(process.waitForFinished(20000));
        QCOMPARE(process.exitCode(), 0);
        const QJsonObject result = QJsonDocument::fromJson(process.readAllStandardOutput()).object();  ///< 结果对象。
        QCOMPARE(result.value(QStringLiteral("status")).toString(), QStringLiteral("success"));
        const QJsonObject footprint = result.value(QStringLiteral("components"))
                                          .toObject()
                                          .value(QStringLiteral("C2040"))
                                          .toObject()
                                          .value(QStringLiteral("Footprint"))
                                          .toObject();  ///< 封装的逐器件结果。
        QVERIFY(!footprint.value(QStringLiteral("diagnostics")).toArray().isEmpty());
        QVERIFY(!result.value(QStringLiteral("stage_diagnostics"))
                     .toObject()
                     .value(QStringLiteral("Footprint"))
                     .toArray()
                     .isEmpty());
    }

    /**
     * @brief 验证机器预检不产生配置、缓存或导出文件。
     */
    void machinePreflightHasNoSideEffects() {
        QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离测试的目录。
        QVERIFY(temp.isValid());
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();  ///< 子进程环境。
        env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
        env.insert(QStringLiteral("XDG_CONFIG_HOME"), temp.path() + QStringLiteral("/config"));
        env.insert(QStringLiteral("XDG_DATA_HOME"), temp.path() + QStringLiteral("/data"));
        const QString output = temp.path() + QStringLiteral("/output");  ///< 尚不存在的输出路径。
        const QList<QStringList> cases = {{QStringLiteral("capabilities"), QStringLiteral("--json")},
                                          {QStringLiteral("convert"),
                                           QStringLiteral("component"),
                                           QStringLiteral("-c"),
                                           QStringLiteral("C2994781"),
                                           QStringLiteral("-o"),
                                           output,
                                           QStringLiteral("--dry-run"),
                                           QStringLiteral("--json")}};  ///< 查询命令。
        for (const QStringList& args : cases) {
            QProcess process;  ///< 待验证的 CLI 进程。
            process.setProcessEnvironment(env);
            QStringList actualArgs = args;  ///< 符合各命令契约的实际参数。
            if (args.first() != QStringLiteral("capabilities"))
                actualArgs += QStringList{QStringLiteral("--log-level"),
                                          QStringLiteral("debug"),
                                          QStringLiteral("--log-file"),
                                          temp.path() + QStringLiteral("/readonly.log")};
            process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE), actualArgs);
            QVERIFY(process.waitForFinished(10000));
            QCOMPARE(process.exitCode(), 0);
            QJsonParseError error;  ///< JSON 解析错误。
            const QJsonDocument result =
                QJsonDocument::fromJson(process.readAllStandardOutput(), &error);  ///< 查询结果。
            QCOMPARE(error.error, QJsonParseError::NoError);
            QVERIFY(result.isObject());
            QCOMPARE(result.object().value(QStringLiteral("schema_version")).toInt(), 1);
        }
        QVERIFY(!QFileInfo::exists(output));
        QVERIFY(!QFileInfo::exists(temp.path() + QStringLiteral("/config")));
        QVERIFY(!QFileInfo::exists(temp.path() + QStringLiteral("/data")));
        QVERIFY(!QFileInfo::exists(temp.path() + QStringLiteral("/readonly.log")));
    }

    /**
     * @brief 验证整库目标的重试计划不会指示原地覆盖。
     */
    void retryPlanKeepsWholeLibrarySafe() {
        QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离报告和输出路径。
        QVERIFY(temp.isValid());
        const QString reportPath = temp.path() + QStringLiteral("/report.json");  ///< 导出结果报告路径。
        const QString output = temp.path() + QStringLiteral("/existing.lbr");  ///< 先前成功的库文件。
        QFile library(output);  ///< 用于验证只读计划不会修改产物。
        QVERIFY(library.open(QIODevice::WriteOnly));
        QCOMPARE(library.write("existing"), 8);
        library.close();
        QJsonObject report{
            {QStringLiteral("schema_version"), 1},
            {QStringLiteral("status"), QStringLiteral("partial_failure")},
            {QStringLiteral("target"), QStringLiteral("eagle")},
            {QStringLiteral("write_mode"), QStringLiteral("overwrite")},
            {QStringLiteral("output_dir"), temp.path()},
            {QStringLiteral("components"),
             QJsonObject{{QStringLiteral("C2040"),
                          QJsonObject{{QStringLiteral("Symbol"),
                                       QJsonObject{{QStringLiteral("status"), QStringLiteral("success")},
                                                   {QStringLiteral("path"), output},
                                                   {QStringLiteral("generated_paths"),
                                                    QJsonArray{output, output + QStringLiteral(".aux")}},
                                                   {QStringLiteral("reason_code"), QString()},
                                                   {QStringLiteral("retryable"), false}}},
                                      {QStringLiteral("Model3D"),
                                       QJsonObject{{QStringLiteral("status"), QStringLiteral("failed")},
                                                   {QStringLiteral("reason_code"), QStringLiteral("timeout")},
                                                   {QStringLiteral("retryable"), true}}}}}}}};  ///< 模拟导出结果。
        QJsonObject components = report.value(QStringLiteral("components")).toObject();  ///< 可追加的器件结果。
        components.insert(QStringLiteral("C25804"),
                          QJsonObject{{QStringLiteral("Model3D"),
                                       QJsonObject{{QStringLiteral("status"), QStringLiteral("skipped")},
                                                   {QStringLiteral("reason_code"), QStringLiteral("no_model_uuid")},
                                                   {QStringLiteral("retryable"), false}}},
                                      {QStringLiteral("Datasheet"),
                                       QJsonObject{{QStringLiteral("status"), QStringLiteral("failed")},
                                                   {QStringLiteral("reason_code"), QStringLiteral("http_not_found")},
                                                   {QStringLiteral("retryable"), true}}},
                                      {QStringLiteral("PreviewImages"),
                                       QJsonObject{{QStringLiteral("status"), QStringLiteral("failed")},
                                                   {QStringLiteral("reason_code"), QStringLiteral("unclassified")},
                                                   {QStringLiteral("retryable"), true}}}});
        report.insert(QStringLiteral("components"), components);
        QFile file(reportPath);  ///< 输入报告文件。
        QVERIFY(file.open(QIODevice::WriteOnly));
        QVERIFY(file.write(QJsonDocument(report).toJson()) > 0);
        file.close();
        QProcess process;  ///< 只读重试计划进程。
        process.start(
            QString::fromUtf8(EASYKI_CLI_EXECUTABLE),
            {QStringLiteral("retry-plan"), QStringLiteral("--from-report"), reportPath, QStringLiteral("--json")});
        QVERIFY(process.waitForFinished(10000));
        QCOMPARE(process.exitCode(), 0);
        const QJsonObject result = QJsonDocument::fromJson(process.readAllStandardOutput()).object();  ///< 计划结果。
        QCOMPARE(result.value(QStringLiteral("strategy")).toString(), QStringLiteral("new_directory"));
        QCOMPARE(result.value(QStringLiteral("in_place_strategy")).toString(), QStringLiteral("full_rebuild_required"));
        QVERIFY(!result.value(QStringLiteral("in_place_safe")).toBool());
        QCOMPARE(result.value(QStringLiteral("retry_items")).toArray().size(), 1);
        QCOMPARE(result.value(QStringLiteral("existing_outputs")).toArray().size(), 1);
        QCOMPARE(result.value(QStringLiteral("existing_outputs"))
                     .toArray()
                     .first()
                     .toObject()
                     .value(QStringLiteral("generated_paths"))
                     .toArray()
                     .size(),
                 2);
        QCOMPARE(result.value(QStringLiteral("skipped_count")).toInt(), 1);
        QCOMPARE(result.value(QStringLiteral("non_retryable_failure_count")).toInt(), 2);
        QCOMPARE(result.value(QStringLiteral("replacement_scope")).toString(), QStringLiteral("unknown"));
        QCOMPARE(Test::TestPaths::readBytes(output), QByteArray("existing"));
    }

    /**
     * @brief 验证 BOM 编号列保留无效和重复单元格来源。
     */
    void bomReportsInvalidAndDuplicateCells() {
        QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离 BOM 和输出的目录。
        QVERIFY(temp.isValid());
        const QString input = temp.path() + QStringLiteral("/bom.csv");  ///< 待解析的 BOM 文件。
        QFile file(input);  ///< BOM 文件句柄。
        QVERIFY(file.open(QIODevice::WriteOnly));
        QVERIFY(file.write("Reference,LCSC Part Number,Value\nU1,C2994781,MCU\nU2,wrong,IC\nU3,c2994781,R\n") > 0);
        file.close();
        for (bool strict : {false, true}) {
            QStringList args = {QStringLiteral("convert"),
                                QStringLiteral("bom"),
                                QStringLiteral("-i"),
                                input,
                                QStringLiteral("-o"),
                                temp.path() + QStringLiteral("/out"),
                                QStringLiteral("--json"),
                                QStringLiteral("--dry-run")};  ///< 预检参数。
            if (strict)
                args.append(QStringLiteral("--strict-input"));
            QProcess process;  ///< BOM 预检进程。
            process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE), args);
            QVERIFY(process.waitForFinished(10000));
            QCOMPARE(process.exitCode(), strict ? 2 : 0);
            const QJsonObject result =
                QJsonDocument::fromJson(process.readAllStandardOutput()).object();  ///< 预检结果。
            const QJsonObject diagnostics =
                result.value(QStringLiteral("input_diagnostics")).toObject();  ///< 输入诊断。
            QCOMPARE(diagnostics.value(QStringLiteral("received_count")).toInt(), 3);
            QCOMPARE(diagnostics.value(QStringLiteral("accepted_count")).toInt(), 1);
            QCOMPARE(diagnostics.value(QStringLiteral("invalid_count")).toInt(), 1);
            QCOMPARE(diagnostics.value(QStringLiteral("duplicate_count")).toInt(), 1);
            QCOMPARE(diagnostics.value(QStringLiteral("invalid"))
                         .toArray()
                         .first()
                         .toObject()
                         .value(QStringLiteral("row"))
                         .toInt(),
                     3);
            QVERIFY(!QFileInfo::exists(temp.path() + QStringLiteral("/out")));
        }
    }

    /**
     * @brief 验证标准输入的诊断、去重和严格模式。
     */
    void batchStdinReportsInputAndSupportsStrictMode() {
        QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离测试目录。
        QVERIFY(temp.isValid());
        const QString cache = temp.path() + QStringLiteral("/cache/C2994781");  ///< 真实器件缓存目录。
        QVERIFY(QDir().mkpath(cache));
        QVERIFY(QFile::copy(Test::TestPaths::fixturePath(QStringLiteral("easyeda/c2994781_api.json")),
                            cache + QStringLiteral("/cad_data.json")));
        QVERIFY(QFile::copy(Test::TestPaths::fixturePath(QStringLiteral("easyeda/c2994781_cache.json")),
                            cache + QStringLiteral("/component.json")));
        for (int mode = 0; mode < 3; ++mode) {
            QProcessEnvironment env = QProcessEnvironment::systemEnvironment();  ///< 隔离子进程环境。
            env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
            env.insert(QStringLiteral("XDG_CONFIG_HOME"), temp.path() + QStringLiteral("/config"));
            env.insert(QStringLiteral("XDG_DATA_HOME"), temp.path() + QStringLiteral("/data"));
            QStringList args = {QStringLiteral("convert"),
                                QStringLiteral("batch"),
                                QStringLiteral("-i"),
                                QStringLiteral("-"),
                                QStringLiteral("-o"),
                                temp.path() + QStringLiteral("/out"),
                                QStringLiteral("--cache-dir"),
                                temp.path() + QStringLiteral("/cache"),
                                QStringLiteral("--offline"),
                                QStringLiteral("--json")};  ///< CLI 参数。
            if (mode == 0)
                args.append(QStringLiteral("--dry-run"));
            if (mode == 1)
                args.append(QStringLiteral("--strict-input"));
            QProcess process;  ///< 接收标准输入的子进程。
            process.setProcessEnvironment(env);
            process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE), args);
            QVERIFY(process.waitForStarted(5000));
            QCOMPARE(process.write("C2994781\r\nwrong\r\nc2994781\r\n"), 27);
            process.closeWriteChannel();
            QVERIFY(process.waitForFinished(20000));
            QCOMPARE(process.exitCode(), mode == 1 ? 2 : 0);
            const QJsonObject result =
                QJsonDocument::fromJson(process.readAllStandardOutput()).object();  ///< 机器结果。
            const QJsonObject input = result.value(QStringLiteral("input_diagnostics")).toObject();  ///< 输入诊断。
            QCOMPARE(input.value(QStringLiteral("received_count")).toInt(), 3);
            QCOMPARE(input.value(QStringLiteral("accepted_count")).toInt(), 1);
            QCOMPARE(input.value(QStringLiteral("invalid_count")).toInt(), 1);
            QCOMPARE(input.value(QStringLiteral("duplicate_count")).toInt(), 1);
            if (mode != 2)
                QVERIFY(!QFileInfo::exists(temp.path() + QStringLiteral("/out")));
        }
    }

    /**
     * @brief 验证批量文件与标准输入生成一致的输入诊断。
     */
    void batchFileAndStdinProduceSameInputPlan() {
        QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离输入和输出目录。
        QVERIFY(temp.isValid());
        const QByteArray input("C2994781\r\nwrong\r\nc2994781\r\nC25804\r\n");  ///< 待比较的批量记录。
        const QString inputPath = temp.path() + QStringLiteral("/ids.txt");  ///< 列表文件路径。
        QFile inputFile(inputPath);  ///< 待写入的列表文件。
        QVERIFY(inputFile.open(QIODevice::WriteOnly));
        QCOMPARE(inputFile.write(input), input.size());
        inputFile.close();
        QJsonObject expected;  ///< 文件模式产生的输入统计。
        for (bool piped : {false, true}) {
            QProcess process;  ///< 文件或管道预检进程。
            process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE),
                          {QStringLiteral("convert"),
                           QStringLiteral("batch"),
                           QStringLiteral("-i"),
                           piped ? QStringLiteral("-") : inputPath,
                           QStringLiteral("-o"),
                           temp.path() + QStringLiteral("/out"),
                           QStringLiteral("--dry-run"),
                           QStringLiteral("--json")});
            QVERIFY(process.waitForStarted(5000));
            if (piped) {
                QCOMPARE(process.write(input), input.size());
                process.closeWriteChannel();
            }
            QVERIFY(process.waitForFinished(10000));
            QCOMPARE(process.exitCode(), 0);
            const QJsonObject result =
                QJsonDocument::fromJson(process.readAllStandardOutput()).object();  ///< 预检计划。
            const QJsonObject diagnostics =
                result.value(QStringLiteral("input_diagnostics")).toObject();  ///< 输入诊断。
            if (piped)
                QCOMPARE(diagnostics, expected);
            else
                expected = diagnostics;
            QCOMPARE(result.value(QStringLiteral("component_ids")).toArray().size(), 2);
            QVERIFY(!QFileInfo::exists(temp.path() + QStringLiteral("/out")));
        }
    }

    /**
     * @brief 验证文件与标准输入导出的器件状态一致。
     */
    void batchFileAndStdinProduceSameExportResults() {
        QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离输入、缓存和导出目录。
        QVERIFY(temp.isValid());
        const QByteArray input("C2994781\r\nwrong\r\nc2994781\r\n");  ///< 待比较的输入记录。
        const QString inputPath = temp.path() + QStringLiteral("/ids.txt");  ///< 批量列表文件。
        QFile inputFile(inputPath);  ///< 列表文件句柄。
        QVERIFY(inputFile.open(QIODevice::WriteOnly));
        QCOMPARE(inputFile.write(input), input.size());
        inputFile.close();
        const QString cache = temp.path() + QStringLiteral("/cache/C2994781");  ///< 真实器件缓存目录。
        QVERIFY(QDir().mkpath(cache));
        QVERIFY(QFile::copy(Test::TestPaths::fixturePath(QStringLiteral("easyeda/c2994781_api.json")),
                            cache + QStringLiteral("/cad_data.json")));
        QVERIFY(QFile::copy(Test::TestPaths::fixturePath(QStringLiteral("easyeda/c2994781_cache.json")),
                            cache + QStringLiteral("/component.json")));
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();  ///< 隔离子进程配置。
        env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
        env.insert(QStringLiteral("XDG_CONFIG_HOME"), temp.path() + QStringLiteral("/config"));
        env.insert(QStringLiteral("XDG_DATA_HOME"), temp.path() + QStringLiteral("/data"));
        QJsonObject expected;  ///< 文件模式的输入统计。
        for (bool piped : {false, true}) {
            QProcess process;  ///< 文件或管道导出进程。
            process.setProcessEnvironment(env);
            const QString output =
                temp.path() + (piped ? QStringLiteral("/pipe") : QStringLiteral("/file"));  ///< 输出目录。
            process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE),
                          {QStringLiteral("convert"),
                           QStringLiteral("batch"),
                           QStringLiteral("-i"),
                           piped ? QStringLiteral("-") : inputPath,
                           QStringLiteral("-o"),
                           output,
                           QStringLiteral("--cache-dir"),
                           temp.path() + QStringLiteral("/cache"),
                           QStringLiteral("--offline"),
                           QStringLiteral("--3d-model"),
                           QStringLiteral("--json")});
            QVERIFY(process.waitForStarted(5000));
            if (piped) {
                QCOMPARE(process.write(input), input.size());
                process.closeWriteChannel();
            }
            QVERIFY(process.waitForFinished(20000));
            QCOMPARE(process.exitCode(), 0);
            const QJsonObject result =
                QJsonDocument::fromJson(process.readAllStandardOutput()).object();  ///< 导出结果。
            const QJsonObject diagnostics =
                result.value(QStringLiteral("input_diagnostics")).toObject();  ///< 输入统计。
            if (piped)
                QCOMPARE(diagnostics, expected);
            else
                expected = diagnostics;
            const QJsonObject component = result.value(QStringLiteral("components"))
                                              .toObject()
                                              .value(QStringLiteral("C2994781"))
                                              .toObject();  ///< 器件结果。
            QCOMPARE(component.value(QStringLiteral("Symbol")).toObject().value(QStringLiteral("status")).toString(),
                     QStringLiteral("success"));
            QCOMPARE(
                component.value(QStringLiteral("Model3D")).toObject().value(QStringLiteral("reason_code")).toString(),
                QStringLiteral("no_model_uuid"));
        }
    }

    /**
     * @brief 验证管道预检、离线部分导出和只读重试计划。
     */
    void pipedBatchOfflineWorkflowAndRetryPlan() {
        QTemporaryDir temp(canonicalTempTemplate());  ///< 验收隔离目录。
        QVERIFY(temp.isValid());
        const QString cache = temp.path() + QStringLiteral("/cache/C2994781");  ///< 真实器件缓存。
        QVERIFY(QDir().mkpath(cache));
        QVERIFY(QFile::copy(Test::TestPaths::fixturePath(QStringLiteral("easyeda/c2994781_api.json")),
                            cache + QStringLiteral("/cad_data.json")));
        QVERIFY(QFile::copy(Test::TestPaths::fixturePath(QStringLiteral("easyeda/c2994781_cache.json")),
                            cache + QStringLiteral("/component.json")));
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();  ///< 验收子进程环境。
        env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
        env.insert(QStringLiteral("XDG_CONFIG_HOME"), temp.path() + QStringLiteral("/config"));
        env.insert(QStringLiteral("XDG_DATA_HOME"), temp.path() + QStringLiteral("/data"));
        const QByteArray input("C2994781\r\nwrong\r\nc2994781\r\nC25804\r\n");  ///< 混合输入记录。
        QJsonObject exportResult;  ///< 实际导出的 JSON 结果。
        for (bool dryRun : {true, false}) {
            QStringList args = {QStringLiteral("convert"),
                                QStringLiteral("batch"),
                                QStringLiteral("-i"),
                                QStringLiteral("-"),
                                QStringLiteral("-o"),
                                temp.path() + QStringLiteral("/out"),
                                QStringLiteral("--cache-dir"),
                                temp.path() + QStringLiteral("/cache"),
                                QStringLiteral("--offline"),
                                QStringLiteral("--3d-model"),
                                QStringLiteral("--json")};  ///< 验收参数。
            if (dryRun)
                args.append(QStringLiteral("--dry-run"));
            QProcess process;  ///< 接收管道输入的 CLI 进程。
            process.setProcessEnvironment(env);
            process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE), args);
            QVERIFY(process.waitForStarted(5000));
            QCOMPARE(process.write(input), input.size());
            process.closeWriteChannel();
            QVERIFY(process.waitForFinished(20000));
            QCOMPARE(process.exitCode(), dryRun ? 0 : 3);
            QJsonParseError parseError;  ///< 标准输出解析状态。
            const QJsonObject result =
                QJsonDocument::fromJson(process.readAllStandardOutput(), &parseError).object();  ///< 结果。
            QCOMPARE(parseError.error, QJsonParseError::NoError);
            const QJsonObject diagnostics =
                result.value(QStringLiteral("input_diagnostics")).toObject();  ///< 输入统计。
            QCOMPARE(diagnostics.value(QStringLiteral("accepted_count")).toInt(), 2);
            QCOMPARE(diagnostics.value(QStringLiteral("invalid_count")).toInt(), 1);
            QCOMPARE(diagnostics.value(QStringLiteral("duplicate_count")).toInt(), 1);
            if (dryRun)
                QVERIFY(!QFileInfo::exists(temp.path() + QStringLiteral("/out")));
            else
                exportResult = result;
        }
        QCOMPARE(exportResult.value(QStringLiteral("status")).toString(), QStringLiteral("partial_failure"));
        QJsonObject components = exportResult.value(QStringLiteral("components")).toObject();  ///< 实际器件结果。
        const QJsonObject first = components.value(QStringLiteral("C2994781")).toObject();  ///< 无模型器件结果。
        QCOMPARE(first.value(QStringLiteral("Model3D")).toObject().value(QStringLiteral("reason_code")).toString(),
                 QStringLiteral("no_model_uuid"));
        const QString symbolPath = first.value(QStringLiteral("Symbol"))
                                       .toObject()
                                       .value(QStringLiteral("path"))
                                       .toString();  ///< 已生成的符号库。
        QVERIFY(QFileInfo::exists(symbolPath));
        const QByteArray before = Test::TestPaths::readBytes(symbolPath);  ///< 计划前符号库内容。
        QMap<QString, QByteArray> outputSnapshot;  ///< 重试计划前所有产物的内容。
        QDirIterator beforeIterator(temp.path() + QStringLiteral("/out"),
                                    QDir::Files,
                                    QDirIterator::Subdirectories);  ///< 计划前产物遍历器。
        while (beforeIterator.hasNext()) {
            const QString filePath = beforeIterator.next();  ///< 当前产物路径。
            outputSnapshot.insert(filePath, Test::TestPaths::readBytes(filePath));
        }
        // 将离线缺失替换为模拟的临时网络错误，以离线验证计划筛选。
        QJsonObject failed = components.value(QStringLiteral("C25804")).toObject();  ///< 缺少缓存的器件结果。
        QJsonObject fetch = failed.value(QStringLiteral("component_data")).toObject();  ///< 获取失败详情。
        fetch.insert(QStringLiteral("network_reason_code"), QStringLiteral("http_server_error"));
        fetch.insert(QStringLiteral("retryable"), true);
        failed.insert(QStringLiteral("component_data"), fetch);
        components.insert(QStringLiteral("C25804"), failed);
        exportResult.insert(QStringLiteral("components"), components);
        const QString report = temp.path() + QStringLiteral("/report.json");  ///< 模拟临时失败的报告。
        QFile reportFile(report);  ///< 输入报告文件。
        QVERIFY(reportFile.open(QIODevice::WriteOnly));
        QVERIFY(reportFile.write(QJsonDocument(exportResult).toJson()) > 0);
        reportFile.close();
        QProcess planner;  ///< 只读重试计划进程。
        planner.setProcessEnvironment(env);
        planner.start(
            QString::fromUtf8(EASYKI_CLI_EXECUTABLE),
            {QStringLiteral("retry-plan"), QStringLiteral("--from-report"), report, QStringLiteral("--json")});
        QVERIFY(planner.waitForFinished(10000));
        QCOMPARE(planner.exitCode(), 0);
        const QJsonObject plan = QJsonDocument::fromJson(planner.readAllStandardOutput()).object();  ///< 重试计划。
        QCOMPARE(plan.value(QStringLiteral("retry_items")).toArray().size(), 1);
        QCOMPARE(plan.value(QStringLiteral("retry_items"))
                     .toArray()
                     .first()
                     .toObject()
                     .value(QStringLiteral("component_id"))
                     .toString(),
                 QStringLiteral("C25804"));
        QVERIFY(!plan.value(QStringLiteral("in_place_safe")).toBool());
        QCOMPARE(Test::TestPaths::readBytes(symbolPath), before);
        QMap<QString, QByteArray> afterSnapshot;  ///< 重试计划后所有产物的内容。
        QDirIterator afterIterator(temp.path() + QStringLiteral("/out"),
                                   QDir::Files,
                                   QDirIterator::Subdirectories);  ///< 计划后产物遍历器。
        while (afterIterator.hasNext()) {
            const QString filePath = afterIterator.next();  ///< 当前产物路径。
            afterSnapshot.insert(filePath, Test::TestPaths::readBytes(filePath));
        }
        QCOMPARE(afterSnapshot, outputSnapshot);
    }

    /**
     * @brief 验证真实无模型样本离线导出及必需模型的失败结果。
     */
    void offlineMissingModelResult() {
        QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离缓存与输出的目录。
        QVERIFY(temp.isValid());
        const QString cache = temp.path() + QStringLiteral("/cache");  ///< 缓存根目录。
        QVERIFY(QDir().mkpath(cache + QStringLiteral("/C2994781")));
        QVERIFY(QFile::copy(Test::TestPaths::fixturePath(QStringLiteral("easyeda/c2994781_api.json")),
                            cache + QStringLiteral("/C2994781/cad_data.json")));
        QVERIFY(QFile::copy(Test::TestPaths::fixturePath(QStringLiteral("easyeda/c2994781_cache.json")),
                            cache + QStringLiteral("/C2994781/component.json")));
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();  ///< 子进程环境。
        env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
        env.insert(QStringLiteral("XDG_CONFIG_HOME"), temp.path() + QStringLiteral("/config"));
        env.insert(QStringLiteral("XDG_DATA_HOME"), temp.path() + QStringLiteral("/data"));
        for (bool required : {false, true}) {
            // 当前是否要求三维模型的完整命令参数。
            QStringList args = {QStringLiteral("convert"),
                                QStringLiteral("component"),
                                QStringLiteral("-c"),
                                QStringLiteral("C2994781"),
                                QStringLiteral("-o"),
                                temp.path() + QStringLiteral("/out"),
                                QStringLiteral("--cache-dir"),
                                cache,
                                QStringLiteral("--offline"),
                                QStringLiteral("--json"),
                                QStringLiteral("--3d-model"),
                                QStringLiteral("--no-symbol"),
                                QStringLiteral("--no-footprint")};  ///< 导出参数。
            if (required)
                args << QStringLiteral("--require") << QStringLiteral("3d");
            QProcess process;  ///< 被测导出进程。
            process.setProcessEnvironment(env);
            process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE), args);
            QVERIFY(process.waitForFinished(20000));
            QCOMPARE(process.exitCode(), required ? 4 : 0);
            QJsonParseError error;  ///< JSON 解析错误。
            const QJsonObject result =
                QJsonDocument::fromJson(process.readAllStandardOutput(), &error).object();  ///< 结果对象。
            QCOMPARE(error.error, QJsonParseError::NoError);
            // 当前元器件的三维模型导出结果。
            const QJsonObject model = result.value(QStringLiteral("components"))
                                          .toObject()
                                          .value(QStringLiteral("C2994781"))
                                          .toObject()
                                          .value(QStringLiteral("Model3D"))
                                          .toObject();  ///< 三维模型结果。
            QCOMPARE(model.value(QStringLiteral("status")).toString(), QStringLiteral("skipped"));
            QCOMPARE(model.value(QStringLiteral("reason_code")).toString(), QStringLiteral("no_model_uuid"));
            QVERIFY(!model.value(QStringLiteral("retryable")).toBool());
            QCOMPARE(result.value(QStringLiteral("success_count")).toInt(), required ? 0 : 1);
            QCOMPARE(result.value(QStringLiteral("failed_count")).toInt(), required ? 1 : 0);
        }
    }

    /**
     * @brief 验证单个器件缺少必需模型但成功导出符号时返回部分失败。
     */
    void singleComponentWithMissingRequiredModelIsPartial() {
        QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离缓存与导出目录。
        QVERIFY(temp.isValid());
        const QString cache = temp.path() + QStringLiteral("/cache/C2994781");  ///< 真实器件缓存。
        QVERIFY(QDir().mkpath(cache));
        QVERIFY(QFile::copy(Test::TestPaths::fixturePath(QStringLiteral("easyeda/c2994781_api.json")),
                            cache + QStringLiteral("/cad_data.json")));
        QVERIFY(QFile::copy(Test::TestPaths::fixturePath(QStringLiteral("easyeda/c2994781_cache.json")),
                            cache + QStringLiteral("/component.json")));
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();  ///< 隔离的进程环境。
        env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
        env.insert(QStringLiteral("XDG_CONFIG_HOME"), temp.path() + QStringLiteral("/config"));
        env.insert(QStringLiteral("XDG_DATA_HOME"), temp.path() + QStringLiteral("/data"));
        QProcess process;  ///< 包含部分成功产物的导出进程。
        process.setProcessEnvironment(env);
        process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE),
                      {QStringLiteral("convert"),
                       QStringLiteral("component"),
                       QStringLiteral("-c"),
                       QStringLiteral("C2994781"),
                       QStringLiteral("-o"),
                       temp.path() + QStringLiteral("/out"),
                       QStringLiteral("--cache-dir"),
                       temp.path() + QStringLiteral("/cache"),
                       QStringLiteral("--offline"),
                       QStringLiteral("--json"),
                       QStringLiteral("--3d-model"),
                       QStringLiteral("--require"),
                       QStringLiteral("3d")});
        QVERIFY(process.waitForFinished(20000));
        QCOMPARE(process.exitCode(), 3);
        const QJsonObject result = QJsonDocument::fromJson(process.readAllStandardOutput()).object();  ///< 导出结果。
        QCOMPARE(result.value(QStringLiteral("status")).toString(), QStringLiteral("partial_failure"));
        QCOMPARE(result.value(QStringLiteral("success_count")).toInt(), 0);
        QCOMPARE(result.value(QStringLiteral("failed_count")).toInt(), 1);
        const QJsonObject item = result.value(QStringLiteral("components"))
                                     .toObject()
                                     .value(QStringLiteral("C2994781"))
                                     .toObject();  ///< 当前器件产物。
        const QJsonObject symbol = item.value(QStringLiteral("Symbol")).toObject();  ///< 已生成的符号库。
        QCOMPARE(symbol.value(QStringLiteral("status")).toString(), QStringLiteral("success"));
        QVERIFY(QFileInfo::exists(symbol.value(QStringLiteral("path")).toString()));
        QCOMPARE(item.value(QStringLiteral("Model3D")).toObject().value(QStringLiteral("reason_code")).toString(),
                 QStringLiteral("no_model_uuid"));
    }

    /**
     * @brief 验证真实 BOM 的离线部分成功及不存在缓存时的失败分类。
     */
    void offlineBomReportsPartialResult() {
        QTemporaryDir temp(canonicalTempTemplate());  ///< 隔离缓存与输出的目录。
        QVERIFY(temp.isValid());
        const QString cache = temp.path() + QStringLiteral("/cache");  ///< 缓存根目录。
        QVERIFY(QDir().mkpath(cache + QStringLiteral("/C2994781")));
        QVERIFY(QFile::copy(Test::TestPaths::fixturePath(QStringLiteral("easyeda/c2994781_api.json")),
                            cache + QStringLiteral("/C2994781/cad_data.json")));
        QVERIFY(QFile::copy(Test::TestPaths::fixturePath(QStringLiteral("easyeda/c2994781_cache.json")),
                            cache + QStringLiteral("/C2994781/component.json")));
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();  ///< 子进程环境。
        env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
        env.insert(QStringLiteral("XDG_CONFIG_HOME"), temp.path() + QStringLiteral("/config"));
        env.insert(QStringLiteral("XDG_DATA_HOME"), temp.path() + QStringLiteral("/data"));
        // 在同一隔离环境中依次查询能力并预检真实 BOM。
        const QList<QStringList> checks = {{QStringLiteral("capabilities"), QStringLiteral("--json")},
                                           {QStringLiteral("convert"),
                                            QStringLiteral("bom"),
                                            QStringLiteral("-i"),
                                            Test::TestPaths::fixturePath(QStringLiteral("bom/testbom.xlsx")),
                                            QStringLiteral("-o"),
                                            temp.path() + QStringLiteral("/out"),
                                            QStringLiteral("--3d-model"),
                                            QStringLiteral("--dry-run"),
                                            QStringLiteral("--json")}};  ///< 导出前的只读查询。
        for (const QStringList& args : checks) {
            QProcess query;  ///< 能力查询或预检进程。
            query.setProcessEnvironment(env);
            query.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE), args);
            QVERIFY(query.waitForFinished(20000));
            QCOMPARE(query.exitCode(), 0);
            QJsonParseError queryError;  ///< 查询 JSON 的解析错误。
            const QJsonObject response =
                QJsonDocument::fromJson(query.readAllStandardOutput(), &queryError).object();  ///< 查询结果。
            QCOMPARE(queryError.error, QJsonParseError::NoError);
            QCOMPARE(response.value(QStringLiteral("schema_version")).toInt(), 1);
            QVERIFY(!QFileInfo::exists(temp.path() + QStringLiteral("/out")));
            QVERIFY(!QFileInfo::exists(temp.path() + QStringLiteral("/config")));
            QVERIFY(!QFileInfo::exists(temp.path() + QStringLiteral("/data")));
        }
        QProcess process;  ///< 真实 BOM 的离线导出进程。
        process.setProcessEnvironment(env);
        process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE),
                      {QStringLiteral("convert"),
                       QStringLiteral("bom"),
                       QStringLiteral("-i"),
                       Test::TestPaths::fixturePath(QStringLiteral("bom/testbom.xlsx")),
                       QStringLiteral("-o"),
                       temp.path() + QStringLiteral("/out"),
                       QStringLiteral("--cache-dir"),
                       cache,
                       QStringLiteral("--offline"),
                       QStringLiteral("--json"),
                       QStringLiteral("--3d-model")});
        QVERIFY(process.waitForFinished(20000));
        QCOMPARE(process.exitCode(), 3);
        QJsonParseError error;  ///< JSON 解析错误。
        const QJsonObject result =
            QJsonDocument::fromJson(process.readAllStandardOutput(), &error).object();  ///< 导出结果。
        QCOMPARE(error.error, QJsonParseError::NoError);
        QCOMPARE(result.value(QStringLiteral("status")).toString(), QStringLiteral("partial_failure"));
        QCOMPARE(result.value(QStringLiteral("success_count")).toInt(), 1);
        QCOMPARE(result.value(QStringLiteral("failed_count")).toInt(), 57);
        // 验证离线缓存缺失不会被误认为可自动重试的网络故障。
        const QJsonObject components = result.value(QStringLiteral("components")).toObject();  ///< 全部器件结果。
        int missingCount = 0;  ///< 缺少本地器件数据的数量。
        for (auto it = components.constBegin(); it != components.constEnd(); ++it) {
            if (it.key() == QStringLiteral("C2994781"))
                continue;
            const QJsonObject failure =
                it.value().toObject().value(QStringLiteral("component_data")).toObject();  ///< 器件数据失败详情。
            QCOMPARE(failure.value(QStringLiteral("reason_code")).toString(),
                     QStringLiteral("component_data_unavailable"));
            QCOMPARE(failure.value(QStringLiteral("network_reason_code")).toString(),
                     QStringLiteral("offline_cache_miss"));
            QVERIFY(!failure.value(QStringLiteral("retryable")).toBool());
            ++missingCount;
        }
        QCOMPARE(missingCount, 57);
        // 有缓存元器件的产物结果。
        const QJsonObject item = result.value(QStringLiteral("components"))
                                     .toObject()
                                     .value(QStringLiteral("C2994781"))
                                     .toObject();  ///< 有缓存的元器件结果。
        QCOMPARE(item.value(QStringLiteral("Model3D")).toObject().value(QStringLiteral("reason_code")).toString(),
                 QStringLiteral("no_model_uuid"));
        QVERIFY(QFileInfo::exists(
            item.value(QStringLiteral("Symbol")).toObject().value(QStringLiteral("path")).toString()));
        QVERIFY(QFileInfo::exists(
            item.value(QStringLiteral("Footprint")).toObject().value(QStringLiteral("path")).toString()));
        // 定位第一次导出的封装库目录。
        const QString footprintDir = item.value(QStringLiteral("Footprint"))
                                         .toObject()
                                         .value(QStringLiteral("path"))
                                         .toString();  ///< 已生成的封装库目录。
        const QStringList files =
            QDir(footprintDir).entryList({QStringLiteral("*.kicad_mod")}, QDir::Files);  ///< 封装文件。
        QCOMPARE(files.size(), 1);
        const QString footprintPath = QDir(footprintDir).filePath(files.first());  ///< 已成功导出的封装文件。
        QFile footprintFile(footprintPath);  ///< 用于模拟用户修改的封装文件。
        QVERIFY(footprintFile.open(QIODevice::Append));
        QVERIFY(footprintFile.write("\n; preserved user data\n") > 0);
        footprintFile.close();
        const QByteArray original = Test::TestPaths::readBytes(footprintPath);  ///< 重试前的文件内容。
        QStringList retryArgs = process.arguments();  ///< 保留先前 BOM 和目标目录的重试参数。
        retryArgs.append(QStringLiteral("--no-overwrite"));
        QProcess retry;  ///< 使用不覆盖模式重新导出的进程。
        retry.setProcessEnvironment(env);
        retry.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE), retryArgs);
        QVERIFY(retry.waitForFinished(20000));
        QCOMPARE(retry.exitCode(), 3);
        const QJsonObject retryResult =
            QJsonDocument::fromJson(retry.readAllStandardOutput(), &error).object();  ///< 重试结果。
        QCOMPARE(error.error, QJsonParseError::NoError);
        // 提取已成功器件的重试结果。
        const QJsonObject retryItem = retryResult.value(QStringLiteral("components"))
                                          .toObject()
                                          .value(QStringLiteral("C2994781"))
                                          .toObject();  ///< 成功器件的重试结果。
        QCOMPARE(retryItem.value(QStringLiteral("Footprint")).toObject().value(QStringLiteral("status")).toString(),
                 QStringLiteral("reused"));
        QCOMPARE(Test::TestPaths::readBytes(footprintPath), original);
    }

    /**
     * @brief 验证错误的 CLI 参数在无图形会话时立即失败。
     */
    void invalidArgumentsExitWithoutGui() {
        const QString program = QString::fromUtf8(EASYKI_CLI_EXECUTABLE);  ///< 构建系统提供的应用程序路径。
        const QList<QStringList> arguments = {
            {QStringLiteral("convert"), QStringLiteral("component"), QStringLiteral("--unknown")},
            {QStringLiteral("convert"), QStringLiteral("component"), QStringLiteral("--symbol=false")},
            {QStringLiteral("convert"),
             QStringLiteral("component"),
             QStringLiteral("-c"),
             QStringLiteral("C12345"),
             QStringLiteral("-o"),
             QStringLiteral("test-output"),
             QStringLiteral("--target-format"),
             QStringLiteral("kicda")}};  ///< 无效参数用例。
        for (const QStringList& args : arguments) {
            QProcess process;  ///< 被测命令行进程。
            QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();  ///< 隔离图形平台的进程环境。
            environment.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
            process.setProcessEnvironment(environment);
            process.start(program, args);
            QVERIFY(process.waitForStarted(5000));
            if (!process.waitForFinished(5000)) {
                process.kill();
                process.waitForFinished();
                QFAIL("无效参数导致进程一直等待");
            }
            QVERIFY(process.exitCode() != 0);
            QVERIFY(!process.readAllStandardError().isEmpty());
        }
    }

    /**
     * @brief 验证同步发出的导出失败不会在进入事件循环后永久等待。
     */
    void synchronousExportFailureDoesNotHang() {
        ParallelExportService service;  ///< 尚未预加载的导出服务。
        bool timedOut = false;  ///< 标记回归测试保护定时器是否触发。
        QTimer timer;  ///< 限制失败时的等待时长。
        timer.setSingleShot(true);
        connect(&timer, &QTimer::timeout, &service, [&]() {
            timedOut = true;
            service.cancelExport();
            QCoreApplication::quit();
        });
        timer.start(1000);
        CliExportWaiter::waitForExport(&service);
        QVERIFY(!timedOut);
    }

    // ========== CliConverter 分发 ==========

    /**
     * @brief 验证 cliConverterRejectsUnknownCliMode 测试场景。
     */
    void cliConverterRejectsUnknownCliMode() {
        // parser：负责解析测试输入的解析器实例。
        auto* parser = makeParser({"easykiconverter", "convert", "unknown", "-o", "out"});
        QVERIFY(parser->parse());

        CliConverter converter(*parser);
        QVERIFY(!converter.execute());
        QVERIFY(!converter.errorMessage().isEmpty());

        delete parser;
    }

    /**
     * @brief 验证 cliConverterDispatchesToBomConverter 测试场景。
     */
    void cliConverterDispatchesToBomConverter() {
        // outDir：测试使用的文件系统路径。
        QTemporaryDir outDir;
        QVERIFY(outDir.isValid());

        auto* parser =
            makeParser({"easykiconverter", "convert", "bom", "-i", "/nonexistent/bom.xlsx", "-o", outDir.path()});
        QVERIFY(parser->parse());

        CliConverter converter(*parser);
        QVERIFY(!converter.execute());  // 文件不存在
        QVERIFY(!converter.errorMessage().isEmpty());

        delete parser;
    }

    /**
     * @brief 验证 cliConverterDispatchesToBatchConverter 测试场景。
     */
    void cliConverterDispatchesToBatchConverter() {
        // outDir：测试使用的文件系统路径。
        QTemporaryDir outDir;
        QVERIFY(outDir.isValid());

        auto* parser =
            makeParser({"easykiconverter", "convert", "batch", "-i", "/nonexistent/list.txt", "-o", outDir.path()});
        QVERIFY(parser->parse());

        CliConverter converter(*parser);
        QVERIFY(!converter.execute());  // 文件不存在
        QVERIFY(!converter.errorMessage().isEmpty());

        delete parser;
    }

    // ========== ComponentConverter 前置验证 ==========

    /**
     * @brief 验证 componentConverterFailsWhenComponentIdIsEmpty 测试场景。
     */
    void componentConverterFailsWhenComponentIdIsEmpty() {
        // parser：负责解析测试输入的解析器实例。
        auto* parser = makeParser({"easykiconverter", "convert", "component", "-o", "/tmp/out"});
        QVERIFY(parser->parse());

        CliContext context(*parser);
        ComponentConverter converter(&context);
        QVERIFY(!converter.execute());
        QVERIFY(!converter.errorMessage().isEmpty());

        delete parser;
    }

    /**
     * @brief 验证 componentConverterErrorMessageForEmptyId 测试场景。
     */
    void componentConverterErrorMessageForEmptyId() {
        // parser：负责解析测试输入的解析器实例。
        auto* parser = makeParser({"easykiconverter", "convert", "component", "-o", "/tmp/out"});
        QVERIFY(parser->parse());

        CliContext context(*parser);
        ComponentConverter converter(&context);
        QVERIFY(!converter.execute());
        QCOMPARE(converter.errorMessage(), QCoreApplication::translate("CliConverter", "未指定元器件编号"));

        delete parser;
    }

    // ========== BomConverter 前置验证 ==========

    /**
     * @brief 验证 bomConverterFailsWhenInputFileIsMissing 测试场景。
     */
    void bomConverterFailsWhenInputFileIsMissing() {
        // outDir：测试使用的文件系统路径。
        QTemporaryDir outDir;
        QVERIFY(outDir.isValid());

        auto* parser =
            makeParser({"easykiconverter", "convert", "bom", "-i", "/nonexistent/bom.xlsx", "-o", outDir.path()});
        QVERIFY(parser->parse());

        CliContext context(*parser);
        BomConverter converter(&context);
        QVERIFY(!converter.execute());
        QVERIFY(!converter.errorMessage().isEmpty());

        delete parser;
    }

    // ========== BatchConverter 前置验证 ==========

    /**
     * @brief 验证 batchConverterFailsWhenInputFileIsMissing 测试场景。
     */
    void batchConverterFailsWhenInputFileIsMissing() {
        // outDir：测试使用的文件系统路径。
        QTemporaryDir outDir;
        QVERIFY(outDir.isValid());

        auto* parser =
            makeParser({"easykiconverter", "convert", "batch", "-i", "/nonexistent/list.txt", "-o", outDir.path()});
        QVERIFY(parser->parse());

        CliContext context(*parser);
        BatchConverter converter(&context);
        QVERIFY(!converter.execute());
        QVERIFY(!converter.errorMessage().isEmpty());

        delete parser;
    }

    // ========== LibraryConverter ==========

    /**
     * @brief 验证 convert library 可将 KiCad 符号库端到端导出为目标格式。
     */
    void libraryConverterExportsKicadLibraryEndToEnd() {
        // outDir：测试使用的文件系统路径。
        QTemporaryDir outDir;
        QVERIFY(outDir.isValid());
        // inputPath：KiCad 样本库路径。
        const QString inputPath =
            EasyKiConverter::Test::TestPaths::goldenPath(QStringLiteral("kicad/golden_multi_component_lib.kicad_sym"));
        QVERIFY(QFileInfo::exists(inputPath));

        auto* parser = makeParser({"easykiconverter",  ///< 命令行解析器。
                                   "convert",
                                   "library",
                                   "-i",
                                   inputPath,
                                   "-o",
                                   outDir.path(),
                                   "--lib-name",
                                   "ConvertedLib",
                                   "--target-format",
                                   "kicad",
                                   "--no-overwrite"});
        QVERIFY(parser->parse());
        QVERIFY(parser->validate());

        CliConverter converter(*parser);
        QVERIFY(converter.execute());
        QVERIFY(converter.errorMessage().isEmpty());
        // json：机器可读转换结果（全部成功契约）。
        const QJsonObject json = converter.jsonResult();
        QCOMPARE(json.value(QStringLiteral("status")).toString(), QStringLiteral("success"));
        QCOMPARE(json.value(QStringLiteral("success")).toBool(), true);
        QCOMPARE(json.value(QStringLiteral("renames")).toArray().size(), 0);

        // outputPath：导出的符号库路径。
        const QString outputPath = outDir.filePath(QStringLiteral("ConvertedLib.kicad_sym"));
        QVERIFY(QFileInfo::exists(outputPath));
        QFile outputFile(outputPath);  ///< 导出符号库文件。
        QVERIFY(outputFile.open(QIODevice::ReadOnly | QIODevice::Text));
        // content：导出符号库内容。
        const QString content = QString::fromUtf8(outputFile.readAll());
        QVERIFY(content.contains(QStringLiteral("CAPACITOR_0402")));
        QVERIFY(content.contains(QStringLiteral("INDUCTOR_0603")));

        delete parser;
    }

    /**
     * @brief 验证 convert library 对纯封装输入生成目标封装库。
     */
    void libraryConverterExportsFootprintOnlyInput() {
        // outDir：测试输出目录。
        QTemporaryDir outDir;
        QVERIFY(outDir.isValid());
        // inputPath：KiCad 封装样本。
        const QString inputPath =
            EasyKiConverter::Test::TestPaths::goldenPath(QStringLiteral("kicad/golden_footprint.kicad_mod"));
        QVERIFY(QFileInfo::exists(inputPath));

        auto* parser = makeParser({"easykiconverter",
                                   "convert",
                                   "library",
                                   "-i",
                                   inputPath,
                                   "-o",
                                   outDir.path(),
                                   "--lib-name",
                                   "FootLib",
                                   "--target-format",
                                   "kicad"});
        QVERIFY(parser->parse());
        QVERIFY(parser->validate());
        CliConverter converter(*parser);  ///< 库转换执行器。
        QVERIFY(converter.execute());
        // json：封装计数与产物。
        const QJsonObject json = converter.jsonResult();  ///< 机器可读结果。
        QCOMPARE(json.value(QStringLiteral("footprint_count")).toInt(), 1);
        QCOMPARE(json.value(QStringLiteral("symbol_count")).toInt(), 0);
        // footprintDir：KiCad 封装输出目录。
        const QString footprintDir = outDir.filePath(QStringLiteral("FootLib.pretty"));
        const bool hasFootprintOutput =  ///< 是否生成封装产物。
            QFileInfo::exists(footprintDir) ||
            QFileInfo::exists(outDir.filePath(QStringLiteral("FootLib.kicad_mod"))) ||
            !QDir(outDir.path()).entryList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot).isEmpty();
        QVERIFY(hasFootprintOutput);
        delete parser;
    }

    /**
     * @brief 验证 convert library 混合符号与封装批次两种产物均可导出。
     */
    void libraryConverterExportsMixedSymbolFootprintBatch() {
        // outDir：测试输出目录。
        QTemporaryDir outDir;
        QVERIFY(outDir.isValid());
        // symPath：符号样本。
        const QString symPath =
            EasyKiConverter::Test::TestPaths::goldenPath(QStringLiteral("kicad/golden_symbol_library.kicad_sym"));
        // fpPath：封装样本。
        const QString fpPath =
            EasyKiConverter::Test::TestPaths::goldenPath(QStringLiteral("kicad/golden_footprint.kicad_mod"));
        QVERIFY(QFileInfo::exists(symPath));
        QVERIFY(QFileInfo::exists(fpPath));

        auto* parser = makeParser({"easykiconverter",  ///< 命令行解析器。
                                   "convert",
                                   "library",
                                   "-i",
                                   symPath,
                                   "-i",
                                   fpPath,
                                   "-o",
                                   outDir.path(),
                                   "--lib-name",
                                   "MixedLib",
                                   "--target-format",
                                   "kicad"});
        QVERIFY(parser->parse());
        QVERIFY(parser->validate());
        CliConverter converter(*parser);
        QVERIFY(converter.execute());
        const QJsonObject json = converter.jsonResult();
        QCOMPARE(json.value(QStringLiteral("symbol_count")).toInt(), 1);
        QCOMPARE(json.value(QStringLiteral("footprint_count")).toInt(), 1);
        QVERIFY(QFileInfo::exists(outDir.filePath(QStringLiteral("MixedLib.kicad_sym"))));
        delete parser;
    }

    /**
     * @brief 验证 convert library 支持多个输入库并按契约报告部分失败。
     */
    void libraryConverterAcceptsMultipleInputs() {
        // outDir：测试使用的文件系统路径。
        QTemporaryDir outDir;
        QVERIFY(outDir.isValid());
        // goodPath：合法 KiCad 样本库路径。
        const QString goodPath =
            EasyKiConverter::Test::TestPaths::goldenPath(QStringLiteral("kicad/golden_symbol_library.kicad_sym"));
        // badPath：未知格式输入路径。
        const QString badPath = outDir.filePath(QStringLiteral("unknown.bin"));
        QFile badFile(badPath);  ///< 未知格式输入文件。
        QVERIFY(badFile.open(QIODevice::WriteOnly));
        badFile.write("definitely-not-a-library");
        badFile.close();

        auto* parser = makeParser({"easykiconverter",
                                   "convert",
                                   "library",
                                   "-i",
                                   goodPath,
                                   "-i",
                                   badPath,
                                   "-o",
                                   outDir.path(),
                                   "--lib-name",
                                   "PartialLib",
                                   "--target-format",
                                   "kicad"});
        QVERIFY(parser->parse());

        CliConverter converter(*parser);
        // 部分输入失败时与既有子命令契约一致：success=false 且 execute 返回 false。
        QVERIFY(!converter.execute());
        // json：机器可读转换结果。
        const QJsonObject json = converter.jsonResult();
        QCOMPARE(json.value(QStringLiteral("status")).toString(), QStringLiteral("partial_failure"));
        QCOMPARE(json.value(QStringLiteral("success")).toBool(), false);

        // outputPath：导出的符号库路径。
        const QString outputPath = outDir.filePath(QStringLiteral("PartialLib.kicad_sym"));
        QVERIFY(QFileInfo::exists(outputPath));
        QFile outputFile(outputPath);  ///< 导出符号库文件。
        QVERIFY(outputFile.open(QIODevice::ReadOnly | QIODevice::Text));
        // content：导出符号库内容。
        const QString content = QString::fromUtf8(outputFile.readAll());
        QVERIFY(content.contains(QStringLiteral("GOLDEN_SYMBOL")));

        delete parser;
    }

    /**
     * @brief 验证 convert library 子进程的 JSON 字段与退出码符合部分失败契约。
     */
    void libraryConverterPartialFailureExitCodeContract() {
        // outDir：测试使用的文件系统路径。
        QTemporaryDir outDir;
        QVERIFY(outDir.isValid());
        // goodPath：合法 KiCad 样本库路径。
        const QString goodPath =
            EasyKiConverter::Test::TestPaths::goldenPath(QStringLiteral("kicad/golden_symbol_library.kicad_sym"));
        // badPath：未知格式输入路径。
        const QString badPath = outDir.filePath(QStringLiteral("unknown.bin"));
        QFile badFile(badPath);  ///< 未知格式输入文件。
        QVERIFY(badFile.open(QIODevice::WriteOnly));
        badFile.write("definitely-not-a-library");
        badFile.close();

        // partialProcess：部分失败场景的真实 CLI 进程。
        QProcess partialProcess;
        partialProcess.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE),
                             {"convert",
                              "library",
                              "-i",
                              goodPath,
                              "-i",
                              badPath,
                              "-o",
                              outDir.path(),
                              "--lib-name",
                              "ContractLib",
                              "--target-format",
                              "kicad",
                              "--json"});
        QVERIFY(partialProcess.waitForFinished(30000));
        // 部分失败的 JSON 契约：status=partial_failure 且退出码 3。
        QCOMPARE(partialProcess.exitCode(), 3);
        // partialResult：部分失败的机器可读结果。
        const QJsonObject partialResult = QJsonDocument::fromJson(partialProcess.readAllStandardOutput()).object();
        QCOMPARE(partialResult.value(QStringLiteral("status")).toString(), QStringLiteral("partial_failure"));
        QCOMPARE(partialResult.value(QStringLiteral("success")).toBool(), false);

        // failedProcess：全部失败场景的真实 CLI 进程。
        QProcess failedProcess;
        failedProcess.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE),
                            {"convert",
                             "library",
                             "-i",
                             badPath,
                             "-o",
                             outDir.path(),
                             "--lib-name",
                             "ContractFailLib",
                             "--target-format",
                             "kicad",
                             "--json"});
        QVERIFY(failedProcess.waitForFinished(30000));
        // 全部失败的 JSON 契约：status=failed 且退出码 4。
        QCOMPARE(failedProcess.exitCode(), 4);
        // failedResult：全部失败的机器可读结果。
        const QJsonObject failedResult = QJsonDocument::fromJson(failedProcess.readAllStandardOutput()).object();
        QCOMPARE(failedResult.value(QStringLiteral("status")).toString(), QStringLiteral("failed"));
        QCOMPARE(failedResult.value(QStringLiteral("success")).toBool(), false);
    }

    /**
     * @brief 验证 convert library 对混合大小写符号按原名导出，不落入网络流程。
     */
    void libraryConverterExportsMixedCaseNames() {
        // outDir：测试使用的文件系统路径。
        QTemporaryDir outDir;
        QVERIFY(outDir.isValid());
        // inputPath：含混合大小写符号的库文件。
        const QString inputPath = outDir.filePath(QStringLiteral("mixed.kicad_sym"));
        QVERIFY(writeSymbolLibraryFile(inputPath, {QStringLiteral("R_Small"), QStringLiteral("Conn_01x04")}) > 0);

        auto* parser = makeParser({"easykiconverter",  ///< 命令行解析器。
                                   "convert",
                                   "library",
                                   "-i",
                                   inputPath,
                                   "-o",
                                   outDir.path(),
                                   "--lib-name",
                                   "MixedCaseLib",
                                   "--target-format",
                                   "kicad"});
        QVERIFY(parser->parse());

        CliConverter converter(*parser);
        QVERIFY(converter.execute());
        // json：机器可读转换结果。
        const QJsonObject json = converter.jsonResult();
        QCOMPARE(json.value(QStringLiteral("status")).toString(), QStringLiteral("success"));
        QCOMPARE(json.value(QStringLiteral("success")).toBool(), true);

        // outputPath：导出的符号库路径。
        QFile outputFile(outDir.filePath(QStringLiteral("MixedCaseLib.kicad_sym")));  ///< 导出符号库文件。
        QVERIFY(outputFile.open(QIODevice::ReadOnly | QIODevice::Text));
        // content：导出符号库内容。
        const QString content = QString::fromUtf8(outputFile.readAll());
        // 符号名大小写原样保留，不被 toUpper 规范化。
        QVERIFY(content.contains(QStringLiteral("(symbol \"R_Small\"")));
        QVERIFY(content.contains(QStringLiteral("(symbol \"Conn_01x04\"")));

        delete parser;
    }

    /**
     * @brief 验证 convert library 对 R、R#2、R 冲突序列唯一化目标名并记录重命名。
     * @details 同名符号跨文件聚合后到达分配层（单文件内同名由解析层按 KiCad 语义拒绝）。
     */
    void libraryConverterUniquifiesDuplicateTargetNames() {
        // outDir：测试使用的文件系统路径。
        QTemporaryDir outDir;
        QVERIFY(outDir.isValid());
        // firstPath：首个含符号 R 的库文件。
        const QString firstPath = outDir.filePath(QStringLiteral("first.kicad_sym"));
        QVERIFY(writeSymbolLibraryFile(firstPath, {QStringLiteral("R")}) > 0);
        // secondPath：含符号 R#2 与 R 的库文件。
        const QString secondPath = outDir.filePath(QStringLiteral("second.kicad_sym"));
        QVERIFY(writeSymbolLibraryFile(secondPath, {QStringLiteral("R#2"), QStringLiteral("R")}) > 0);

        auto* parser = makeParser({"easykiconverter",  ///< 命令行解析器。
                                   "convert",
                                   "library",
                                   "-i",
                                   firstPath,
                                   "-i",
                                   secondPath,
                                   "-o",
                                   outDir.path(),
                                   "--lib-name",
                                   "DupLib",
                                   "--target-format",
                                   "kicad"});
        QVERIFY(parser->parse());

        CliConverter converter(*parser);
        QVERIFY(converter.execute());

        // json：机器可读转换结果。
        const QJsonObject json = converter.jsonResult();
        // renames：目标名重命名记录（R 重命名为 R#3）。
        const QJsonArray renames = json.value(QStringLiteral("renames")).toArray();
        QCOMPARE(renames.size(), 1);
        QCOMPARE(renames.at(0).toObject().value(QStringLiteral("original_name")).toString(), QStringLiteral("R"));
        QCOMPARE(renames.at(0).toObject().value(QStringLiteral("target_name")).toString(), QStringLiteral("R#3"));
        // 重命名记录携带确定性内部任务 ID。
        QVERIFY(
            renames.at(0).toObject().value(QStringLiteral("task_id")).toString().startsWith(QStringLiteral("IMPORT_")));

        // outputPath：导出的符号库路径。
        QFile outputFile(outDir.filePath(QStringLiteral("DupLib.kicad_sym")));  ///< 导出符号库文件。
        QVERIFY(outputFile.open(QIODevice::ReadOnly | QIODevice::Text));
        // content：导出符号库内容。
        const QString content = QString::fromUtf8(outputFile.readAll());
        // 目标名循环验证全批次唯一：R、R#2、R#3 均存在。
        QVERIFY(content.contains(QStringLiteral("(symbol \"R\"")));
        QVERIFY(content.contains(QStringLiteral("(symbol \"R#2\"")));
        QVERIFY(content.contains(QStringLiteral("(symbol \"R#3\"")));

        delete parser;
    }

    /**
     * @brief 验证 convert library 在输入不存在时非零失败并给出诊断。
     */
    void libraryConverterFailsOnMissingInput() {
        // outDir：测试使用的文件系统路径。
        QTemporaryDir outDir;
        QVERIFY(outDir.isValid());

        auto* parser = makeParser({"easykiconverter",
                                   "convert",
                                   "library",
                                   "-i",
                                   "/nonexistent/device.kicad_sym",
                                   "-o",
                                   outDir.path(),
                                   "--target-format",
                                   "kicad"});
        QVERIFY(parser->parse());

        CliConverter converter(*parser);
        QVERIFY(!converter.execute());
        QVERIFY(!converter.errorMessage().isEmpty());

        delete parser;
    }

    /**
     * @brief 验证 convert library 在全部文件无法识别时失败并给出诊断。
     */
    void libraryConverterFailsOnUnknownFormat() {
        // outDir：测试使用的文件系统路径。
        QTemporaryDir outDir;
        QVERIFY(outDir.isValid());
        // unknownPath：未知格式输入路径。
        const QString unknownPath = outDir.filePath(QStringLiteral("mystery.dat"));
        QFile unknownFile(unknownPath);  ///< 未知格式输入文件。
        QVERIFY(unknownFile.open(QIODevice::WriteOnly));
        unknownFile.write("not-a-known-library");
        unknownFile.close();

        auto* parser = makeParser({"easykiconverter",
                                   "convert",
                                   "library",
                                   "-i",
                                   unknownPath,
                                   "-o",
                                   outDir.path(),
                                   "--target-format",
                                   "kicad"});
        QVERIFY(parser->parse());

        CliConverter converter(*parser);
        QVERIFY(!converter.execute());
        QVERIFY(!converter.errorMessage().isEmpty());

        delete parser;
    }

#ifdef Q_OS_LINUX
    /**
     * @brief 等待第一个阶段时中断，符号阶段不得继续执行，信号处理器必须恢复。
     */
    void interruptLibraryStages() {
        QTemporaryDir root;  ///< 两个独立产物所在目录。
        QVERIFY(root.isValid());
        const auto fp =
            EasyKiConverter::Test::TestPaths::goldenPath("kicad/golden_footprint.kicad_mod");  ///< 封装输入。
        const auto sym =
            EasyKiConverter::Test::TestPaths::goldenPath("kicad/golden_symbol_library.kicad_sym");  ///< 符号输入。
        std::unique_ptr<CommandLineParser> parser(makeParser({"easykiconverter",
                                                              "convert",
                                                              "library",
                                                              "-i",
                                                              fp,
                                                              "-i",
                                                              sym,
                                                              "--lib-name",
                                                              "Stop",
                                                              "-o",
                                                              root.path()}));  ///< 与控制台一致的参数。
        QVERIFY(parser->parse());
        CliConverter converter(*parser);  ///< 仅中断本次调用。
        const auto saved = std::signal(SIGINT, SIG_IGN);  ///< 旧实现未注册时避免终止测试进程。
        QVERIFY(saved != SIG_ERR);
        QTimer::singleShot(0, &converter, []() { std::raise(SIGINT); });
        const bool ok = converter.execute();  ///< 在等待循环内触发中断。
        const auto restored = std::signal(SIGINT, saved);  ///< 立即恢复测试进程信号设置。
        QVERIFY(restored == SIG_IGN);
        QVERIFY(!ok);
        QCOMPARE(converter.jsonResult().value("status").toString(), QString("cancelled"));
        QVERIFY(!QFileInfo::exists(root.filePath("Stop.kicad_sym")));
        QCOMPARE(converter.jsonResult().value("success_count").toInt(-1),
                 int(QFileInfo::exists(root.filePath("Stop.pretty"))));
    }
#endif

    /**
     * @brief 预检耗尽总预算后两个阶段都不能重新获得完整超时。
     */
    void libraryDeadlineIncludesPreflight() {
        QTemporaryDir root;  ///< 仅检查本次调用目标。
        QVERIFY(root.isValid());
        const auto fp =
            EasyKiConverter::Test::TestPaths::goldenPath("kicad/golden_footprint.kicad_mod");  ///< 封装阶段。
        const auto sym =
            EasyKiConverter::Test::TestPaths::goldenPath("kicad/golden_symbol_library.kicad_sym");  ///< 符号阶段。
        std::unique_ptr<CommandLineParser> parser(makeParser({"easykiconverter",
                                                              "convert",
                                                              "library",
                                                              "-i",
                                                              fp,
                                                              "-i",
                                                              sym,
                                                              "--timeout",
                                                              "1",
                                                              "--lib-name",
                                                              "Limited",
                                                              "-o",
                                                              root.path()}));  ///< 有限预算的混合输入。
        QVERIFY(parser->parse());
        QString error;  ///< 预检错误。
        QSharedPointer<const LibraryConversionPlan> snapshot;  ///< 绑定任务时限的解析结果。
        const auto plan = CliMachine::preflight(*parser, "test", error, {}, &snapshot);  ///< 取得可执行的计划。
        QVERIFY2(error.isEmpty(), qPrintable(error));
        parser->setInputPlan(plan, snapshot);
        QTest::qWait(1050);
        CliConverter converter(*parser);  ///< 两个阶段均不得提交。
        QVERIFY(!converter.execute());
        QCOMPARE(converter.jsonResult().value("status").toString(), QString("timeout"));
        QCOMPARE(converter.jsonResult().value("success_count").toInt(-1), 0);
        QVERIFY(!QFileInfo::exists(root.filePath("Limited.kicad_sym")));
        QVERIFY(!QFileInfo::exists(root.filePath("Limited.pretty")));
    }

    /**
     * @brief 本地库转换的 JSON 文件与标准输出必须一致，禁止覆盖时保留已有报告。
     */
    void libraryJsonReport() {
        QTemporaryDir root;  ///< 独立命令输出。
        QVERIFY(root.isValid());
        const auto input =
            EasyKiConverter::Test::TestPaths::goldenPath("kicad/golden_symbol_library.kicad_sym");  ///< 符号输入。
        const auto report = root.filePath("report.json");  ///< 与目标库分开的报告路径。
        QProcess process;  ///< 模拟脚本同时获取标准输出和持久报告。
        const QStringList args = {"convert",
                                  "library",
                                  "-i",
                                  input,
                                  "-o",
                                  root.filePath("out"),
                                  "--json",
                                  "--json-report",
                                  report};  ///< 原生命令参数。
        process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE), args);
        QVERIFY(process.waitForFinished(10000));
        QCOMPARE(process.exitCode(), 0);
        const auto bytes = EasyKiConverter::Test::TestPaths::readBytes(report);  ///< 实际存储的机器报告。
        QVERIFY(!bytes.isEmpty());
        const auto result = QJsonDocument::fromJson(bytes).object();  ///< 核对业务状态和报告状态。
        QCOMPARE(result, QJsonDocument::fromJson(process.readAllStandardOutput()).object());
        QCOMPARE(result.value("report").toObject().value("status").toString(), QString("success"));
        process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE), args + QStringList{"--no-overwrite"});
        QVERIFY(process.waitForFinished(10000));
        QCOMPARE(process.exitCode(), 2);
        QCOMPARE(EasyKiConverter::Test::TestPaths::readBytes(report), bytes);
    }

    /**
     * @brief 报告和库路径都不得覆盖本次选中的输入库及其目录内容。
     */
    void libraryRejectsInputOverlap() {
        QTemporaryDir root;  ///< 只在独立目录中尝试重复输出。
        QVERIFY(root.isValid());
        const auto library = root.filePath("Source.pretty");  ///< 输入封装库。
        QVERIFY(QDir().mkpath(library));
        const auto input = library + "/Part.kicad_mod";  ///< 可能被报告误覆盖的源文件。
        const auto fixture =
            EasyKiConverter::Test::TestPaths::goldenPath("kicad/golden_footprint.kicad_mod");  ///< 原始基准数据。
        QVERIFY(QFile::copy(fixture, input));
        for (const auto& extra : QList<QStringList>{{"-i", library, "-o", root.path(), "--lib-name", "Source"},
                                                    {"-i", input, "-o", root.path(), "--lib-name", "Source"},
                                                    {"-i",
                                                     library,
                                                     "-o",
                                                     root.filePath("out"),
                                                     "--json-report",
                                                     input}}) {  // 覆盖整个目录、选中子文件、报告写入输入库。
            for (bool dry : {true, false}) {  // 实际执行也必须在写入前拒绝。
                QProcess process;  ///< 真实 CLI 进程。
                QStringList args = {"convert", "library", "--json"};  ///< 独立命令选项。
                args.append(extra);
                if (dry)
                    args.append("--dry-run");
                process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE), args);
                QVERIFY(process.waitForFinished(10000));
                QCOMPARE(process.exitCode(), 2);
                QCOMPARE(
                    QJsonDocument::fromJson(process.readAllStandardOutput()).object().value("reason_code").toString(),
                    QString("preflight_failed"));
                QCOMPARE(EasyKiConverter::Test::TestPaths::readBytes(input),
                         EasyKiConverter::Test::TestPaths::readBytes(fixture));
                QVERIFY(!QFileInfo::exists(root.filePath("out")));
            }
        }
    }

    /**
     * @brief 命令行预检按真实输入类型、模型和条目数计划，不创建目标目录。
     */
    void libraryDryRunPlansRealArtifacts() {
        QTemporaryDir root;  ///< 输入与输出完全隔离。
        QVERIFY(root.isValid());
        const auto library = root.filePath("Input.pretty");  ///< 封装目录输入。
        QVERIFY(QDir().mkpath(library));
        const auto symbol =
            EasyKiConverter::Test::TestPaths::goldenPath("kicad/golden_symbol_library.kicad_sym");  ///< 独立符号。
        QFile fp(library + "/Case.kicad_mod");  ///< 带本地 STEP 引用的封装。
        QVERIFY(fp.open(QIODevice::WriteOnly));
        QVERIFY(fp.write("(footprint Case (pad 1 smd rect (at 0 0) (size 1 1) (layers F.Cu F.Mask F.Paste)) (model "
                         "Case.step))") > 0);
        fp.close();
        QFile model(library + "/Case.step");  ///< 离线快照。
        QVERIFY(model.open(QIODevice::WriteOnly));
        QVERIFY(model.write("ISO-10303-21;\nHEADER;\nENDSEC;\nDATA;\nENDSEC;\nEND-ISO-10303-21;") > 0);
        model.close();
        const auto output = root.filePath("out");  ///< 预检目标。
        const auto run = [&](const QStringList& inputs) {  // 直接调用真实 CLI 二进制。
            QProcess process;  ///< 独立机器报告。
            auto env = QProcessEnvironment::systemEnvironment();  ///< 本次调用专用配置目录。
            env.insert("XDG_CONFIG_HOME", root.filePath("config"));
            env.insert("XDG_DATA_HOME", root.filePath("data"));
            process.setProcessEnvironment(env);
            process.start(QString::fromUtf8(EASYKI_CLI_EXECUTABLE),
                          QStringList{"convert",
                                      "library",
                                      "-o",
                                      output,
                                      "--lib-name",
                                      "Planned",
                                      "--dry-run",
                                      "--json",
                                      "--3d-model",
                                      "--3d-model-format",
                                      "both"} +
                              inputs);
            if (!process.waitForFinished(10000))
                return QJsonObject{};
            return QJsonDocument::fromJson(process.readAllStandardOutput()).object();
        };
        const auto only = run({"-i", library});  ///< 纯封装不能预报符号。
        QCOMPARE(only.value("outputs").toArray(), QJsonArray({"footprint", "3d"}));
        QCOMPARE(only.value("model_format").toString(), QString("step"));
        QCOMPARE(only.value("known_paths").toArray().first().toObject().value("kind").toString(), QString("directory"));
        const auto mixed = run({"-i", library, "-i", symbol});  ///< 同时计划两类库。
        QCOMPARE(mixed.value("outputs").toArray(), QJsonArray({"symbol", "footprint", "3d"}));
        QCOMPARE(mixed.value("known_paths").toArray().size(), 2);
        QCOMPARE(mixed.value("input_file_count").toInt(), 2);
        QCOMPARE(mixed.value("imported_count").toInt(), 2);
        QCOMPARE(run({"-i", symbol}).value("outputs").toArray(), QJsonArray({"symbol"}));
        QVERIFY(!QFileInfo::exists(output));
        QVERIFY(QDir().mkpath(output));
        QFile collision(output + "/Planned.pretty");  ///< 目录位置已有同名文件。
        QVERIFY(collision.open(QIODevice::WriteOnly));
        collision.close();
        QCOMPARE(run({"-i", library}).value("reason_code").toString(), QString("preflight_failed"));
        QVERIFY(!QFileInfo::exists(output + "/Planned.kicad_sym"));
    }

    /**
     * @brief 一个器件生成两类文件时区分唯一条目、阶段次数和实际复用路径。
     */
    void libraryEntryAndArtifactCounts() {
        QTemporaryDir root;  ///< 同目录重复导出。
        QVERIFY(root.isValid());
        const auto source = EasyKiConverter::Test::TestPaths::fixturePath("cadstar/Sample.lib");  ///< 显式关联的器件。
        for (bool repeat : {false, true}) {  // 追加时检查两个库的独立复用结果。
            QStringList args = {"easykiconverter",
                                "convert",
                                "library",
                                "-i",
                                source,
                                "-o",
                                root.path(),
                                "--lib-name",
                                "Parts",
                                "--target-format",
                                "kicad"};  ///< 使用分库目标。
            if (repeat)
                args.append("--no-overwrite");
            std::unique_ptr<CommandLineParser> parser(makeParser(args));  ///< 与调用脚本一致的参数。
            QVERIFY(parser->parse());
            CliConverter converter(*parser);  ///< 实际执行两个阶段。
            QVERIFY(converter.execute());
            const auto result = converter.jsonResult();  ///< 保留已有计数，增补独立条目结果。
            QCOMPARE(result.value("success_count").toInt(-1), 2);
            QCOMPARE(result.value("entry_success_count").toInt(-1), 1);
            QCOMPARE(result.value("entry_failed_count").toInt(-1), 0);
            QCOMPARE(result.value("entry_skipped_count").toInt(-1), 0);
            QCOMPARE(result.value("generated_paths").toArray().size(), repeat ? 0 : 2);
            QCOMPARE(result.value("reused_paths").toArray().size(), repeat ? 2 : 0);
            const auto entries = result.value("entries").toArray();  ///< 每个器件保留一次关联结果。
            QCOMPARE(entries.size(), 1);
            QCOMPARE(entries.first().toObject().value("name").toString(), QString("PART_TEST"));
            QCOMPARE(entries.first().toObject().value("status").toString(), QString("success"));
        }
    }

    /**
     * @brief 原始 CADSTAR 组件不能被拆成两条无关联任务。
     */
    void libraryConverterPreservesExplicitPart() {
        QTemporaryDir root;  ///< 独立目标目录。
        QVERIFY(root.isValid());
        const auto source = EasyKiConverter::Test::TestPaths::fixturePath("cadstar/Sample.lib");  ///< 未修改的组合库。
        std::unique_ptr<CommandLineParser> parser(makeParser({"easykiconverter",
                                                              "convert",
                                                              "library",
                                                              "-i",
                                                              source,
                                                              "-o",
                                                              root.path(),
                                                              "--lib-name",
                                                              "Linked",
                                                              "--target-format",
                                                              "cadstar"}));  ///< 走实际参数入口。
        QVERIFY(parser->parse());
        QVERIFY(parser->validate());
        CliConverter converter(*parser);  ///< 执行本地转换。
        QVERIFY(converter.execute());
        const auto json = converter.jsonResult();  ///< 组合库只统计一次。
        QCOMPARE(json.value("imported_count").toInt(), 1);
        QCOMPARE(json.value("success_count").toInt(), 1);
        QCOMPARE(json.value("failed_count").toInt(), 0);
        LibraryImportService reader;  ///< 目标文件结构回读。
        const auto back = reader.importFile(root.filePath("Linked.lib"));  ///< 不能以文件存在代替实际关系。
        QCOMPARE(back.components.size(), 1);
        const auto& part = back.components.first();  ///< 回读的显式器件。
        QCOMPARE(part.name, QString("PART_TEST"));
        QCOMPARE(part.symbol.name, QString("SYM_TEST"));
        QCOMPARE(part.footprint.name, QString("PKG_TEST"));
        QCOMPARE(part.symbol.pins.size(), 2);
        QCOMPARE(part.footprint.pads.size(), 2);
    }

    /**
     * @brief 验证真实 LibraryConverter 入口产出的库文件与 ViewModel 路径一致。
     */
    void libraryConverterMatchesViewModelProducts() {
        // outCli/outGui：两条路径输出目录。
        QTemporaryDir outCli;
        QTemporaryDir outGui;
        QVERIFY(outCli.isValid());
        QVERIFY(outGui.isValid());
        const QString symPath =
            EasyKiConverter::Test::TestPaths::goldenPath(QStringLiteral("kicad/golden_symbol_library.kicad_sym"));
        const QString fpPath =
            EasyKiConverter::Test::TestPaths::goldenPath(QStringLiteral("kicad/golden_footprint.kicad_mod"));
        QVERIFY(QFileInfo::exists(symPath));
        QVERIFY(QFileInfo::exists(fpPath));

        // CLI 真实入口：CliConverter → LibraryConverter。
        auto* parser = makeParser({"easykiconverter",
                                   "convert",
                                   "library",
                                   "-i",
                                   symPath,
                                   "-i",
                                   fpPath,
                                   "-o",
                                   outCli.path(),
                                   "--lib-name",
                                   "MatchLib",
                                   "--target-format",
                                   "kicad"});
        QVERIFY(parser->parse());
        QVERIFY(parser->validate());
        CliConverter cliConverter(*parser);
        QVERIFY(cliConverter.execute());
        delete parser;

        // GUI 真实入口：ViewModel + ExportService（同 lib 名）。
        LibraryImportService guiService;
        LibraryImportViewModel viewModel(&guiService);
        viewModel.importFiles({symPath, fpPath});
        const LibraryImportExportPlan plan = viewModel.buildExportPlan();
        ParallelExportService exportService(nullptr, nullptr);
        ExportOptions options;
        options.outputPath = outGui.path();
        options.libName = QStringLiteral("MatchLib");
        options.targetFormat = TargetEdaFormat::KiCad;
        options.exportSymbol = true;
        options.exportFootprint = true;
        options.exportModel3D = false;
        options.exportPreviewImages = false;
        options.exportDatasheet = false;
        exportService.setOptions(options);
        QSignalSpy guiDone(&exportService, &ParallelExportService::completed);
        exportService.startPreload(plan.componentIds, plan.prebuiltTaskContext());
        exportService.startExport();
        QVERIFY(guiDone.wait(60000));

        // 产物比较：符号库与封装文件集合一致且非空。
        const QString cliSym = QDir(outCli.path()).filePath(QStringLiteral("MatchLib.kicad_sym"));
        const QString guiSym = QDir(outGui.path()).filePath(QStringLiteral("MatchLib.kicad_sym"));
        QVERIFY(QFileInfo::exists(cliSym));
        QVERIFY(QFileInfo::exists(guiSym));
        QVERIFY(QFileInfo(cliSym).size() > 0);
        QVERIFY(QFileInfo(guiSym).size() > 0);
        const QStringList cliFp = QDir(QDir(outCli.path()).filePath(QStringLiteral("MatchLib.pretty")))
                                      .entryList({QStringLiteral("*.kicad_mod")}, QDir::Files);
        const QStringList guiFp = QDir(QDir(outGui.path()).filePath(QStringLiteral("MatchLib.pretty")))
                                      .entryList({QStringLiteral("*.kicad_mod")}, QDir::Files);
        QCOMPARE(QSet<QString>(cliFp.begin(), cliFp.end()), QSet<QString>(guiFp.begin(), guiFp.end()));
        QVERIFY(!cliFp.isEmpty());
    }

    /**
     * @brief 验证 convert library 未指定 -i 时校验失败。
     */
    void libraryConverterRequiresInputOption() {
        auto* parser =
            makeParser({"easykiconverter", "convert", "library", "-o", "/tmp/out", "--target-format", "kicad"});
        QVERIFY(parser->parse());
        QVERIFY(!parser->validate());
        QVERIFY(parser->validationError().contains(QStringLiteral("库转换必须指定至少一个输入文件")));

        delete parser;
    }
};

QTEST_GUILESS_MAIN(TestCliConverters)
#include "test_cli_converters.moc"
