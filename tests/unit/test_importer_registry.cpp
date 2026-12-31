#include "core/parser/ConversionReport.h"
#include "core/parser/ImporterRegistry.h"

#include <QTest>

using namespace EasyKiConverter::Parser;

class TestImporterRegistry : public QObject {
    Q_OBJECT

private slots:

    // 验证注册表拒绝无效描述和重复 ID，并保留合法注册顺序。
    /**
     * @brief 验证 registersUniqueImporters 测试场景。
     */
    void registersUniqueImporters() {
        // registry：导入器注册表。
        ImporterRegistry registry;
        const ImporterDescriptor descriptor{
            QStringLiteral("pcad"),
            QStringLiteral("P-CAD ASCII"),
            DetectedFormat::PcadSExpression,
            {QStringLiteral(".pcb")},
            [](const QString& fileName, const QByteArray&) { return fileName.endsWith(QStringLiteral(".pcb")); }};
        QVERIFY(registry.registerImporter(descriptor));
        QVERIFY(!registry.registerImporter(descriptor));
        QVERIFY(!registry.registerImporter({{}, {}, DetectedFormat::Unknown, {}, {}}));
        QCOMPARE(registry.importers().size(), 1);
        QCOMPARE(registry.detect(QStringLiteral("board.pcb"), {})->id, QStringLiteral("pcad"));
        QVERIFY(registry.detect(QStringLiteral("board.txt"), {}) == nullptr);
    }

    // 验证内置导入器覆盖当前已有解析器，且重复初始化不会注册重复项。
    /**
     * @brief 验证 registersBuiltInImporters 测试场景。
     */
    void registersBuiltInImporters() {
        // registry：导入器注册表。
        ImporterRegistry registry;
        QVERIFY(registry.registerBuiltInImporters());
        QCOMPARE(registry.importers().size(), 7);
        QVERIFY(registry.registerBuiltInImporters());
        QCOMPARE(registry.importers().size(), 7);

        const ImporterDescriptor* pcad =
            registry.detect(QStringLiteral("board.pcb"), QByteArrayLiteral("(ACCEL_ASCII \"board\""));
        QVERIFY(pcad != nullptr);
        QCOMPARE(pcad->id, QStringLiteral("pcad-ascii-pcb"));
        const ImporterDescriptor* hkp =
            registry.detect(QStringLiteral("device.pdb.hkp"), QByteArrayLiteral(".FILETYPE ASCII_PDB\n"));
        QVERIFY(hkp != nullptr);
        QCOMPARE(hkp->id, QStringLiteral("xpedition-hkp"));
        // KiCad 符号库导入器同时要求扩展名与内容头，任一不满足都不得误匹配。
        const ImporterDescriptor* kicad = registry.detect(QStringLiteral("device.kicad_sym"),
                                                          QByteArrayLiteral("(kicad_symbol_lib (version 20211014)"));
        QVERIFY(kicad != nullptr);
        QCOMPARE(kicad->id, QStringLiteral("kicad-symbol-lib"));
        QVERIFY(registry.detect(QStringLiteral("device.kicad_sym"), QByteArrayLiteral("(not_a_kicad_lib")) == nullptr);
        QVERIFY(registry.detect(QStringLiteral("device.txt"), QByteArrayLiteral("(kicad_symbol_lib")) == nullptr);
    }

    // 验证可为已注册导入器挂接解析回调，并在未挂接时保持空回调。
    /**
     * @brief 验证 setParseCallbackUpdatesExistingImporter 测试场景。
     */
    void setParseCallbackUpdatesExistingImporter() {
        // registry：导入器注册表。
        ImporterRegistry registry;
        QVERIFY(registry.registerBuiltInImporters());
        const ImporterDescriptor* kicad =
            registry.detect(QStringLiteral("device.kicad_sym"), QByteArrayLiteral("(kicad_symbol_lib"));
        QVERIFY(kicad != nullptr);
        QVERIFY(!kicad->parse);

        bool invoked = false;  ///< 回调是否被调用。
        QVERIFY(registry.setParseCallback(QStringLiteral("kicad-symbol-lib"),
                                          [&invoked](const QString&, const QByteArray&, ParseDiagnostics*) {
                                              invoked = true;
                                              return ImportOutcome{};
                                          }));
        const ImporterDescriptor* updated =
            registry.detect(QStringLiteral("device.kicad_sym"), QByteArrayLiteral("(kicad_symbol_lib"));
        QVERIFY(updated != nullptr);
        QVERIFY(updated->parse);
        const ImportOutcome invokedOutcome =
            updated->parse(QStringLiteral("device.kicad_sym"), QByteArrayLiteral("x"), nullptr);  ///< 回调输出。
        QVERIFY(invokedOutcome.symbols.isEmpty());
        QVERIFY(invoked);
        QVERIFY(!registry.setParseCallback(QStringLiteral("missing-id"), ImportParseCallback{}));
    }

    // 验证报告可以合并解析诊断、记录进度，并保留取消后的部分成功状态。
    /**
     * @brief 验证 reportsPartialProgressAndCancellation 测试场景。
     */
    void reportsPartialProgressAndCancellation() {
        // report：测试生成的诊断报告。
        ConversionReport report;
        report.setProgress(2, 5, QStringLiteral("part-2"));
        QCOMPARE(report.progress().completed, 2);
        QCOMPARE(report.progress().total, 5);
        QCOMPARE(report.status(), ConversionStatus::Ok);

        // warning：导入器检测过程产生的警告信息。
        ParseDiagnostic warning;
        warning.severity = ParseSeverity::Warning;
        warning.scope = ParseScope::Component;
        warning.entity = QStringLiteral("U1");
        warning.message = QStringLiteral("测试警告");
        report.add(warning);
        QCOMPARE(report.status(), ConversionStatus::Warning);

        report.markCancelled();
        QVERIFY(report.isCancelled());
        QCOMPARE(report.status(), ConversionStatus::Skipped);
        QCOMPARE(report.progress().currentItem, QStringLiteral("part-2"));
    }
};

QTEST_GUILESS_MAIN(TestImporterRegistry)
#include "test_importer_registry.moc"
