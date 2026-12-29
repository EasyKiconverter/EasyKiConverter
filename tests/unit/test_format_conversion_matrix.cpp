#include "core/ExporterFactory.h"
#include "services/LibraryImportService.h"
#include "tests/common/TestPaths.hpp"

#include <QDir>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>

using namespace EasyKiConverter;
using namespace EasyKiConverter::Test;

class TestFormatConversionMatrix final : public QObject {
    Q_OBJECT

private slots:

    /**
     * @brief 验证各输入格式产物可经 IR 导出到多种目标格式。
     */
    void convertsImportedIrToMultipleTargets() {
        // service：统一导入服务。
        LibraryImportService service;
        // tempDir：导出输出目录。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        // fixtures：输入样本（格式 → 路径）。
        const QList<QPair<QString, QString>> fixtures = {
            {QStringLiteral("kicad-symbol"),
             TestPaths::goldenPath(QStringLiteral("kicad/golden_symbol_library.kicad_sym"))},
            {QStringLiteral("kicad-footprint"),
             TestPaths::goldenPath(QStringLiteral("kicad/golden_footprint.kicad_mod"))},
            {QStringLiteral("cadstar"), TestPaths::fixturePath(QStringLiteral("cadstar/Sample.lib"))},
            {QStringLiteral("pcad"), TestPaths::fixturePath(QStringLiteral("pcad/Sample.pcb"))},
            {QStringLiteral("xpedition-symbol"), TestPaths::fixturePath(QStringLiteral("xpedition/Sample.SYM.1"))},
            {QStringLiteral("xpedition-hkp"), TestPaths::fixturePath(QStringLiteral("xpedition/Sample.CEL.HKP"))},
        };

        // targets：目标格式子集，覆盖符号与封装导出入口。
        const QList<TargetEdaFormat> targets = {
            TargetEdaFormat::KiCad,
            TargetEdaFormat::Altium,
            TargetEdaFormat::Eagle,
            TargetEdaFormat::Pcad,
            TargetEdaFormat::Xpedition,
        };

        for (const auto& fixture : fixtures) {  // 当前输入样本。
            const QString sourceName = fixture.first;  ///< 输入格式名。
            const QString sourcePath = fixture.second;  ///< 输入文件路径。
            if (!QFileInfo::exists(sourcePath)) {
                QSKIP("fixture missing");
            }
            // result：导入结果。
            const LibraryImportFileResult result = service.importFile(sourcePath);
            QVERIFY2(result.hasExportableIr(), qPrintable(sourceName + " produced no IR"));

            for (const TargetEdaFormat target : targets) {  // 当前目标格式。
                // outDir：当前组合的输出目录。
                const QString outDir =
                    tempDir.filePath(sourceName + QStringLiteral("_") + QString::number(static_cast<int>(target)));
                QVERIFY(QDir().mkpath(outDir));

                bool exported = false;  ///< 本组合是否至少完成一种导出。
                QString failureHint;  ///< 失败提示，便于定位能力缺口。
                if (!result.symbols.isEmpty()) {
                    auto symbolExporter = ExporterFactory::createSymbolExporter(target);  ///< 符号导出器。
                    if (symbolExporter) {
                        // symbolPath：符号库输出文件路径。
                        const QString symbolPath = QDir(outDir).filePath(QStringLiteral("MatrixLib.kicad_sym"));
                        exported = symbolExporter->exportSymbolLibrary(
                                       result.symbols, QStringLiteral("MatrixLib"), symbolPath, false, false) ||
                                   exported;
                        if (!exported)
                            failureHint = QStringLiteral("symbol export failed");
                    } else {
                        failureHint = QStringLiteral("no symbol exporter");
                    }
                }
                if (!exported && !result.footprints.isEmpty()) {
                    auto footprintExporter = ExporterFactory::createFootprintExporter(target);  ///< 封装导出器。
                    if (footprintExporter) {
                        // footprintPath：封装库输出路径（目录或单文件，由格式决定）。
                        const QString footprintPath = QDir(outDir).filePath(QStringLiteral("MatrixLib"));
                        exported = footprintExporter->exportFootprintLibrary(
                                       result.footprints, QStringLiteral("MatrixLib"), footprintPath) ||
                                   exported;
                    } else if (failureHint.isEmpty()) {
                        failureHint = QStringLiteral("no footprint exporter");
                    }
                }
                // KiCad 是通用基线必须成功；符号输入还应到达 Altium。
                if (target == TargetEdaFormat::KiCad) {
                    QVERIFY2(exported, qPrintable(sourceName + " -> kicad failed: " + failureHint));
                }
                if (!result.symbols.isEmpty() && target == TargetEdaFormat::Altium) {
                    QVERIFY2(exported, qPrintable(sourceName + " -> altium failed: " + failureHint));
                }
            }
        }
    }

    /**
     * @brief 验证全部注册目标格式均可创建符号与封装导出器（互转目标覆盖）。
     */
    void everyTargetHasSymbolAndFootprintExporters() {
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
            // OrCAD 当前仅支持符号库，不要求封装导出器。
            if (format != TargetEdaFormat::Orcad) {
                QVERIFY2(ExporterFactory::createFootprintExporter(format) != nullptr,
                         qPrintable(QStringLiteral("missing footprint exporter for %1").arg(static_cast<int>(format))));
            }
        }
    }
};

QTEST_GUILESS_MAIN(TestFormatConversionMatrix)
#include "test_format_conversion_matrix.moc"
