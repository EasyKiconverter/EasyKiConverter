#include "../common/MockNetworkClient.hpp"
#include "../common/TestPaths.hpp"
#include "models/ComponentData.h"
#include "services/CadDataLoader.h"
#include "services/ComponentCacheService.h"
#include "services/export/DatasheetExportWorker.h"
#include "services/export/ParallelExportService.h"
#include "utils/logging/ErrorLogAppender.h"
#include "utils/logging/ErrorLogFormatter.h"
#include "utils/logging/FileLogProcess.h"
#include "utils/logging/FileLogWorker.h"
#include "utils/logging/Log.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QProcess>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QTest>
#include <QTextStream>

#include <cerrno>
#include <cstdlib>
#include <thread>
#include <vector>

#ifdef Q_OS_UNIX
#    include <fcntl.h>
#    include <signal.h>
#    include <stdlib.h>
#    include <sys/resource.h>
#    include <sys/stat.h>
#    include <unistd.h>
#endif
#ifdef Q_OS_WIN
#    include <windows.h>
#endif

using namespace EasyKiConverter;

class TestLogging : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();

    // LogLevel 测试
    void testLogLevelToString();
    void testLogLevelFromString();

    // LogModule 测试
    void testLogModuleBitwise();
    void testLogModuleToString();
    void testLogModuleFromString();

    // LogRecord 测试
    void testLogRecordTimestamp();
    void testLogRecordShortFileName();

    // PatternFormatter 测试
    void testPatternFormatterBasic();
    void testPatternFormatterPlaceholders();
    void testPatternFormatterClone();

    // ConsoleAppender 测试
    void testConsoleAppenderCreation();
    void testConsoleAppenderColors();
    void testConsoleAppenderOutput();
    void testConsoleWorkerForwarding();
    void testStandaloneConsoleWorker();
#ifdef Q_OS_WIN
    void testWindowsConsoleWorker();
#endif
    void testConsoleColorsFollowDestination();
    void testConsoleFlushWaitsForInflightWrite();
    void testConsoleDestructorStopsBlockedPipe();
    void testConsoleDestructorWhenKillFails();
    void testConsoleDestructorStopsBlockedFile();
    void testConsoleReportsBrokenPipe();

    // FileAppender 测试
    void testFileAppenderCreation();
    void testFileInitializationFailureClose();
    void testFileAppenderWrite();
    void testFileAppenderRollOver();
    void testFileRapidRollOverPreservesRecords();
    void testFileRapidRollOverRetainsNewest();
    void testFileRollOverIgnoresTrailingNewline();
    void testFileRollOverLegacySequenceOrder();
    void testFileSingleFileRollOver();
    void testFileWriteFailurePreservesPath();
    void testFileRolloverRenameFailurePreservesContents();
    void testFileRolloverCleanupFailure();
    void testFileAsyncFlushAndClose();
    void testFileLogWorkerProtocol();
    void testFileLogWorkerBlockedWrite();
    void testLogWorkersExitWithParent();
    void testFileLogProcessController();
    void testFileCloseWaitsForFinalFlush();
    void testFileDestructorStopsBlockedWrite();
    void testFileDestructorWhenKillFails();
    void testFileWorkerReapedAfterRecovery();
    void testTransferredWorkerReapedAfterRecovery();
    void testFileAsyncFlushReportsWriteFailure();

    // Logger 测试
    void testLoggerSingleton();
    void testLoggerGlobalLevel();
    void testLoggerModuleLevel();
    void testLoggerShouldLog();
    void testLoggerLogRecord();
    void testLoggerAppenderManagement();
    void testLoggerProgressIgnoresLevel();
    void testIndependentErrorLevel();
    void testErrorLogRedaction();
    void testQtCredentialRedaction();
    void testOverlappingRedaction_data();
    void testOverlappingRedaction();
    void testUrlQuoteBoundaries();
    void testBasicAuthContext();
    void testExportRequestRedaction();
    void testNetworkErrorDiagnostics();
    void testWriteFailureDiagnostic();
    void testManualRetryDiagnostic();
    void testEmbeddedStepDiagnostic();
    void testDisplayVersion();
    void testServiceInitFatal();
#ifdef Q_OS_LINUX
    void testServiceInitFatalWriteFailure_data();
    void testServiceInitFatalWriteFailure();
    void testServiceInitFatalFullPipe_data();
    void testServiceInitFatalFullPipe();
    void testServiceInitFatalSyncFile_data();
    void testServiceInitFatalSyncFile();
#endif
    void testLongRedactionInputs();
    void testOversizedErrorMetadata();
    void testBulkErrorLog();
    void testDeferredErrorLog();
    void testDeferredOverflow();
    void testDeferredWorkerFailure();
    void testSharedExplicitProgressIsRedacted();
    void testFatalErrorFlushedBeforeAbort();
    void testSharedErrorLogConcurrentRotation();
    void testSharedErrorLogRetention();
    void testCustomAppenderWithoutTimedMethods();

    // 日志宏测试
    void testLogMacros();

    // QtLogAdapter 测试
    void testQtLogAdapter();

private:
    // m_tempLogPath：测试使用的文件系统路径。
    QString m_tempLogPath;
};

/**
 * @brief 验证 initTestCase 测试场景。
 */
void TestLogging::initTestCase() {
    m_tempLogPath = QDir::tempPath() + "/easykiconverter_test.log";

    // 清理之前的测试文件
    QFile::remove(m_tempLogPath);
}

/**
 * @brief 清理测试用例使用的资源。
 */
void TestLogging::cleanupTestCase() {
    // 清理测试文件
    QFile::remove(m_tempLogPath);

    // 清理 Logger 状态
    Logger::instance()->clearAppenders();
    Logger::instance()->clearAllModuleLevels();
}

// ========== LogLevel 测试 ==========

/**
 * @brief 验证 testLogLevelToString 测试场景。
 */
void TestLogging::testLogLevelToString() {
    QCOMPARE(logLevelToString(LogLevel::Trace), QString("TRACE"));
    QCOMPARE(logLevelToString(LogLevel::Debug), QString("DEBUG"));
    QCOMPARE(logLevelToString(LogLevel::Info), QString("INFO"));
    QCOMPARE(logLevelToString(LogLevel::Warn), QString("WARN"));
    QCOMPARE(logLevelToString(LogLevel::Error), QString("ERROR"));
    QCOMPARE(logLevelToString(LogLevel::Fatal), QString("FATAL"));
    QCOMPARE(logLevelToString(LogLevel::Off), QString("OFF"));
}

/**
 * @brief 验证 testLogLevelFromString 测试场景。
 */
void TestLogging::testLogLevelFromString() {
    QCOMPARE(logLevelFromString("TRACE"), LogLevel::Trace);
    QCOMPARE(logLevelFromString("debug"), LogLevel::Debug);
    QCOMPARE(logLevelFromString("INFO"), LogLevel::Info);
    QCOMPARE(logLevelFromString("Warning"), LogLevel::Warn);
    QCOMPARE(logLevelFromString("ERROR"), LogLevel::Error);
    QCOMPARE(logLevelFromString("FATAL"), LogLevel::Fatal);
    QCOMPARE(logLevelFromString("OFF"), LogLevel::Off);
    QCOMPARE(logLevelFromString("unknown"), LogLevel::Info);  // 默认
}

// ========== LogModule 测试 ==========

/**
 * @brief 验证 testLogModuleBitwise 测试场景。
 */
void TestLogging::testLogModuleBitwise() {
    // 测试位运算
    LogModule combined = LogModule::Network | LogModule::Export;
    QVERIFY(hasModule(combined, LogModule::Network));
    QVERIFY(hasModule(combined, LogModule::Export));
    QVERIFY(!hasModule(combined, LogModule::UI));

    // 测试 &= 运算
    LogModule result = combined & LogModule::Network;
    QVERIFY(hasModule(result, LogModule::Network));
    QVERIFY(!hasModule(result, LogModule::Export));
}

/**
 * @brief 验证 testLogModuleToString 测试场景。
 */
void TestLogging::testLogModuleToString() {
    QCOMPARE(logModuleToString(LogModule::Core), QString("Core"));
    QCOMPARE(logModuleToString(LogModule::Network), QString("Network"));
    QCOMPARE(logModuleToString(LogModule::Export), QString("Export"));
    QCOMPARE(logModuleToString(LogModule::None), QString("None"));
    QCOMPARE(logModuleToString(LogModule::All), QString("All"));
}

/**
 * @brief 验证 testLogModuleFromString 测试场景。
 */
void TestLogging::testLogModuleFromString() {
    QCOMPARE(logModuleFromString("CORE"), LogModule::Core);
    QCOMPARE(logModuleFromString("network"), LogModule::Network);
    QCOMPARE(logModuleFromString("Export"), LogModule::Export);
    QCOMPARE(logModuleFromString("unknown"), LogModule::Core);  // 默认
}

// ========== LogRecord 测试 ==========

/**
 * @brief 验证 testLogRecordTimestamp 测试场景。
 */
void TestLogging::testLogRecordTimestamp() {
    // record：当前回读的记录。
    LogRecord record;
    record.timestamp = QDateTime::currentMSecsSinceEpoch();

    // formatted：格式化后的日志文本。
    QString formatted = record.formattedTimestamp();
    QVERIFY(formatted.contains("20"));  // 年份
    QVERIFY(formatted.contains(":"));  // 时间分隔符
}

/**
 * @brief 验证 testLogRecordShortFileName 测试场景。
 */
void TestLogging::testLogRecordShortFileName() {
    // record：当前回读的记录。
    LogRecord record;

    // Unix 路径
    record.fileName = "/home/user/project/src/file.cpp";
    QCOMPARE(record.shortFileName(), QString("file.cpp"));

    // Windows 路径
    record.fileName = "C:\\Users\\test\\src\\file.cpp";
    QCOMPARE(record.shortFileName(), QString("file.cpp"));

    // 无路径
    record.fileName = "file.cpp";
    QCOMPARE(record.shortFileName(), QString("file.cpp"));
}

// ========== PatternFormatter 测试 ==========

/**
 * @brief 验证 testPatternFormatterBasic 测试场景。
 */
void TestLogging::testPatternFormatterBasic() {
    // formatter：负责生成日志文本的格式化器。
    PatternFormatter formatter;

    // record：当前回读的记录。
    LogRecord record;
    record.level = LogLevel::Info;
    record.module = LogModule::Network;
    record.message = "Test message";
    record.timestamp = QDateTime::currentMSecsSinceEpoch();
    record.threadId = reinterpret_cast<Qt::HANDLE>(0x1234);
    record.fileName = "test.cpp";
    record.line = 42;

    // result：测试得到的实际结果数据。
    QString result = formatter.format(record);
    QVERIFY(result.contains("INFO"));
    QVERIFY(result.contains("Network"));
    QVERIFY(result.contains("Test message"));
    QVERIFY(result.contains("test.cpp"));
    QVERIFY(result.contains("42"));
}

/**
 * @brief 验证 testPatternFormatterPlaceholders 测试场景。
 */
void TestLogging::testPatternFormatterPlaceholders() {
    PatternFormatter formatter("%{level} - %{module} - %{message}");

    // record：当前回读的记录。
    LogRecord record;
    record.level = LogLevel::Debug;
    record.module = LogModule::Export;
    record.message = "Hello World";
    record.timestamp = QDateTime::currentMSecsSinceEpoch();

    // result：测试得到的实际结果数据。
    QString result = formatter.format(record);
    QCOMPARE(result, QString("DEBUG - Export - Hello World"));
}

/**
 * @brief 验证 testPatternFormatterClone 测试场景。
 */
void TestLogging::testPatternFormatterClone() {
    PatternFormatter original("%{level} %{message}");
    // cloned：复制得到的日志记录。
    auto cloned = original.clone();

    QVERIFY(cloned != nullptr);

    // 验证克隆的格式化器能正常工作
    LogRecord record;
    record.level = LogLevel::Debug;
    record.message = "Test";
    record.timestamp = QDateTime::currentMSecsSinceEpoch();

    // originalResult：测试得到的实际结果数据。
    QString originalResult = original.format(record);
    // clonedResult：测试得到的实际结果数据。
    QString clonedResult = cloned->format(record);
    QCOMPARE(originalResult, clonedResult);
}

// ========== ConsoleAppender 测试 ==========

/**
 * @brief 验证 testConsoleAppenderCreation 测试场景。
 */
void TestLogging::testConsoleAppenderCreation() {
    // termBefore：变更颜色设置前的终端状态。
    const QByteArray termBefore = qgetenv("TERM");
    ConsoleAppender appender(true);
    // useColors() 可能返回 false，取决于控制台支持
    // 重要的是构造函数不会崩溃
    QCOMPARE(qgetenv("TERM"), termBefore);

    ConsoleAppender appenderNoColor(false);
    QVERIFY(!appenderNoColor.useColors());
}

/**
 * @brief 验证 testConsoleAppenderColors 测试场景。
 */
void TestLogging::testConsoleAppenderColors() {
    ConsoleAppender appender(true);

    // 设置自定义颜色
    appender.setLevelColor(LogLevel::Error, "\033[31m");
    appender.setLevelBackground(LogLevel::Fatal, "\033[41m");

    // 验证不会崩溃
    LogRecord record;
    record.level = LogLevel::Info;
    record.message = "Test";
    appender.append(record, "Test message");

    appender.flush();
}

/**
 * @brief 对比独立进程中同步与异步日志的正文及输出流。
 */
void TestLogging::testConsoleAppenderOutput() {
    // mode：本轮验证的同步或异步输出模式。
    for (const QString& mode : {QStringLiteral("sync"), QStringLiteral("async")}) {
        QProcess process;  ///< 隔离 stdout 和 stderr 的日志测试进程。
        process.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--console-probe"), mode});
        QVERIFY(process.waitForFinished(10000));
        QCOMPARE(process.exitCode(), 0);
        QByteArray output = process.readAllStandardOutput();  ///< 标准输出捕获的日志。
        QByteArray error = process.readAllStandardError();  ///< 标准错误捕获的日志。
        output.replace("\r\n", "\n");
        error.replace("\r\n", "\n");
        QCOMPARE(output, QStringLiteral("普通日志 HELLO\n").toUtf8());
        QCOMPARE(error, QStringLiteral("错误日志 ERROR\n").toUtf8());
    }
}

/**
 * @brief 验证两个辅助进程分别继承标准输出和标准错误，确认消息不混入日志流。
 */
void TestLogging::testConsoleWorkerForwarding() {
    QProcess process;  ///< 同时启用两个控制台辅助进程的测试进程。
    process.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--console-worker-probe")});
    QVERIFY(process.waitForFinished(10000));
    QCOMPARE(process.exitStatus(), QProcess::NormalExit);
    QCOMPARE(process.exitCode(), 0);
    QByteArray output = process.readAllStandardOutput();  ///< 测试进程的标准输出。
    QByteArray error = process.readAllStandardError();  ///< 测试进程的标准错误。
    output.replace("\r\n", "\n");
    error.replace("\r\n", "\n");
    QCOMPARE(output, QStringLiteral("普通日志 HELLO\n").toUtf8());
    QCOMPARE(error, QStringLiteral("错误日志 ERROR\n").toUtf8());
}

/**
 * @brief 验证独立控制台辅助程序通过另一条标准流确认原始 UTF-8 输出。
 */
void TestLogging::testStandaloneConsoleWorker() {
#ifdef EASYKI_LOG_WORKER_EXECUTABLE
    // isError：分别验证标准输出和标准错误作为日志目标。
    for (const bool isError : {false, true}) {
        QProcess process;  ///< 被测独立控制台辅助程序。
        process.setReadChannel(isError ? QProcess::StandardOutput : QProcess::StandardError);
        process.start(QString::fromUtf8(EASYKI_LOG_WORKER_EXECUTABLE),
                      {QStringLiteral("--internal-console-writer"),
                       isError ? QStringLiteral("stderr") : QStringLiteral("stdout")});
        QVERIFY(process.waitForStarted(5000));
        const auto exchange = [&process](const QJsonObject& request) {  ///< 发送请求并等待确认。
            const QByteArray line = QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n';  ///< 请求字节。
            if (process.write(line) != line.size())
                return false;
            while (!process.canReadLine()) {
                if (!process.waitForReadyRead(5000))
                    return false;
            }
            return QJsonDocument::fromJson(process.readLine()).object().value(QStringLiteral("ok")).toBool();
        };
        QVERIFY(exchange({{QStringLiteral("op"), QStringLiteral("open")}}));
        const QByteArray output = QStringLiteral("首字节 UTF-8\n").toUtf8();  ///< 待核对的原始日志字节。
        QVERIFY(exchange({{QStringLiteral("op"), QStringLiteral("append")},
                          {QStringLiteral("data"), QString::fromLatin1(output.toBase64())}}));
        QVERIFY(exchange({{QStringLiteral("op"), QStringLiteral("close")}}));
        QVERIFY(process.waitForFinished(5000));
        QCOMPARE(process.exitCode(), 0);
        QByteArray actual = isError ? process.readAllStandardError() : process.readAllStandardOutput();  ///< 目标流。
        actual.replace("\r\n", "\n");
        QCOMPARE(actual, output);
    }
#else
    QSKIP("未构建独立日志辅助程序");
#endif
}

#ifdef Q_OS_WIN
/**
 * @brief 验证异步输出能写入分别指定的真实 Windows 控制台缓冲区。
 */
void TestLogging::testWindowsConsoleWorker() {
    QProcess process;  ///< 在独立进程中分配和检查控制台，避免更改测试进程的标准句柄。
    process.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--windows-console-probe")});
    QVERIFY(process.waitForFinished(15000));
    QCOMPARE(process.exitStatus(), QProcess::NormalExit);
    if (process.exitCode() == 77)
        QSKIP("当前 Windows 会话无法创建控制台缓冲区");
    QCOMPARE(process.exitCode(), 0);
}
#endif

/**
 * @brief 验证仅连接终端的输出流带颜色，另一重定向流保持纯文本。
 */
void TestLogging::testConsoleColorsFollowDestination() {
#ifdef Q_OS_UNIX
    // mode：本轮验证的同步或异步彩色输出模式。
    for (const QString& mode : {QStringLiteral("color"), QStringLiteral("color-async")}) {
        // errorTerminal：是否将标准错误连接到伪终端。
        for (const bool errorTerminal : {false, true}) {
            const int master = posix_openpt(O_RDWR | O_NOCTTY | O_NONBLOCK);  ///< 伪终端主设备。
            QVERIFY(master >= 0);
            const auto releaseMaster = qScopeGuard([master]() { close(master); });  ///< 退出本轮时关闭主设备。
            QCOMPARE(grantpt(master), 0);
            QCOMPARE(unlockpt(master), 0);
            const QString slave = QString::fromLocal8Bit(ptsname(master));  ///< 子进程使用的终端设备。
            // macOS 关闭最后一个从设备时可能丢弃未读输出，保持从设备打开直到读取完成。
            const int keeper = open(QFile::encodeName(slave).constData(), O_RDWR | O_NOCTTY | O_CLOEXEC);
            ///< 维持伪终端连接的从设备句柄。
            QVERIFY(keeper >= 0);
            const auto releaseSlave = qScopeGuard([keeper]() { close(keeper); });  ///< 读取完成后释放从设备。
            QProcess process;  ///< 一路连接终端、另一路连接管道的测试进程。
            QProcessEnvironment env = QProcessEnvironment::systemEnvironment();  ///< 子进程终端环境。
            env.insert(QStringLiteral("TERM"), QStringLiteral("xterm"));
            process.setProcessEnvironment(env);
            if (errorTerminal)
                process.setStandardErrorFile(slave);
            else
                process.setStandardOutputFile(slave);
            process.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--console-probe"), mode});
            QVERIFY(process.waitForFinished(10000));
            QCOMPARE(process.exitCode(), 0);
            char buffer[4096];  ///< 从伪终端读取输出的缓冲区。
            const ssize_t size = read(master, buffer, sizeof(buffer));  ///< 伪终端返回的字节数。
            QVERIFY(size > 0);
            const QByteArray terminalOutput(buffer, static_cast<int>(size));  ///< 连接终端的日志内容。
            const QByteArray redirectedOutput = errorTerminal ? process.readAllStandardOutput()
                                                              : process.readAllStandardError();  ///< 管道中的日志内容。
            QVERIFY(terminalOutput.contains("\033["));
            QVERIFY(!redirectedOutput.contains("\033["));
            QVERIFY(redirectedOutput.contains(errorTerminal ? "HELLO" : "ERROR"));
        }
    }
#else
    QSKIP("伪终端颜色隔离测试仅在 Unix 平台运行");
#endif
}

/**
 * @brief 验证阻塞管道中的在途写入不会被误判为已刷新，并保留溢出诊断。
 */
