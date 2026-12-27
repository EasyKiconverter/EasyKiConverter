#include "../common/TestPaths.hpp"
#include "core/parser/ImporterRegistry.h"
#include "models/ComponentData.h"
#include "services/LibraryImportService.h"
#include "services/export/ParallelExportService.h"
#include "ui/viewmodels/LibraryImportViewModel.h"

#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest/QtTest>

using namespace EasyKiConverter;
using namespace EasyKiConverter::Test;

namespace {

/**
 * @brief 将文本写入临时文件。
 * @param dir 临时目录。
 * @param fileName 文件名。
 * @param content 文件内容。
 * @return 写出的绝对路径。
 */
QString writeTempFile(const QTemporaryDir& dir, const QString& fileName, const QByteArray& content) {
    const QString path = dir.filePath(fileName);  ///< 输出文件路径。
    QFile file(path);  ///< 临时输出文件。
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        file.write(content);
        file.close();
    }
    return path;
}

}  // namespace

class TestLibraryImportViewModel final : public QObject {
    Q_OBJECT

private slots:

    /**
     * @brief 验证空输入列表给出状态提示且不产生结果。
     */
    void emptyInputReportsStatus() {
        // service：被测导入服务。
        LibraryImportService service;
        // viewModel：被测导入视图模型。
        LibraryImportViewModel viewModel(&service);

        viewModel.importFiles({});
        QCOMPARE(viewModel.importedSymbolCount(), 0);
        QVERIFY(!viewModel.statusMessage().isEmpty());
        QVERIFY(viewModel.importResults().isEmpty());
    }

    /**
     * @brief 验证混合好坏文件导入保持部分成功并上报诊断与失败文件计数。
     */
    void mixedFilesReportPartialSuccessAndDiagnostics() {
        // tempDir：测试临时目录。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        // goodPath：合法 KiCad 库路径。
        const QString goodPath = TestPaths::goldenPath(QStringLiteral("kicad/golden_symbol_library.kicad_sym"));
        QVERIFY(QFileInfo::exists(goodPath));
        // badPath：无法识别格式的文件路径。
        const QString badPath = writeTempFile(tempDir, QStringLiteral("bad.txt"), QByteArrayLiteral("not a library\n"));

        // service：被测导入服务。
        LibraryImportService service;
        // viewModel：被测导入视图模型。
        LibraryImportViewModel viewModel(&service);
        QSignalSpy completedSpy(&viewModel, &LibraryImportViewModel::importCompleted);  ///< 导入完成信号侦听。

        viewModel.importFiles({goodPath, badPath});
        QVERIFY(completedSpy.count() >= 1);

        QCOMPARE(viewModel.importedSymbolCount(), 1);
        QCOMPARE(viewModel.failedFileCount(), 1);
        QCOMPARE(viewModel.importResults().size(), 1);
        QCOMPARE(viewModel.importResults().at(0).toMap().value(QStringLiteral("name")).toString(),
                 QStringLiteral("GOLDEN_SYMBOL"));
        QCOMPARE(viewModel.importResults().at(0).toMap().value(QStringLiteral("sourceFile")).toString(), goodPath);
        QCOMPARE(viewModel.fileResults().size(), 2);
        QCOMPARE(viewModel.fileResults().at(0).toMap().value(QStringLiteral("ok")).toBool(), true);
        QCOMPARE(viewModel.fileResults().at(1).toMap().value(QStringLiteral("ok")).toBool(), false);
        QVERIFY(!viewModel.diagnostics().isEmpty());
        // 部分成功提示必须包含成功符号数与失败文件数。
        QVERIFY(viewModel.statusMessage().contains(QStringLiteral("%1").arg(viewModel.importedSymbolCount())));
        QVERIFY(viewModel.statusMessage().contains(QStringLiteral("%1").arg(viewModel.failedFileCount())));
        QVERIFY(viewModel.statusMessage().contains(QStringLiteral("失败文件")));
    }

