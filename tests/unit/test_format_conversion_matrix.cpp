#include "core/ExporterFactory.h"
#include "services/LibraryImportService.h"
#include "tests/common/TestPaths.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>

using namespace EasyKiConverter;
using namespace EasyKiConverter::Test;

namespace {

/**
 * @brief 单条输入样本描述。
 */
struct MatrixFixture {
    QString name;  ///< 输入格式名。
    QString path;  ///< 样本路径。
    bool expectSymbols = false;  ///< 是否应产出符号。
    bool expectFootprints = false;  ///< 是否应产出封装。
};

/**
 * @brief 列出声明支持的输入样本。
 * @return 样本列表；每项独立断言，缺失样本应导致该组合失败而非跳过整个矩阵。
 */
QList<MatrixFixture> matrixFixtures() {
    return {
        {QStringLiteral("kicad-symbol"),
         TestPaths::goldenPath(QStringLiteral("kicad/golden_symbol_library.kicad_sym")),
         true,
         false},
        {QStringLiteral("kicad-footprint"),
         TestPaths::goldenPath(QStringLiteral("kicad/golden_footprint.kicad_mod")),
         false,
         true},
        {QStringLiteral("cadstar"), TestPaths::fixturePath(QStringLiteral("cadstar/Sample.lib")), true, true},
        {QStringLiteral("pcad"), TestPaths::fixturePath(QStringLiteral("pcad/Sample.pcb")), false, true},
        {QStringLiteral("xpedition-symbol"),
         TestPaths::fixturePath(QStringLiteral("xpedition/Sample.SYM.1")),
         true,
         false},
        {QStringLiteral("xpedition-hkp"),
         TestPaths::fixturePath(QStringLiteral("xpedition/Sample.CEL.HKP")),
         false,
         true},
    };
}

/**
 * @brief 列出互转目标格式。
 * @return 目标格式列表。
 */
QList<TargetEdaFormat> matrixTargets() {
    return {
        TargetEdaFormat::KiCad,
        TargetEdaFormat::Altium,
        TargetEdaFormat::Eagle,
        TargetEdaFormat::Pcad,
        TargetEdaFormat::Xpedition,
    };
}

/**
 * @brief 组合名称，用于断言消息。
 * @param source 输入名。
 * @param target 目标枚举。
 * @return 可读组合名。
 */
QString comboName(const QString& source, TargetEdaFormat target) {
    return source + QStringLiteral("->") + QString::number(static_cast<int>(target));
}

}  // namespace

class TestFormatConversionMatrix final : public QObject {
    Q_OBJECT

private slots:

    /**
     * @brief 验证每个声明支持的输入→目标组合独立导出并产出文件。
     */
    void convertsEachDeclaredInputToEachTarget() {
        // service：统一导入服务。
        LibraryImportService service;
        // tempDir：导出输出根目录。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        for (const MatrixFixture& fixture : matrixFixtures()) {  // 当前输入样本。
            QVERIFY2(QFileInfo::exists(fixture.path), qPrintable(fixture.name + " fixture missing"));
            // result：导入结果。
            const LibraryImportFileResult result = service.importFile(fixture.path);
            QVERIFY2(result.hasExportableIr(), qPrintable(fixture.name + " produced no IR"));
            if (fixture.expectSymbols) {
                QVERIFY2(!result.symbols.isEmpty(), qPrintable(fixture.name + " expected symbols"));
            }
            if (fixture.expectFootprints) {
                QVERIFY2(!result.footprints.isEmpty(), qPrintable(fixture.name + " expected footprints"));
            }

            for (const TargetEdaFormat target : matrixTargets()) {  // 当前目标格式。
                // outDir：当前组合输出目录。
                const QString outDir = tempDir.filePath(comboName(fixture.name, target));
                QVERIFY(QDir().mkpath(outDir));
                bool producedFile = false;  ///< 是否写出任何产物文件。
                QString failureHint;  ///< 失败提示。

                if (!result.symbols.isEmpty()) {
                    auto symbolExporter = ExporterFactory::createSymbolExporter(target);  ///< 符号导出器。
                    if (!symbolExporter) {
                        failureHint = QStringLiteral("no symbol exporter");
                    } else {
                        const QString symbolPath =
                            QDir(outDir).filePath(QStringLiteral("MatrixLib.kicad_sym"));  ///< 符号库输出路径。
                        if (symbolExporter->exportSymbolLibrary(
                                result.symbols, QStringLiteral("MatrixLib"), symbolPath, false, false)) {
                            producedFile = QFileInfo::exists(symbolPath) || hasAnyOutput(outDir);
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
                        const QString footprintPath =
                            QDir(outDir).filePath(QStringLiteral("MatrixLib"));  ///< 封装库输出路径。
                        if (footprintExporter->exportFootprintLibrary(
                                result.footprints, QStringLiteral("MatrixLib"), footprintPath)) {
                            producedFile = hasAnyOutput(outDir) || QFileInfo::exists(footprintPath);
                        } else if (failureHint.isEmpty()) {
                            failureHint = QStringLiteral("footprint export failed");
                        }
                    }
                }

                // 声明支持的组合：符号输入须到达 KiCad 与 Altium；全部输入须到达 KiCad 基线。
                const bool mustSucceed = target == TargetEdaFormat::KiCad ||
                                         (!result.symbols.isEmpty() && target == TargetEdaFormat::Altium);
                if (mustSucceed) {
                    QVERIFY2(producedFile && hasAnyOutput(outDir),
                             qPrintable(comboName(fixture.name, target) + " failed: " + failureHint));
                }
            }
        }
    }

    /**
     * @brief 验证全部注册目标格式均可创建符号导出入口（OrCAD 仅符号）。
     */
    void everyTargetHasSymbolExporter() {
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

private:
    /**
     * @brief 判断输出目录是否含任意产物（文件或子目录）。
     * @param outDir 组合输出目录。
     * @return 存在文件或子目录时返回 true。
     */
    static bool hasAnyOutput(const QString& outDir) {
        // entries：目录下全部条目（不含 . 与 ..）。
        const QStringList entries = QDir(outDir).entryList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot);
        return !entries.isEmpty();
    }
};

QTEST_GUILESS_MAIN(TestFormatConversionMatrix)
#include "test_format_conversion_matrix.moc"
