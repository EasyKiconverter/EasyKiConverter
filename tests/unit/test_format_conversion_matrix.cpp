#include "core/ExporterFactory.h"
#include "services/LibraryImportService.h"
#include "tests/common/TestPaths.hpp"

#include <QDir>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

using namespace EasyKiConverter;
using namespace EasyKiConverter::Test;

class TestFormatConversionMatrix final : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void convertsInputToTarget_data();
    void convertsInputToTarget();
    void everyTargetHasSymbolExporter();

private:
    std::unique_ptr<LibraryImportService> m_service;  ///< 导入服务。
};

/**
 * @brief 初始化导入服务。
 */
void TestFormatConversionMatrix::initTestCase() {
    m_service = std::make_unique<LibraryImportService>();
}

/**
 * @brief 为每个声明支持的输入→目标组合生成独立数据行。
 */
void TestFormatConversionMatrix::convertsInputToTarget_data() {
    QTest::addColumn<QString>("sourceName");
    QTest::addColumn<QString>("sourcePath");
    QTest::addColumn<int>("targetRaw");
    QTest::addColumn<bool>("expectSymbols");
    QTest::addColumn<bool>("expectFootprints");

    struct Sample {
        const char* name;
        QString path;
        bool symbols;
        bool footprints;
    };

    // fixtures：声明支持的输入样本。
    const QList<Sample> fixtures = {
        {"kicad-symbol", TestPaths::goldenPath(QStringLiteral("kicad/golden_symbol_library.kicad_sym")), true, false},
        {"kicad-footprint", TestPaths::goldenPath(QStringLiteral("kicad/golden_footprint.kicad_mod")), false, true},
        {"cadstar", TestPaths::fixturePath(QStringLiteral("cadstar/Sample.lib")), true, true},
        {"pcad", TestPaths::fixturePath(QStringLiteral("pcad/Sample.pcb")), false, true},
        {"xpedition-symbol", TestPaths::fixturePath(QStringLiteral("xpedition/Sample.SYM.1")), true, false},
        {"xpedition-hkp", TestPaths::fixturePath(QStringLiteral("xpedition/Sample.CEL.HKP")), false, true},
    };
    // targets：互转目标格式。
    const QList<TargetEdaFormat> targets = {
        TargetEdaFormat::KiCad,
        TargetEdaFormat::Altium,
        TargetEdaFormat::Eagle,
        TargetEdaFormat::Pcad,
        TargetEdaFormat::Xpedition,
    };
    for (const Sample& sample : fixtures) {  // 当前输入样本。
        for (const TargetEdaFormat target : targets) {  // 当前目标格式。
            // rowName：数据行名称。
            const QByteArray rowName = QByteArray(sample.name) + "->" + QByteArray::number(static_cast<int>(target));
            QTest::newRow(rowName.constData()) << QString::fromLatin1(sample.name) << sample.path
                                               << static_cast<int>(target) << sample.symbols << sample.footprints;
        }
    }
}

/**
 * @brief 单个转换组合：导入 IR 并导出到目标，校验产物非空。
 */