void TestLogging::testConsoleFlushWaitsForInflightWrite() {
#ifdef Q_OS_UNIX
    QTemporaryDir temp;  ///< 测试命名管道所在目录。
    QVERIFY(temp.isValid());
    const QByteArray fifo = QFile::encodeName(temp.filePath(QStringLiteral("stdout.fifo")));  ///< 管道路径。
    QCOMPARE(mkfifo(fifo.constData(), 0600), 0);
    const int reader = open(fifo.constData(), O_RDONLY | O_NONBLOCK);  ///< 不预先读取的管道接收端。
    QVERIFY(reader >= 0);
    QProcess process;  ///< 输出至受控管道的日志探针。
    process.setReadChannel(QProcess::StandardError);
    process.setStandardOutputFile(QFile::decodeName(fifo));
    process.start(QCoreApplication::applicationFilePath(),
                  {QStringLiteral("--console-probe"), QStringLiteral("blocked")});
    QVERIFY(process.waitForStarted());
    QVERIFY(process.waitForReadyRead(5000));
    QCOMPARE(process.readAllStandardError(), QByteArray("TIMEOUT\n"));
    QByteArray captured;  ///< 持续读取的控制台数据。
    QElapsedTimer timer;  ///< 等待子进程退出的时限。
    timer.start();
    while (process.state() != QProcess::NotRunning && timer.elapsed() < 15000) {
        char buffer[65536];  ///< 从管道读取数据的缓冲区。
        const ssize_t count = read(reader, buffer, sizeof(buffer));  ///< 本次读取的字节数。
        if (count > 0)
            captured.append(buffer, static_cast<int>(count));
        process.waitForFinished(1);
    }
    char buffer[65536];  ///< 读取进程结束后的剩余输出。
    ssize_t count = 0;  ///< 剩余输出的字节数。
    while ((count = read(reader, buffer, sizeof(buffer))) > 0)
        captured.append(buffer, static_cast<int>(count));
    close(reader);
    QVERIFY(process.state() == QProcess::NotRunning);
    QCOMPARE(process.exitCode(), 0);
    QVERIFY(captured.contains("Log queue overflow"));
    QVERIFY(captured.contains("LAST_MESSAGE"));
    QVERIFY(!captured.contains("AFTER_CLOSE"));
#else
    QSKIP("受控管道测试仅在 Unix 平台运行");
#endif
}

/**
 * @brief 验证 Linux 管道持续不读取时，析构能够协作中止在途写入。
 */
void TestLogging::testConsoleDestructorStopsBlockedPipe() {
#ifdef Q_OS_LINUX
    QTemporaryDir temp;  ///< 测试命名管道所在目录。
    QVERIFY(temp.isValid());
    const QByteArray fifo = QFile::encodeName(temp.filePath(QStringLiteral("stdout.fifo")));  ///< 管道路径。
    QCOMPARE(mkfifo(fifo.constData(), 0600), 0);
    const int reader = open(fifo.constData(), O_RDONLY | O_NONBLOCK);  ///< 持续不读取数据的接收端。
    QVERIFY(reader >= 0);
    QProcess process;  ///< 析构期间输出管道始终阻塞的子进程。
    process.setReadChannel(QProcess::StandardError);
    process.setStandardOutputFile(QFile::decodeName(fifo));
    process.start(QCoreApplication::applicationFilePath(),
                  {QStringLiteral("--console-probe"), QStringLiteral("blocked-exit")});
    QVERIFY(process.waitForStarted());
    QVERIFY(process.waitForReadyRead(5000));
    QCOMPARE(process.readAllStandardError(), QByteArray("TIMEOUT\n"));
    const bool finished = process.waitForFinished(6000);  ///< 不释放管道时进程是否在时限内退出。
    if (!finished) {
        process.kill();
        process.waitForFinished();
    }
    close(reader);
    QVERIFY(finished);
    QCOMPARE(process.exitCode(), 0);
#else
    QSKIP("非阻塞管道析构测试当前仅支持 Linux");
#endif
}

/**
 * @brief 终止受阻控制台子进程失败时，输出器析构不能无限等待。
 */
void TestLogging::testConsoleDestructorWhenKillFails() {
#ifdef Q_OS_LINUX
    QTemporaryDir temp;  ///< 隔离受控的标准输出管道。
    QVERIFY(temp.isValid());
    const QByteArray fifo = QFile::encodeName(temp.filePath(QStringLiteral("stdout.fifo")));  ///< 管道路径。
    QCOMPARE(mkfifo(fifo.constData(), 0600), 0);
    const int reader = open(fifo.constData(), O_RDONLY | O_NONBLOCK);  ///< 始终不读取的管道接收端。
    QVERIFY(reader >= 0);
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();  ///< 控制终止失败的环境。
    environment.insert(QStringLiteral("LD_PRELOAD"), QString::fromUtf8(EASYKI_TEST_LOG_INTERCEPT));
    environment.insert(QStringLiteral("EASYKI_TEST_DENY_KILL"), QStringLiteral("1"));
    QProcess process;  ///< 标准输出受阻并且不能终止辅助进程的测试进程。
    process.setProcessEnvironment(environment);
    process.setStandardOutputFile(QFile::decodeName(fifo));
    process.start(QCoreApplication::applicationFilePath(),
                  {QStringLiteral("--console-probe"), QStringLiteral("blocked-exit")});
    QVERIFY(process.waitForStarted());
    const bool finished = process.waitForFinished(8000);  ///< 终止失败时是否仍能有界退出。
    if (!finished) {
        process.kill();
        process.waitForFinished();
    }
    close(reader);
    QVERIFY(finished);
    QCOMPARE(process.exitStatus(), QProcess::NormalExit);
    QCOMPARE(process.exitCode(), 0);
    QVERIFY(process.readAllStandardError().contains("TIMEOUT\n"));
#else
    QSKIP("受控终止失败测试当前仅支持 Linux");
#endif
}

/**
 * @brief 控制台重定向到持续阻塞的普通文件时，析构能够回收辅助进程并退出。
 */
void TestLogging::testConsoleDestructorStopsBlockedFile() {
#ifdef Q_OS_LINUX
    // 分别验证标准输出和标准错误被重定向到受阻文件的情况。
    for (const bool isError : {false, true}) {
        QTemporaryDir temp;  ///< 重定向文件和释放标记所在目录。
        QVERIFY(temp.isValid());
        const QString path = temp.filePath(QStringLiteral("console.log"));  ///< 模拟阻塞的标准输出文件。
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();  ///< 子进程的受控故障环境。
        environment.insert(QStringLiteral("LD_PRELOAD"), QString::fromUtf8(EASYKI_TEST_LOG_INTERCEPT));
        environment.insert(QStringLiteral("EASYKI_TEST_BLOCK_LOG"), path);
        environment.insert(QStringLiteral("EASYKI_TEST_RELEASE_FILE"), temp.filePath(QStringLiteral("never-release")));
        QProcess process;  ///< 重定向标准输出并测试析构的子进程。
        process.setProcessEnvironment(environment);
        process.setReadChannel(isError ? QProcess::StandardOutput : QProcess::StandardError);
        if (isError)
            process.setStandardErrorFile(path);
        else
            process.setStandardOutputFile(path);
        process.start(QCoreApplication::applicationFilePath(),
                      {QStringLiteral("--console-probe"),
                       isError ? QStringLiteral("blocked-error-exit") : QStringLiteral("blocked-exit")});
        QVERIFY(process.waitForStarted());
        QVERIFY(process.waitForReadyRead(5000));
        QCOMPARE(isError ? process.readAllStandardOutput() : process.readAllStandardError(), QByteArray("TIMEOUT\n"));
        const bool finished = process.waitForFinished(6000);  ///< 不解除文件阻塞时子进程是否按时退出。
        if (!finished) {
            QFile release(temp.filePath(QStringLiteral("never-release")));  ///< 失败时释放故障进程。
            if (release.open(QIODevice::WriteOnly))
                release.close();
            process.kill();
            process.waitForFinished();
        }
        QVERIFY(finished);
        QCOMPARE(process.exitStatus(), QProcess::NormalExit);
        QCOMPARE(process.exitCode(), 0);
    }
#else
    QSKIP("受控控制台文件阻塞测试当前仅支持 Linux");
#endif
}

/**
 * @brief 验证管道读取端关闭时，异步写入报告失败而非被 SIGPIPE 终止。
 */
void TestLogging::testConsoleReportsBrokenPipe() {
#ifdef Q_OS_LINUX
    QTemporaryDir temp;  ///< 测试命名管道所在目录。
    QVERIFY(temp.isValid());
    const QByteArray fifo = QFile::encodeName(temp.filePath(QStringLiteral("broken.fifo")));  ///< 管道路径。
    QCOMPARE(mkfifo(fifo.constData(), 0600), 0);
    const int reader = open(fifo.constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);  ///< 待关闭的管道接收端。
    QVERIFY(reader >= 0);
    QProcess process;  ///< 在读取端关闭后输出日志的子进程。
    process.setReadChannel(QProcess::StandardError);
    process.setStandardOutputFile(QFile::decodeName(fifo));
    process.start(QCoreApplication::applicationFilePath(),
                  {QStringLiteral("--console-probe"), QStringLiteral("broken-pipe")});
    QVERIFY(process.waitForStarted());
    QVERIFY(process.waitForReadyRead(5000));
    QCOMPARE(process.readAllStandardError(), QByteArray("READY\n"));
    close(reader);
    QCOMPARE(process.write("x", 1), qint64(1));
    QVERIFY(process.waitForFinished(5000));
    QCOMPARE(process.exitStatus(), QProcess::NormalExit);
    QCOMPARE(process.exitCode(), 0);
#else
    QSKIP("独立管道写入和 SIGPIPE 测试当前仅支持 Linux");
#endif
}

/**
 * @brief 验证文件初始化失败后刷新和重复关闭均报告失败并保留原因。
 */
void TestLogging::testFileInitializationFailureClose() {
    QTemporaryDir temp;  ///< 用作无效文件目标的现有目录。
    QVERIFY(temp.isValid());
    // async：分别检查同步和异步初始化失败。
    for (const bool async : {false, true}) {
        FileAppender appender(temp.path(), 1024, 3, async);  ///< 目标是目录，不能作为日志文件打开。
        QVERIFY(!appender.isValidPath());
        const QString error = appender.lastError();  ///< 初始化失败的原始诊断。
        QVERIFY(error.contains(temp.path()));
        QVERIFY(!appender.flushWithTimeout(5000));
        QVERIFY(!appender.closeWithTimeout(5000));
        QVERIFY(!appender.closeWithTimeout(5000));
        QCOMPARE(appender.lastError(), error);
    }
}

/**
 * @brief 验证异步文件刷新与关闭均保留最后一条已接受记录。
 */
void TestLogging::testFileAsyncFlushAndClose() {
    QTemporaryDir temp;  ///< 独立日志目录。
    QVERIFY(temp.isValid());
    const QString path = temp.filePath(QStringLiteral("async.log"));  ///< 异步日志路径。
    FileAppender appender(path, 10 * 1024 * 1024, 3, true);  ///< 被测异步文件输出器。
    QVERIFY(appender.isValidPath());
    appender.setMaxQueueSize(0);
    LogRecord record;  ///< 通用测试记录。
    // index：本轮生成的记录序号。
    for (int index = 0; index < 200; ++index)
        appender.append(record, QStringLiteral("record-%1").arg(index));
    QVERIFY(appender.flushWithTimeout(5000));
    QFile file(path);  ///< 用于验证刷新结果的文件。
    QVERIFY(file.open(QIODevice::ReadOnly | QIODevice::Text));
    QVERIFY(file.readAll().contains("record-199\n"));
    file.close();
    appender.append(record, QStringLiteral("final-record"));
    appender.close();
    appender.append(record, QStringLiteral("after-close"));
    appender.close();
    QVERIFY(file.open(QIODevice::ReadOnly | QIODevice::Text));
    const QByteArray content = file.readAll();  ///< 关闭后的完整日志内容。
    QVERIFY(content.endsWith("final-record\n"));
    QVERIFY(!content.contains("after-close"));
}

/**
 * @brief 验证内部文件日志进程的初始化、批量写入、刷新及关闭协议。
 */
void TestLogging::testFileLogWorkerProtocol() {
    QTemporaryDir temp;  ///< 隔离辅助进程输出的日志目录。
    QVERIFY(temp.isValid());
    const QString path = temp.filePath(QStringLiteral("worker.log"));  ///< 辅助进程使用的日志路径。
    QProcess process;  ///< 运行内部文件日志协议的独立进程。
    process.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--internal-log-writer")});
    QVERIFY(process.waitForStarted());
    const auto exchange = [&process](const QJsonObject& request) {  ///< 发送请求并读取单条应答。
        QByteArray line = QJsonDocument(request).toJson(QJsonDocument::Compact);  ///< 序列化后的请求。
        line.append('\n');
        if (process.write(line) != line.size() || !process.waitForReadyRead(5000))
            return QJsonObject{};
        const QByteArray response = process.readLine();  ///< 辅助进程返回的应答。
        return QJsonDocument::fromJson(response).object();
    };
    QVERIFY(exchange({{QStringLiteral("op"), QStringLiteral("open")},
                      {QStringLiteral("path"), path},
                      {QStringLiteral("max_size"), 1048576},
                      {QStringLiteral("max_files"), 3}})
                .value(QStringLiteral("ok"))
                .toBool());
    QVERIFY(exchange({{QStringLiteral("op"), QStringLiteral("append")},
                      {QStringLiteral("messages"), QJsonArray{QStringLiteral("第一条"), QStringLiteral("last")}}})
                .value(QStringLiteral("ok"))
                .toBool());
    QVERIFY(exchange({{QStringLiteral("op"), QStringLiteral("flush")}}).value(QStringLiteral("ok")).toBool());
    QVERIFY(exchange({{QStringLiteral("op"), QStringLiteral("close")}}).value(QStringLiteral("ok")).toBool());
    QVERIFY(process.waitForFinished(5000));
    QCOMPARE(process.exitCode(), 0);
    QFile file(path);  ///< 回读辅助进程写出的文件。
    QVERIFY(file.open(QIODevice::ReadOnly | QIODevice::Text));
    QCOMPARE(file.readAll(), QStringLiteral("第一条\nlast\n").toUtf8());

    QProcess invalid;  ///< 日志文件无法打开的辅助进程。
    invalid.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--internal-log-writer")});
    QVERIFY(invalid.waitForStarted());
    const QJsonObject openInvalid{{QStringLiteral("op"), QStringLiteral("open")},
                                  {QStringLiteral("path"), temp.path()},
                                  {QStringLiteral("max_size"), 1048576},
                                  {QStringLiteral("max_files"), 3}};  ///< 将目录作为日志文件的无效请求。
    const QByteArray invalidLine = QJsonDocument(openInvalid).toJson(QJsonDocument::Compact) + '\n';  ///< 请求字节。
    QCOMPARE(invalid.write(invalidLine), qint64(invalidLine.size()));
    QVERIFY(invalid.waitForFinished(5000));
    QCOMPARE(invalid.exitCode(), 2);
    const QJsonObject error = QJsonDocument::fromJson(invalid.readAllStandardOutput()).object();  ///< 初始化错误应答。
    QVERIFY(!error.value(QStringLiteral("ok")).toBool());
    QVERIFY(error.value(QStringLiteral("error")).toString().contains(temp.path()));
}

/**
 * @brief 子进程设备持续阻塞时，父进程可以终止并回收该子进程。
 */
void TestLogging::testFileLogWorkerBlockedWrite() {
#ifdef Q_OS_LINUX
    QTemporaryDir temp;  ///< 故障设备和释放标记所在目录。
    QVERIFY(temp.isValid());
    const QString path = temp.filePath(QStringLiteral("worker.log"));  ///< 模拟阻塞的日志路径。
    const QString release = temp.filePath(QStringLiteral("release"));  ///< 保持不存在的写入释放标记。
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();  ///< 子进程的故障注入环境。
    environment.insert(QStringLiteral("LD_PRELOAD"), QString::fromUtf8(EASYKI_TEST_LOG_INTERCEPT));
    environment.insert(QStringLiteral("EASYKI_TEST_BLOCK_LOG"), path);
    environment.insert(QStringLiteral("EASYKI_TEST_RELEASE_FILE"), release);
    QProcess process;  ///< 写入会持续阻塞的辅助进程。
    process.setProcessEnvironment(environment);
    process.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--internal-log-writer")});
    QVERIFY(process.waitForStarted());
    const QJsonObject open{{QStringLiteral("op"), QStringLiteral("open")},
                           {QStringLiteral("path"), path},
                           {QStringLiteral("max_size"), 1048576},
                           {QStringLiteral("max_files"), 3}};  ///< 初始化日志文件的请求。
    const QByteArray openLine = QJsonDocument(open).toJson(QJsonDocument::Compact) + '\n';  ///< 初始化请求字节。
    QCOMPARE(process.write(openLine), qint64(openLine.size()));
    QVERIFY(process.waitForReadyRead(5000));
    QVERIFY(QJsonDocument::fromJson(process.readLine()).object().value(QStringLiteral("ok")).toBool());
    const QJsonObject append{{QStringLiteral("op"), QStringLiteral("append")},
                             {QStringLiteral("messages"), QJsonArray{QStringLiteral("blocked")}}};  ///< 写入请求。
    const QByteArray appendLine = QJsonDocument(append).toJson(QJsonDocument::Compact) + '\n';  ///< 写入请求字节。
    QCOMPARE(process.write(appendLine), qint64(appendLine.size()));
    QVERIFY(!process.waitForReadyRead(300));
    QCOMPARE(process.state(), QProcess::Running);
    process.kill();
    QVERIFY(process.waitForFinished(5000));
    QCOMPARE(process.exitStatus(), QProcess::CrashExit);
#else
    QSKIP("受控文件写入阻塞测试当前仅支持 Linux");
#endif
}

/**
 * @brief 父进程被强制终止时，设备写入受阻的辅助进程也应退出。
 */
void TestLogging::testLogWorkersExitWithParent() {
#ifdef Q_OS_LINUX
    // 分别验证文件日志和标准错误日志子进程。
    for (const QString& mode : {QStringLiteral("file"), QStringLiteral("console")}) {
        QTemporaryDir temp;  ///< 故障设备及同步标记所在目录。
        QVERIFY(temp.isValid());
        const QString path = temp.filePath(QStringLiteral("blocked.log"));  ///< 受阻设备路径。
        const QString notified = temp.filePath(QStringLiteral("blocked"));  ///< 写入开始阻塞的通知文件。
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();  ///< 故障注入环境。
        environment.insert(QStringLiteral("LD_PRELOAD"), QString::fromUtf8(EASYKI_TEST_LOG_INTERCEPT));
        environment.insert(QStringLiteral("EASYKI_TEST_BLOCK_LOG"), path);
        environment.insert(QStringLiteral("EASYKI_TEST_RELEASE_FILE"), temp.filePath(QStringLiteral("never-release")));
        environment.insert(QStringLiteral("EASYKI_TEST_BLOCK_NOTIFY"), notified);
        QProcess parent;  ///< 启动并持有受阻辅助进程的父进程。
        const auto cleanup = qScopeGuard([&]() {
            QFile release(temp.filePath(QStringLiteral("never-release")));  ///< 提前失败时释放受阻辅助进程。
            if (release.open(QIODevice::WriteOnly))
                release.close();
            if (parent.state() != QProcess::NotRunning) {
                parent.kill();
                parent.waitForFinished();
            }
        });  ///< 确保断言失败时不遗留受控测试进程。
        parent.setProcessEnvironment(environment);
        parent.setStandardErrorFile(path);
        parent.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--parent-exit-probe"), mode, path});
        QVERIFY(parent.waitForStarted());
        QVERIFY(parent.waitForReadyRead(5000));
        bool parsed = false;  ///< 辅助进程编号是否成功解析。
        const qint64 childPid = parent.readLine().trimmed().toLongLong(&parsed);  ///< 待观察的辅助进程编号。
        QVERIFY(parsed && childPid > 1);
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(notified), 5000);
        parent.kill();
        QVERIFY(parent.waitForFinished(5000));
        const QString statPath = QStringLiteral("/proc/%1/stat").arg(childPid);  ///< Linux 子进程状态文件。
        QElapsedTimer timer;  ///< 等待受阻子进程退出的时限。
        timer.start();
        bool running = true;  ///< 子进程是否仍处于非僵尸状态。
        while (running && timer.elapsed() < 5000) {
            QFile status(statPath);  ///< 待读取的内核进程状态。
            if (!status.open(QIODevice::ReadOnly)) {
                running = false;
                break;
            }
            const QByteArray data = status.readAll();  ///< 进程状态记录。
            const qsizetype end = data.lastIndexOf(')');  ///< 进程名后的状态字段位置。
            running = end < 0 || data.mid(end + 2, 1) != QByteArrayLiteral("Z");
            if (running)
                QTest::qWait(20);
        }
        if (running) {
            QFile release(temp.filePath(QStringLiteral("never-release")));  ///< 测试失败时释放故障进程。
            if (release.open(QIODevice::WriteOnly))
                release.close();
            ::kill(static_cast<pid_t>(childPid), SIGKILL);
        }
        QVERIFY(!running);
    }
    QProcessEnvironment staleEnvironment = QProcessEnvironment::systemEnvironment();  ///< 模拟启动期间父进程已退出。
    staleEnvironment.insert(QStringLiteral("EASYKI_LOG_PARENT_PID"),
                            QString::number(QCoreApplication::applicationPid() + 1));
    QProcess stale;  ///< 父进程身份不再匹配的辅助进程。
    stale.setProcessEnvironment(staleEnvironment);
    stale.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--internal-log-writer")});
    QVERIFY(stale.waitForFinished(5000));
    QCOMPARE(stale.exitStatus(), QProcess::NormalExit);
    QCOMPARE(stale.exitCode(), 2);
    QVERIFY(stale.readAllStandardOutput().isEmpty());
#else
    QSKIP("父进程退出信号测试当前仅支持 Linux");
#endif
}

/**
 * @brief 验证子进程控制器确认输出、报告初始化错误并响应协作取消。
 */