    /**
     * @brief 验证选中集合控制导出计划，命中条目携带预构建符号 IR（IR 直通关联）。
     */
    void selectionControlsExportPlanWithPrebuiltIrs() {
        // multiPath：含多个符号的黄金库路径。
        const QString multiPath = TestPaths::goldenPath(QStringLiteral("kicad/golden_multi_component_lib.kicad_sym"));
        QVERIFY(QFileInfo::exists(multiPath));

        // service：被测导入服务。
        LibraryImportService service;
        // viewModel：被测导入视图模型。
        LibraryImportViewModel viewModel(&service);
        viewModel.importFiles({multiPath});

        // symbolCount：黄金库符号数量。
        const int symbolCount = viewModel.importedSymbolCount();
        QVERIFY(symbolCount >= 2);

        // fullPlan：全选导出计划。
        const LibraryImportExportPlan fullPlan = viewModel.buildExportPlan();
        QCOMPARE(fullPlan.componentIds.size(), symbolCount);
        QCOMPARE(fullPlan.prebuiltIrs.size(), symbolCount);
        QCOMPARE(fullPlan.cachedData.size(), symbolCount);
        for (const QString& componentId : fullPlan.componentIds) {  // 当前条目编号。
            QVERIFY(fullPlan.prebuiltIrs.contains(componentId));
            QVERIFY(fullPlan.cachedData.contains(componentId));
            QVERIFY(fullPlan.cachedData.value(componentId));
            QCOMPARE(fullPlan.cachedData.value(componentId)->lcscId(), componentId);
            QCOMPARE(fullPlan.prebuiltIrs.value(componentId).name, fullPlan.cachedData.value(componentId)->name());
        }

        viewModel.setResultSelected(0, false);
        QCOMPARE(viewModel.selectedCount(), symbolCount - 1);
        // reducedPlan：取消首个符号后的导出计划。
        const LibraryImportExportPlan reducedPlan = viewModel.buildExportPlan();
        QCOMPARE(reducedPlan.componentIds.size(), symbolCount - 1);
        QVERIFY(!reducedPlan.prebuiltIrs.contains(fullPlan.componentIds.at(0)));

        viewModel.selectAllResults(false);
        QVERIFY(viewModel.buildExportPlan().isEmpty());
        QCOMPARE(viewModel.selectedCount(), 0);

        viewModel.selectAllResults(true);
        QCOMPARE(viewModel.buildExportPlan().componentIds.size(), symbolCount);
    }

    /**
     * @brief 验证预构建 IR 注入导出服务后可跳过网络预加载并导出符号库。
     */
    void prebuiltIrsFlowThroughExportService() {
        // tempDir：测试临时目录。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        // goldenPath：黄金样本路径。
        const QString goldenPath = TestPaths::goldenPath(QStringLiteral("kicad/golden_symbol_library.kicad_sym"));
        QVERIFY(QFileInfo::exists(goldenPath));

        // service：被测导入服务。
        LibraryImportService importService;
        // viewModel：被测导入视图模型。
        LibraryImportViewModel viewModel(&importService);
        viewModel.importFiles({goldenPath});
        // plan：待导出计划。
        const LibraryImportExportPlan plan = viewModel.buildExportPlan();
        QVERIFY(!plan.isEmpty());

        // exportService：不挂接网络服务的导出服务（导入链路无需网络）。
        ParallelExportService exportService;
        exportService.setPrebuiltSymbolIrs(plan.prebuiltIrs);
        ExportOptions options;  ///< 仅符号导出选项。
        options.outputPath = tempDir.path();
        options.libName = QStringLiteral("ImportedLib");
        options.exportSymbol = true;
        options.exportFootprint = false;
        options.exportModel3D = false;
        options.exportPreviewImages = false;
        options.exportDatasheet = false;
        options.targetFormat = TargetEdaFormat::KiCad;
        exportService.setOptions(options);

        QSignalSpy preloadSpy(&exportService, &ParallelExportService::preloadCompleted);  ///< 预加载完成信号侦听。
        exportService.startPreload(plan.componentIds);
        // 预构建条目应同步完成预加载，不触发网络获取。
        QVERIFY(preloadSpy.count() >= 1);
        QCOMPARE(preloadSpy.first().at(0).toInt(), plan.componentIds.size());
        QCOMPARE(exportService.cachedData().size(), plan.componentIds.size());

        QSignalSpy completedSpy(&exportService, &ParallelExportService::completed);  ///< 导出完成信号侦听。
        exportService.startExport();
        QVERIFY(completedSpy.wait(30000));
        QCOMPARE(completedSpy.first().at(0).toInt(), plan.componentIds.size());

        // 输出符号库应包含预构建 IR 的符号名。
        const QString libraryPath = tempDir.filePath(QStringLiteral("ImportedLib.kicad_sym"));  ///< 输出符号库路径。
        QVERIFY(QFileInfo::exists(libraryPath));
        QFile libraryFile(libraryPath);  ///< 输出符号库文件。
        QVERIFY(libraryFile.open(QIODevice::ReadOnly));
        const QByteArray libraryContent = libraryFile.readAll();  ///< 输出符号库内容。
        libraryFile.close();
        QVERIFY(libraryContent.contains("GOLDEN_SYMBOL"));
    }
};

QTEST_GUILESS_MAIN(TestLibraryImportViewModel)
#include "test_library_import_viewmodel.moc"
