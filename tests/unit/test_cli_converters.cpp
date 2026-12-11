#include "services/export/ParallelExportService.h"
#include "utils/CommandLineParser.h"
#include "utils/cli/BatchConverter.h"
#include "utils/cli/BomConverter.h"
#include "utils/cli/CliContext.h"
#include "utils/cli/CliConverter.h"
#include "utils/cli/CliExportWaiter.h"
#include "utils/cli/ComponentConverter.h"

#include <QCoreApplication>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

using namespace EasyKiConverter;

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