void TestLogging::testFileLogProcessController() {
    QTemporaryDir temp;  ///< 隔离控制器输出的临时目录。
    QVERIFY(temp.isValid());
    const QString path = temp.filePath(QStringLiteral("controlled.log"));  ///< 正常输出的日志文件。
    FileLogProcess controller;  ///< 正常初始化和关闭的日志进程控制器。
    QVERIFY2(controller.open(path, 1048576, 3, 5000), qPrintable(controller.lastError()));
    QVERIFY2(controller.append(QJsonArray{QStringLiteral("第一条"), QStringLiteral("最后一条")}, 5000),
             qPrintable(controller.lastError()));
    QVERIFY(controller.flush(5000));
    QVERIFY2(controller.close(5000), qPrintable(controller.lastError()));
    QFile file(path);  ///< 验证子进程确认后实际落盘的日志。
    QVERIFY(file.open(QIODevice::ReadOnly | QIODevice::Text));
    QCOMPARE(file.readAll(), QStringLiteral("第一条\n最后一条\n").toUtf8());

    FileLogProcess invalid;  ///< 日志文件初始化失败的控制器。
    QVERIFY(!invalid.open(temp.path(), 1048576, 3, 5000));
    QVERIFY(invalid.lastError().contains(temp.path()));
#ifdef Q_OS_LINUX
    const QString blockedPath = temp.filePath(QStringLiteral("blocked-controller.log"));  ///< 被控阻塞的日志文件。
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();  ///< 写入故障注入环境。
    environment.insert(QStringLiteral("LD_PRELOAD"), QString::fromUtf8(EASYKI_TEST_LOG_INTERCEPT));
    environment.insert(QStringLiteral("EASYKI_TEST_BLOCK_LOG"), blockedPath);
    environment.insert(QStringLiteral("EASYKI_TEST_RELEASE_FILE"), temp.filePath(QStringLiteral("never-release")));
    std::atomic_bool cancel{false};  ///< 由另一个线程触发的取消标志。
    FileLogProcess blocked(&cancel, environment);  ///< 正在等待阻塞设备的控制器。
    QVERIFY2(blocked.open(blockedPath, 1048576, 3, 5000), qPrintable(blocked.lastError()));
    QThread* trigger = QThread::create([&cancel]() {
        QThread::msleep(150);
        cancel.store(true);
    });  ///< 在写入开始后请求协作取消的线程。
    trigger->start();
    const bool written = blocked.append(QJsonArray{QStringLiteral("blocked")});  ///< 受阻写入的结果。
    trigger->wait();
    delete trigger;
    QVERIFY(!written);
    QVERIFY(blocked.lastError().contains(QStringLiteral("cancelled")));
    QVERIFY(blocked.terminate());
#endif
}

/**
 * @brief 在途写入受阻时刷新和关闭按时返回，恢复后保留未被队列策略丢弃的日志。
 */
void TestLogging::testFileCloseWaitsForFinalFlush() {
#ifdef Q_OS_LINUX
    // 分别验证关闭、刷新和队列溢出时的在途文件写入。
    for (const QString& mode : {QStringLiteral("--file-close-probe"),
                                QStringLiteral("--file-flush-probe"),
                                QStringLiteral("--file-overflow-probe")}) {
        QTemporaryDir temp;  ///< 受控日志及释放标记所在目录。
        QVERIFY(temp.isValid());
        const QString logPath = temp.filePath(QStringLiteral("blocked.log"));  ///< 被控制写入的日志文件。
        const QString releasePath = temp.filePath(QStringLiteral("release"));  ///< 恢复设备写入的标记文件。
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();  ///< 子进程的受控环境。
        environment.insert(QStringLiteral("LD_PRELOAD"), QString::fromUtf8(EASYKI_TEST_LOG_INTERCEPT));
        environment.insert(QStringLiteral("EASYKI_TEST_BLOCK_LOG"), logPath);
        environment.insert(QStringLiteral("EASYKI_TEST_RELEASE_FILE"), releasePath);
        environment.insert(QStringLiteral("EASYKI_TEST_BLOCK_NOTIFY"), temp.filePath(QStringLiteral("blocked")));
        QProcess process;  ///< 调用异步文件限时关闭的独立进程。
        const auto cleanup = qScopeGuard([&]() {
            QFile release(releasePath);  ///< 断言失败时释放受阻的辅助进程。
            if (release.open(QIODevice::WriteOnly))
                release.close();
            if (process.state() != QProcess::NotRunning) {
                process.kill();
                process.waitForFinished();
            }
        });  ///< 保证测试失败时清理受控进程。
        process.setProcessEnvironment(environment);
        process.setReadChannel(QProcess::StandardError);
        process.start(QCoreApplication::applicationFilePath(), {mode, logPath});
        QVERIFY(process.waitForStarted());
        QVERIFY(process.waitForReadyRead(5000));
        QCOMPARE(process.readAllStandardError(), QByteArray("TIMEOUT\n"));
        QFile release(releasePath);  ///< 创建后允许写入继续的标记文件。
        QVERIFY(release.open(QIODevice::WriteOnly));
        release.close();
        QCOMPARE(process.write("x", 1), qint64(1));
        QVERIFY(process.waitForFinished(5000));
        QCOMPARE(process.exitStatus(), QProcess::NormalExit);
        QCOMPARE(process.exitCode(), 0);
        QFile log(logPath);  ///< 验证设备恢复后完成刷新的文件。
        QVERIFY(log.open(QIODevice::ReadOnly));
        const QByteArray contents = log.readAll();  ///< 最终写入并刷新的日志内容。
        QVERIFY(contents.contains("final-file-record\n"));
        QVERIFY(!contents.contains("after-close"));
        if (mode == QStringLiteral("--file-overflow-probe")) {
            QVERIFY(contents.contains("Log queue overflow"));
            QVERIFY(contents.contains("LAST_FILE_MESSAGE\n"));
        }
    }
#else
    QSKIP("受控文件写入拦截测试当前仅支持 Linux");
#endif
}

/**
 * @brief 文件写入持续阻塞时，关闭超时后的析构能够回收日志进程并退出。
 */
void TestLogging::testFileDestructorStopsBlockedWrite() {
#ifdef Q_OS_LINUX
    QTemporaryDir temp;  ///< 受控日志设备的临时目录。
    QVERIFY(temp.isValid());
    const QString path = temp.filePath(QStringLiteral("stuck.log"));  ///< 需要持续阻塞的日志文件。
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();  ///< 子进程的写入故障环境。
    environment.insert(QStringLiteral("LD_PRELOAD"), QString::fromUtf8(EASYKI_TEST_LOG_INTERCEPT));
    environment.insert(QStringLiteral("EASYKI_TEST_BLOCK_LOG"), path);
    environment.insert(QStringLiteral("EASYKI_TEST_RELEASE_FILE"), temp.filePath(QStringLiteral("never-release")));
    QProcess process;  ///< 测试输出器析构的独立进程。
    process.setProcessEnvironment(environment);
    process.setReadChannel(QProcess::StandardError);
    process.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--file-destructor-probe"), path});
    QVERIFY(process.waitForStarted());
    QVERIFY(process.waitForReadyRead(5000));
    QCOMPARE(process.readAllStandardError(), QByteArray("TIMEOUT\n"));
    const bool finished = process.waitForFinished(6000);  ///< 不解除阻塞时进程是否在时限内退出。
    if (!finished) {
        process.kill();
        process.waitForFinished();
    }
    QVERIFY(finished);
    QCOMPARE(process.exitStatus(), QProcess::NormalExit);
    QCOMPARE(process.exitCode(), 0);
#else
    QSKIP("受控文件写入阻塞测试当前仅支持 Linux");
#endif
}

/**
 * @brief 验证底层设备拒绝写入时异步刷新返回失败。
 */
void TestLogging::testFileAsyncFlushReportsWriteFailure() {
#ifdef Q_OS_LINUX
    QTemporaryDir temp;  ///< 日志设备链接所在目录。
    QVERIFY(temp.isValid());
    const QString path = temp.filePath(QStringLiteral("full.log"));  ///< 指向写满设备的测试路径。
    QVERIFY(QFile::link(QStringLiteral("/dev/full"), path));
    // async：本轮使用同步或异步文件输出。
    for (bool async : {false, true}) {
        FileAppender appender(path, 10 * 1024 * 1024, 3, async);  ///< 向写满设备输出的日志器。
        QVERIFY(appender.isValidPath());
        LogRecord record;  ///< 触发写入错误的日志记录。
        appender.append(record, QStringLiteral("cannot write"));
        QVERIFY(!appender.flushWithTimeout(5000));
        QVERIFY(!appender.closeWithTimeout(5000));
        QVERIFY(!appender.closeWithTimeout(5000));
    }
#else
    QSKIP("该测试需要 Linux /dev/full 设备");
#endif
}

/**
 * @brief 终止受阻子进程失败时，输出器析构不能无限等待。
 */
void TestLogging::testFileDestructorWhenKillFails() {
#ifdef Q_OS_LINUX
    QTemporaryDir temp;  ///< 隔离受控设备及其通知文件。
    QVERIFY(temp.isValid());
    const QString path = temp.filePath(QStringLiteral("stuck.log"));  ///< 需要阻塞的日志文件。
    const QString notified = temp.filePath(QStringLiteral("blocked"));  ///< 写入已阻塞的通知文件。
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();  ///< 故障注入环境。
    environment.insert(QStringLiteral("LD_PRELOAD"), QString::fromUtf8(EASYKI_TEST_LOG_INTERCEPT));
    environment.insert(QStringLiteral("EASYKI_TEST_BLOCK_LOG"), path);
    environment.insert(QStringLiteral("EASYKI_TEST_RELEASE_FILE"), temp.filePath(QStringLiteral("never-release")));
    environment.insert(QStringLiteral("EASYKI_TEST_BLOCK_NOTIFY"), notified);
    environment.insert(QStringLiteral("EASYKI_TEST_DENY_KILL"), QStringLiteral("1"));
    QProcess process;  ///< 验证终止失败后析构行为的进程。
    process.setProcessEnvironment(environment);
    process.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--file-destructor-probe"), path});
    QVERIFY(process.waitForStarted());
    const bool finished = process.waitForFinished(8000);  ///< 终止被拒绝时是否仍能有界退出。
    if (!finished) {
        process.kill();
        process.waitForFinished();
    }
    QVERIFY(QFileInfo::exists(notified));
    QVERIFY(finished);
    QCOMPARE(process.exitStatus(), QProcess::NormalExit);
    QCOMPARE(process.exitCode(), 0);
    QVERIFY(process.readAllStandardError().contains("TIMEOUT\n"));
#else
    QSKIP("受控终止失败测试当前仅支持 Linux");
#endif
}

/**
 * @brief 子进程终止失败且设备恢复后，辅助进程应自行退出并被回收。
 */
void TestLogging::testFileWorkerReapedAfterRecovery() {
#ifdef Q_OS_LINUX
    QTemporaryDir temp;  ///< 保存受控日志和释放标记的目录。
    QVERIFY(temp.isValid());
    const QString path = temp.filePath(QStringLiteral("stuck.log"));  ///< 需要阻塞的日志文件。
    const QString release = temp.filePath(QStringLiteral("release"));  ///< 设备恢复标记。
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();  ///< 故障注入环境。
    environment.insert(QStringLiteral("LD_PRELOAD"), QString::fromUtf8(EASYKI_TEST_LOG_INTERCEPT));
    environment.insert(QStringLiteral("EASYKI_TEST_BLOCK_LOG"), path);
    environment.insert(QStringLiteral("EASYKI_TEST_RELEASE_FILE"), release);
    environment.insert(QStringLiteral("EASYKI_TEST_DENY_KILL"), QStringLiteral("1"));
    QProcess process;  ///< 验证延迟回收的独立进程。
    process.setProcessEnvironment(environment);
    process.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--file-reaper-probe"), path, release});
    QVERIFY(process.waitForFinished(8000));
    QCOMPARE(process.exitStatus(), QProcess::NormalExit);
    QCOMPARE(process.exitCode(), 0);
#else
    QSKIP("受控进程回收测试当前仅支持 Linux");
#endif
}

/**
 * @brief 后台线程转交辅助进程后，主线程事件循环应在设备恢复时回收它。
 */
void TestLogging::testTransferredWorkerReapedAfterRecovery() {
#ifdef Q_OS_LINUX
    QTemporaryDir temp;  ///< 保存受控日志和释放标记的目录。
    QVERIFY(temp.isValid());
    const QString path = temp.filePath(QStringLiteral("stuck.log"));  ///< 需要阻塞的日志文件。
    const QString release = temp.filePath(QStringLiteral("release"));  ///< 设备恢复标记。
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();  ///< 故障注入环境。
    environment.insert(QStringLiteral("LD_PRELOAD"), QString::fromUtf8(EASYKI_TEST_LOG_INTERCEPT));
    environment.insert(QStringLiteral("EASYKI_TEST_BLOCK_LOG"), path);
    environment.insert(QStringLiteral("EASYKI_TEST_RELEASE_FILE"), release);
    environment.insert(QStringLiteral("EASYKI_TEST_DENY_KILL"), QStringLiteral("1"));
    QProcess process;  ///< 后台线程转交辅助进程的独立测试进程。
    process.setProcessEnvironment(environment);
    process.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--thread-reaper-probe"), path, release});
    const bool finished = process.waitForFinished(12000);  ///< 是否按时完成回收。
    if (!finished) {
        QFile unblock(release);  ///< 超时清理前释放受阻写入。
        if (unblock.open(QIODevice::WriteOnly))
            unblock.close();
        process.kill();
        process.waitForFinished();
    }
    QVERIFY(finished);
    QCOMPARE(process.exitStatus(), QProcess::NormalExit);
    QCOMPARE(process.exitCode(), 0);
#else
    QSKIP("受控跨线程回收测试当前仅支持 Linux");
#endif
}

// ========== FileAppender 测试 ==========

/**
 * @brief 验证 testFileAppenderCreation 测试场景。
 */
void TestLogging::testFileAppenderCreation() {
    FileAppender appender(m_tempLogPath, 1024, 3, false);
    QCOMPARE(appender.filePath(), m_tempLogPath);
    QCOMPARE(appender.maxSize(), 1024LL);
    QCOMPARE(appender.maxFiles(), 3);
    QVERIFY(!appender.isAsync());
}

/**
 * @brief 验证 testFileAppenderWrite 测试场景。
 */
void TestLogging::testFileAppenderWrite() {
    // testPath：测试使用的文件系统路径。
    QString testPath = QDir::tempPath() + "/test_write.log";
    QFile::remove(testPath);

    {
        FileAppender appender(testPath, 1024 * 1024, 1, false);

        // record：当前回读的记录。
        LogRecord record;
        record.level = LogLevel::Info;
        record.message = "Test write";

        appender.append(record, "Test write message");
        appender.flush();
    }

    // 验证文件内容
    QFile file(testPath);
    QVERIFY(file.open(QIODevice::ReadOnly));
    // content：测试使用的文本或数据内容。
    QString content = QString::fromUtf8(file.readAll());
    QVERIFY(content.contains("Test write message"));
    file.close();

    QFile::remove(testPath);
}

/**
 * @brief 验证 testFileAppenderRollOver 测试场景。
 */
void TestLogging::testFileAppenderRollOver() {
    // testPath：测试使用的文件系统路径。
    QString testPath = QDir::tempPath() + "/test_rollover.log";
    QFile::remove(testPath);

    // 创建一个小文件限制的 appender
    FileAppender appender(testPath, 100, 2, false);  // 100 bytes max

    // 写入足够触发滚动的内容
    for (int i = 0; i < 20; ++i) {
        // record：当前回读的记录。
        LogRecord record;
        record.level = LogLevel::Info;
        appender.append(record, QString("Test message number %1 with enough content").arg(i));
    }

    appender.close();
    QFile::remove(testPath);
}

/**
 * @brief 短时间多次滚动时，未超过保留数量的日志不能互相覆盖。
 */
void TestLogging::testFileRapidRollOverPreservesRecords() {
    QTemporaryDir temp;  ///< 隔离滚动日志的目录。
    QVERIFY(temp.isValid());
    const QString path = temp.filePath(QStringLiteral("rapid.log"));  ///< 待滚动的日志路径。
    FileAppender appender(path, 16, 5, true);  ///< 至多保留五个文件的异步日志器。
    QVERIFY(appender.isValidPath());
    appender.setMaxQueueSize(0);
    LogRecord record;  ///< 触发滚动的日志记录。
    // index：本轮生成的滚动记录序号。
    for (int index = 0; index < 3; ++index)
        appender.append(record, QStringLiteral("rollover-record-%1-abcdefghijklmnopqrstuvwxyz").arg(index));
    QVERIFY(appender.closeWithTimeout(5000));
    const QStringList files = QDir(temp.path()).entryList(QDir::Files, QDir::Name);  ///< 实际保留的日志文件。
    QCOMPARE(files.size(), 4);
    QByteArray contents;  ///< 所有日志文件的合并内容。
    // name：本轮读取的日志文件名。
    for (const QString& name : files) {
        QFile file(temp.filePath(name));  ///< 当前待读取的日志文件。
        QVERIFY(file.open(QIODevice::ReadOnly));
        contents += file.readAll();
    }
    // index：本轮验证的滚动记录序号。
    for (int index = 0; index < 3; ++index)
        QCOMPARE(contents.count(QStringLiteral("rollover-record-%1-").arg(index).toUtf8()), 1);
}

/**
 * @brief 保留数量受限时只清理最旧的历史日志，不触及名称相近的用户文件。
 */
void TestLogging::testFileRapidRollOverRetainsNewest() {
    QTemporaryDir temp;  ///< 隔离滚动日志和用户文件的目录。
    QVERIFY(temp.isValid());
    const QString path = temp.filePath(QStringLiteral("[rapid].log"));  ///< 包含通配符字符的日志路径。
    const QString userPath = temp.filePath(QStringLiteral("[rapid]_notes.log"));  ///< 名称相近的用户文件。
    QFile userFile(userPath);  ///< 不应被日志清理删除的文件。
    QVERIFY(userFile.open(QIODevice::WriteOnly));
    QCOMPARE(userFile.write("keep"), qint64(4));
    userFile.close();
    FileAppender appender(path, 16, 3, true);  ///< 包含当前文件在内最多保留三个日志文件。
    QVERIFY(appender.isValidPath());
    appender.setMaxQueueSize(0);
    LogRecord record;  ///< 触发连续滚动的日志记录。
    // index：本轮生成的历史记录序号。
    for (int index = 0; index < 5; ++index)
        appender.append(record, QStringLiteral("retained-record-%1-abcdefghijklmnopqrstuvwxyz").arg(index));
    QVERIFY(appender.closeWithTimeout(5000));
    QVERIFY(userFile.open(QIODevice::ReadOnly));
    QCOMPARE(userFile.readAll(), QByteArray("keep"));
    userFile.close();
    const QStringList files = QDir(temp.path()).entryList(QDir::Files, QDir::Name);  ///< 日志文件和用户文件。
    QCOMPARE(files.size(), 4);
    QByteArray contents;  ///< 保留日志文件中的内容。
    // name：本轮读取的保留日志文件名。
    for (const QString& name : files) {
        if (temp.filePath(name) == userPath)
            continue;
        QFile file(temp.filePath(name));  ///< 当前待读取的日志文件。
        QVERIFY(file.open(QIODevice::ReadOnly));
        contents += file.readAll();
    }
    // index：本轮验证的历史记录序号。
    for (int index = 0; index < 5; ++index)
        QCOMPARE(contents.contains(QStringLiteral("retained-record-%1-").arg(index).toUtf8()), index >= 3);
}

/**
 * @brief 后缀多一个换行符的用户文件不能被误识别为历史日志。
 */
void TestLogging::testFileRollOverIgnoresTrailingNewline() {
#ifdef Q_OS_UNIX
    QTemporaryDir temp;  ///< 保存日志及相似名称用户文件的临时目录。
    QVERIFY(temp.isValid());
    const QString userPath = temp.filePath(QStringLiteral("rapid_20000101_000000_1.log\n"));  ///< 非日志用户文件。
    QFile userFile(userPath);  ///< 清理时必须保留的用户文件。
    QVERIFY(userFile.open(QIODevice::WriteOnly));
    QCOMPARE(userFile.write("keep"), qint64(4));
    userFile.close();
    FileAppender appender(temp.filePath(QStringLiteral("rapid.log")), 16, 2, true);  ///< 触发历史日志清理的输出器。
    QVERIFY(appender.isValidPath());
    LogRecord record;  ///< 触发滚动的日志记录。
    appender.append(record, QStringLiteral("trigger-rollover-abcdefghijklmnopqrstuvwxyz"));
    QVERIFY(appender.closeWithTimeout(5000));
    QVERIFY(userFile.open(QIODevice::ReadOnly));
    QCOMPARE(userFile.readAll(), QByteArray("keep"));
#else
    QSKIP("带换行符的文件名测试仅在 Unix 平台运行");
#endif
}

/**
 * @brief 旧版本未补零的历史序号也必须按数值顺序清理。
 */
void TestLogging::testFileRollOverLegacySequenceOrder() {
    QTemporaryDir temp;  ///< 保存旧版历史日志的临时目录。
    QVERIFY(temp.isValid());
    // index：旧格式历史文件的序号。
    for (const int index : {1, 2, 10}) {
        QFile file(temp.filePath(QStringLiteral("legacy_20000101_000000_%1.log").arg(index)));  ///< 旧版历史文件。
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray content = QStringLiteral("legacy-%1").arg(index).toUtf8();  ///< 当前历史文件内容。
        QCOMPARE(file.write(content), qint64(content.size()));
    }
    FileAppender appender(temp.filePath(QStringLiteral("legacy.log")), 16, 3, true);  ///< 保留两个历史日志的输出器。
    QVERIFY(appender.isValidPath());
    LogRecord record;  ///< 触发滚动的日志记录。
    appender.append(record, QStringLiteral("new-record-abcdefghijklmnopqrstuvwxyz"));
    QVERIFY(appender.closeWithTimeout(5000));
    QVERIFY(!QFileInfo::exists(temp.filePath(QStringLiteral("legacy_20000101_000000_1.log"))));
    QVERIFY(!QFileInfo::exists(temp.filePath(QStringLiteral("legacy_20000101_000000_2.log"))));
    QVERIFY(QFileInfo::exists(temp.filePath(QStringLiteral("legacy_20000101_000000_10.log"))));
}

