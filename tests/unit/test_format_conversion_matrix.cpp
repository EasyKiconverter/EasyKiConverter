#include "core/ExporterFactory.h"
#include "services/LibraryImportService.h"
#include "tests/common/TestPaths.hpp"
#include "utils/TargetCapabilities.h"

#include <QDir>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

using namespace EasyKiConverter;
using namespace EasyKiConverter::Test;

namespace {

/**
 * @brief 返回目标格式符号库文件扩展名。
 * @param target 目标格式。
 * @return 扩展名（含点）。
 */
QString symbolExtension(TargetEdaFormat target) {
    switch (target) {
        case TargetEdaFormat::Altium:
            return QStringLiteral(".SchLib");
        case TargetEdaFormat::Eagle:
            return QStringLiteral(".lbr");
        case TargetEdaFormat::Xpedition:
            return QStringLiteral("_Symbols.zip");
        default:
            return QStringLiteral(".kicad_sym");
    }
}

/**
 * @brief 声明支持的输入→输出能力矩阵。
 * @param hasSymbols 是否产出符号。
 * @param hasFootprints 是否产出封装。
 * @param target 目标格式。
 * @param expectSymbolSuccess 是否期望符号导出必须成功。
 * @param expectFootprintSuccess 是否期望封装导出必须成功。
 * @details 必成：符号/封装 → KiCad 与 Altium。其余目标允许能力缺口，但失败须有诊断。
 */
void capabilityFor(bool hasSymbols,
                   bool hasFootprints,
                   TargetEdaFormat target,
                   bool& expectSymbolSuccess,
                   bool& expectFootprintSuccess) {
    const bool mustBaseline =
        target == TargetEdaFormat::KiCad || target == TargetEdaFormat::Altium;  ///< 通用基线目标。
    expectSymbolSuccess = hasSymbols && mustBaseline;
    expectFootprintSuccess = hasFootprints && mustBaseline;
}

/**
 * @brief 判断路径是否为非空产物。
 * @param path 文件或目录路径。
 * @return 文件非空或目录含条目时返回 true。
 */
bool hasNonEmptyOutput(const QString& path) {
    const QFileInfo info(path);  ///< 路径信息。
    if (!info.exists())
        return false;
    if (info.isDir())
        return !QDir(path).entryList(QDir::Files | QDir::NoDotAndDotDot).isEmpty();
    return info.size() > 0;
}

}  // namespace

class TestFormatConversionMatrix final : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void convertsInputToTarget_data();
    void convertsInputToTarget();
    void everyTargetHasSymbolExporter();
    void declaresModel3DCapabilityPerFormat();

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

    // fixtures：声明支持的输入样本（含 Altium SchLib）。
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
 * @brief 单个转换组合：符号与封装分别断言导出产物。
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
    QVERIFY2(!result.symbols.isEmpty() == expectSymbols, qPrintable(sourceName + " symbol presence mismatch"));
    QVERIFY2(!result.footprints.isEmpty() == expectFootprints, qPrintable(sourceName + " footprint presence mismatch"));

    const auto target = static_cast<TargetEdaFormat>(targetRaw);  ///< 当前目标格式。
    bool expectSymbolSuccess = false;  ///< 是否期望符号导出成功。
    bool expectFootprintSuccess = false;  ///< 是否期望封装导出成功。
    capabilityFor(expectSymbols, expectFootprints, target, expectSymbolSuccess, expectFootprintSuccess);

    // tempDir：本组合输出目录。
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    bool symbolExported = false;  ///< 符号导出是否成功且产物非空。
    bool footprintExported = false;  ///< 封装导出是否成功且产物非空。
    QString failureHint;  ///< 失败提示。
    QStringList symbolDiags;  ///< 符号导出器诊断。
    QStringList footprintDiags;  ///< 封装导出器诊断。

    if (expectSymbols) {
        auto symbolExporter = ExporterFactory::createSymbolExporter(target);  ///< 符号导出器。
        if (!symbolExporter) {
            failureHint = QStringLiteral("no symbol exporter");
        } else {
            const QString symbolPath =
                tempDir.filePath(QStringLiteral("MatrixLib") + symbolExtension(target));  ///< 符号输出路径。
            if (symbolExporter->exportSymbolLibrary(
                    result.symbols, QStringLiteral("MatrixLib"), symbolPath, false, false)) {
                symbolExported = hasNonEmptyOutput(symbolPath);
                if (!symbolExported)
                    failureHint = QStringLiteral("symbol output empty");
            } else {
                failureHint = QStringLiteral("symbol export failed");
            }
            symbolDiags = symbolExporter->diagnostics();
        }
    }
    if (expectFootprints) {
        auto footprintExporter = ExporterFactory::createFootprintExporter(target);  ///< 封装导出器。
        if (!footprintExporter) {
            if (failureHint.isEmpty())
                failureHint = QStringLiteral("no footprint exporter");
        } else {
            const QString footprintPath = tempDir.filePath(QStringLiteral("MatrixLib"));  ///< 封装输出路径。
            if (footprintExporter->exportFootprintLibrary(
                    result.footprints, QStringLiteral("MatrixLib"), footprintPath)) {
                footprintExported = hasNonEmptyOutput(footprintPath);
                if (!footprintExported && failureHint.isEmpty())
                    failureHint = QStringLiteral("footprint output empty");
            } else if (failureHint.isEmpty()) {
                failureHint = QStringLiteral("footprint export failed: ") +
                              footprintExporter->diagnostics().join(QLatin1Char(';'));
            }
            footprintDiags = footprintExporter->diagnostics();
        }
    }

    // 符号与封装分别断言，不得互相掩盖。
    if (expectSymbolSuccess) {
        QVERIFY2(symbolExported,
                 qPrintable(sourceName + "->" + QString::number(targetRaw) + " symbol failed: " + failureHint));
    }
    if (expectFootprintSuccess) {
        QVERIFY2(footprintExported,
                 qPrintable(sourceName + "->" + QString::number(targetRaw) + " footprint failed: " + failureHint));
    }
    // 非基线目标允许能力缺口，但失败必须留下诊断。
    if (expectSymbols && !expectSymbolSuccess && !symbolExported) {
        QVERIFY2(!symbolDiags.isEmpty(),
                 qPrintable(sourceName + "->" + QString::number(targetRaw) + " symbol failed without diagnostics"));
    }
    if (expectFootprints && !expectFootprintSuccess && !footprintExported) {
        QVERIFY2(!footprintDiags.isEmpty(),
                 qPrintable(sourceName + "->" + QString::number(targetRaw) + " footprint failed without diagnostics"));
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

/**
 * @brief 验证三维能力按格式声明，且嵌入式目标只接受 STEP。
 */
void TestFormatConversionMatrix::declaresModel3DCapabilityPerFormat() {
    for (const auto& cap : targetCapabilities()) {  // 当前目标能力。
        QVERIFY2(cap.model3D || cap.id == QStringLiteral("orcad"), qPrintable(cap.id + " should declare model3D"));
        if (cap.embeddedModel) {
            QVERIFY2(cap.modelFormats.contains(QStringLiteral("step")),
                     qPrintable(cap.id + " embedded model requires step"));
            QVERIFY2(!cap.modelFormats.contains(QStringLiteral("wrl")),
                     qPrintable(cap.id + " embedded model must not advertise wrl"));
        } else if (cap.model3D) {
            QVERIFY2(!cap.modelFormats.isEmpty(), qPrintable(cap.id + " standalone model needs formats"));
        }
    }
}

QTEST_GUILESS_MAIN(TestFormatConversionMatrix)
#include "test_format_conversion_matrix.moc"
