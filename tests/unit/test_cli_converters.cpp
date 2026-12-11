#include "../common/TestPaths.hpp"
#include "core/ExporterFactory.h"
#include "core/altium/ExporterAltiumFootprint.h"
#include "core/altium/compound/OLECompoundReader.h"
#include "services/export/ExportRunPlan.h"
#include "services/export/ParallelExportService.h"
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

#include <QCoreApplication>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSet>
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
                QCOMPARE(process.exitCode(), 0);
                QJsonParseError parseError;  ///< 标准输出的 JSON 解析状态。
                QVERIFY(QJsonDocument::fromJson(process.readAllStandardOutput(), &parseError).isObject());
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
            QCOMPARE(invalid.exitCode(), 4);
            QJsonParseError parseError;  ///< 初始化错误的 JSON 解析状态。
            const QJsonObject result = QJsonDocument::fromJson(invalid.readAllStandardOutput(), &parseError).object();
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
        QVERIFY(output.contains("convert bom|component|batch"));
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
     * @brief 验证下载错误中的 404 与超时具有不同的重试策略。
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
};

QTEST_GUILESS_MAIN(TestCliConverters)
#include "test_cli_converters.moc"