/**
 * @brief 只保留当前日志文件时，触发滚动不应卡住或生成历史文件。
 */
void TestLogging::testFileSingleFileRollOver() {
    QTemporaryDir temp;  ///< 保存单文件滚动结果的目录。
    QVERIFY(temp.isValid());
    const QString path = temp.filePath(QStringLiteral("single.log"));  ///< 单文件日志路径。
    QProcess process;  ///< 隔离潜在滚动错误的子进程。
    process.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--single-file-probe"), path});
    QVERIFY(process.waitForFinished(5000));
    QCOMPARE(process.exitStatus(), QProcess::NormalExit);
    QCOMPARE(process.exitCode(), 0);
    QCOMPARE(QDir(temp.path()).entryList(QDir::Files), QStringList{QStringLiteral("single.log")});
    QFile file(path);  ///< 检查滚动后继续写入的内容。
    QVERIFY(file.open(QIODevice::ReadOnly | QIODevice::Text));
    QVERIFY(file.readAll().contains("after rollover\n"));
}

/**
 * @brief 触发滚动的日志写入失败时，关闭应报告失败并保留原日志路径。
 */
void TestLogging::testFileWriteFailurePreservesPath() {
#ifdef Q_OS_LINUX
    QTemporaryDir temp;  ///< 受控失败设备所在目录。
    QVERIFY(temp.isValid());
    const QString path = temp.filePath(QStringLiteral("rollover.log"));  ///< 模拟写入失败的日志文件。
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();  ///< 进程的故障注入环境。
    environment.insert(QStringLiteral("LD_PRELOAD"), QString::fromUtf8(EASYKI_TEST_LOG_INTERCEPT));
    environment.insert(QStringLiteral("EASYKI_TEST_FAIL_LOG"), path);
    QProcess process;  ///< 验证滚动刷新错误的独立进程。
    process.setProcessEnvironment(environment);
    process.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--rollover-error-probe"), path});
    QVERIFY(process.waitForFinished(5000));
    QCOMPARE(process.exitStatus(), QProcess::NormalExit);
    QCOMPARE(process.exitCode(), 0);
    QVERIFY(QFileInfo::exists(path));
    QCOMPARE(QDir(temp.path()).entryList(QDir::Files), QStringList{QStringLiteral("rollover.log")});
#else
    QSKIP("受控文件写入错误测试当前仅支持 Linux");
#endif
}

/**
 * @brief 重命名失败时保留现有日志内容并报告滚动错误。
 */
void TestLogging::testFileRolloverRenameFailurePreservesContents() {
#ifdef Q_OS_LINUX
    QTemporaryDir temp;  ///< 受控重命名失败的日志目录。
    QVERIFY(temp.isValid());
    const QString path = temp.filePath(QStringLiteral("rollover.log"));  ///< 待滚动的日志路径。
    // 即将达到保留上限的历史文件必须在新归档失败时保持完整。
    // index：待创建历史日志的序号。
    for (const int index : {1, 2}) {
        QFile oldFile(temp.filePath(QStringLiteral("rollover_20000101_000000_%1.log").arg(index)));
        ///< 当前历史日志文件。
        QVERIFY(oldFile.open(QIODevice::WriteOnly));
        QCOMPARE(oldFile.write("old-record"), qint64(10));
    }
    QProcess process;  ///< 验证滚动失败的独立进程。
    process.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--rollover-rename-probe"), path});
    QVERIFY(process.waitForFinished(5000));
    QCOMPARE(process.exitStatus(), QProcess::NormalExit);
    if (process.exitCode() == 77)
        QSKIP("当前用户可以绕过目录写入权限");
    QCOMPARE(process.exitCode(), 0);
    QFile log(path);  ///< 应保留原有内容的日志文件。
    QVERIFY(log.open(QIODevice::ReadOnly));
    QVERIFY(log.readAll().contains("this message triggers rollover\n"));
    // index：待验证历史日志的序号。
    for (const int index : {1, 2}) {
        QFile oldFile(temp.filePath(QStringLiteral("rollover_20000101_000000_%1.log").arg(index)));
        ///< 应保持原内容的历史日志文件。
        QVERIFY(oldFile.open(QIODevice::ReadOnly));
        QCOMPARE(oldFile.readAll(), QByteArray("old-record"));
    }
#else
    QSKIP("受控重命名错误测试当前仅支持 Linux");
#endif
}

/**
 * @brief 删除历史日志失败时报告错误，并保留当前及历史文件。
 */
void TestLogging::testFileRolloverCleanupFailure() {
#ifdef Q_OS_LINUX
    QTemporaryDir temp;  ///< 受控删除错误的日志目录。
    QVERIFY(temp.isValid());
    const QString path = temp.filePath(QStringLiteral("cleanup.log"));  ///< 当前日志路径。
    const QString oldPath = temp.filePath(QStringLiteral("cleanup_20000101_000000_1.log"));  ///< 待清理历史文件。
    QFile oldFile(oldPath);  ///< 应在清理失败后保留的历史日志。
    QVERIFY(oldFile.open(QIODevice::WriteOnly));
    QCOMPARE(oldFile.write("old-record"), qint64(10));
    oldFile.close();
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();  ///< 控制历史文件删除失败的环境。
    environment.insert(QStringLiteral("LD_PRELOAD"), QString::fromUtf8(EASYKI_TEST_LOG_INTERCEPT));
    environment.insert(QStringLiteral("EASYKI_TEST_FAIL_UNLINK"), oldPath);
    QProcess process;  ///< 执行故障注入的日志进程。
    process.setProcessEnvironment(environment);
    process.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--rollover-cleanup-probe"), path, oldPath});
    QVERIFY(process.waitForFinished(5000));
    QCOMPARE(process.exitStatus(), QProcess::NormalExit);
    QCOMPARE(process.exitCode(), 0);
    QVERIFY(QFileInfo::exists(path));
    QVERIFY(oldFile.open(QIODevice::ReadOnly));
    QCOMPARE(oldFile.readAll(), QByteArray("old-record"));
    oldFile.close();
    QByteArray contents;  ///< 保留的当前日志及历史日志内容。
    // name：本轮读取的日志文件名。
    for (const QString& name : QDir(temp.path()).entryList(QDir::Files)) {
        QFile file(temp.filePath(name));  ///< 当前待读取的日志文件。
        QVERIFY(file.open(QIODevice::ReadOnly));
        contents += file.readAll();
    }
    QVERIFY(contents.contains("current-record-abcdefghijklmnopqrstuvwxyz"));
#else
    QSKIP("受控文件删除错误测试当前仅支持 Linux");
#endif
}

// ========== Logger 测试 ==========

/**
 * @brief 验证 testLoggerSingleton 测试场景。
 */
void TestLogging::testLoggerSingleton() {
    // instance1：第一个日志实例。
    Logger* instance1 = Logger::instance();
    // instance2：第二个日志实例。
    Logger* instance2 = Logger::instance();
    QCOMPARE(instance1, instance2);
}

/**
 * @brief 验证 testLoggerGlobalLevel 测试场景。
 */
void TestLogging::testLoggerGlobalLevel() {
    Logger::instance()->setGlobalLevel(LogLevel::Debug);
    QCOMPARE(Logger::instance()->globalLevel(), LogLevel::Debug);

    Logger::instance()->setGlobalLevel(LogLevel::Info);
    QCOMPARE(Logger::instance()->globalLevel(), LogLevel::Info);
}

/**
 * @brief 验证 testLoggerModuleLevel 测试场景。
 */
void TestLogging::testLoggerModuleLevel() {
    Logger::instance()->setModuleLevel(LogModule::Network, LogLevel::Warn);
    QCOMPARE(Logger::instance()->moduleLevel(LogModule::Network), LogLevel::Warn);

    Logger::instance()->clearModuleLevel(LogModule::Network);
    // 清除后应该返回全局级别
    QCOMPARE(Logger::instance()->moduleLevel(LogModule::Network), Logger::instance()->globalLevel());
}

/**
 * @brief 验证 testLoggerShouldLog 测试场景。
 */
void TestLogging::testLoggerShouldLog() {
    Logger::instance()->setGlobalLevel(LogLevel::Info);

    // Info 级别应该记录
    QVERIFY(Logger::instance()->shouldLog(LogLevel::Info, LogModule::Core));
    QVERIFY(Logger::instance()->shouldLog(LogLevel::Warn, LogModule::Core));
    QVERIFY(Logger::instance()->shouldLog(LogLevel::Error, LogModule::Core));

    // Debug 级别不应该记录
    QVERIFY(!Logger::instance()->shouldLog(LogLevel::Debug, LogModule::Core));
    QVERIFY(!Logger::instance()->shouldLog(LogLevel::Trace, LogModule::Core));

    // 模块级别覆盖
    Logger::instance()->setModuleLevel(LogModule::Network, LogLevel::Debug);
    QVERIFY(Logger::instance()->shouldLog(LogLevel::Debug, LogModule::Network));
    Logger::instance()->clearModuleLevel(LogModule::Network);
}

/**
 * @brief 验证 testLoggerLogRecord 测试场景。
 */
void TestLogging::testLoggerLogRecord() {
    QSignalSpy spy(Logger::instance(), &Logger::logRecord);

    Logger::instance()->setGlobalLevel(LogLevel::Debug);
    Logger::instance()->clearAppenders();

    Logger::instance()->log(LogLevel::Info, LogModule::Core, "Test message");

    QCOMPARE(spy.count(), 1);
    // record：当前回读的记录。
    LogRecord record = spy.at(0).at(0).value<LogRecord>();
    QCOMPARE(record.level, LogLevel::Info);
    QCOMPARE(record.module, LogModule::Core);
    QCOMPARE(record.message, QString("Test message"));
}

/**
 * @brief 验证 testLoggerAppenderManagement 测试场景。
 */
void TestLogging::testLoggerAppenderManagement() {
    // 清除现有 appenders
    Logger::instance()->clearAppenders();
    QCOMPARE(Logger::instance()->appenders().size(), 0);

    // 添加 appender
    auto appender = QSharedPointer<ConsoleAppender>::create(false);
    Logger::instance()->addAppender(appender);
    QCOMPARE(Logger::instance()->appenders().size(), 1);

    // 重复添加不应该增加
    Logger::instance()->addAppender(appender);
    QCOMPARE(Logger::instance()->appenders().size(), 1);

    // 移除 appender
    Logger::instance()->removeAppender(appender);
    QCOMPARE(Logger::instance()->appenders().size(), 0);
}

/**
 * @brief 验证人读进度不受日志级别过滤，并按原文交给输出器。
 */
void TestLogging::testLoggerProgressIgnoresLevel() {
    class CaptureAppender : public IAppender {
    public:
        QString content;  ///< 最近一次收到的进度文本。

        void append(const LogRecord&, const QString& formatted) override {
            content = formatted;
        }
    };

    auto* logger = Logger::instance();  ///< 本次测试使用的日志器。
    logger->clearAppenders();
    logger->setGlobalLevel(LogLevel::Off);
    const auto capture = QSharedPointer<CaptureAppender>::create();  ///< 捕获进度输出的测试输出器。
    logger->addAppender(capture);
    logger->writeProgress(QStringLiteral("Progress: 42%"));
    QCOMPARE(capture->content, QStringLiteral("Progress: 42%"));
    logger->clearAppenders();
    logger->setGlobalLevel(LogLevel::Info);
}

/**
 * @brief 独立错误输出器不受全局级别影响，也不接收普通日志或进度。
 */
void TestLogging::testIndependentErrorLevel() {
    class CaptureAppender : public IAppender {
    public:
        /**
         * @brief 创建模拟普通输出或独立错误输出的捕获器。
         * @param independent 是否独立接收错误级别。
         */
        explicit CaptureAppender(bool independent) : independent(independent) {}

        bool independent;  ///< 是否模拟独立错误输出器。
        QStringList messages;  ///< 已收到的日志正文。

        /** @brief 模拟错误输出器的级别过滤。 */
        bool acceptsLevel(LogLevel level) const override {
            return !independent || level >= LogLevel::Error;
        }

        /** @brief 指明是否绕过常规级别配置。 */
        bool acceptsUnconfiguredLevel(LogLevel level) const override {
            return independent && level >= LogLevel::Error;
        }

        /** @brief 独立错误输出器不接收用户进度。 */
        bool acceptsProgress() const override {
            return !independent;
        }

        /** @brief 保存接收到的日志正文。 */
        void append(const LogRecord&, const QString& formatted) override {
            messages.append(formatted);
        }
    };

    auto* logger = Logger::instance();  ///< 测试使用的日志器。
    logger->clearAppenders();
    logger->clearAllModuleLevels();
    logger->setGlobalLevel(LogLevel::Fatal);
    const auto ordinary = QSharedPointer<CaptureAppender>::create(false);  ///< 遵循常规级别的输出器。
    const auto errors = QSharedPointer<CaptureAppender>::create(true);  ///< 独立错误输出器。
    logger->addAppender(ordinary);
    logger->addAppender(errors);
    LOG_WARN(LogModule::Core, "warning");
    LOG_ERROR(LogModule::Core, "failure");
    LOG_FATAL(LogModule::Core, "fatal");
    logger->writeProgress(QStringLiteral("progress"));
    QCOMPARE(errors->messages, QStringList({QStringLiteral("failure"), QStringLiteral("fatal")}));
    QCOMPARE(ordinary->messages, QStringList({QStringLiteral("fatal"), QStringLiteral("progress")}));
    logger->clearAppenders();
    logger->setGlobalLevel(LogLevel::Info);
}

/**
 * @brief 持久化错误记录应省略常见凭据、网络地址和请求内容。
 */
void TestLogging::testErrorLogRedaction() {
    PatternFormatter formatter(PatternFormatter::simplePattern());  ///< 默认错误日志格式化器。
    LogRecord record;  ///< 包含模拟敏感数据的错误记录。
    record.timestamp = QDateTime::currentMSecsSinceEpoch();
    record.level = LogLevel::Error;
    record.module = LogModule::Network;
    record.message = QStringLiteral(
        "download failed https://example.invalid/a?token=url-secret "
        "Authorization: Bearer bearer-secret password=pass-secret "
        "access_token=access-secret 密码：chinese-secret "
        "request body: private-body\nprivate-second-line");
    const QString output = ErrorLogFormatter::sanitize(formatter.format(record));  ///< 经过脱敏的持久化记录。
    QVERIFY(!output.contains(QStringLiteral("download failed")));
    QVERIFY(!output.contains(QStringLiteral("url-secret")));
    QVERIFY(!output.contains(QStringLiteral("bearer-secret")));
    QVERIFY(!output.contains(QStringLiteral("pass-secret")));
    QVERIFY(!output.contains(QStringLiteral("access-secret")));
    QVERIFY(!output.contains(QStringLiteral("chinese-secret")));
    QVERIFY(!output.contains(QStringLiteral("private-body")));
    QVERIFY(!output.contains(QStringLiteral("private-second-line")));
    const QString request = ErrorLogFormatter::sanitize(
        QStringLiteral("failed POST /api/private?key=secret HTTP/1.1"));  ///< 包含请求行的错误。
    QVERIFY(!request.contains(QStringLiteral("/api/private")));
    QVERIFY(!request.contains(QStringLiteral("secret")));
    // sample：每条独立覆盖一条规则，避免前面的头字段遮蔽后面的泄漏。
    for (const QString& sample : QStringList{"Cookie: a=1; session=demo123",
                                             "SET-cookie: a=demo; Secure; HttpOnly",
                                             "Authorization: Digest username=alice, response=demo456",
                                             "'Proxy-Authorization' = Basic demo",
                                             "AUTHORIZATION: Bearer demo",
                                             "Digest username=alice, response=demo",
                                             "x-api-key: demo",
                                             "api key = 'key demo'",
                                             "access_token=\"key demo\"",
                                             "password = \"abc\\\" demo\"",
                                             "Bearer demo",
                                             "Basic demo",
                                             "密码：demo",
                                             "请求正文：demo",
                                             "Response-Body: demo",
                                             "bad\r\nCookie: demo",
                                             "https://host/api?x=demo",
                                             "https://host/api?token=\"two demo\"",
                                             "https://host/api?token=\\\"two demo\\\"",
                                             "GET /private?token=\"two demo\" HTTP/1.1",
                                             "GET /private?x=demo",
                                             "path /api?query=demo",
                                             "body: demo",
                                             "POST demo HTTP/2",
                                             "DELETE https://host/demo HTTP/1.1",
                                             "request payload: demo",
                                             "response data: demo"}) {
        const QString prefix = QStringLiteral("C123 HTTP 401 failed ");  ///< 需要保留的诊断。
        const QString safe = ErrorLogFormatter::sanitize(prefix + sample);  ///< 单项规则的输出。
        QVERIFY(!safe.contains(prefix));
        QVERIFY2(!safe.contains("demo") && !safe.contains("alice") && !safe.contains("a=1"), qPrintable(safe));
    }
    // requestText：真正的请求行及含查询参数的地址仍需脱敏。
    for (const auto& requestText : QStringList{"GET /private",
                                               "request: DELETE /private",
                                               "failed get /private HTTP/1.1",
                                               "DELETE https://host/private",
                                               "get /private?x=abc&y=123"}) {
        const auto result = ErrorLogFormatter::sanitize(requestText);  ///< 应完整隐藏请求目标。
        QVERIFY(!result.isEmpty());
        QVERIFY(!result.contains("private") && !result.contains("123"));
    }
    QVERIFY(!ErrorLogFormatter::sanitize("https://host/path?token=abc&x=123 HTTP 403 C123").contains("abc"));
    // description：未验证的诊断不能将本地路径带入默认日志。
    for (const QString& description : QStringList{"Failed to get component C123",
                                                  "Failed to delete temporary file",
                                                  "Failed to delete /tmp/file.step: permission denied",
                                                  "Failed to delete /tmp/file.step",
                                                  "Failed to get /home/user/model.step",
                                                  "Unable to put /tmp/output.json",
                                                  "Failed to delete /var/cache/component.json",
                                                  "Failed to DELETE /tmp/file.step",
                                                  "Could not post update",
                                                  "Failed to put data",
                                                  "Invalid head position"})
        QVERIFY(!ErrorLogFormatter::sanitize(description).contains(description));
}

/**
 * @brief 不同引号和转义方式均不能暴露地址内容。
 */
void TestLogging::testUrlQuoteBoundaries() {
    // address：参数内部的原始引号、转义引号及未闭合片段。
    for (const QString& address : QStringList{"https://host/path?token=abc'demo",
                                              "https://host/path?token=abc\"demo",
                                              "https://host/path?token=abc\\\"two demo",
                                              "/api?token=abc\\'demo",
                                              "'https://host/path?token=abc' demo'",
                                              "'https://host/path?token=abc'demo'",
                                              "\"https://host/path?token=abc' demo\""})
        QVERIFY(!ErrorLogFormatter::sanitize(address).contains("demo"));
    // quoted：边界明确的单引号和双引号包裹地址。
    for (const QString& quoted : QStringList{"'https://host/path?token=abc'", "\"https://host/path?token=abc\""})
        QVERIFY(!ErrorLogFormatter::sanitize(quoted + " HTTP 403 C123").contains("abc"));
}

/**
 * @brief 连续斜杠、无查询路径和无效地址不能让业务线程长时间等待。
 */
void TestLogging::testLongRedactionInputs() {
    QElapsedTimer timer;  ///< 单轮脱敏耗时。
    ErrorLogFormatter::sanitize("warmup");
    qint64 total = 0;  ///< 累计连续斜杠耗时，避免依赖单次调度精度。
    // length：逐步增大输入，覆盖容易重复回溯的长度。
    for (int length : {1000, 5000, 10000, 20000}) {
        const QString slashes(length, '/');  ///< 不包含查询参数的连续分隔符。
        timer.start();
        const auto result = ErrorLogFormatter::sanitize(slashes);  ///< 业务线程同步执行的脱敏结果。
        const auto nanos = timer.nsecsElapsed();  ///< 本轮处理纳秒数。
        total += nanos;
        qInfo() << "连续斜杠长度及脱敏耗时（纳秒）" << length << nanos;
        QVERIFY(result.size() < 100);
    }
    QVERIFY(total < 200000000);
    const QString path = QStringLiteral("/a").repeated(10000);  ///< 长本地路径。
    timer.restart();
    // input：无效协议、相对路径和嵌套查询均不能泄漏原文。
    for (const QString& input : QStringList{path + " other?x=1",
                                            path + "?token=private",
                                            "https://" + path + "?token=private",
                                            "https:" + path,
                                            "/api?token=private&redirect=https://host/path",
                                            "C123 https://host/a /api?token=private HTTP 403"}) {
        const auto output = ErrorLogFormatter::sanitize(input);  ///< 受限的兜底结果。
        QVERIFY(output.size() < 100);
        QVERIFY(!output.contains("private") && !output.contains("host"));
    }
    QVERIFY(timer.elapsed() < 250);
    const QString huge = QStringLiteral("https:/") + path.repeated(50) + "?token=private";  ///< 异常长的无效地址。
    timer.restart();
    const auto limited = ErrorLogFormatter::sanitize(huge);  ///< 超长记录必须有明确省略标记。
    QVERIFY(limited.contains(QStringLiteral("超长")));
    QVERIFY(!limited.contains("private"));
    QVERIFY(limited.size() < 1024);
    QVERIFY(timer.elapsed() < 250);
}

/**
 * @brief 超长正文仅保留可信元数据和原始长度，临界长度的正文仍按原规则脱敏。
 */