void TestFormatConversionMatrix::convertsInputToTarget() {
    QFETCH(QString, sourceName);
    QFETCH(QString, sourcePath);
    QFETCH(int, targetRaw);
    QFETCH(bool, expectSymbols);
    QFETCH(bool, expectFootprints);

    QVERIFY2(QFileInfo::exists(sourcePath), qPrintable(sourceName + " fixture missing"));
    // result：导入结果。
    const LibraryImportFileResult result = m_service->importFile(sourcePath);
    QVERIFY2(result.hasExportableIr(), qPrintable(sourceName + " produced no IR"));
    if (expectSymbols)
        QVERIFY2(!result.symbols.isEmpty(), qPrintable(sourceName + " expected symbols"));
    if (expectFootprints)
        QVERIFY2(!result.footprints.isEmpty(), qPrintable(sourceName + " expected footprints"));

    const auto target = static_cast<TargetEdaFormat>(targetRaw);  ///< 当前目标格式。
    // tempDir：本组合输出目录。
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    bool producedFile = false;  ///< 是否写出非空产物。
    QString failureHint;  ///< 失败提示。

    if (!result.symbols.isEmpty()) {
        auto symbolExporter = ExporterFactory::createSymbolExporter(target);  ///< 符号导出器。
        if (!symbolExporter) {
            failureHint = QStringLiteral("no symbol exporter");
        } else {
            const QString symbolPath = tempDir.filePath(QStringLiteral("MatrixLib.kicad_sym"));  ///< 符号输出路径。
            if (symbolExporter->exportSymbolLibrary(
                    result.symbols, QStringLiteral("MatrixLib"), symbolPath, false, false)) {
                producedFile = QFileInfo::exists(symbolPath) && QFileInfo(symbolPath).size() > 0;
                if (!producedFile)
                    failureHint = QStringLiteral("symbol output empty");
            } else {
                failureHint = QStringLiteral("symbol export failed");
            }
        }
    }
    if (!result.footprints.isEmpty()) {
        auto footprintExporter = ExporterFactory::createFootprintExporter(target);  ///< 封装导出器。
        if (!footprintExporter) {
            if (failureHint.isEmpty())
                failureHint = QStringLiteral("no footprint exporter");
        } else {
            const QString footprintPath = tempDir.filePath(QStringLiteral("MatrixLib"));  ///< 封装输出路径。
            if (footprintExporter->exportFootprintLibrary(
                    result.footprints, QStringLiteral("MatrixLib"), footprintPath)) {
                // 目录格式看条目，单文件看大小。
                const bool hasOutput =
                    QFileInfo::exists(footprintPath) &&
                    (QFileInfo(footprintPath).isDir()
                         ? !QDir(footprintPath).entryList(QDir::Files | QDir::NoDotAndDotDot).isEmpty()
                         : QFileInfo(footprintPath).size() > 0);
                if (hasOutput)
                    producedFile = true;
                else if (failureHint.isEmpty())
                    failureHint = QStringLiteral("footprint output empty");
            } else if (failureHint.isEmpty()) {
                failureHint = QStringLiteral("footprint export failed");
            }
        }
    }

    // 声明支持的组合必须成功：全部输入→KiCad；符号输入→Altium。
    const bool mustSucceed =
        target == TargetEdaFormat::KiCad || (!result.symbols.isEmpty() && target == TargetEdaFormat::Altium);
    if (mustSucceed) {
        QVERIFY2(producedFile, qPrintable(sourceName + "->" + QString::number(targetRaw) + " failed: " + failureHint));
    }
}

/**
 * @brief 验证全部注册目标格式均可创建符号导出入口（OrCAD 仅符号）。
 */
void TestFormatConversionMatrix::everyTargetHasSymbolExporter() {
    // formats：全部目标格式。
    const QList<TargetEdaFormat> formats = {
        TargetEdaFormat::KiCad,
        TargetEdaFormat::Altium,
        TargetEdaFormat::Xpedition,
        TargetEdaFormat::Allegro,
        TargetEdaFormat::Pads,
        TargetEdaFormat::Eagle,
        TargetEdaFormat::Pcad,
        TargetEdaFormat::Cadstar,
        TargetEdaFormat::Orcad,
        TargetEdaFormat::LibrePcb,
        TargetEdaFormat::Horizon,
    };
    for (const TargetEdaFormat format : formats) {  // 当前目标格式。
        QVERIFY2(ExporterFactory::createSymbolExporter(format) != nullptr,
                 qPrintable(QStringLiteral("missing symbol exporter for %1").arg(static_cast<int>(format))));
        if (format != TargetEdaFormat::Orcad) {
            QVERIFY2(ExporterFactory::createFootprintExporter(format) != nullptr,
                     qPrintable(QStringLiteral("missing footprint exporter for %1").arg(static_cast<int>(format))));
        }
    }
}

QTEST_GUILESS_MAIN(TestFormatConversionMatrix)
#include "test_format_conversion_matrix.moc"