void TestLogging::testOversizedErrorMetadata() {
    QTemporaryDir temp;  ///< 隔离默认日志文件。
    QVERIFY(temp.isValid());
    const QString path = temp.filePath("error.log");  ///< 真实落盘路径。
    auto* logger = Logger::instance();  ///< 通过日志分发器触发格式化及限时刷新。
    const auto sink = QSharedPointer<ErrorLogAppender>::create(path);  ///< 默认错误输出器。
    logger->addAppender(sink);
    const auto cleanup = qScopeGuard([&] { logger->removeAppender(sink); });  ///< 保证移除测试输出器。
    const QString boundary = QStringLiteral("boundary ").leftJustified(32768, 'x');  ///< 恰好达到正文上限。
    const QString huge =
        QStringLiteral("private-prefix password=secret").leftJustified(65536, '%');  ///< 含格式转义的敏感正文。
    logger->log(LogLevel::Error, LogModule::Core, boundary);
    const auto task = QUuid::createUuid();  ///< 业务分配的任务编号。
    const auto diagnostic = QSharedPointer<ErrorDiagnostic>::create(
        task, TargetEdaFormat::Altium, QStringLiteral("Footprint"), QStringLiteral("C123"), ExportItemStatus{});
    ///< 可信业务字段独立于超长错误正文。
    logger->log(LogLevel::Error, LogModule::Export, huge, nullptr, nullptr, 0, diagnostic);
    logger->log(LogLevel::Error, LogModule::Export, huge);
    logger->log(LogLevel::Fatal, LogModule::Network, huge + "!");
    QVERIFY(sink->flushWithTimeout(5000));
    QFile file(path);  ///< 检查格式化后写入的真实记录。
    QVERIFY(file.open(QIODevice::ReadOnly));
    const auto data = QString::fromUtf8(file.readAll());  ///< 错误和致命日志的持久化内容。
    QVERIFY(!data.contains(boundary));
    QVERIFY(!data.contains(QStringLiteral("原始长度：32768")));
    QVERIFY(!data.contains("private-prefix") && !data.contains("secret"));
    const QRegularExpression timestamp{
        QStringLiteral(R"(\[\d{4}-\d\d-\d\d \d\d:\d\d:\d\d\.\d{3}\] )")};  ///< 时间戳格式。
    QCOMPARE(data.count(timestamp), 4);
    QVERIFY(data.contains(task.toString(QUuid::WithoutBraces)));
    QVERIFY(data.contains(QStringLiteral("目标=altium 阶段=Footprint 器件=C123")));
    QCOMPARE(data.count(QStringLiteral("原始长度：65536")), 2);
    QVERIFY(data.contains(QStringLiteral("[ERROR] [Export] [超长消息已省略，原始长度：65536]")));
    QVERIFY(data.contains(QStringLiteral("[FATAL] [Network] [超长消息已省略，原始长度：65537]")));
}

/**
 * @brief 实际导出阶段产生的前缀不能遮蔽正文开头的请求行。
 */
void TestLogging::testExportRequestRedaction() {
    QTemporaryDir temp;  ///< 隔离实际错误日志。
    QVERIFY(temp.isValid());
    const QString path = temp.filePath("error.log");  ///< 生产输出器的落盘路径。
    auto* logger = Logger::instance();  ///< 分发真实导出服务的失败记录。
    const auto sink = QSharedPointer<ErrorLogAppender>::create(path);  ///< 默认输出器。
    logger->addAppender(sink);
    const auto cleanup = qScopeGuard([&] { logger->removeAppender(sink); });  ///< 恢复输出器列表。
    ParallelExportService service;  ///< 产生带器件、目标和阶段的诊断前缀。
    ExportItemStatus failure;  ///< 模拟封装阶段返回未经处理的 HTTP 请求。
    failure.status = ExportItemStatus::Status::Failed;
    failure.errorMessage = "GET /private/C123";
    QVERIFY(QMetaObject::invokeMethod(&service,
                                      "onExportItemStatusChanged",
                                      Qt::DirectConnection,
                                      Q_ARG(QString, QStringLiteral("C123")),
                                      Q_ARG(QString, QStringLiteral("Footprint")),
                                      Q_ARG(ExportItemStatus, failure)));
    QVERIFY(sink->flushWithTimeout(5000));
    QFile file(path);  ///< 读取导出上下文和脱敏正文。
    QVERIFY(file.open(QIODevice::ReadOnly));
    const auto data = QString::fromUtf8(file.readAll());  ///< 持久化的诊断文本。
    QVERIFY(!data.contains("/private/"));
    QVERIFY(data.contains(QStringLiteral("阶段=Footprint 器件=C123")));
}

/**
 * @brief 嵌入式目标在封装阶段补下载 STEP 失败时，模型状态和默认文件保留网络诊断。
 */
void TestLogging::testEmbeddedStepDiagnostic() {
    QTemporaryDir temp;  ///< 隔离输出库和错误日志。
    QVERIFY(temp.isValid());
    const auto path = temp.filePath("error.log");  ///< 默认错误文件。
    auto* logger = Logger::instance();  ///< 使用生产日志分发器。
    const auto sink = QSharedPointer<ErrorLogAppender>::create(path);  ///< 捕获阶段失败。
    logger->addAppender(sink);
    const auto cleanup = qScopeGuard([&] { logger->removeAppender(sink); });  ///< 恢复输出器。
    auto* cache = ComponentCacheService::instance();  ///< 使用真实磁盘缓存预加载离线器件。
    const auto previous = cache->cacheDir();  ///< 保存原有缓存目录。
    const auto tempRoot = QFileInfo(temp.path()).canonicalFilePath();  ///< 解析 macOS /var 等临时目录别名。
    QVERIFY(!tempRoot.isEmpty());
    const auto cachePath = QDir(tempRoot).filePath("cache");  ///< 使用已解析的父目录拼接尚未创建的缓存路径。
    QString cacheError;  ///< 缓存安全校验或目录创建失败的原因。
    QVERIFY2(cache->setCacheDir(cachePath, false, &cacheError), qPrintable(cacheError));
    const auto restore = qScopeGuard([&] { cache->setCacheDir(previous); });  ///< 恢复全局目录。
    const QString id = QStringLiteral("C2040");  ///< 同时包含符号、封装和模型编号的离线样本。
    const auto directory = QDir(cachePath).filePath(id);  ///< 仅提供 CAD 和元数据，不预置 STEP。
    QVERIFY(QDir().mkpath(directory));
    QVERIFY(QFile::copy(Test::TestPaths::fixturePath("easyeda/c2040_cache.json"), directory + "/component.json"));
    QVERIFY(QFile::copy(Test::TestPaths::fixturePath("easyeda/c2040_api.json"), directory + "/cad_data.json"));
    // target：覆盖常规封装和以 Symbol 注册的组合库两条路径。
    for (const auto target :
         {TargetEdaFormat::Altium, TargetEdaFormat::Allegro, TargetEdaFormat::LibrePcb, TargetEdaFormat::Horizon}) {
        QTemporaryDir output;  ///< 不同目标使用独立输出目录。
        QVERIFY(output.isValid());
        ExportOptions options;  ///< Allegro 仅选择符号和模型，保留 GUI 的实际选项组合。
        options.outputPath = output.path();
        options.libName = QStringLiteral("Embedded");
        options.targetFormat = target;
        options.exportSymbol = target == TargetEdaFormat::Allegro;
        options.exportFootprint = !options.exportSymbol;
        options.exportModel3D = true;
        Test::MockNetworkClient client;  ///< 模型请求只访问模拟响应。
        ParallelExportService service(nullptr, &client);  ///< 经过导出计划、阶段注册和真实信号连接。
        service.setOptions(options);
        QSignalSpy ready(&service, &ParallelExportService::preloadCompleted);  ///< 等待离线预加载。
        QSignalSpy done(&service, &ParallelExportService::completed);  ///< 等待阶段结束。
        QSignalSpy items(&service, &ParallelExportService::itemStatusChanged);  ///< 核对实际注册名称和模型状态。
        service.startPreload({id});
        QTRY_COMPARE(ready.size(), 1);
        QCOMPARE(ready.first().first().toInt(), 1);
        const auto data = service.cachedData().value(id);  ///< 样本解析出的模型数据。
        QVERIFY(data && data->model3DData() && !data->model3DData()->uuid().isEmpty());
        const auto url = QStringLiteral("https://modules.easyeda.com/qAxj6KHrDKw4blvCG8QJPs7Y/") +
                         data->model3DData()->uuid();  ///< STEP 端点。
        client.addErrorResponse(url, "Cookie: private-value", 429, 1);
        service.startExport();
        QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 10000);
        QCOMPARE(client.lastUrl(), url);
        QStringList stages;  ///< 服务实际转发的阶段名称。
        int failures = 0;  ///< 独立模型下载失败数，不计封装派生状态。
        // item：真实服务信号中的器件、阶段和状态。
        for (const auto& item : items) {
            stages << item.at(1).toString();
            const auto status = qvariant_cast<ExportItemStatus>(item.at(2));  ///< 通过信号转发的状态。
            if (stages.last() != "Model3D" || status.propagatedFromFootprint ||
                status.status != ExportItemStatus::Status::Failed)
                continue;
            QCOMPARE(status.networkStatusCode, 429);
            QCOMPARE(status.networkRetryCount, 1);
            ++failures;
        }
        QVERIFY(stages.contains(options.exportSymbol ? "Symbol" : "Footprint"));
        QCOMPARE(failures, 1);
    }
    QVERIFY(sink->flushWithTimeout(5000));
    QFile file(path);  ///< 检查四条实际错误记录。
    QVERIFY(file.open(QIODevice::ReadOnly));
    const auto text = QString::fromUtf8(file.readAll());  ///< 受控的网络诊断。
    QCOMPARE(text.count("阶段=Model3D 器件=C2040"), 4);
    QCOMPARE(text.count("HTTP=429 错误类型=RateLimited 已取消=0 网络重试=1"), 4);
    QVERIFY(!text.contains("private-value") && !text.contains("modules.easyeda.com"));
}

/**
 * @brief 保留显示版本，拒绝将任意文本作为构建元数据。
 */
void TestLogging::testDisplayVersion() {
    const auto original = QCoreApplication::applicationVersion();  ///< 测试前的版本。
    const auto restore = qScopeGuard([&] { QCoreApplication::setApplicationVersion(original); });  ///< 恢复版本。
    // version：稳定、候选、夜间和带构建信息的展示版本。
    for (const auto& version : QStringList{"3.3",
                                           "3.3-rc1",
                                           "3.3-dev.20261212.1",
                                           "3.1.15-dev.20261213.101+git.abcdef123456",
                                           "3.3.1-rc.2+ci.123",
                                           "3.3+linux-amd64"}) {
        QCoreApplication::setApplicationVersion(version);
        const ErrorDiagnostic diagnostic(ErrorDiagnostic::Event::CacheRestore);  ///< 模拟已验证的构建版本。
        QVERIFY(diagnostic.summary().contains("版本=" + version + " "));
    }
    QCoreApplication::setApplicationVersion("3.3+ci\ntoken=private");
    QVERIFY(!ErrorDiagnostic(ErrorDiagnostic::Event::CacheRestore).summary().contains("版本="));
}

/**
 * @brief 首条服务初始化失败必须在立即终止前限时刷新。
 */
void TestLogging::testServiceInitFatal() {
    QTemporaryDir temp;  ///< 隔离子进程日志。
    QVERIFY(temp.isValid());
    const auto path = temp.filePath("error.log");  ///< 子进程首次创建的文件。
    QProcess process;  ///< 用真实终止路径验证延迟启动。
    process.start(QCoreApplication::applicationFilePath(), {"--service-fatal-probe", path});
    QVERIFY(process.waitForFinished(10000));
    QVERIFY(process.exitStatus() == QProcess::CrashExit || process.exitCode() != 0);
    QFile file(path);  ///< 子进程终止后立即检查。
    QVERIFY(file.open(QIODevice::ReadOnly));
    const auto text = QString::fromUtf8(file.readAll());  ///< 已写入的致命诊断。
    QCOMPARE(text.count("[FATAL] [Core]"), 1);
    QVERIFY(text.contains("原因=元件服务初始化失败") && !text.contains("sensitive-value"));
    QVERIFY(!process.readAllStandardError().contains("[FATAL]"));
}

#ifdef Q_OS_LINUX
/**
 * @brief 覆盖写入报错和写入进程阻塞两种刷新失败。
 */
void TestLogging::testServiceInitFatalWriteFailure_data() {
    QTest::addColumn<bool>("blocked");
    QTest::newRow("ENOSPC") << false;
    QTest::newRow("timeout") << true;
}

/**
 * @brief 首条致命错误未及时落盘时只向标准错误报告一次受控诊断。
 */
void TestLogging::testServiceInitFatalWriteFailure() {
    QTemporaryDir temp;  ///< 隔离子进程默认文件。
    QVERIFY(temp.isValid());
    const auto path = temp.filePath("error.log");  ///< 故障注入目标。
    QFETCH(bool, blocked);  ///< 是否模拟写入阻塞。
    const auto release = temp.filePath("release");  ///< 退出时解除写入阻塞。
    const auto notify = temp.filePath("blocked");  ///< 确认写入进程已命中阻塞钩子。
    const auto cleanup =
        qScopeGuard([&] { (void)QFile(release).open(QIODevice::WriteOnly); });  ///< 断言失败时也释放钩子。
    auto environment = QProcessEnvironment::systemEnvironment();  ///< 只向子进程注入文件故障。
    environment.insert("LD_PRELOAD", QString::fromUtf8(EASYKI_TEST_LOG_INTERCEPT));
    if (blocked) {
        environment.insert("EASYKI_TEST_BLOCK_LOG", path);
        environment.insert("EASYKI_TEST_RELEASE_FILE", release);
        environment.insert("EASYKI_TEST_BLOCK_NOTIFY", notify);
    } else {
        environment.insert("EASYKI_TEST_FAIL_LOG", path);
    }
    QProcess process;  ///< 直接调用服务初始化故障路径，随后立即终止。
    process.setProcessEnvironment(environment);
    process.start(QCoreApplication::applicationFilePath(), {"--service-fatal-probe", path});
    QVERIFY(process.waitForFinished(10000));
    QVERIFY(process.exitStatus() == QProcess::CrashExit || process.exitCode() != 0);
    QVERIFY(QFileInfo::exists(path));
    QCOMPARE(QFileInfo(path).size(), 0);
    if (blocked)
        QVERIFY(QFileInfo::exists(notify));
    const auto text = QString::fromUtf8(process.readAllStandardError());  ///< 仅允许受控字段。
    QCOMPARE(text.count("[FATAL] [Core]"), 1);
    QCOMPARE(text.count("原因=元件服务初始化失败"), 1);
    QVERIFY(!text.contains("sensitive-value"));
    QVERIFY(process.readAllStandardOutput().isEmpty());
}

/**
 * @brief 同时验证仅默认文件和显式同步控制台两种致命输出路径。
 */
void TestLogging::testServiceInitFatalFullPipe_data() {
    QTest::addColumn<bool>("syncConsole");
    QTest::newRow("fallback") << false;
    QTest::newRow("sync-console") << true;
}

/**
 * @brief 写盘失败且标准错误管道已满，无人读取时也必须在时限内异常退出。
 */
void TestLogging::testServiceInitFatalFullPipe() {
    QFETCH(bool, syncConsole);  ///< 是否同时配置同步控制台。
    QTemporaryDir temp;  ///< 隔离命名管道和日志文件。
    QVERIFY(temp.isValid());
    const auto path = temp.filePath("error.log");  ///< 注入磁盘写满的目标。
    const auto fifo = QFile::encodeName(temp.filePath("stderr.fifo"));  ///< 避免 QProcess 自动排空标准错误。
    QCOMPARE(mkfifo(fifo.constData(), 0600), 0);
    const int pipe = open(fifo.constData(), O_RDWR | O_NONBLOCK | O_CLOEXEC);  ///< 保持读端打开，全程不读取。
    QVERIFY(pipe >= 0);
    const auto cleanup = qScopeGuard([pipe] { close(pipe); });  ///< 子进程结束后释放管道。
    const QByteArray block(4096, 'x');  ///< 填充到 Linux 管道不再接受单字节写入。
    while (write(pipe, block.constData(), block.size()) > 0) {
    }
    QCOMPARE(write(pipe, "x", 1), -1);
    QCOMPARE(errno, EAGAIN);
    auto environment = QProcessEnvironment::systemEnvironment();  ///< 使默认文件刷新失败。
    environment.insert("LD_PRELOAD", QString::fromUtf8(EASYKI_TEST_LOG_INTERCEPT));
    environment.insert("EASYKI_TEST_FAIL_LOG", path);
    if (syncConsole)
        environment.insert("EASYKI_TEST_FATAL_SYNC", "1");
    QProcess process;  ///< 使用真正阻塞的标准错误写端。
    process.setProcessEnvironment(environment);
    process.setStandardErrorFile(QFile::decodeName(fifo));
    process.start(QCoreApplication::applicationFilePath(), {"--service-fatal-probe", path});
    const bool exited = process.waitForFinished(4000);  ///< 不能依赖父进程排空管道。
    if (!exited) {
        process.kill();
        process.waitForFinished(1000);
    }
    QVERIFY(exited);
    QCOMPARE(process.exitStatus(), QProcess::CrashExit);
    QVERIFY(QFileInfo::exists(path));
    QCOMPARE(QFileInfo(path).size(), 0);
    QVERIFY(process.readAllStandardOutput().isEmpty());
}

/**
 * @brief 覆盖可写及写入阻塞的独立同步日志文件。
 */
void TestLogging::testServiceInitFatalSyncFile_data() {
    QTest::addColumn<bool>("blocked");
    QTest::addColumn<bool>("denyKill");
    QTest::newRow("writable") << false << false;
    QTest::newRow("blocked") << true << false;
    QTest::newRow("kill-denied") << true << true;
}

/**
 * @brief 按 CLI 的注册顺序配置独立同步文件，验证默认日志先落盘且退出有界。
 */
void TestLogging::testServiceInitFatalSyncFile() {
    QFETCH(bool, blocked);  ///< 是否阻塞显式文件写入。
    QFETCH(bool, denyKill);  ///< 是否拒绝对写入辅助进程发出的终止请求。
    QTemporaryDir temp;  ///< 隔离默认文件、显式文件和故障注入标记。
    QVERIFY(temp.isValid());
    const auto defaultLog = temp.filePath("error.log");  ///< 结构化错误日志。
    const auto explicitLog = temp.filePath("explicit.log");  ///< 模拟独立 --log-file。
    const auto release = temp.filePath("release");  ///< 失败后解除阻塞。
    const auto notify = temp.filePath("blocked");  ///< 证明显式文件确实进入写入钩子。
    const auto elapsedPath = temp.filePath("elapsed");  ///< 子进程记录的致命日志调用耗时。
    auto environment = QProcessEnvironment::systemEnvironment();  ///< 子进程环境。
    environment.insert("EASYKI_TEST_FATAL_ELAPSED", elapsedPath);
    if (blocked) {
        environment.insert("LD_PRELOAD", QString::fromUtf8(EASYKI_TEST_LOG_INTERCEPT));
        environment.insert("EASYKI_TEST_BLOCK_LOG", explicitLog);
        environment.insert("EASYKI_TEST_RELEASE_FILE", release);
        environment.insert("EASYKI_TEST_BLOCK_NOTIFY", notify);
    }
    if (denyKill)
        environment.insert("EASYKI_TEST_DENY_KILL", "1");
    QProcess process;  ///< 模拟记录启动致命错误后立即终止。
    const auto cleanup = qScopeGuard([&] { (void)QFile(release).open(QIODevice::WriteOnly); });  ///< 清理故障注入。
    process.setProcessEnvironment(environment);
    process.start(QCoreApplication::applicationFilePath(), {"--service-fatal-probe", defaultLog, explicitLog});
    if (blocked) {
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(notify), 2000);
        QFile alreadyWritten(defaultLog);  ///< 显式写入一旦阻塞，默认日志应已可读。
        QVERIFY(alreadyWritten.open(QIODevice::ReadOnly));
        QVERIFY(QString::fromUtf8(alreadyWritten.readAll()).contains("原因=元件服务初始化失败"));
    }
    const bool exited = process.waitForFinished(6000);  ///< 保持写入阻塞，给系统处理异常终止预留时间。
    if (!exited) {
        process.kill();
        process.waitForFinished(1000);
    }
    QVERIFY(exited);
    QCOMPARE(process.exitStatus(), QProcess::CrashExit);
    QFile elapsedFile(elapsedPath);  ///< 读取调用耗时，排除子进程启动和系统处理 abort 的时间。
    QVERIFY(elapsedFile.open(QIODevice::ReadOnly));
    const auto elapsed = elapsedFile.readAll().trimmed();  ///< Logger 返回时采样的毫秒数。
    bool valid = false;  ///< 耗时文件必须包含有效整数。
    const auto milliseconds = elapsed.toLongLong(&valid);  ///< 给调度波动预留半秒，仍能检测额外的一秒等待。
    QVERIFY2(valid && milliseconds >= 0 && milliseconds < 3000, elapsed.constData());
    QFile error(defaultLog);  ///< 默认文件必须在退出前写好。
    QVERIFY(error.open(QIODevice::ReadOnly));
    const auto summary = QString::fromUtf8(error.readAll());  ///< 已持久化的受控摘要。
    QCOMPARE(summary.count("原因=元件服务初始化失败"), 1);
    QVERIFY(!summary.contains("sensitive-value"));
    if (blocked) {
        QVERIFY(QFileInfo::exists(notify));
    } else {
        QFile file(explicitLog);  ///< 正常情况下显式日志也保留最后一条记录。
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll().count("sensitive-value"), 1);
    }
    QVERIFY(process.readAllStandardOutput().isEmpty());
}
#endif

/**
 * @brief 缓存缺失时重新预加载同一器件，重试轮次独立于导出项重试，原始消息不得落盘。
 */
void TestLogging::testManualRetryDiagnostic() {
    QTemporaryDir temp;  ///< 日志隔离目录。
    QVERIFY(temp.isValid());
    const auto path = temp.filePath("error.log");  ///< 当前任务的默认文件。
    auto* logger = Logger::instance();  ///< 真实分发器。
    const auto sink = QSharedPointer<ErrorLogAppender>::create(path);  ///< 生产错误输出器。
    logger->addAppender(sink);
    const auto cleanup = qScopeGuard([&] { logger->removeAppender(sink); });  ///< 恢复配置。
    ParallelExportService service;  ///< 无组件服务时只读取本地缓存。
    ExportOptions options;  ///< 重用界面发起重试时的配置。
    QSignalSpy done(&service, &ParallelExportService::preloadCompleted);  ///< 验证实际失败未因日志而改变。
    // attempt：首次预加载、两次手动重试和一次新任务。
    for (int attempt = 0; attempt < 4; ++attempt) {
        options.retryMode = attempt == 1 || attempt == 2;
        service.setOptions(options);
        service.startPreload({"C999999999999999"});
        QTRY_COMPARE(done.size(), attempt + 1);
        QCOMPARE(done.last().at(1).toInt(), 1);
    }
    logger->logError(LogModule::Core, ErrorDiagnostic::Event::CacheRollback, "Cookie: private");
    QVERIFY(sink->flushWithTimeout(5000));
    QFile file(path);  ///< 本次预加载记录。
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QString text = QString::fromUtf8(file.readAll());  ///< 检查手动重试及受控事件。
    QCOMPARE(text.count("阶段=preload 器件=C999999999999999"), 4);
    const auto lines = text.split('\n', Qt::SkipEmptyParts);  ///< 按实际落盘顺序核对任务。
    QCOMPARE(lines.size(), 5);
    const auto task = lines.first().section("任务=", 1).section(' ', 0, 0);  ///< 首次失败对应的 UUID。
    QVERIFY(!QUuid(task).isNull());
    QVERIFY(lines.at(1).contains(task) && lines.at(1).contains("重试轮次=1"));
    QVERIFY(lines.at(2).contains(task) && lines.at(2).contains("重试轮次=2"));
    QVERIFY(lines.at(3).contains("任务=") && !lines.at(3).contains(task) && !lines.at(3).contains("重试轮次="));
    QCOMPARE(text.count("重试轮次=1"), 1);
    QVERIFY(text.contains("缓存迁移回滚失败") && !text.contains("private"));
}

/**
 * @brief 真实手册写入失败时只记录失败类型和器件，不能持久化路径及原始正文。
 */
void TestLogging::testWriteFailureDiagnostic() {
    QTemporaryDir temp;  ///< 隔离写入和日志目录。
    QVERIFY(temp.isValid());
    const auto path = temp.filePath("error.log");  ///< 真实错误文件。
    auto* logger = Logger::instance();  ///< 生产分发器。
    const auto sink = QSharedPointer<ErrorLogAppender>::create(path);  ///< 实际错误输出。
    logger->addAppender(sink);
    const auto cleanup = qScopeGuard([&] { logger->removeAppender(sink); });  ///< 恢复测试环境。
    const auto component = QSharedPointer<ComponentData>::create();  ///< 内存数据避免任何网络请求。
    component->setLcscId("C2040");
    component->setDatasheetData("private-pdf");
    ExportOptions options;  ///< 有效目录，但将写入目标设为目录以触发打开失败。
    options.outputPath = temp.path();
    ParallelExportService service;  ///< 测试实际失败回调和重试去重。
    service.setOptions(options);
    // attempt：同一器件第一次写入失败后再尝试一次。
    for (int attempt = 0; attempt < 2; ++attempt) {
        DatasheetExportWorker worker;  ///< 使用生产文件写入逻辑。
        worker.setData("C2040", component, options);
        worker.setTempPath(temp.path());
        QSignalSpy done(&worker, &DatasheetExportWorker::completed);  ///< 捕获真实写入结果。
        worker.run();
        QCOMPARE(done.size(), 1);
        QVERIFY(!done.first().at(1).toBool());
        QCOMPARE(worker.failure(), ExportItemStatus::Failure::Write);
        ExportItemStatus status;  ///< 以实际失败结果通知导出服务。
        status.status = ExportItemStatus::Status::Failed;
        status.failure = worker.failure();
        status.retryCount = attempt;
        status.errorMessage = done.first().at(2).toString();
        QVERIFY(QMetaObject::invokeMethod(&service,
                                          "onExportItemStatusChanged",
                                          Qt::DirectConnection,
                                          Q_ARG(QString, QStringLiteral("C2040")),
                                          Q_ARG(QString, QStringLiteral("Datasheet")),
                                          Q_ARG(ExportItemStatus, status)));
    }
    QVERIFY(sink->flushWithTimeout(5000));
    QFile file(path);  ///< 写入失败后的日志文件。
    QVERIFY(file.open(QIODevice::ReadOnly));
    const auto text = QString::fromUtf8(file.readAll());  ///< 两次写入应有可区分的记录。
    QCOMPARE(text.count("目标文件写入失败"), 2);
    QCOMPARE(text.count("器件=C2040"), 2);
    QVERIFY(text.contains("重试=0") && text.contains("重试=1"));
    QVERIFY(!text.contains(temp.path()) && !text.contains("private-pdf"));
}

/**
 * @brief 使用离线 CAD 响应验证状态码、错误分类和重试上下文的实际落盘。
 */
void TestLogging::testNetworkErrorDiagnostics() {
    QTemporaryDir temp;  ///< 隔离本次网络失败的日志。
    QVERIFY(temp.isValid());
    const auto path = temp.filePath("error.log");  ///< 默认错误文件。
    auto* logger = Logger::instance();  ///< 生产日志分发器。
    const auto sink = QSharedPointer<ErrorLogAppender>::create(path);  ///< 保留真实异步写入链路。
    logger->addAppender(sink);
    const auto cleanup = qScopeGuard([&] { logger->removeAppender(sink); });  ///< 恢复原有配置。
    ParallelExportService service;  ///< 接收失败及重试回调。
    ExportOptions options;  ///< 当前任务使用的目标。
    options.targetFormat = TargetEdaFormat::Altium;
    service.setOptions(options);
    service.startPreload({});
    Test::MockNetworkClient client;  ///< 使用离线响应，禁止实际网络请求。
    const QString url =
        QStringLiteral("https://easyeda.com/api/products/C123/components?version=6.5.51");  ///< 模拟 CAD 端点。
    const QMap<int, QString> cases{{0, "Timeout"},
                                   {401, "AuthenticationRequired"},
                                   {403, "Forbidden"},
                                   {404, "NotFound"},
                                   {429, "RateLimited"},
                                   {500, "ServerError"}};
    ///< 返回状态及对应的可读网络诊断。
    int attempt = 0;  ///< 同一器件的不同尝试。
    // it：模拟的状态和预期分类。
    for (auto it = cases.cbegin(); it != cases.cend(); ++it) {
        if (it.key())
            client.addErrorResponse(url, "HTTP 599 Cookie: private-value", it.key());
        else
            client.addTimeoutResponse(url);
        const auto result = CadDataLoader::fetchAndParseCadData("C123", &client);  ///< 真实加载器解析的失败。
        QVERIFY(!result.success && result.hasNetworkDiagnostic);
        QCOMPARE(result.networkDiagnostic.statusCode, it.key());
        ExportItemStatus status;  ///< 通过阶段回调传递已有网络字段。
        status.status = ExportItemStatus::Status::Failed;
        status.errorMessage = result.errorMessage;
        status.hasNetworkDiagnostic = true;
        status.networkErrorType = static_cast<int>(result.networkDiagnostic.errorType);
        status.networkStatusCode = result.networkDiagnostic.statusCode;
        status.retryCount = attempt++;
        status.networkRetryCount = 2;
        // repeat：同次重试的重复通知只能写一次。
        for (int repeat = 0; repeat < 2; ++repeat)
            QVERIFY(QMetaObject::invokeMethod(&service,
                                              "onExportItemStatusChanged",
                                              Qt::DirectConnection,
                                              Q_ARG(QString, QStringLiteral("C123")),
                                              Q_ARG(QString, QStringLiteral("Model3D")),
                                              Q_ARG(ExportItemStatus, status)));
    }
    ExportItemStatus cancelled;  ///< 无 HTTP 状态的取消诊断。
    cancelled.hasNetworkDiagnostic = true;
    cancelled.networkWasCancelled = true;
    cancelled.networkErrorType = static_cast<int>(NetworkErrorType::Canceled);
    const auto invalid = QSharedPointer<ErrorDiagnostic>::create(
        QUuid(), TargetEdaFormat::KiCad, QStringLiteral("token=private"), QStringLiteral("C123\nprivate"), cancelled);
    ///< 非法标识符不得成为可信字段。
    LogRecord ordinary;  ///< 常规输出保留上下文和原始原因。
    ordinary.diagnostic = invalid;
    ordinary.message = QStringLiteral("private");
    const auto formatted = PatternFormatter(PatternFormatter::simplePattern()).format(ordinary);  ///< 普通输出文本。
    QVERIFY(formatted.contains("已取消=1") && formatted.contains("private"));
    logger->log(LogLevel::Error, LogModule::Network, "private", nullptr, nullptr, 0, invalid);
    QVERIFY(sink->flushWithTimeout(5000));
    QFile file(path);  ///< 读取最终记录而非模拟格式化结果。
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QString text = QString::fromUtf8(file.readAll());  ///< 网络失败和取消的落盘内容。
    QVERIFY(!text.contains("private") && !text.contains("HTTP=599") && !text.contains("easyeda.com"));
    const auto lines = text.split('\n', Qt::SkipEmptyParts);  ///< 一次失败对应一行。
    QCOMPARE(lines.size(), cases.size() + 1);
    attempt = 0;
    // it：逐行检查状态、任务关联和独立的重试次数。
    for (auto it = cases.cbegin(); it != cases.cend(); ++it) {
        const auto& line = lines.at(attempt);  ///< 当前尝试对应的任务记录。
        QVERIFY(line.contains("任务="));
        QVERIFY(line.contains("目标=altium 阶段=Model3D 器件=C123"));
        QVERIFY(line.contains("重试=" + QString::number(attempt) + " "));
        QVERIFY(line.contains("网络重试=2"));
        QVERIFY(line.contains("错误类型=" + it.value()));
        if (it.key())
            QVERIFY(line.contains("HTTP=" + QString::number(it.key())));
        else
            QVERIFY(!line.contains("HTTP="));
        ++attempt;
    }
    QVERIFY(lines.last().contains("已取消=1"));
    QVERIFY(!lines.last().contains("器件=") && !lines.last().contains("阶段=") && !lines.last().contains("任务="));
}

/**
 * @brief 旧版独立凭据和组合诊断均按不可信来源处理，不依赖 Base64 或认证窗口。
 */
void TestLogging::testBasicAuthContext() {
    // input：历史认证样本与普通诊断遵循同一正文隔离规则。
    for (const QString& input : QStringList{"Basic export failed for C123: HTTP 401",
                                            "Basic export failed: HTTP 401",
                                            "Basic configuration missing: authentication failed",
                                            "HTTP 401: Basic export failed for C123",
                                            "authentication failed; Basic import unavailable for C123",
                                            "Basic library check failed: HTTP 407",
                                            "Basic invalid-token failed: HTTP 401",
                                            "Basic invalid-token HTTP 401",
                                            "Basic dXNlcjpwYXNz=== HTTP 401 C123",
                                            "Basic export failed for C123: HTTP 401 Basic abc_def-123 retry",
                                            "Basic dTpw HTTP 401 Basic YTpi failed",
                                            "Basic validation failed for C123: invalid input",
                                            "Basic configuration error",
                                            "HTTP 401 Basic validation failed for C123",
                                            "HTTP 407 Basic configuration error",
                                            "Basic validation failed for C123 HTTP 401",
                                            "Basic configuration error HTTP 407",
                                            "basic settings failed",
                                            "Basic test failed for C123",
                                            "BASIC YTpiY2Q=",
                                            "HTTP/1.1 401 Basic bad-token failed",
                                            "authentication failed: Basic bad-token retry",
                                            "Basic abc_def-123 HTTP/1.1 407",
                                            "Basic dXNlcjpwYXNz=== HTTP 401",
                                            "Basic dXNlcjpwYXNz===",
                                            "Basic YTpiYw====",
                                            "Basic YWxpY2U===",
                                            "Basic YTpiYw",
                                            "Basic \"dXNlcjpwYXNz===\"",
                                            "Basic invalid-token authentication failed",
                                            "Basic dXNlcjpwYXNz",
                                            "basic YTpiYw==",
                                            "Basic dTpw HTTP 401",
                                            "Authorization: Basic invalid-token"}) {
        QCOMPARE(ErrorLogFormatter::sanitize(input), ErrorLogFormatter::sanitize(QString()));
    }
    // candidate：异常填充及不符合认证协议的候选值仍然需要保护。
    for (const auto& candidate : QStringList{"invalid-token",
                                             "abc_def-123",
                                             "dXNlcjpwYXNz===",
                                             "YWxpY2U= failed",
                                             "plain failed",
                                             "bad+padding=== HTTP 403",
                                             "\"bad token\" rejected",
                                             "!invalid&value",
                                             "validation-secret"}) {
        QVERIFY(!ErrorLogFormatter::sanitize("HTTP 401 Basic " + candidate).contains(candidate));
        QVERIFY(!ErrorLogFormatter::sanitize("HTTP 407 basic " + candidate).contains(candidate));
    }
}

/**
 * @brief 覆盖 Basic 紧邻敏感字段、混合请求内容和多重认证规则的场景。
 */
void TestLogging::testOverlappingRedaction_data() {
    QTest::addColumn<QString>("message");
    // separator：认证提示前后允许使用的中英文诊断标点。
    for (const auto separator : QStringLiteral(":,;：，；")) {
        const QString tag = QString::number(separator.unicode());  ///< 使用标点码位区分测试行。
        const QString suffix = QString(separator) + " ";  ///< 状态码和后续诊断之间的分隔符。
        QTest::newRow(qPrintable("basic-before-" + tag)) << "/login?token= HTTP 401" + suffix + "Basic invalid-token";
        QTest::newRow(qPrintable("basic-tight-" + tag))
            << QStringLiteral("/login?token= HTTP 401") + separator + "Basic abc_def-123";
        QTest::newRow(qPrintable("basic-failed-" + tag)) << "/login?token= HTTP 401" + suffix + "Basic YWxpY2U= failed";
        QTest::newRow(qPrintable("basic-after-" + tag)) << "Basic invalid-token failed" + suffix + "HTTP 407";
        QTest::newRow(qPrintable("basic-postfix-" + tag)) << "Basic bad-key" + suffix + "HTTP 401";
        QTest::newRow(qPrintable("basic-tight-postfix-" + tag))
            << QStringLiteral("Basic bad-key") + separator + "HTTP 407";
        QTest::newRow(qPrintable("basic-internal-" + tag))
            << QStringLiteral("HTTP 401 Basic bad-key") + separator + "auth-demo123 failed";
        QTest::newRow(qPrintable("basic-diagnostic-" + tag))
            << "/login?token= HTTP 401" + suffix + "Basic export failed for C123";
    }
    QTest::newRow("empty-token") << QStringLiteral("https://host/login?token= HTTP 401 C123");
    // 网络请求失败时使用 HTTP %1: %2 拼接状态码和错误描述。
    QTest::newRow("empty-token-network-error") << QStringLiteral("/login?token= HTTP 401: Unauthorized C123");
    QTest::newRow("empty-token-comma") << QStringLiteral("/login?token= HTTP 401, C123");
    QTest::newRow("empty-session-status-secret")
        << QStringLiteral("GET /login?session= HTTP 403: C123 password= two words");
    QTest::newRow("empty-session") << QStringLiteral("/login?session= HTTP 403 C123");
    QTest::newRow("empty-request") << QStringLiteral("GET /login?token= HTTP 403 C123");
    QTest::newRow("empty-followed-by-token") << QStringLiteral("/login?token= HTTP 403 C123 token= two words");
    QTest::newRow("ambiguous-token") << QStringLiteral("https://host/login?token= demo123 HTTP 401 C123");
    QTest::newRow("ambiguous-session") << QStringLiteral("GET /login?session= two words HTTP 403 C123");
    QTest::newRow("invalid-status") << QStringLiteral("/login?token= HTTP 401demo123");
    QTest::newRow("request-followed-by-secret")
        << QStringLiteral("Failed GET /private/C123/token=demo HTTP/1.1 HTTP 403 token= two words");
    QTest::newRow("bare-request-secret") << QStringLiteral("request: GET /private/C123/password=abc def");
    QTest::newRow("request-token") << QStringLiteral("Failed GET /private/C123/token=demo HTTP/1.1");
    QTest::newRow("request-session") << QStringLiteral("Failed GET /private/C123/session=demo HTTP/1.1");
    QTest::newRow("request-object") << QStringLiteral("failed GET /private/C123/{id} HTTP/1.1");
    QTest::newRow("password-spaces") << QStringLiteral("Basic password= two words");
    QTest::newRow("token-space") << QStringLiteral("Basic token= demo123");
    QTest::newRow("password-colon") << QStringLiteral("Basic password: demo123");
    QTest::newRow("password-tail") << QStringLiteral("Basic password=abc def");
    QTest::newRow("quoted") << QStringLiteral("Basic \"access_token\" = \"two words\"");
    QTest::newRow("chinese") << QStringLiteral("Basic 密码： demo123");
    QTest::newRow("body") << QStringLiteral("Basic payload: two words");
    QTest::newRow("unquoted-object") << QStringLiteral("Basic {field: two words}");
    QTest::newRow("cookie") << QStringLiteral("Basic Cookie: session=demo123; secret=two words");
    QTest::newRow("authorization") << QStringLiteral("Basic Authorization: Bearer demo123");
    QTest::newRow("overlap") << QStringLiteral("Basic password=abc def Bearer demo123");
    QTest::newRow("structured") << QStringLiteral("Basic {\"field\": \"two words\"}");
    QTest::newRow("multiple") << QStringLiteral("Basic dTpw HTTP 407 Basic token= demo123");
    QTest::newRow("url") << QStringLiteral("Basic password=abc https://host/path?token=demo123 def");
}

/**
 * @brief 直接调用、Qt 流式错误及共享进度都必须隐藏完整敏感值。
 */
void TestLogging::testOverlappingRedaction() {
    QFETCH(QString, message);  ///< 同时命中多条脱敏规则的正文。
    const QString input = QStringLiteral("C123 HTTP 401 ") + message;  ///< 含必要诊断前缀的原文。
    QTemporaryDir temp;  ///< 每个组合独立检查文件内容。
    QVERIFY(temp.isValid());
    const QString path = temp.filePath("error.log");  ///< 共享错误日志。
    const auto sink = QSharedPointer<ErrorLogAppender>::create(path, 1048576, 5, true);  ///< 同时接收进度和错误。
    auto* logger = Logger::instance();  ///< 使用真实日志分发链路。
    logger->addAppender(sink);
    QtLogAdapter::install();
    const auto cleanup = qScopeGuard([&] {
        QtLogAdapter::uninstall();
        logger->removeAppender(sink);
    });  ///< 每行数据执行完毕后恢复路由。
    qCritical() << input;
    logger->writeProgress(input);
    QVERIFY(sink->flushWithTimeout(5000));
    QFile file(path);  ///< 检查最终日志字节。
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QString data = QString::fromUtf8(file.readAll());  ///< Qt 错误与进度的持久化结果。
    QCOMPARE(data.count('\n'), 2);
    QVERIFY(data.contains("[ERROR]"));
    QVERIFY(!data.contains("C123 HTTP 401"));
    const auto direct = ErrorLogFormatter::sanitize(input);  ///< 直接处理同一正文的结果。
    QVERIFY(!direct.contains("C123 HTTP 401"));
    QVERIFY(!data.contains(message));
    // fragment：敏感值首部、尾部以及第二个凭据均不可残留。
    for (const auto& fragment : {"invalid-token",
                                 "bad-key",
                                 "YWxpY2U=",
                                 "two",
                                 "words",
                                 "demo123",
                                 "abc",
                                 " def",
                                 "dTpw",
                                 "host/path",
                                 "/private/",
                                 "{id}",
                                 "demo"}) {
        QVERIFY2(!data.contains(fragment), fragment);
        QVERIFY2(!direct.contains(fragment), fragment);
    }
}

/**
 * @brief 验证 Qt 流式引号转义和特殊字符不会使凭据后缀进入真实错误文件。
 */
void TestLogging::testQtCredentialRedaction() {
    QTemporaryDir temp;  ///< 隔离错误日志。
    QVERIFY(temp.isValid());
    const QString path = temp.filePath("error.log");  ///< 持久化目标文件。
    auto* logger = Logger::instance();  ///< 接收 Qt 适配器转发的错误。
    const auto sink = QSharedPointer<ErrorLogAppender>::create(path);  ///< 生产错误输出器。
    logger->addAppender(sink);
    QtLogAdapter::install();
    const auto cleanup = qScopeGuard([&] {
        QtLogAdapter::uninstall();
        logger->removeAppender(sink);
    });  ///< 保证断言失败时复原全局日志路由。
    const QStringList samples{"Proxy-Authorization: Basic canary",
                              "Set-Cookie: canary",
                              "Cookie: canary",
                              "Authorization: Bearer canary",
                              "refresh_token=canary",
                              "API Key: canary",
                              "request body: canary",
                              "response body: canary",
                              "password=\"two words\"",
                              "API key=\"two words\"",
                              "token=\"abc def\"",
                              "password=abc&123",
                              "password=\"abc \\\"nested\\\" tail\"",
                              "\"access_token\" : \"abc def\"",
                              "password=\"unterminated tail",
                              "密码：\"abc def\"",
                              "Bearer \"abc def\"",
                              "Basic invalid-token",
                              "Basic abc_def-123",
                              "Basic dXNlcjpwYXNz===",
                              "Basic YWxpY2U= failed",
                              "token=abc;123,tail",
                              "password=abc def"};  ///< 独立经过 Qt 转义的敏感字段。
    // sample：每次只写入一个字段，确保各条规则单独生效。
    for (const auto& sample : samples)
        qCritical() << "C123 HTTP 401" << sample;
    qCritical() << QStringLiteral("Failed to delete /tmp/file.step: permission denied");
    qCritical() << QStringLiteral("Basic invalid-token HTTP 401");
    qCritical() << QStringLiteral("Basic dXNlcjpwYXNz=== HTTP 401");
    qCritical() << QStringLiteral("Basic dXNlcjpwYXNz===");
    qCritical() << QStringLiteral("GET /private/C123");
    qCritical() << QStringLiteral("Failed to get /home/user/model.step");
    qCritical() << QStringLiteral("\"DELETE /private/C456\"");
    qCritical() << QStringLiteral("https://host/path?token=abc'demo");
    qCritical() << QStringLiteral("https://host/path?token=abc\"demo");
    qCritical() << QStringLiteral("Basic export failed for C123: HTTP 401");
    qCritical() << QStringLiteral("Basic configuration missing: authentication failed");
    qCritical() << QStringLiteral("Basic validation failed for C123: invalid input");
    QVERIFY(sink->flushWithTimeout(5000));
    QFile file(path);  ///< 检查最终落盘字节。
    QVERIFY(file.open(QIODevice::ReadOnly));
    const auto data = file.readAll();  ///< 实际经过 Qt 转义和日志脱敏的记录。
    QCOMPARE(data.count("[ERROR]"), samples.size() + 12);
    QVERIFY(!data.contains("canary"));
    QVERIFY(!data.contains("/home/user/") && !data.contains("/private/") && !data.contains("host/path"));
    QVERIFY(!data.contains("demo"));
    QVERIFY(!data.contains("invalid-token") && !data.contains("dXNlcjpwYXNz") && !data.contains("YWxpY2U"));
    // fragment：凭据开头、内嵌引号内容和各类边界后的尾部都不得残留。
    for (const auto& fragment : {"two", "words", "abc", " def", "&123", ";123", "nested", "tail", "unterminated"})
        QVERIFY2(!data.contains(fragment), fragment);
    QVERIFY(!data.contains("/tmp/file.step"));
}

/**
 * @brief 批量过滤与写入测试只约束总超时和完整性，输出分段耗时便于跨版本比较。
 */
void TestLogging::testBulkErrorLog() {
    QTemporaryDir temp;  ///< 隔离批量日志输出。
    QVERIFY(temp.isValid());
    const QString path = temp.filePath("bulk.log");  ///< 批量错误日志。
    QProcess probe;  ///< 独立进程排除其他测试日志和信号订阅影响。
    probe.start(QCoreApplication::applicationFilePath(), {"--error-benchmark", path});
    QVERIFY(probe.waitForFinished(30000));
    QCOMPARE(probe.exitCode(), 0);
    const auto timings = probe.readAllStandardOutput().trimmed().split(' ');  ///< 初始化、过滤、生产和刷新总耗时。
    QCOMPARE(timings.size(), 4);
    qInfo() << "默认日志分段耗时（纳秒）" << timings;
    QFile file(path);  ///< 检查过滤结果及落盘数量。
    QVERIFY(file.open(QIODevice::ReadOnly));
    const auto data = file.readAll();  ///< 批量写入后的实际记录。
    QCOMPARE(data.count("[ERROR] [Export]"), 5000);
    QVERIFY(!data.contains("progress"));
    QVERIFY(!data.contains("secret"));
}

/**
 * @brief 无错误时不创建文件，并发首次写入在正常关闭时全部落盘。
 */
void TestLogging::testDeferredErrorLog() {
    QTemporaryDir temp;  ///< 隔离日志路径。
    QVERIFY(temp.isValid());
    const QString path = temp.filePath("logs/error.log");  ///< 尚不存在的文件。
    ErrorLogAppender sink(path);  ///< 延迟启动的默认输出器。
    LogRecord record;  ///< 用于测试过滤和并发的日志。
    // level：不应触发工作进程的级别。
    for (const auto level : {LogLevel::Trace, LogLevel::Debug, LogLevel::Info, LogLevel::Warn}) {
        record.level = level;
        QVERIFY(!sink.acceptsLevel(level));
        sink.append(record, "ignored");
    }
    QVERIFY(sink.flushWithTimeout(100));
    QVERIFY(!QFileInfo::exists(temp.filePath("logs")));
    record.level = LogLevel::Error;
    std::vector<std::thread> threads;  ///< 并发提交首批记录的线程。
    // i：每个线程使用独立的可信器件编号，正文包含模拟 Cookie。
    for (int i = 0; i < 8; ++i)
        threads.emplace_back([&, i] {
            LogRecord item = record;  ///< 并发首条错误记录。
            item.message = "Cookie: a=1; session=demo";
            item.diagnostic = QSharedPointer<ErrorDiagnostic>::create(QUuid(),
                                                                      TargetEdaFormat::KiCad,
                                                                      QStringLiteral("Symbol"),
                                                                      "C" + QString::number(i),
                                                                      ExportItemStatus{});
            sink.appendRecord(item);
        });
    // thread：等待所有生产者完成入队。
    for (auto& thread : threads)
        thread.join();
    QVERIFY(sink.closeWithTimeout(5000));
    QFile file(path);  ///< 关闭后读取实际文件。
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QByteArray data = file.readAll();  ///< 所有并发记录。
    QVERIFY(!data.contains("ignored") && !data.contains("demo"));
    // i：确认每条首批消息仅保留一次。
    for (int i = 0; i < 8; ++i)
        QCOMPARE(data.count(QStringLiteral("器件=C").toUtf8() + QByteArray::number(i)), 1);
}

/**
 * @brief 持有跨进程锁时首条错误不等待打开文件，超限只保留最新记录。
 */
void TestLogging::testDeferredOverflow() {
    QTemporaryDir temp;  ///< 隔离共享文件及锁。
    QVERIFY(temp.isValid());
    const QString path = temp.filePath("error.log");  ///< 模拟锁竞争的文件。
    QLockFile lock(path + ".lock");  ///< 阻止工作进程完成初始化。
    QVERIFY(lock.tryLock());
    QElapsedTimer timer;  ///< 构造和入队的总耗时。
    timer.start();
    ErrorLogAppender sink(path);  ///< 正在初始化的输出器。
    sink.setMaxQueueSize(2);
    LogRecord record;  ///< 待入队的错误消息。
    record.level = LogLevel::Error;
    // id：按顺序写入三个可区分的器件，队列仅保留后两个。
    for (const auto& id : QStringList{"C100", "C200", "C300"}) {
        record.diagnostic = QSharedPointer<ErrorDiagnostic>::create(
            QUuid(), TargetEdaFormat::KiCad, QStringLiteral("Symbol"), id, ExportItemStatus{});
        sink.appendRecord(record);
    }
    QVERIFY(timer.elapsed() < 1000);
    QVERIFY(!sink.flushWithTimeout(100));
    lock.unlock();
    QVERIFY(sink.flushWithTimeout(5000));
    QFile file(path);  ///< 获取实际队列输出。
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QByteArray data = file.readAll();  ///< 队列溢出后的内容。
    QVERIFY(data.contains(QStringLiteral("队列溢出").toUtf8()));
    QVERIFY(!data.contains("C100") && data.contains("C200") && data.contains("C300"));
}

/**
 * @brief 初始化阶段子进程异常退出时及时唤醒刷新调用。
 */
void TestLogging::testDeferredWorkerFailure() {
    QTemporaryDir temp;  ///< 隔离失败日志。
    QVERIFY(temp.isValid());
    qputenv("EASYKI_TEST_EXIT_WRITER", "1");
    const auto cleanup = qScopeGuard([] { qunsetenv("EASYKI_TEST_EXIT_WRITER"); });  ///< 复原测试环境。
    ErrorLogAppender sink(temp.filePath("error.log"));  ///< 工作进程在握手前退出的输出器。
    LogRecord record;  ///< 触发首次启动的记录。
    record.level = LogLevel::Error;
    sink.append(record, "early failure");
    QElapsedTimer timer;  ///< 检查是否等待完整超时时间。
    timer.start();
    QVERIFY(!sink.flushWithTimeout(5000));
    QVERIFY(timer.elapsed() < 4000);
    QVERIFY(!sink.lastError().isEmpty());
    QVERIFY(!sink.closeWithTimeout(1000));
}

/**
 * @brief 默认和显式日志共用路径时，直写进度也必须在入队前脱敏。
 */
void TestLogging::testSharedExplicitProgressIsRedacted() {
    QTemporaryDir temp;  ///< 保存合并日志的临时目录。
    QVERIFY(temp.isValid());
    const QString path = temp.filePath(QStringLiteral("error.log"));  ///< 默认和显式日志共用的路径。
    const auto sink = QSharedPointer<ErrorLogAppender>::create(path, 1048576, 5, true);  ///< 共用输出器。
    QVERIFY(sink->isValidPath());
    auto* logger = Logger::instance();  ///< 分发人读进度的日志器。
    logger->clearAppenders();
    logger->addAppender(sink);
    logger->writeProgress(QStringLiteral("progress access_token=hidden-value"));
    logger->writeProgress(QStringLiteral("progress Cookie: a=1; session=hidden-cookie"));
    logger->log(LogLevel::Error,
                LogModule::Export,
                QStringLiteral("C123 Authorization: Digest username=hidden-user, response=hidden-response"));
    QVERIFY(sink->flushWithTimeout(5000));
    logger->clearAppenders();
    QVERIFY(sink->closeWithTimeout(5000));
    QFile file(path);  ///< 用于检查脱敏结果的日志文件。
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QByteArray contents = file.readAll();  ///< 持久化的人读进度。
    QCOMPARE(contents.count('\n'), 3);
    QVERIFY(!contents.contains("hidden-value"));
    QVERIFY(contents.contains("[ERROR]"));
    QVERIFY(!contents.contains("hidden-"));
}

/**
 * @brief Qt 致命错误终止进程前应尽力刷新已接受的错误记录。
 */
void TestLogging::testFatalErrorFlushedBeforeAbort() {
    QTemporaryDir temp;  ///< 隔离致命错误测试使用的日志。
    QVERIFY(temp.isValid());
    const QString path = temp.filePath(QStringLiteral("error.log"));  ///< 被测错误文件。
    QProcess process;  ///< 会在发出 Qt 致命消息后终止的进程。
    process.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--fatal-error-probe"), path});
    QVERIFY(process.waitForFinished(10000));
    QVERIFY(process.exitStatus() == QProcess::CrashExit || process.exitCode() != 0);
    QFile file(path);  ///< 子进程终止后读取的持久化记录。
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QByteArray contents = file.readAll();  ///< 已刷新的致命错误正文。
    QVERIFY(contents.contains("[FATAL]"));
    QCOMPARE(contents.count("[FATAL]"), 1);
    QVERIFY(!contents.contains("sensitive-value"));
}

/**
 * @brief 多个进程同时追加和滚动时，每条错误记录只能保留一次。
 */
void TestLogging::testSharedErrorLogConcurrentRotation() {
    QTemporaryDir temp;  ///< 隔离并发输出和历史日志的目录。
    QVERIFY(temp.isValid());
    const QString path = temp.filePath(QStringLiteral("error.log"));  ///< 多个进程共享的日志文件。
    QList<QSharedPointer<QProcess>> processes;  ///< 同时运行的日志写入进程。
    // index：当前启动的并发实例编号。
    for (int index = 0; index < 4; ++index) {
        const auto process = QSharedPointer<QProcess>::create();  ///< 当前测试进程。
        process->start(QCoreApplication::applicationFilePath(),
                       {QStringLiteral("--shared-error-probe"), path, QString::number(index)});
        QVERIFY(process->waitForStarted(5000));
        processes.append(process);
    }
    // process：等待当前并发实例完成。
    for (const auto& process : processes) {
        QVERIFY(process->waitForFinished(20000));
        QCOMPARE(process->exitStatus(), QProcess::NormalExit);
        QCOMPARE(process->exitCode(), 0);
    }
    const QStringList files =
        QDir(temp.path()).entryList({QStringLiteral("*.log")}, QDir::Files);  ///< 当前和历史日志。
    QVERIFY(files.size() > 1);
    QSet<QByteArray> lines;  ///< 已验证的唯一日志记录。
    // name：当前读取的日志文件。
    for (const QString& name : files) {
        QFile file(temp.filePath(name));  ///< 当前或历史日志文件。
        QVERIFY(file.open(QIODevice::ReadOnly));
        while (!file.atEnd()) {
            const QByteArray line = file.readLine().trimmed();  ///< 当前日志记录。
            QVERIFY(!line.isEmpty());
            QVERIFY(!lines.contains(line));
            lines.insert(line);
        }
    }
    QCOMPARE(lines.size(), 400);
    // producer：并发实例编号。
    for (int producer = 0; producer < 4; ++producer) {
        // index：该实例的消息序号。
        for (int index = 0; index < 100; ++index)
            QVERIFY(std::any_of(lines.cbegin(), lines.cend(), [&](const QByteArray& line) {
                // line：每个器件在滚动文件集合中都应有完整记录。
                return line.contains("C" + QByteArray::number(1000 + producer * 100 + index) + " ");
            }));
    }
}

/**
 * @brief 错误日志滚动后只保留约定数量的最新文件。
 */
void TestLogging::testSharedErrorLogRetention() {
    QTemporaryDir temp;  ///< 隔离滚动输出的临时目录。
    QVERIFY(temp.isValid());
    const QString path = temp.filePath(QStringLiteral("error.log"));  ///< 被测错误日志路径。
    QProcess process;  ///< 使用较小保留数量写入错误的独立进程。
    process.start(QCoreApplication::applicationFilePath(),
                  {QStringLiteral("--shared-error-retention-probe"), path, QStringLiteral("0")});
    QVERIFY(process.waitForFinished(20000));
    QCOMPARE(process.exitCode(), 0);
    const QStringList files = QDir(temp.path()).entryList({QStringLiteral("*.log")}, QDir::Files);  ///< 日志文件集合。
    QCOMPARE(files.size(), 3);
    QByteArray contents;  ///< 当前文件与保留历史文件的内容。
    // name：当前检查的日志文件名。
    for (const QString& name : files) {
        QFile file(temp.filePath(name));  ///< 当前或历史日志文件。
        QVERIFY(file.open(QIODevice::ReadOnly));
        contents += file.readAll();
    }
    QVERIFY(contents.contains("C1099 "));
}

/**
 * @brief 未实现限时接口的自定义输出器不得被误报为刷新或关闭成功。
 */
void TestLogging::testCustomAppenderWithoutTimedMethods() {
    class LegacyAppender : public IAppender {
    public:
        bool legacyCalled = false;  ///< 限时接口是否意外调用了旧接口。

        /**
         * @brief 接受测试记录但不产生输出。
         */
        void append(const LogRecord&, const QString&) override {}

        void flush() override {
            legacyCalled = true;
        }

        void close() override {
            legacyCalled = true;
        }
    };

    LegacyAppender appender;  ///< 只实现传统接口的自定义输出器。
    QVERIFY(!appender.flushWithTimeout(1));
    QVERIFY(!appender.closeWithTimeout(1));
    QVERIFY(!appender.legacyCalled);
}

// ========== 日志宏测试 ==========

/**
 * @brief 验证 testLogMacros 测试场景。
 */
void TestLogging::testLogMacros() {
    Logger::instance()->clearAppenders();
    Logger::instance()->setGlobalLevel(LogLevel::Trace);

    QSignalSpy spy(Logger::instance(), &Logger::logRecord);

    LOG_TRACE(LogModule::Core, "Trace message");
    LOG_DEBUG(LogModule::Network, "Debug message");
    LOG_INFO(LogModule::Export, "Info message");
    LOG_WARN(LogModule::UI, "Warn message");
    LOG_ERROR(LogModule::Pipeline, "Error message");

    QCOMPARE(spy.count(), 5);

    // 验证级别
    QCOMPARE(spy.at(0).at(0).value<LogRecord>().level, LogLevel::Trace);
    QCOMPARE(spy.at(1).at(0).value<LogRecord>().level, LogLevel::Debug);
    QCOMPARE(spy.at(2).at(0).value<LogRecord>().level, LogLevel::Info);
    QCOMPARE(spy.at(3).at(0).value<LogRecord>().level, LogLevel::Warn);
    QCOMPARE(spy.at(4).at(0).value<LogRecord>().level, LogLevel::Error);
}

// ========== QtLogAdapter 测试 ==========

/**
 * @brief 验证 testQtLogAdapter 测试场景。
 */
void TestLogging::testQtLogAdapter() {
    Logger::instance()->clearAppenders();
    Logger::instance()->setGlobalLevel(LogLevel::Debug);

    QSignalSpy spy(Logger::instance(), &Logger::logRecord);

    // 安装适配器
    QtLogAdapter::install();
    QVERIFY2(QtLogAdapter::isInstalled(), "QtLogAdapter should be installed");
    QtLogAdapter::setDefaultModule(LogModule::Core);

    // 使用 Qt 日志 — 用 qInfo/qWarning 而非 qDebug，因为 CI Qt release 构建下 qDebug 可能是 no-op
    qInfo() << "Qt info message";
    qWarning() << "Qt warning message";

    // 验证 Qt 日志被捕获 — QTRY_VERIFY 适应 offscreen 平台下可能的异步投递
    QTRY_VERIFY_WITH_TIMEOUT(spy.count() == 2, 1000);

    // 卸载适配器
    QtLogAdapter::uninstall();
}

/**
 * @brief 执行控制台输出探针或常规日志单元测试。
 * @param argc 命令行参数数量。
 * @param argv 命令行参数。
 * @return 测试进程退出状态。
 */
int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);  ///< 测试进程的 Qt 应用对象。
    const QStringList args = app.arguments();  ///< 当前测试进程的参数。
    if (args.contains(QStringLiteral("--internal-log-writer")) && qEnvironmentVariableIsSet("EASYKI_TEST_EXIT_WRITER"))
        return 77;
    const bool structured =
        args.size() == 3 && args.at(1) == QStringLiteral("--structured-benchmark");  ///< 测量导出诊断。
    if (structured || (args.size() == 3 && args.at(1) == QStringLiteral("--error-benchmark"))) {
        QElapsedTimer timer;  ///< 分段统计主线程耗时。
        timer.start();
        auto sink = QSharedPointer<ErrorLogAppender>::create(args.at(2));  ///< 使用生产队列与滚动策略。
        auto* logger = Logger::instance();  ///< 按生产路径分发日志。
        logger->clearAppenders();
        logger->addAppender(sink);
        logger->setGlobalLevel(LogLevel::Trace);
        const auto init = timer.nsecsElapsed();  ///< 初始化耗时。
        timer.restart();
        // i：低级别消息序号。
        for (int i = 0; i < 100000; ++i)
            logger->log(LogLevel::Info, LogModule::Export, QStringLiteral("progress"));
        const auto low = timer.nsecsElapsed();  ///< 过滤耗时。
        ExportItemStatus status;  ///< 模拟网络失败时已有的进度信息。
        status.hasNetworkDiagnostic = true;
        status.networkStatusCode = 403;
        status.networkErrorType = static_cast<int>(NetworkErrorType::Forbidden);
        const auto task = QUuid::createUuid();  ///< 同一批导出的任务编号。
        timer.restart();
        // i：批量错误序号。
        for (int i = 0; i < 5000; ++i) {
            const auto message = QStringLiteral("C2040 export failed HTTP 403 token=secret");  ///< 非可信正文。
            if (structured) {
                const auto diagnostic = QSharedPointer<ErrorDiagnostic>::create(
                    task, TargetEdaFormat::KiCad, QStringLiteral("Model3D"), QStringLiteral("C2040"), status);
                ///< 包含提取受控字段的开销。
                logger->log(LogLevel::Error, LogModule::Export, message, nullptr, nullptr, 0, diagnostic);
            } else {
                logger->log(LogLevel::Error, LogModule::Export, message);
            }
        }
        const auto errors = timer.nsecsElapsed();  ///< 生产者耗时。
        if (!sink->flushWithTimeout(10000))
            return 1;
        QTextStream(stdout) << init << " " << low << " " << errors << " " << timer.nsecsElapsed() << Qt::endl;
        return 0;
    }
    if (args.size() == 3 && (args.at(1) == QStringLiteral("--fatal-error-probe") ||
                             args.at(1) == QStringLiteral("--service-fatal-probe")) ||
        (args.size() == 4 && args.at(1) == QStringLiteral("--service-fatal-probe"))) {
#ifdef Q_OS_UNIX
        const rlimit noCore{0, 0};  ///< 避免致命消息测试产生崩溃转储。
        (void)setrlimit(RLIMIT_CORE, &noCore);
#endif
        const auto sink = QSharedPointer<ErrorLogAppender>::create(args.at(2));  ///< 持久化致命日志的输出器。
        if (!sink->isValidPath())
            return 1;
        Logger::instance()->clearAppenders();
        if (args.size() == 4) {
            const auto explicitLog = QSharedPointer<FileAppender>::create(args.at(3), 10 * 1024 * 1024, 5, false);
            ///< 模拟 CLI 在默认文件前注册独立同步日志。
            if (!explicitLog->isValidPath())
                return 1;
            Logger::instance()->addAppender(explicitLog);
        }
        Logger::instance()->addAppender(sink);
        if (args.at(1) == QStringLiteral("--service-fatal-probe")) {
            if (qEnvironmentVariableIsSet("EASYKI_TEST_FATAL_SYNC"))
                Logger::instance()->addAppender(QSharedPointer<ConsoleAppender>::create(false, false, true));
            const QString elapsedPath = qEnvironmentVariable("EASYKI_TEST_FATAL_ELAPSED");  ///< 可选的耗时记录。
            QElapsedTimer elapsed;  ///< 仅测量日志分发、写入和辅助进程回收。
            elapsed.start();
            Logger::instance()->logError(LogModule::Core, ErrorDiagnostic::Event::ServiceInit, "sensitive-value");
            const auto milliseconds = elapsed.elapsed();  ///< 在系统处理异常退出之前采样。
            if (!elapsedPath.isEmpty()) {
                QFile elapsedFile(elapsedPath);  ///< 在终止前持久化测量结果。
                if (!elapsedFile.open(QIODevice::WriteOnly) ||
                    elapsedFile.write(QByteArray::number(milliseconds)) < 0 || !elapsedFile.flush())
                    return 1;
            }
            std::abort();
        }
        QtLogAdapter::install();
        qFatal("fatal-probe access_token=sensitive-value");
    }
    if (args.size() == 4 && (args.at(1) == QStringLiteral("--shared-error-probe") ||
                             args.at(1) == QStringLiteral("--shared-error-retention-probe"))) {
        const int maxFiles = args.at(1) == QStringLiteral("--shared-error-probe") ? 100 : 3;  ///< 日志保留数量。
        ErrorLogAppender appender(args.at(2), 2048, maxFiles);  ///< 多个进程共同写入的错误日志。
        if (!appender.isValidPath())
            return 1;
        LogRecord record;  ///< 此实例产生的错误记录。
        record.level = LogLevel::Error;
        // index：本实例产生的消息序号。
        for (int index = 0; index < 100; ++index) {
            const QString id =
                QStringLiteral("C%1").arg(1000 + args.at(3).toInt() * 100 + index);  ///< 跨进程唯一编号。
            record.diagnostic = QSharedPointer<ErrorDiagnostic>::create(
                QUuid(), TargetEdaFormat::KiCad, QStringLiteral("Symbol"), id, ExportItemStatus{});
            appender.appendRecord(record);
        }
        return appender.closeWithTimeout(15000) ? 0 : 2;
    }
#ifdef Q_OS_WIN
    if (args.size() == 2 && args.at(1) == QStringLiteral("--windows-console-probe")) {
        HANDLE output = CreateConsoleScreenBuffer(GENERIC_READ | GENERIC_WRITE,
                                                  FILE_SHARE_READ | FILE_SHARE_WRITE,
                                                  nullptr,
                                                  CONSOLE_TEXTMODE_BUFFER,
                                                  nullptr);  ///< 标准输出缓冲区。
        if (output == INVALID_HANDLE_VALUE && AllocConsole())
            output = CreateConsoleScreenBuffer(GENERIC_READ | GENERIC_WRITE,
                                               FILE_SHARE_READ | FILE_SHARE_WRITE,
                                               nullptr,
                                               CONSOLE_TEXTMODE_BUFFER,
                                               nullptr);
        if (output == INVALID_HANDLE_VALUE)
            return 77;
        HANDLE error = CreateConsoleScreenBuffer(GENERIC_READ | GENERIC_WRITE,
                                                 FILE_SHARE_READ | FILE_SHARE_WRITE,
                                                 nullptr,
                                                 CONSOLE_TEXTMODE_BUFFER,
                                                 nullptr);  ///< 标准错误缓冲区。
        if (error == INVALID_HANDLE_VALUE) {
            CloseHandle(output);
            return 77;
        }
        const HANDLE oldOutput = GetStdHandle(STD_OUTPUT_HANDLE);  ///< 原始标准输出句柄。
        const HANDLE oldError = GetStdHandle(STD_ERROR_HANDLE);  ///< 原始标准错误句柄。
        const auto restore = qScopeGuard([&]() {
            SetStdHandle(STD_OUTPUT_HANDLE, oldOutput);
            SetStdHandle(STD_ERROR_HANDLE, oldError);
            CloseHandle(output);
            CloseHandle(error);
        });  ///< 恢复标准句柄并关闭测试缓冲区。
        if (!SetStdHandle(STD_OUTPUT_HANDLE, output) || !SetStdHandle(STD_ERROR_HANDLE, error))
            return 1;
        {
            ConsoleAppender appender(false, true);  ///< 通过辅助进程写入控制台的异步输出器。
            LogRecord record;  ///< 分别发送到标准输出和标准错误的日志记录。
            record.level = LogLevel::Info;
            appender.append(record, QStringLiteral("OUT_FIRST"));
            record.level = LogLevel::Error;
            appender.append(record, QStringLiteral("ERR_FIRST"));
            if (!appender.closeWithTimeout(10000))
                return 2;
        }
        char outputText[9] = {};  ///< 标准输出首行的字符。
        char errorText[9] = {};  ///< 标准错误首行的字符。
        DWORD outputCount = 0;  ///< 已读取的标准输出字符数。
        DWORD errorCount = 0;  ///< 已读取的标准错误字符数。
        const COORD origin{0, 0};  ///< 两个测试缓冲区的左上角。
        if (!ReadConsoleOutputCharacterA(output, outputText, sizeof(outputText), origin, &outputCount) ||
            !ReadConsoleOutputCharacterA(error, errorText, sizeof(errorText), origin, &errorCount))
            return 3;
        return outputCount == sizeof(outputText) && errorCount == sizeof(errorText) &&
                       QByteArray(outputText, sizeof(outputText)) == QByteArrayLiteral("OUT_FIRST") &&
                       QByteArray(errorText, sizeof(errorText)) == QByteArrayLiteral("ERR_FIRST")
                   ? 0
                   : 4;
    }
#endif
#ifdef Q_OS_LINUX
    if (args.size() == 4 && args.at(1) == QStringLiteral("--thread-reaper-probe")) {
        std::atomic_int phase{0};  ///< 线程状态：0 为启动，1 为已转交，2 为结束，负数为失败。
        QThread* worker = QThread::create([&]() {
            {
                FileLogProcess process;  ///< 由工作线程启动和转交的日志子进程。
                if (!process.open(args.at(2), 1048576, 3, 5000) ||
                    process.append(QJsonArray{QStringLiteral("blocked")}, 200)) {
                    phase.store(-1);
                    return;
                }
            }
            int expected = 0;  ///< 仅在主线程尚未放弃时报告转交完成。
            if (!phase.compare_exchange_strong(expected, 1))
                return;
            while (phase.load() == 1)
                QThread::msleep(10);
        });  ///< 保持创建线程存活以测试真实的跨线程转交。
        worker->start();
        const auto cleanup = qScopeGuard([&]() {
            phase.store(2);
            worker->wait();
            delete worker;
        });  ///< 始终停止并回收测试工作线程。
        QElapsedTimer timer;  ///< 等待转交和回收的时限。
        timer.start();
        while (phase.load() == 0 && timer.elapsed() < 7000)
            QThread::msleep(10);
        if (phase.load() != 1)
            return 1;
        QFile release(args.at(3));  ///< 允许辅助进程完成受阻写入的标记。
        if (!release.open(QIODevice::WriteOnly))
            return 2;
        release.close();
        timer.restart();
        while (timer.elapsed() < 4000) {
            QCoreApplication::processEvents();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            bool hasChildren = false;  ///< 当前进程的任一线程是否仍持有子进程。
            const QDir tasks(QStringLiteral("/proc/self/task"));  ///< 当前进程的线程目录。
            // task：当前检查的线程编号。
            for (const QString& task : tasks.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
                QFile children(tasks.filePath(task + QStringLiteral("/children")));  ///< 当前线程的子进程列表。
                if (children.open(QIODevice::ReadOnly) && !children.readAll().trimmed().isEmpty()) {
                    hasChildren = true;
                    break;
                }
            }
            if (!hasChildren)
                return 0;
            QThread::msleep(10);
        }
        return 3;
    }
    if (args.size() == 4 && args.at(1) == QStringLiteral("--file-reaper-probe")) {
        {
            FileLogProcess process;  ///< 由主线程直接管理的受阻日志子进程。
            if (!process.open(args.at(2), 1048576, 3, 5000))
                return 1;
            if (process.append(QJsonArray{QStringLiteral("blocked")}, 200))
                return 2;
        }
        QFile release(args.at(3));  ///< 允许辅助进程完成受阻写入的标记。
        if (!release.open(QIODevice::WriteOnly))
            return 3;
        release.close();
        const QString childrenPath = QStringLiteral("/proc/self/task/%1/children").arg(getpid());  ///< 子进程列表。
        QElapsedTimer timer;  ///< 等待辅助进程被回收的时限。
        timer.start();
        while (timer.elapsed() < 4000) {
            QCoreApplication::processEvents();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            QFile children(childrenPath);  ///< 主线程创建的未回收子进程。
            if (children.open(QIODevice::ReadOnly) && children.readAll().trimmed().isEmpty())
                return 0;
            QThread::msleep(10);
        }
        return 4;
    }
    if (args.size() == 4 && args.at(1) == QStringLiteral("--rollover-cleanup-probe")) {
        FileAppender appender(args.at(2), 16, 2, true);  ///< 清理历史文件时受控失败的输出器。
        if (!appender.isValidPath())
            return 1;
        LogRecord record;  ///< 触发滚动的日志记录。
        appender.append(record, QStringLiteral("current-record-abcdefghijklmnopqrstuvwxyz"));
        if (appender.closeWithTimeout(5000))
            return 2;
        return appender.lastError().contains(args.at(3)) ? 0 : 3;
    }
    if (args.size() == 4 && args.at(1) == QStringLiteral("--parent-exit-probe")) {
        const bool console = args.at(2) == QStringLiteral("console");  ///< 是否测试标准错误子进程。
        QProcess helper;  ///< 故意在父进程被杀死时仍处于写入阻塞的辅助进程。
        QProcessEnvironment helperEnvironment = QProcessEnvironment::systemEnvironment();  ///< 辅助进程的父进程身份。
        helperEnvironment.insert(QStringLiteral("EASYKI_LOG_PARENT_PID"),
                                 QString::number(QCoreApplication::applicationPid()));
        helper.setProcessEnvironment(helperEnvironment);
        if (console)
            helper.setProcessChannelMode(QProcess::ForwardedErrorChannel);
        else
            helper.setStandardErrorFile(QProcess::nullDevice());
        helper.start(QCoreApplication::applicationFilePath(),
                     console ? QStringList{QStringLiteral("--internal-console-writer"), QStringLiteral("stderr")}
                             : QStringList{QStringLiteral("--internal-log-writer")});
        if (!helper.waitForStarted(5000))
            return 1;
        QJsonObject open{{QStringLiteral("op"), QStringLiteral("open")}};  ///< 初始化辅助进程的请求。
        if (!console) {
            open.insert(QStringLiteral("path"), args.at(3));
            open.insert(QStringLiteral("max_size"), 1048576);
            open.insert(QStringLiteral("max_files"), 3);
        }
        const QByteArray openLine = QJsonDocument(open).toJson(QJsonDocument::Compact) + '\n';  ///< 初始化请求字节。
        if (helper.write(openLine) != openLine.size() || !helper.waitForReadyRead(5000) ||
            !QJsonDocument::fromJson(helper.readLine()).object().value(QStringLiteral("ok")).toBool())
            return 2;
        QJsonObject append{{QStringLiteral("op"), QStringLiteral("append")}};  ///< 触发受阻写入的请求。
        if (console)
            append.insert(QStringLiteral("data"), QString::fromLatin1(QByteArrayLiteral("blocked").toBase64()));
        else
            append.insert(QStringLiteral("messages"), QJsonArray{QStringLiteral("blocked")});
        const QByteArray appendLine = QJsonDocument(append).toJson(QJsonDocument::Compact) + '\n';  ///< 写入请求字节。
        if (helper.write(appendLine) != appendLine.size())
            return 3;
        helper.waitForBytesWritten(1000);
        fprintf(stdout, "%lld\n", static_cast<long long>(helper.processId()));
        fflush(stdout);
        helper.waitForFinished(-1);
        return 4;
    }
#endif
    if (args.size() == 3 && args.at(1) == QStringLiteral("--internal-console-writer"))
        return runConsoleLogWorker(args.at(2) == QStringLiteral("stderr"));
    if (args.size() == 2 && args.at(1) == QStringLiteral("--internal-log-writer"))
        return runFileLogWorker();
    if (args.size() == 2 && args.at(1) == QStringLiteral("--console-worker-probe")) {
        FileLogProcess output;  ///< 继承标准输出的子进程控制器。
        FileLogProcess error;  ///< 继承标准错误的子进程控制器。
        if (!output.openConsole(false, 5000) || !error.openConsole(true, 5000))
            return 1;
        if (!output.appendConsole(QStringLiteral("普通日志 HELLO\n").toUtf8(), 5000) ||
            !error.appendConsole(QStringLiteral("错误日志 ERROR\n").toUtf8(), 5000))
            return 2;
        return output.close(5000) && error.close(5000) ? 0 : 3;
    }
    if (args.size() == 3 && args.at(1) == QStringLiteral("--single-file-probe")) {
        FileAppender appender(args.at(2), 1048576, 3, true);  ///< 运行时调整滚动配置的异步日志器。
        if (!appender.isValidPath())
            return 1;
        // 预留 Windows 的 CRLF 空间，确保第二条记录不会再次触发滚动。
        appender.setMaxSize(20);
        appender.setMaxFiles(1);
        LogRecord record;  ///< 触发滚动及后续写入的日志记录。
        appender.append(record, QStringLiteral("this message triggers rollover"));
        appender.append(record, QStringLiteral("after rollover"));
        return appender.closeWithTimeout(2000) ? 0 : 2;
    }
#ifdef Q_OS_LINUX
    if (args.size() == 3 && args.at(1) == QStringLiteral("--file-destructor-probe")) {
        FileAppender appender(args.at(2), 1048576, 3, true);  ///< 向永久阻塞设备输出的异步日志器。
        if (!appender.isValidPath())
            return 1;
        LogRecord record;  ///< 触发受阻写入的日志记录。
        appender.append(record, QStringLiteral("blocked"));
        if (appender.closeWithTimeout(100))
            return 2;
        fprintf(stderr, "TIMEOUT\n");
        fflush(stderr);
        return 0;
    }
    if (args.size() == 3 && args.at(1) == QStringLiteral("--rollover-rename-probe")) {
        FileAppender appender(args.at(2), 16, 3, true);  ///< 滚动重命名受控失败的文件输出器。
        if (!appender.isValidPath())
            return 1;
        const QByteArray directory = QFile::encodeName(QFileInfo(args.at(2)).absolutePath());  ///< 日志目录的本地路径。
        if (chmod(directory.constData(), 0500) != 0)
            return 4;
        if (access(directory.constData(), W_OK) == 0) {
            chmod(directory.constData(), 0700);
            return 77;
        }
        LogRecord record;  ///< 触发滚动的日志记录。
        appender.append(record, QStringLiteral("this message triggers rollover"));
        const bool closed = appender.closeWithTimeout(2000);  ///< 无目录写权限时的关闭结果。
        chmod(directory.constData(), 0700);
        if (closed)
            return 2;
        const QString error = appender.lastError();  ///< 滚动重命名失败的诊断。
        return error.contains(args.at(2)) && error.contains(QStringLiteral("rename")) ? 0 : 3;
    }
    if (args.size() == 3 && args.at(1) == QStringLiteral("--rollover-error-probe")) {
        FileAppender appender(args.at(2), 16, 3, true);  ///< 滚动时底层写入失败的文件输出器。
        if (!appender.isValidPath())
            return 1;
        LogRecord record;  ///< 触发滚动的日志记录。
        appender.append(record, QStringLiteral("this message triggers rollover"));
        if (appender.closeWithTimeout(2000))
            return 2;
        const QString error = appender.lastError();  ///< 写入失败的路径及原因。
        return error.contains(args.at(2)) ? 0 : 3;
    }
    if (args.size() == 3 &&
        (args.at(1) == QStringLiteral("--file-close-probe") || args.at(1) == QStringLiteral("--file-flush-probe") ||
         args.at(1) == QStringLiteral("--file-overflow-probe"))) {
        FileAppender appender(args.at(2), 1024 * 1024, 3, true);  ///< 被控设备上的异步文件输出器。
        if (!appender.isValidPath())
            return 1;
        const bool overflow = args.at(1) == QStringLiteral("--file-overflow-probe");  ///< 是否需要触发队列溢出。
        const bool closeFirst = args.at(1) == QStringLiteral("--file-close-probe");  ///< 首次等待是否请求关闭。
        if (overflow)
            appender.setMaxQueueSize(2);
        LogRecord record;  ///< 限时关闭测试使用的日志记录。
        appender.append(record, QStringLiteral("final-file-record"));
        const QString notification = qEnvironmentVariable("EASYKI_TEST_BLOCK_NOTIFY");  ///< 写入已进入设备的标记。
        QElapsedTimer timer;  ///< 等待首次写入进入设备的时限。
        timer.start();
        while (!QFileInfo::exists(notification) && timer.elapsed() < 5000)
            QThread::msleep(10);
        if (!QFileInfo::exists(notification))
            return 5;
        if (overflow) {
            // index：用于触发文件队列溢出的记录序号。
            for (int index = 0; index < 100; ++index)
                appender.append(record, QStringLiteral("queued-%1").arg(index));
            appender.append(record, QStringLiteral("LAST_FILE_MESSAGE"));
        }
        if (closeFirst ? appender.closeWithTimeout(100) : appender.flushWithTimeout(100))
            return 2;
        if (closeFirst)
            appender.append(record, QStringLiteral("after-close"));
        fprintf(stderr, "TIMEOUT\n");
        fflush(stderr);
        if (getchar() == EOF)
            return 3;
        if (!closeFirst && !appender.flushWithTimeout(5000))
            return 4;
        if (!appender.closeWithTimeout(5000))
            return 4;
        appender.append(record, QStringLiteral("after-close"));
        return 0;
    }
#endif
    if (args.size() == 3 && args.at(1) == QStringLiteral("--console-probe")) {
        if (args.at(2) == QStringLiteral("blocked-error-exit")) {
            ConsoleAppender appender(false, true, true);  ///< 将全部日志发送到受阻标准错误的输出器。
            LogRecord record;  ///< 触发标准错误写入的日志记录。
            record.level = LogLevel::Error;
            appender.append(record, QString(1024 * 1024, QLatin1Char('X')));
            QThread::msleep(100);
            if (appender.closeWithTimeout(50))
                return 1;
            fprintf(stdout, "TIMEOUT\n");
            fflush(stdout);
            return 0;
        }
#ifdef Q_OS_LINUX
        if (args.at(2) == QStringLiteral("broken-pipe")) {
            ConsoleAppender appender(false, true);  ///< 写向即将失去接收端的管道。
            LogRecord record;  ///< 断管测试使用的日志记录。
            record.level = LogLevel::Info;
            fprintf(stderr, "READY\n");
            fflush(stderr);
            if (getchar() == EOF)
                return 1;
            appender.append(record, QStringLiteral("broken pipe"));
            if (appender.flushWithTimeout(3000))
                return 2;
            if (appender.closeWithTimeout(3000))
                return 3;
            return 0;
        }
#endif
        if (args.at(2) == QStringLiteral("blocked-exit")) {
#ifdef Q_OS_LINUX
            const int originalFlags = fcntl(STDOUT_FILENO, F_GETFL);  ///< 创建输出器前原始管道的状态标志。
#endif
            ConsoleAppender appender(false, true);  ///< 向持续阻塞的管道写入日志。
#ifdef Q_OS_LINUX
            if (originalFlags < 0 || fcntl(STDOUT_FILENO, F_GETFL) != originalFlags)
                return 2;
#endif
            LogRecord record;  ///< 析构测试使用的日志记录。
            record.level = LogLevel::Info;
            appender.append(record, QString(1024 * 1024, QLatin1Char('X')));
            QThread::msleep(100);
            if (appender.closeWithTimeout(50))
                return 1;
            fprintf(stderr, "TIMEOUT\n");
            fflush(stderr);
            return 0;
        }
        if (args.at(2) == QStringLiteral("blocked")) {
            ConsoleAppender appender(false, true);  ///< 异步管道写入器。
            appender.setMaxQueueSize(2);
            LogRecord record;  ///< 管道测试使用的日志记录。
            record.level = LogLevel::Info;
            appender.append(record, QString(1024 * 1024, QLatin1Char('X')));
            QThread::msleep(100);
            // index：用于触发控制台队列溢出的记录序号。
            for (int index = 0; index < 100; ++index)
                appender.append(record, QStringLiteral("queued-%1").arg(index));
            appender.append(record, QStringLiteral("LAST_MESSAGE"));
            if (appender.flushWithTimeout(50))
                return 1;
            if (appender.closeWithTimeout(50))
                return 3;
            appender.append(record, QStringLiteral("AFTER_CLOSE"));
            fprintf(stderr, "TIMEOUT\n");
            fflush(stderr);
            if (!appender.closeWithTimeout(10000))
                return 2;
            appender.close();
            return 0;
        }
        ConsoleAppender appender(args.at(2).startsWith(QStringLiteral("color")),
                                 args.at(2) == QStringLiteral("async") ||
                                     args.at(2) == QStringLiteral("color-async"));  ///< 待验证的控制台输出器。
        LogRecord record;  ///< 用于验证输出流的日志记录。
        record.level = LogLevel::Info;
        appender.append(record, QStringLiteral("普通日志 HELLO"));
        record.level = LogLevel::Error;
        appender.append(record, QStringLiteral("错误日志 ERROR"));
        appender.close();
        return 0;
    }
    TestLogging test;  ///< 日志测试集合。
    return QTest::qExec(&test, argc, argv);
}

#include "test_logging.moc"
