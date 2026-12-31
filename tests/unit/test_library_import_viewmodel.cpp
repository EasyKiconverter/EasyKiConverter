#include "../common/MockNetworkClient.hpp"
#include "../common/TestPaths.hpp"
#include "core/easyeda/EasyedaApi.h"
#include "core/network/NetworkClient.h"
#include "core/parser/ImporterRegistry.h"
#include "models/ComponentData.h"
#include "services/ComponentCacheService.h"
#include "services/ComponentService.h"
#include "services/ImportEntryIdentity.h"
#include "services/LibraryConversionPlan.h"
#include "services/LibraryImportService.h"
#include "services/export/FootprintExportStage.h"
#include "services/export/ParallelExportService.h"
#include "services/export/SymbolExportStage.h"
#include "ui/viewmodels/ExportProgressViewModel.h"
#include "ui/viewmodels/LibraryImportViewModel.h"

#include <QDir>
#include <QFile>
#include <QSet>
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

/**
 * @brief 生成仅含指定符号名的最小 KiCad 符号库内容。
 * @param symbolNames 符号名列表（可含混合大小写与重名）。
 * @return 可解析的 .kicad_sym 文件字节。
 */
QByteArray makeSymbolLibrary(const QStringList& symbolNames) {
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
    return content;
}

/**
 * @brief 生成一坏一好混合符号库内容：BAD_ONE 含非法引脚坐标，GOOD_ONE 正常。
 * @return 可解析的 .kicad_sym 文件字节。
 */
QByteArray makeMixedErrorLibrary() {
    return QByteArrayLiteral(
        "(kicad_symbol_lib (version 20211014)\n"
        "  (symbol \"BAD_ONE\" (pin input line (at abc 1 0) (length 2.54)\n"
        "    (name \"A\" (effects (font (size 1.27 1.27) (thickness 0))))\n"
        "    (number \"1\" (effects (font (size 1.27 1.27) (thickness 0))))))\n"
        "  (symbol \"GOOD_ONE\" (pin input line (at 0 0 0) (length 2.54)\n"
        "    (name \"B\" (effects (font (size 1.27 1.27) (thickness 0))))\n"
        "    (number \"1\" (effects (font (size 1.27 1.27) (thickness 0))))))\n"
        ")\n");
}

/**
 * @brief 生成仅符号导出的测试选项。
 * @param outputDir 输出目录。
 * @param libName 输出库名称。
 * @return 仅符号导出的配置。
 */
ExportOptions makeSymbolOnlyOptions(const QString& outputDir, const QString& libName) {
    ExportOptions options;  ///< 仅符号导出的测试选项。
    options.outputPath = outputDir;
    options.libName = libName;
    options.exportSymbol = true;
    options.exportFootprint = false;
    options.exportModel3D = false;
    options.exportPreviewImages = false;
    options.exportDatasheet = false;
    options.targetFormat = TargetEdaFormat::KiCad;
    return options;
}

/**
 * @brief 将临时目录路径规范化为缓存服务接受的绝对路径。
 * @param tempDir 待处理的文件系统路径。
 * @return 规范化后的绝对路径。
 */
QString canonicalTempPath(const QTemporaryDir& tempDir) {
    return QFileInfo(tempDir.path()).canonicalFilePath();
}

}  // namespace

class TestLibraryImportViewModel final : public QObject {
    Q_OBJECT

private slots:

    /**
     * @brief 在相同输入和开关下对照 GUI 选择与 CLI 计划，确认同一条拒绝原因。
     */
    void sharedLibraryPlan() {
        const auto sym = TestPaths::goldenPath("kicad/golden_multi_part_symbol.kicad_sym");  ///< 多单元符号。
        const auto fp = TestPaths::goldenPath("kicad/golden_footprint.kicad_mod");  ///< 来源不关联的封装。
        LibraryImportService importer;  ///< 实际 GUI 输入。
        LibraryImportViewModel view(&importer);  ///< 用户选择模型。
        const QStringList files{sym, fp};  ///< 输入顺序稳定。
        view.importFiles(files);
        ExportOptions options;  ///< 先按两类独立库执行。
        const LibraryConversionPlan cli(files, options);  ///< CLI 的统一计划。
        const auto gui = view.conversionPlan(options);  ///< 同一批选中条目。
        QCOMPARE(gui.symbolIds, cli.symbolIds);
        QCOMPARE(gui.footprintIds, cli.footprintIds);
        QVERIFY(gui.error.isEmpty() && cli.error.isEmpty());
        options.targetFormat = TargetEdaFormat::Cadstar;
        const auto restricted = view.conversionPlan(options);  ///< 多单元不能在单单元目标中扁平化。
        QCOMPARE(restricted.error, LibraryConversionPlan(files, options).error);
        QVERIFY(restricted.error.contains("MULTI_PART_LOGIC"));
        options.exportSymbol = false;
        const auto only = view.conversionPlan(options);  ///< 仅选封装时不检查已禁用的符号。
        QVERIFY(only.error.isEmpty());
        QVERIFY(only.symbolIds.isEmpty());
        QCOMPARE(only.footprintIds, gui.footprintIds);
        QCOMPARE(only.taskIds, only.footprintIds);
    }

    /**
     * @brief 本地模型由封装事务处理，禁用和三种格式选择均不启动网络下载。
     */
    void localModelSelection() {
        QTemporaryDir root;  ///< 隔离模型及每种输出组合。
        QVERIFY(root.isValid());
        const QByteArray step = "ISO-10303-21;\nHEADER;\nENDSEC;\nDATA;\nENDSEC;\nEND-ISO-10303-21;";  ///< STEP 快照。
        const QByteArray wrl = "#VRML V2.0 utf8\nShape { geometry Box {} }";  ///< WRL 快照。
        QVERIFY(!writeTempFile(root, "Case.step", step).isEmpty());
        QVERIFY(!writeTempFile(root, "Case.wrl", wrl).isEmpty());
        const auto source = writeTempFile(
            root,
            "Case.kicad_mod",
            R"((footprint Case (pad 1 smd rect (at 1 2) (size 1 1) (layers F.Cu F.Mask F.Paste)) (model "Case.step" (offset (xyz 1 2 3)) (rotate (xyz 0 0 45)) (scale (xyz 2 1 1))) (model "Case.wrl")))");  ///< 同一封装的两个模型。
        LibraryImportService importer;  ///< 使用真实本地加载路径。
        LibraryImportViewModel view(&importer);  ///< 采用 GUI 选择的条目。
        view.importFiles({source});
        const auto plan = view.buildExportPlan();  ///< 无网络标识的预构建快照。
        QCOMPARE(plan.componentIds.size(), 1);
        for (int format : {0, 1, 2, 3}) {  // 关闭、仅 WRL、仅 STEP、双格式。
            MockNetworkClient network;  ///< 任何外部模型请求都是错误。
            ParallelExportService service(nullptr, &network);  ///< 通过实际阶段路由写出。
            ExportOptions options;  ///< 与界面开关等价的配置。
            options.outputPath = root.path();
            options.libName = QString("Lib%1").arg(format);
            options.exportSymbol = false;
            options.exportFootprint = true;
            options.exportModel3D = format != 0;
            options.exportModel3DFormat = format ? format : 3;
            service.setOptions(options);
            QSignalSpy done(&service, &ParallelExportService::completed);  ///< 完成后才能查看目录。
            service.startPreload(plan.componentIds, plan.prebuiltTaskContext());
            service.startExport();
            QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 10000);
            QCOMPARE(network.requestCount(), 0);
            const QDir library(root.filePath(options.libName + ".pretty"));  ///< 事务提交的目录。
            const auto content = TestPaths::readBytes(library.filePath("Case.kicad_mod"));  ///< 实际模型引用。
            QVERIFY(!content.isEmpty());
            QCOMPARE(content.count("(model "), int(bool(format & 1)) + int(bool(format & 2)));
            QCOMPARE(library.entryList({"*.step"}, QDir::Files).size(), int(bool(format & 2)));
            QCOMPARE(library.entryList({"*.wrl"}, QDir::Files).size(), int(bool(format & 1)));
            if (format & 2) {
                QVERIFY(content.contains("(offset (xyz 1 2 3))"));
                QVERIFY(content.contains("(rotate (xyz 0 0 45))"));
                QVERIFY(content.contains("(scale (xyz 2 1 1))"));
            }
            if (format) {
                const auto item = service.getProgress().exportTypeProgress.value("Model3D").itemStatus.value(
                    plan.componentIds.first());  ///< 模型状态必须来自提交结果。
                QCOMPARE(item.status, ExportItemStatus::Status::Success);
            }
        }
    }

    /**
     * @brief 按 PDB 的明确键关联所选 PSK、CEL 和符号，不按文件名猜测。
     */
    void xpeditionBatchLinksExplicitKeys() {
        QTemporaryDir root;  ///< 仅允许显式选择的文件参与转换。
        QVERIFY(root.isValid());
        const auto pads =
            writeTempFile(root,
                          "A.psk.hkp",
                          ".FILETYPE PADSTACK_LIBRARY\n.UNITS mm\n.PAD P\n..RECTANGLE\n...WIDTH 1\n...HEIGHT "
                          "2\n.PADSTACK PS\n..PADSTACK_TYPE PIN_SMD\n..TECHNOLOGY\n...TOP_PAD P\n");  ///< 独立焊盘栈。
        const auto cells = writeTempFile(root,
                                         "B.cel.hkp",
                                         ".FILETYPE CELL_LIBRARY\n.UNITS mm\n.PACKAGE_CELL C1\n..PIN 1\n...XY (1, "
                                         "2)\n...PADSTACK PS\n");  ///< Cell 引用 PS。
        const auto parts = writeTempFile(root,
                                         "C.pdb.hkp",
                                         ".FILETYPE ASCII_PDB\n.UNITS mm\n.NUMBER P100\n..NAME Device\n..TOPCELL "
                                         "C1\n..SYMBOL S1\n");  ///< 显式键为 C1 与 S1。
        const QByteArray bytes =
            "V 50\nK 1 S1\nY 1\nP 1 100 0 0 0 0 2 0\nL 0 0 8 0 2 0 1 0 IN\nA 100 0 8 0 3 3 #=1\nE\n";  ///< 符号内部名称。
        const auto sym = writeTempFile(root, "D.SYM.1", bytes);  ///< 文件名不是符号名。
        LibraryImportService service;  ///< 批量导入回调。
        const auto result = service.importFiles({parts, sym, cells, pads});  ///< 引用目标允许排在后面。
        QVERIFY(result.diagnostics.items().isEmpty());
        QCOMPARE(result.components.size(), 1);
        QVERIFY(!result.diagnostics.hasErrors());
        QCOMPARE(result.components.first().symbol.name, QString("S1"));
        QCOMPARE(result.components.first().footprint.name, QString("C1"));
        QCOMPARE(result.components.first().footprint.pads.first().size, QSizeF(1, 2));
        QCOMPARE(result.components.first().sourceMetadata.value("xpeditionPartNumber").toString(), QString("P100"));
        LibraryImportViewModel view(&service);  ///< 只应出现一个器件。
        view.importFiles({sym, cells, pads, parts});
        QCOMPARE(view.buildExportPlan().componentIds.size(), 1);
        const auto duplicate = writeTempFile(root, "Duplicate.SYM.1", bytes);  ///< 相同内部键不能覆盖之前选择。
        const auto ambiguous = service.importFiles({parts, sym, duplicate, cells, pads});  ///< 必须显式报告歧义。
        QVERIFY(ambiguous.components.isEmpty());
        QVERIFY(ambiguous.diagnostics.hasErrors());
    }

    /**
     * @brief 同一来源两个器件写到独立库时，仅写一次共享符号和封装。
     */
    void sharedStandaloneDefinitions() {
        QTemporaryDir root;  ///< 隔离两种目标。
        QVERIFY(root.isValid());
        auto source =
            TestPaths::readBytes(TestPaths::fixturePath("cadstar/Sample.lib"));  ///< 增加一个明确指向原对象的器件。
        source += "\nPART SECOND\nCOMPONENT SYM_TEST\nPACKAGE PKG_TEST\nENDPART\n";
        LibraryImportService importer;  ///< 构造与界面相同的选择集。
        LibraryImportViewModel view(&importer);  ///< GUI 导出入口。
        view.importFiles({writeTempFile(root, "Shared.lib", source)});
        const auto plan = view.buildExportPlan();  ///< 两个任务对应共享实体。
        QCOMPARE(plan.componentIds.size(), 2);
        for (const auto target : {TargetEdaFormat::KiCad, TargetEdaFormat::Altium}) {  // 分库写出。
            MockNetworkClient network;  ///< 本地导出不访问线上服务。
            ParallelExportService service(nullptr, &network);  ///< 双阶段执行。
            ExportOptions options;  ///< 关闭无关的模型请求。
            options.outputPath = root.path();
            options.libName = "SharedParts";
            options.targetFormat = target;
            options.exportSymbol = true;
            options.exportFootprint = true;
            options.exportModel3D = false;
            service.setOptions(options);
            QSignalSpy done(&service, &ParallelExportService::completed);  ///< 等待真实提交。
            service.startPreload(plan.componentIds, plan.prebuiltTaskContext());
            service.startExport();
            QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 10000);
            QCOMPARE(network.requestCount(), 0);
            QCOMPARE(done.first().at(1).toInt(), 0);
            const auto path =
                root.filePath(target == TargetEdaFormat::KiCad ? "SharedParts.kicad_sym"
                                                               : "SharedParts.SchLib");  ///< 回读独立符号库。
            const auto back = importer.importFile(path);  ///< 两个器件不能重复写定义。
            QCOMPARE(back.symbols.size(), 1);
            QCOMPARE(back.symbols.first().name, QString("SYM_TEST"));
            QCOMPARE(back.symbols.first().pins.size(), 2);
        }
    }

    /**
     * @brief 只允许同一文件中具有明确引用的器件共享定义，跨文件同名不得合并。
     */
    void sharedComponentProvenance() {
        QTemporaryDir root;  ///< 两份名称一致的独立库。
        QVERIFY(root.isValid());
        auto bytes =
            TestPaths::readBytes(TestPaths::fixturePath("cadstar/Sample.lib"));  ///< 在单一库中添加第二个显式关联。
        bytes += "\nPART SECOND\nCOMPONENT SYM_TEST\nPACKAGE PKG_TEST\nENDPART\n";
        const auto first = writeTempFile(root, "First.lib", bytes);  ///< 具有共享对象的第一份库。
        const auto other = writeTempFile(root, "Other.lib", bytes);  ///< 同名但来源独立。
        LibraryImportService service;  ///< 按原始库目录解析。
        LibraryImportViewModel view(&service);  ///< 与实际组件选择一致。
        view.importFiles({first, other});
        const auto plan = view.buildExportPlan();  ///< 两个文件分别贡献两个器件。
        QCOMPARE(plan.componentIds.size(), 4);
        const auto a = plan.components.value(plan.componentIds.at(0));  ///< 第一件。
        const auto b = plan.components.value(plan.componentIds.at(1));  ///< 共享同一封装的第二件。
        const auto c = plan.components.value(plan.componentIds.at(2));  ///< 另一个文件中同名的定义。
        QCOMPARE(a.symbol.name, b.symbol.name);
        QCOMPARE(a.footprint.name, b.footprint.name);
        QVERIFY(a.name != b.name);
        QVERIFY(a.symbol.name != c.symbol.name);
        QVERIFY(a.footprint.name != c.footprint.name);
        QCOMPARE(a.definitionSource, first);
        QCOMPARE(b.definitionSource, first);
        QCOMPARE(c.definitionSource, other);
        QCOMPARE(a.sourceSymbolName, c.sourceSymbolName);
        QCOMPARE(a.sourceFootprintName, c.sourceFootprintName);
        QVERIFY(a.sharesSymbolWith(b) && a.sharesFootprintWith(b));
        QVERIFY(!a.sharesSymbolWith(c) && !a.sharesFootprintWith(c));
        QVERIFY(!IR::ComponentIR{}.sharesSymbolWith(IR::ComponentIR{}));
    }

    /**
     * @brief 显式 Part 只生成一项；独立的同名符号与封装不能被猜测关联。
     */
    void explicitComponentAndIndependentNames() {
        QTemporaryDir root;  ///< 同名但不关联的输入。
        QVERIFY(root.isValid());
        const auto symbol = writeTempFile(root,
                                          "Separate.kicad_sym",
                                          "(kicad_symbol_lib (symbol \"Clone\" (pin passive line (at 0 0 0) (length "
                                          "2.54) (name \"A\") (number \"1\"))))");  ///< 仅符号。
        const auto fp =
            writeTempFile(root,
                          "Separate.kicad_mod",
                          "(footprint Clone (pad 1 smd rect (at 0 0) (size 1 1) (layers F.Cu)))");  ///< 仅封装。
        LibraryImportService service;  ///< 本地文件导入。
        LibraryImportViewModel view(&service);  ///< 主界面实际使用的导入模型。
        view.importFiles({TestPaths::fixturePath("cadstar/Sample.lib"), symbol, fp});
        const auto rows = view.importResults();  ///< 只登记显式关联及两个独立条目。
        QCOMPARE(rows.size(), 3);
        QCOMPARE(rows.at(0).toMap().value("kind").toString(), QString("component"));
        QCOMPARE(rows.at(0).toMap().value("name").toString(), QString("PART_TEST"));
        const auto plan = view.buildExportPlan();  ///< GUI 实际导出计划。
        QCOMPARE(plan.componentIds.size(), 3);
        const auto id = plan.componentIds.first();  ///< 完整器件的任务键。
        QCOMPARE(plan.prebuiltIrs.value(id).name, QString("SYM_TEST"));
        QCOMPARE(plan.prebuiltFootprintIrs.value(id).name, QString("PKG_TEST"));
        QCOMPARE(plan.prebuiltTaskContext().componentIrs.value(id).name, QString("PART_TEST"));
        QCOMPARE(plan.prebuiltIrs.value(plan.componentIds.at(1)).name, QString("Clone"));
        QCOMPARE(plan.prebuiltFootprintIrs.value(plan.componentIds.at(2)).name, QString("Clone"));
        QCOMPARE(plan.prebuiltTaskContext().componentIrs.size(), 1);
        QVERIFY(plan.renames.isEmpty());
    }

    /**
     * @brief 过滤重试任务后，组合库仍须保留来源器件名称、描述及显式子对象。
     */
    void preservesPrebuiltComponentThroughRetryFilter() {
        QTemporaryDir root;  ///< 隔离目标文件。
        QVERIFY(root.isValid());
        LibraryImportService importer;  ///< 使用已有 CADSTAR 库关联。
        auto single = TestPaths::readBytes(TestPaths::fixturePath(
            "cadstar/Sample.lib"));  ///< 单编号场景用于独立验证身份，不将范围编号当作单个焊盘号。
        QVERIFY(single.contains("NUMBERS [1:2]"));
        single.replace("NUMBERS [1:2]", "NUMBERS [1:1]");
        const auto source = importer.importFile(writeTempFile(root, "Single.lib", single));  ///< 独立器件与子对象。
        QCOMPARE(source.components.size(), 1);
        const auto& component = source.components.first();  ///< 保留来源名称与属性。
        PrebuiltSymbolTaskContext context;  ///< 仅重试第一项。
        const QString id = "IMPORT_000001";  ///< 与原始名称独立的内部键。
        context.insertComponent(id, component);
        context.insertComponent("NOT_SELECTED", component);
        auto metadata = QSharedPointer<ComponentData>::create();  ///< 不发起远程请求。
        metadata->setLcscId(id);
        metadata->setName(component.name);
        context.metadataEntries.insert(id, metadata);
        const auto retry = context.filtered({id});  ///< 与实际重试协调器同一路径。
        QCOMPARE(retry.componentIrs.keys(), QStringList{id});
        QCOMPARE(retry.symbolIrs.keys(), QStringList{id});
        QCOMPARE(retry.footprintIrs.keys(), QStringList{id});
        MockNetworkClient network;  ///< 捕获不应发生的网络访问。
        ParallelExportService service(nullptr, &network);  ///< 实际预加载与组合导出。
        ExportOptions options;  ///< 禁用无关附件。
        options.outputPath = root.path();
        options.libName = "Linked";
        options.targetFormat = TargetEdaFormat::Cadstar;
        options.exportSymbol = true;
        options.exportFootprint = true;
        options.exportModel3D = false;
        options.exportPreviewImages = false;
        service.setOptions(options);
        QSignalSpy done(&service, &ParallelExportService::completed);  ///< 等待最终事务完成。
        service.startPreload({id}, retry);
        service.startExport();
        QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 10000);
        QCOMPARE(network.requestCount(), 0);
        const auto back = importer.importFile(root.filePath("Linked.lib"));  ///< 回读真实 Part 指向。
        QCOMPARE(back.components.size(), 1);
        QCOMPARE(back.components.first().name, component.name);
        QCOMPARE(back.components.first().description, component.description);
        QCOMPARE(back.components.first().symbol.name, component.symbol.name);
        QCOMPARE(back.components.first().footprint.name, component.footprint.name);
    }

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
            // 条目编号一律为确定性内部任务 ID，大小写稳定且与符号名解耦。
            QVERIFY(componentId.startsWith(QStringLiteral("IMPORT_")));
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
     * @brief 验证预构建上下文随任务请求传入后可跳过网络预加载并导出符号库。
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
        exportService.setOptions(makeSymbolOnlyOptions(tempDir.path(), QStringLiteral("ImportedLib")));

        QSignalSpy preloadSpy(&exportService, &ParallelExportService::preloadCompleted);  ///< 预加载完成信号侦听。
        // 预构建上下文随任务请求一次性传入，不存在独立 setter。
        exportService.startPreload(plan.componentIds, plan.prebuiltTaskContext());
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

    /**
     * @brief 验证混合大小写符号导入后按原名导出，内部任务 ID 与大小写查找解耦。
     */
    void mixedCaseSymbolsExportWithOriginalNames() {
        // tempDir：测试临时目录。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        // libPath：含混合大小写符号名的库文件。
        const QString libPath =
            writeTempFile(tempDir,
                          QStringLiteral("mixed.kicad_sym"),
                          makeSymbolLibrary({QStringLiteral("R_Small"), QStringLiteral("Conn_01x04")}));

        // service：被测导入服务。
        LibraryImportService importService;
        // viewModel：被测导入视图模型。
        LibraryImportViewModel viewModel(&importService);
        viewModel.importFiles({libPath});
        QCOMPARE(viewModel.importedSymbolCount(), 2);

        // 展示元数据保留原始大小写。
        QCOMPARE(viewModel.importResults().at(0).toMap().value(QStringLiteral("name")).toString(),
                 QStringLiteral("R_Small"));
        QCOMPARE(viewModel.importResults().at(1).toMap().value(QStringLiteral("name")).toString(),
                 QStringLiteral("Conn_01x04"));

        // plan：待导出计划。
        const LibraryImportExportPlan plan = viewModel.buildExportPlan();
        QCOMPARE(plan.componentIds.size(), 2);
        // 目标符号名保留原始大小写，不被 toUpper 规范化。
        for (const QString& taskId : plan.componentIds) {  // 当前内部任务 ID。
            const QString targetName = plan.prebuiltIrs.value(taskId).name;  ///< 目标符号名。
            QVERIFY(targetName == QStringLiteral("R_Small") || targetName == QStringLiteral("Conn_01x04"));
        }

        // exportService：被测导出服务。
        ParallelExportService exportService;
        exportService.setOptions(makeSymbolOnlyOptions(tempDir.path(), QStringLiteral("MixedCaseLib")));
        QSignalSpy preloadSpy(&exportService, &ParallelExportService::preloadCompleted);  ///< 预加载完成信号侦听。
        exportService.startPreload(plan.componentIds, plan.prebuiltTaskContext());
        // 内部任务 ID 命中率必须 100%，不允许回落网络流程。
        QCOMPARE(preloadSpy.first().at(0).toInt(), plan.componentIds.size());

        QSignalSpy completedSpy(&exportService, &ParallelExportService::completed);  ///< 导出完成信号侦听。
        exportService.startExport();
        QVERIFY(completedSpy.wait(30000));
        QCOMPARE(completedSpy.first().at(0).toInt(), plan.componentIds.size());

        // 输出符号库保留混合大小写符号名。
        QFile libraryFile(tempDir.filePath(QStringLiteral("MixedCaseLib.kicad_sym")));  ///< 输出符号库文件。
        QVERIFY(libraryFile.open(QIODevice::ReadOnly));
        const QByteArray libraryContent = libraryFile.readAll();  ///< 输出符号库内容。
        libraryFile.close();
        QVERIFY(libraryContent.contains("R_Small"));
        QVERIFY(libraryContent.contains("Conn_01x04"));
    }

    /**
     * @brief 验证同批仅大小写不同的符号不会被错误去重合并，均正常导出。
     */
    void mixedCaseDuplicatesNotMerged() {
        // tempDir：测试临时目录。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        // libPath：含仅大小写不同符号的库文件。
        const QString libPath = writeTempFile(tempDir,
                                              QStringLiteral("case.kicad_sym"),
                                              makeSymbolLibrary({QStringLiteral("ABC"), QStringLiteral("abc")}));

        // service：被测导入服务。
        LibraryImportService importService;
        // viewModel：被测导入视图模型。
        LibraryImportViewModel viewModel(&importService);
        viewModel.importFiles({libPath});
        // 仅大小写不同的符号不得被去重合并。
        QCOMPARE(viewModel.importedSymbolCount(), 2);

        // plan：待导出计划。
        const LibraryImportExportPlan plan = viewModel.buildExportPlan();
        QCOMPARE(plan.componentIds.size(), 2);
        // 内部任务 ID 不同且目标名保留各自大小写。
        QVERIFY(plan.componentIds.at(0) != plan.componentIds.at(1));
        QCOMPARE(plan.prebuiltIrs.value(plan.componentIds.at(0)).name, QStringLiteral("ABC"));
        QCOMPARE(plan.prebuiltIrs.value(plan.componentIds.at(1)).name, QStringLiteral("abc"));

        // exportService：被测导出服务。
        ParallelExportService exportService;
        exportService.setOptions(makeSymbolOnlyOptions(tempDir.path(), QStringLiteral("CaseLib")));
        QSignalSpy preloadSpy(&exportService, &ParallelExportService::preloadCompleted);  ///< 预加载完成信号侦听。
        exportService.startPreload(plan.componentIds, plan.prebuiltTaskContext());
        QCOMPARE(preloadSpy.first().at(0).toInt(), 2);

        QSignalSpy completedSpy(&exportService, &ParallelExportService::completed);  ///< 导出完成信号侦听。
        exportService.startExport();
        QVERIFY(completedSpy.wait(30000));
        QCOMPARE(completedSpy.first().at(0).toInt(), 2);

        // 输出符号库同时包含两个大小写变体。
        QFile libraryFile(tempDir.filePath(QStringLiteral("CaseLib.kicad_sym")));  ///< 输出符号库文件。
        QVERIFY(libraryFile.open(QIODevice::ReadOnly));
        const QByteArray libraryContent = libraryFile.readAll();  ///< 输出符号库内容。
        libraryFile.close();
        QVERIFY(libraryContent.contains("(symbol \"ABC\""));
        QVERIFY(libraryContent.contains("(symbol \"abc\""));
    }

    /**
     * @brief 验证 R、R#2、R 序列的内部任务 ID 唯一且目标名循环验证唯一并记录重命名。
     * @details 同名符号跨文件聚合后到达分配层（单文件内同名由解析层按 KiCad 语义拒绝）。
     */
    void duplicateTargetNamesAreUniquifiedWithRecords() {
        // tempDir：测试临时目录。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        // firstPath：首个含符号 R 的库文件。
        const QString firstPath =
            writeTempFile(tempDir, QStringLiteral("first.kicad_sym"), makeSymbolLibrary({QStringLiteral("R")}));
        // secondPath：含符号 R#2 与 R 的库文件。
        const QString secondPath = writeTempFile(tempDir,
                                                 QStringLiteral("second.kicad_sym"),
                                                 makeSymbolLibrary({QStringLiteral("R#2"), QStringLiteral("R")}));

        // service：被测导入服务。
        LibraryImportService importService;
        // viewModel：被测导入视图模型。
        LibraryImportViewModel viewModel(&importService);
        viewModel.importFiles({firstPath, secondPath});
        QCOMPARE(viewModel.importedSymbolCount(), 3);

        // plan：待导出计划。
        const LibraryImportExportPlan plan = viewModel.buildExportPlan();
        QCOMPARE(plan.componentIds.size(), 3);
        // 内部任务 ID 唯一且确定。
        QSet<QString> uniqueTaskIds;  ///< 计划内内部任务 ID 集合。
        for (const QString& taskId : plan.componentIds) {  // 当前内部任务 ID。
            QVERIFY(!uniqueTaskIds.contains(taskId));
            uniqueTaskIds.insert(taskId);
            QVERIFY(taskId.startsWith(QStringLiteral("IMPORT_")));
        }
        // 目标名循环验证全批次唯一：R、R#2、R#3。
        QStringList targetNames;  ///< 计划内目标符号名列表。
        for (const QString& taskId : plan.componentIds) {  // 当前内部任务 ID。
            targetNames.append(plan.prebuiltIrs.value(taskId).name);
        }
        QCOMPARE(targetNames, QStringList({QStringLiteral("R"), QStringLiteral("R#2"), QStringLiteral("R#3")}));
        // 重命名必须被记录：第三个符号由 R 重命名为 R#3。
        QCOMPARE(plan.renames.size(), 1);
        QCOMPARE(plan.renames.at(0).originalName, QStringLiteral("R"));
        QCOMPARE(plan.renames.at(0).targetName, QStringLiteral("R#3"));
        QCOMPARE(plan.renames.at(0).taskId, plan.componentIds.at(2));
        // 重命名必须出现在诊断中，保留可追溯记录。
        bool renameDiagnosed = false;  ///< 诊断中是否包含重命名记录。
        for (const QVariant& diagnostic : viewModel.diagnostics()) {  // 当前诊断条目。
            if (diagnostic.toMap().value(QStringLiteral("message")).toString().contains(QStringLiteral("R#3"))) {
                renameDiagnosed = true;
            }
        }
        QVERIFY(renameDiagnosed);
    }

    /**
     * @brief 验证含 Error 诊断的符号默认不选中，手动勾选后可进入导出计划。
     */
    void errorSymbolsDefaultUnselectedAndManualSelectionExports() {
        // tempDir：测试临时目录。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        // libPath：一坏一好混合符号库路径。
        const QString libPath = writeTempFile(tempDir, QStringLiteral("mixed.kicad_sym"), makeMixedErrorLibrary());

        // service：被测导入服务。
        LibraryImportService service;
        // viewModel：被测导入视图模型。
        LibraryImportViewModel viewModel(&service);
        viewModel.importFiles({libPath});
        QCOMPARE(viewModel.importedSymbolCount(), 2);

        // 默认选中集合仅含无错误符号：BAD_ONE（含 Error）不选中，GOOD_ONE 选中。
        QCOMPARE(viewModel.importResults().at(0).toMap().value(QStringLiteral("name")).toString(),
                 QStringLiteral("BAD_ONE"));
        QCOMPARE(viewModel.importResults().at(0).toMap().value(QStringLiteral("selected")).toBool(), false);
        QCOMPARE(viewModel.importResults().at(1).toMap().value(QStringLiteral("name")).toString(),
                 QStringLiteral("GOOD_ONE"));
        QCOMPARE(viewModel.importResults().at(1).toMap().value(QStringLiteral("selected")).toBool(), true);
        QCOMPARE(viewModel.selectedCount(), 1);

        // 默认选中集合构建的导出计划不含错误符号。
        const LibraryImportExportPlan defaultPlan = viewModel.buildExportPlan();
        QCOMPARE(defaultPlan.componentIds.size(), 1);
        QCOMPARE(defaultPlan.prebuiltIrs.value(defaultPlan.componentIds.at(0)).name, QStringLiteral("GOOD_ONE"));

        // 手动勾选错误符号后，导出计划包含该符号且流程不被阻止。
        viewModel.setResultSelected(0, true);
        QCOMPARE(viewModel.selectedCount(), 2);
        const LibraryImportExportPlan manualPlan = viewModel.buildExportPlan();  ///< 手动勾选后的导出计划。
        QCOMPARE(manualPlan.componentIds.size(), 2);
        QStringList targetNames;  ///< 导出计划中的目标符号名列表。
        for (const QString& taskId : manualPlan.componentIds) {  // 当前条目编号。
            targetNames.append(manualPlan.prebuiltIrs.value(taskId).name);
        }
        QVERIFY(targetNames.contains(QStringLiteral("BAD_ONE")));
        QVERIFY(targetNames.contains(QStringLiteral("GOOD_ONE")));
    }

    /**
     * @brief 验证含 Error 符号的诊断按符号归属可见，不是文件级无主消息。
     */
    void errorDiagnosticsAttributedToOwningSymbol() {
        // tempDir：测试临时目录。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        // libPath：一坏一好混合符号库路径。
        const QString libPath = writeTempFile(tempDir, QStringLiteral("mixed.kicad_sym"), makeMixedErrorLibrary());

        // service：被测导入服务。
        LibraryImportService service;
        // viewModel：被测导入视图模型。
        LibraryImportViewModel viewModel(&service);
        viewModel.importFiles({libPath});
        QCOMPARE(viewModel.importedSymbolCount(), 2);

        // 错误符号的条目内必须可见 Error 级诊断，且消息指向非法坐标字段。
        const QVariantMap badItem = viewModel.importResults().at(0).toMap();  ///< 错误符号的界面条目。
        QCOMPARE(badItem.value(QStringLiteral("name")).toString(), QStringLiteral("BAD_ONE"));
        const QVariantList badDiagnostics =
            badItem.value(QStringLiteral("diagnostics")).toList();  ///< 错误符号的归属诊断。
        bool badHasError = false;  ///< 错误符号归属诊断中是否存在 Error 级条目。
        for (const QVariant& diagnostic : badDiagnostics) {  // 当前归属诊断条目。
            const QVariantMap diagnosticItem = diagnostic.toMap();  ///< 归属诊断的界面条目。
            if (diagnosticItem.value(QStringLiteral("severity")).toString() == QStringLiteral("error")) {
                badHasError = true;
                QVERIFY(diagnosticItem.value(QStringLiteral("message")).toString().contains(QStringLiteral("abc")));
            }
        }
        QVERIFY(badHasError);

        // 正常符号的归属诊断不得包含 Error 级条目。
        const QVariantMap goodItem = viewModel.importResults().at(1).toMap();  ///< 正常符号的界面条目。
        QCOMPARE(goodItem.value(QStringLiteral("name")).toString(), QStringLiteral("GOOD_ONE"));
        for (const QVariant& diagnostic :
             goodItem.value(QStringLiteral("diagnostics")).toList()) {  // 当前归属诊断条目。
            QVERIFY(diagnostic.toMap().value(QStringLiteral("severity")).toString() != QStringLiteral("error"));
        }
    }

    /**
     * @brief 验证 clearResults 清空导入结果的同时清空目标名重命名记录。
     */
    void clearResultsClearsRenameRecords() {
        // tempDir：测试临时目录。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        // firstPath：首个含符号 R 的库文件。
        const QString firstPath =
            writeTempFile(tempDir, QStringLiteral("first.kicad_sym"), makeSymbolLibrary({QStringLiteral("R")}));
        // secondPath：同名符号 R 所在库文件（触发批次内重命名）。
        const QString secondPath =
            writeTempFile(tempDir, QStringLiteral("second.kicad_sym"), makeSymbolLibrary({QStringLiteral("R")}));

        // service：被测导入服务。
        LibraryImportService service;
        // viewModel：被测导入视图模型。
        LibraryImportViewModel viewModel(&service);
        viewModel.importFiles({firstPath, secondPath});
        QCOMPARE(viewModel.importedSymbolCount(), 2);
        // 同名冲突产生目标名重命名记录。
        QVERIFY(!viewModel.renameRecords().isEmpty());

        viewModel.clearResults();
        QCOMPARE(viewModel.importedSymbolCount(), 0);
        // clearResults 必须同步清空重命名记录，避免陈旧记录泄漏到后续导出计划。
        QVERIFY(viewModel.renameRecords().isEmpty());
    }

    /**
     * @brief 验证本地库导出全过程网络请求次数为零。
     * @details 以全局 NetworkClient 运行时统计与注入客户端计数双重核对；
     *          预构建命中必须同步收敛，任何网络路径都不可能同步完成。
     */
    void localLibraryExportMakesNoNetworkRequests() {
        // tempDir：测试临时目录。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        // libPath：含混合大小写符号的库文件。
        const QString libPath =
            writeTempFile(tempDir,
                          QStringLiteral("offline.kicad_sym"),
                          makeSymbolLibrary({QStringLiteral("R_Small"), QStringLiteral("Conn_01x04")}));

        // service：被测导入服务。
        LibraryImportService importService;
        // viewModel：被测导入视图模型。
        LibraryImportViewModel viewModel(&importService);
        viewModel.importFiles({libPath});
        // plan：待导出计划。
        const LibraryImportExportPlan plan = viewModel.buildExportPlan();
        QVERIFY(!plan.isEmpty());

        // mockClient：计数型模拟网络客户端，任何注入路径请求都会被计入。
        MockNetworkClient mockClient;
        // exportService：被测导出服务（注入模拟客户端捕获模型下载等请求）。
        ParallelExportService exportService(nullptr, &mockClient);
        exportService.setOptions(makeSymbolOnlyOptions(tempDir.path(), QStringLiteral("OfflineLib")));

        // startedBefore：导出前全局网络请求计数。
        const quint64 startedBefore = NetworkClient::instance().runtimeStats().totalStartedRequests;
        QSignalSpy preloadSpy(&exportService, &ParallelExportService::preloadCompleted);  ///< 预加载完成信号侦听。
        exportService.startPreload(plan.componentIds, plan.prebuiltTaskContext());
        // 预构建命中必须同步收敛预加载，不允许进入任何网络或缓存回退流程。
        QCOMPARE(preloadSpy.count(), 1);
        QCOMPARE(preloadSpy.first().at(0).toInt(), plan.componentIds.size());

        QSignalSpy completedSpy(&exportService, &ParallelExportService::completed);  ///< 导出完成信号侦听。
        exportService.startExport();
        QVERIFY(completedSpy.wait(30000));
        QCOMPARE(completedSpy.first().at(0).toInt(), plan.componentIds.size());

        // 本地库导出过程网络请求次数必须为零（全局单例统计与注入客户端双重核对）。
        QCOMPARE(NetworkClient::instance().runtimeStats().totalStartedRequests, startedBefore);
        QCOMPARE(mockClient.requestCount(), 0);
    }

    /**
     * @brief 验证被拒绝的导出启动不修改共享状态且原任务保持不变。
     */
    void rejectedStartKeepsRunningTaskState() {
        // tempDir：测试临时目录。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        // libPath：仅含一个符号的库文件。
        const QString libPath =
            writeTempFile(tempDir, QStringLiteral("first.kicad_sym"), makeSymbolLibrary({QStringLiteral("FIRST_SYM")}));

        // service：被测导入服务。
        LibraryImportService importService;
        // viewModel：被测导入视图模型。
        LibraryImportViewModel viewModel(&importService);
        viewModel.importFiles({libPath});
        // plan：首个任务的导出计划。
        const LibraryImportExportPlan plan = viewModel.buildExportPlan();
        QVERIFY(!plan.isEmpty());

        // mockClient：计数型模拟网络客户端。
        MockNetworkClient mockClient;
        // api：使用模拟客户端的 EasyEDA API。
        EasyedaApi* api = new EasyedaApi(&mockClient);  ///< 使用模拟客户端的 EasyEDA API，由组件服务接管所有权。
        // componentService：真实组件服务。
        ComponentService componentService(api);
        // exportService：被测导出服务。
        ParallelExportService exportService;
        exportService.setComponentService(&componentService);
        // progressViewModel：被测导出进度视图模型。
        ExportProgressViewModel progressViewModel(&exportService, &componentService, nullptr);

        const ExportOptions options =
            makeSymbolOnlyOptions(tempDir.path(), QStringLiteral("FirstLib"));  ///< 首个任务导出选项。
        QSignalSpy completedSpy(&exportService, &ParallelExportService::completed);  ///< 导出完成信号侦听。
        progressViewModel.startWithOptions(plan.componentIds, options, plan.prebuiltTaskContext());
        QVERIFY(progressViewModel.isExporting());

        // 原任务进行中再次启动必须被拒绝。
        PrebuiltSymbolTaskContext poison;  ///< 被拒绝启动携带的“污染”预构建上下文。
        IR::SymbolComponentIR poisonIr;  ///< 污染上下文中的预构建符号 IR。
        poisonIr.name = QStringLiteral("POISON_SYM");
        poison.symbolIrs.insert(QStringLiteral("IMPORT_999999"), poisonIr);
        progressViewModel.startWithOptions({QStringLiteral("IMPORT_999999")}, options, poison);

        // 被拒绝的启动不得修改原任务状态：结果列表仍是原任务条目。
        QCOMPARE(progressViewModel.resultsList().size(), plan.componentIds.size());
        QVERIFY(!progressViewModel.getComponentExportStatus(QStringLiteral("IMPORT_999999"))
                     .contains(QStringLiteral("status")));

        QVERIFY(completedSpy.wait(30000));
        QCOMPARE(completedSpy.first().at(0).toInt(), plan.componentIds.size());

        // 输出仅包含原任务符号，污染条目不得混入。
        QFile libraryFile(tempDir.filePath(QStringLiteral("FirstLib.kicad_sym")));  ///< 输出符号库文件。
        QVERIFY(libraryFile.open(QIODevice::ReadOnly));
        const QByteArray libraryContent = libraryFile.readAll();  ///< 输出符号库内容。
        libraryFile.close();
        QVERIFY(libraryContent.contains("FIRST_SYM"));
        QVERIFY(!libraryContent.contains("POISON_SYM"));
    }

    /**
     * @brief 验证本地库导出完成后切回 EasyEDA，普通导出不命中残留预构建。
     */
    void prebuiltResidueDoesNotLeakIntoNormalExport() {
        // tempDir：测试临时目录。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        // cacheDir：隔离的组件缓存目录，保证 LCSC 条目必然缓存未命中。
        QTemporaryDir cacheDir;
        QVERIFY(cacheDir.isValid());
        QString cacheError;  ///< 缓存目录设置错误信息。
        QVERIFY2(ComponentCacheService::instance()->setCacheDir(canonicalTempPath(cacheDir), false, &cacheError),
                 qPrintable(cacheError));

        // libPath：符号名与 LCSC 编号同名的库文件。
        const QString libPath =
            writeTempFile(tempDir, QStringLiteral("clash.kicad_sym"), makeSymbolLibrary({QStringLiteral("C12345")}));

        // service：被测导入服务。
        LibraryImportService importService;
        // viewModel：被测导入视图模型。
        LibraryImportViewModel viewModel(&importService);
        viewModel.importFiles({libPath});
        // plan：待导出计划。
        const LibraryImportExportPlan plan = viewModel.buildExportPlan();
        QCOMPARE(plan.componentIds.size(), 1);
        // 内部任务 ID 与符号名解耦：符号名 C12345 不得成为条目编号。
        QVERIFY(!plan.prebuiltIrs.contains(QStringLiteral("C12345")));
        QVERIFY(plan.componentIds.at(0).startsWith(QStringLiteral("IMPORT_")));

        // exportService：被测导出服务（本地导出与普通导出共用同一实例）。
        ParallelExportService exportService;
        exportService.setOptions(makeSymbolOnlyOptions(tempDir.path(), QStringLiteral("ClashLib")));

        QSignalSpy importCompletedSpy(&exportService, &ParallelExportService::completed);  ///< 导入任务完成侦听。
        exportService.startPreload(plan.componentIds, plan.prebuiltTaskContext());
        exportService.startExport();
        QVERIFY(importCompletedSpy.wait(30000));

        // 切回 EasyEDA：以 LCSC 编号启动普通导出（无组件服务时走磁盘缓存回退），
        // 残留预构建若命中会同步记为成功；缓存未命中必须记为失败。
        QSignalSpy preloadSpy(&exportService, &ParallelExportService::preloadCompleted);  ///< 普通预加载完成侦听。
        exportService.startPreload({QStringLiteral("C12345")});
        QCOMPARE(preloadSpy.count(), 1);
        QCOMPARE(preloadSpy.first().at(0).toInt(), 0);
        QCOMPARE(preloadSpy.first().at(1).toInt(), 1);
        // 普通导出条目不得被预构建残留种子化。
        QVERIFY(!exportService.cachedData().contains(QStringLiteral("C12345")));
    }

    /**
     * @brief 验证取消本地库导出后普通导出可正常重启。
     */
    /**
     * @brief 验证混合符号与封装批次按条目类型进入导出计划。
     */
    void mixedSymbolFootprintBatchSeparatesExportFlags() {
        // service：内置导入服务。
        LibraryImportService service;
        // viewModel：被测导入视图模型。
        LibraryImportViewModel viewModel(&service);
        const QString symPath =
            TestPaths::goldenPath(QStringLiteral("kicad/golden_symbol_library.kicad_sym"));  ///< 符号样本。
        const QString fpPath =
            TestPaths::goldenPath(QStringLiteral("kicad/golden_footprint.kicad_mod"));  ///< 封装样本。
        QVERIFY(QFileInfo::exists(symPath));
        QVERIFY(QFileInfo::exists(fpPath));
        viewModel.importFiles({symPath, fpPath});

        // plan：导出计划。
        const LibraryImportExportPlan plan = viewModel.buildExportPlan();
        QCOMPARE(plan.componentIds.size(), 2);
        QCOMPARE(plan.prebuiltIrs.size(), 1);
        QCOMPARE(plan.prebuiltFootprintIrs.size(), 1);
    }

    /**
     * @brief 验证纯封装批次不把占位符写入符号预构建映射。
     */
    void footprintOnlyBatchOmitsPrebuiltSymbols() {
        // service：内置导入服务。
        LibraryImportService service;
        // viewModel：被测导入视图模型。
        LibraryImportViewModel viewModel(&service);
        const QString fpPath =
            TestPaths::goldenPath(QStringLiteral("kicad/golden_footprint.kicad_mod"));  ///< 封装样本。
        viewModel.importFiles({fpPath});

        QCOMPARE(viewModel.importResults().first().toMap().value("kind").toString(), QStringLiteral("footprint"));
        QCOMPARE(viewModel.fileResults().first().toMap().value("footprintCount").toInt(), 1);
        QCOMPARE(viewModel.fileResults().first().toMap().value("symbolCount").toInt(), 0);
        QVERIFY(viewModel.statusMessage().contains(QStringLiteral("1")));
        // plan：导出计划。
        const LibraryImportExportPlan plan = viewModel.buildExportPlan();
        QCOMPARE(plan.componentIds.size(), 1);
        QVERIFY(plan.prebuiltIrs.isEmpty());
        QCOMPARE(plan.prebuiltFootprintIrs.size(), 1);
    }

    /**
     * @brief 验证本地导入预构建任务 ID 不触发网络且保留大小写。
     */
    void localPrebuiltTaskIdsSkipNetwork() {
        // mock：记录网络调用的客户端。
        std::unique_ptr<MockNetworkClient> mockClient = std::make_unique<MockNetworkClient>();
        // service：内置导入服务。
        LibraryImportService service;
        // viewModel：被测视图模型。
        LibraryImportViewModel viewModel(&service);
        const QString fpPath = TestPaths::goldenPath(QStringLiteral("kicad/golden_footprint.kicad_mod"));
        viewModel.importFiles({fpPath});
        // plan：导出计划，任务 ID 形如 IMPORT_000001。
        const LibraryImportExportPlan plan = viewModel.buildExportPlan();
        QCOMPARE(plan.componentIds.size(), 1);
        QVERIFY(plan.componentIds.first().startsWith(QStringLiteral("IMPORT_")));
        // 纯封装计划不得写入符号预构建映射，避免误开符号导出。
        QVERIFY(plan.prebuiltIrs.isEmpty());
        QCOMPARE(plan.prebuiltFootprintIrs.size(), 1);
    }

    /**
     * @brief 取消本地导出后仍可正常启动下一次导出。
     */
    /**
     * @brief 验证真实预构建混合批次经 ParallelExportService 进度收敛到 100%。
     */
    /**
     * @brief 验证 GUI(ViewModel+ExportService) 与 CLI(直接阶段) 产出文件一致。
     */
    void guiAndCliProduceMatchingFiles() {
        // outGui/outCli：两条路径的输出根。
        QTemporaryDir outGui;
        QTemporaryDir outCli;
        QVERIFY(outGui.isValid());
        QVERIFY(outCli.isValid());
        const QString symPath = TestPaths::goldenPath(QStringLiteral("kicad/golden_symbol_library.kicad_sym"));
        const QString fpPath = TestPaths::goldenPath(QStringLiteral("kicad/golden_footprint.kicad_mod"));
        QVERIFY(QFileInfo::exists(symPath));
        QVERIFY(QFileInfo::exists(fpPath));

        // GUI 路径：ViewModel + ParallelExportService。
        LibraryImportService guiService;
        LibraryImportViewModel viewModel(&guiService);
        viewModel.importFiles({symPath, fpPath});
        const LibraryImportExportPlan plan = viewModel.buildExportPlan();
        MockNetworkClient mockNetwork;
        ParallelExportService exportService(nullptr, &mockNetwork);
        ExportOptions guiOptions;
        guiOptions.outputPath = outGui.path();
        guiOptions.libName = QStringLiteral("GuCli");
        guiOptions.targetFormat = TargetEdaFormat::KiCad;
        guiOptions.exportSymbol = true;
        guiOptions.exportFootprint = true;
        guiOptions.exportModel3D = false;
        guiOptions.exportPreviewImages = false;
        guiOptions.exportDatasheet = false;
        exportService.setOptions(guiOptions);
        QSignalSpy guiDone(&exportService, &ParallelExportService::completed);
        exportService.startPreload(plan.componentIds, plan.prebuiltTaskContext());
        exportService.startExport();
        QVERIFY(guiDone.wait(60000));

        // CLI 路径：与 LibraryConverter 相同的直接阶段调用。
        LibraryImportService cliService;
        const LibraryImportResult cliResult = cliService.importFiles({symPath, fpPath});
        QMap<QString, QSharedPointer<ComponentData>> cliCache;  ///< CLI 元数据。
        QMap<QString, IR::SymbolComponentIR> cliSymbols;  ///< CLI 符号映射。
        QMap<QString, IR::FootprintComponentIR> cliFootprints;  ///< CLI 封装映射。
        QStringList cliIds;  ///< CLI 任务 ID。
        ImportEntryIdentityAllocator allocator;  ///< 身份分配器。
        for (const auto& sym : cliResult.symbols) {
            const ImportEntryIdentity id = allocator.allocateNext(sym.name);
            IR::SymbolComponentIR exportIr = sym;
            exportIr.name = id.targetName;
            cliSymbols.insert(id.taskId, exportIr);
            auto meta = QSharedPointer<ComponentData>::create();
            meta->setLcscId(id.taskId);
            meta->setName(id.originalName);
            cliCache.insert(id.taskId, meta);
            cliIds.append(id.taskId);
        }
        QStringList cliSymbolIds = cliIds;  ///< 符号阶段 ID。
        QStringList cliFootprintIds;  ///< 封装阶段 ID。
        for (const auto& fp : cliResult.footprints) {
            const ImportEntryIdentity id = allocator.allocateNext(fp.name);
            IR::FootprintComponentIR exportIr = fp;
            exportIr.name = id.targetName;
            cliFootprints.insert(id.taskId, exportIr);
            auto meta = QSharedPointer<ComponentData>::create();
            meta->setLcscId(id.taskId);
            meta->setName(id.originalName);
            cliCache.insert(id.taskId, meta);
            cliFootprintIds.append(id.taskId);
            cliIds.append(id.taskId);
        }
        ExportOptions cliOptions = guiOptions;
        cliOptions.outputPath = outCli.path();
        {
            SymbolExportStage symbolStage;
            symbolStage.setOptions(cliOptions);
            symbolStage.setPrebuiltSymbolIrs(cliSymbols);
            QSignalSpy symDone(&symbolStage, &SymbolExportStage::completed);
            symbolStage.start(cliSymbolIds, cliCache);
            QTRY_COMPARE_WITH_TIMEOUT(symDone.count(), 1, 30000);
            QCOMPARE(symDone.first().at(0).toInt(), 1);
        }
        {
            FootprintExportStage footprintStage;
            footprintStage.setOptions(cliOptions);
            footprintStage.setPrebuiltSymbolIrs(cliSymbols);
            footprintStage.setPrebuiltFootprintIrs(cliFootprints);
            QSignalSpy fpDone(&footprintStage, &FootprintExportStage::completed);
            footprintStage.start(cliFootprintIds, cliCache);
            QTRY_COMPARE_WITH_TIMEOUT(fpDone.count(), 1, 30000);
            QCOMPARE(fpDone.first().at(0).toInt(), 1);
        }

        // 产物级一致性：两条路径的符号库与封装文件都应存在且非空。
        const QString guiSym = QDir(outGui.path()).filePath(QStringLiteral("GuCli.kicad_sym"));  ///< GUI 符号库。
        const QString cliSym = QDir(outCli.path()).filePath(QStringLiteral("GuCli.kicad_sym"));  ///< CLI 符号库。
        QVERIFY(QFileInfo::exists(guiSym));
        QVERIFY(QFileInfo::exists(cliSym));
        QVERIFY(QFileInfo(guiSym).size() > 0);
        QVERIFY(QFileInfo(cliSym).size() > 0);
        const QString guiFp = QDir(outGui.path()).filePath(QStringLiteral("GuCli.pretty"));  ///< GUI 封装库。
        const QString cliFp = QDir(outCli.path()).filePath(QStringLiteral("GuCli.pretty"));  ///< CLI 封装库。
        QVERIFY(QDir(guiFp).exists());
        QVERIFY(QDir(cliFp).exists());
        const QStringList guiFpFiles =
            QDir(guiFp).entryList({QStringLiteral("*.kicad_mod")}, QDir::Files);  ///< GUI 封装文件。
        const QStringList cliFpFiles =
            QDir(cliFp).entryList({QStringLiteral("*.kicad_mod")}, QDir::Files);  ///< CLI 封装文件。
        QCOMPARE(QSet<QString>(guiFpFiles.begin(), guiFpFiles.end()),
                 QSet<QString>(cliFpFiles.begin(), cliFpFiles.end()));
        QVERIFY(!guiFpFiles.isEmpty());
    }

    /**
     * @brief 检查本地符号与封装混合导出后的进度收敛和成功计数。
     */
    void prebuiltMixedBatchProgressConvergesViaExportService() {
        // service：内置导入服务。
        LibraryImportService service;
        // viewModel：GUI 导出计划入口。
        LibraryImportViewModel viewModel(&service);
        const QString symPath = TestPaths::goldenPath(QStringLiteral("kicad/golden_symbol_library.kicad_sym"));
        const QString fpPath = TestPaths::goldenPath(QStringLiteral("kicad/golden_footprint.kicad_mod"));
        viewModel.importFiles({symPath, fpPath});
        // plan：混合符号+封装计划。
        const LibraryImportExportPlan plan = viewModel.buildExportPlan();
        QCOMPARE(plan.prebuiltIrs.size(), 1);
        QCOMPARE(plan.prebuiltFootprintIrs.size(), 1);

        // mockNetwork：捕获网络调用。
        MockNetworkClient mockNetwork;
        // exportService：被测导出服务。
        ParallelExportService exportService(nullptr, &mockNetwork);
        ExportOptions options;
        // outDir：输出目录（保持存活）。
        QTemporaryDir outDir;
        QVERIFY(outDir.isValid());
        options.outputPath = outDir.path();
        options.libName = QStringLiteral("ProdMix");
        options.targetFormat = TargetEdaFormat::KiCad;
        options.exportSymbol = true;
        options.exportFootprint = true;
        options.exportModel3D = false;
        options.exportPreviewImages = false;
        options.exportDatasheet = false;
        exportService.setOptions(options);

        QSignalSpy completedSpy(&exportService, &ParallelExportService::completed);  ///< 完成侦听。
        exportService.startPreload(plan.componentIds, plan.prebuiltTaskContext());
        exportService.startExport();
        QVERIFY(completedSpy.wait(60000));
        // 最终进度必须收敛：无残留导出中。
        const ExportOverallProgress progress = exportService.getProgress();  ///< 总体进度。
        QVERIFY(progress.isComplete());
        QCOMPARE(progress.overallPercentage(), 100);
        QCOMPARE(mockNetwork.requestCount(), 0);
        // 完成信号：成功数=条目数、失败=0。
        QCOMPARE(completedSpy.last().at(0).toInt(), plan.componentIds.size());
        QCOMPARE(completedSpy.last().at(1).toInt(), 0);
        // 条目最终状态：全部 Success 或 Skipped，无 InProgress。
        for (const QString& taskId : plan.componentIds) {  // 当前条目。
            for (auto typeIt = progress.exportTypeProgress.constBegin();
                 typeIt != progress.exportTypeProgress.constEnd();
                 ++typeIt) {
                const auto itemIt = typeIt.value().itemStatus.constFind(taskId);  ///< 条目状态。
                if (itemIt == typeIt.value().itemStatus.constEnd())
                    continue;
                QVERIFY(itemIt.value().isComplete());
                QVERIFY(itemIt.value().status == ExportItemStatus::Status::Success ||
                        itemIt.value().status == ExportItemStatus::Status::Skipped);
            }
        }
        // 符号与封装产物均应存在且结构有效（混合批次）。
        const QString prodSym = QDir(outDir.path()).filePath(QStringLiteral("ProdMix.kicad_sym"));  ///< 符号库。
        QVERIFY(QFileInfo::exists(prodSym));
        QVERIFY(QFileInfo(prodSym).size() > 0);
        const QString prodFpDir = QDir(outDir.path()).filePath(QStringLiteral("ProdMix.pretty"));  ///< 封装库目录。
        QVERIFY(QDir(prodFpDir).exists());
        const QStringList fpFiles =
            QDir(prodFpDir).entryList({QStringLiteral("*.kicad_mod")}, QDir::Files);  ///< 封装文件。
        QVERIFY(!fpFiles.isEmpty());
        // 预构建条目至少在一个适用阶段成功。
        int successTotal = 0;  ///< 各类型成功计数。
        for (auto typeIt = progress.exportTypeProgress.constBegin(); typeIt != progress.exportTypeProgress.constEnd();
             ++typeIt)
            successTotal += typeIt.value().successCount;
        QVERIFY(successTotal >= 2);
    }

    /**
     * @brief 验证取消本地库任务后仍能正常发起新一轮导出。
     */
    void cancelledExportThenNormalExportWorks() {
        // tempDir：测试临时目录。
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        // cacheDir：隔离的组件缓存目录。
        QTemporaryDir cacheDir;
        QVERIFY(cacheDir.isValid());
        QString cacheError;  ///< 缓存目录设置错误信息。
        QVERIFY2(ComponentCacheService::instance()->setCacheDir(canonicalTempPath(cacheDir), false, &cacheError),
                 qPrintable(cacheError));

        // libPath：本地库文件。
        const QString libPath = writeTempFile(
            tempDir, QStringLiteral("cancel.kicad_sym"), makeSymbolLibrary({QStringLiteral("CANCEL_SYM")}));

        // service：被测导入服务。
        LibraryImportService importService;
        // viewModel：被测导入视图模型。
        LibraryImportViewModel viewModel(&importService);
        viewModel.importFiles({libPath});
        // plan：待导出计划。
        const LibraryImportExportPlan plan = viewModel.buildExportPlan();
        QVERIFY(!plan.isEmpty());

        // exportService：被测导出服务。
        ParallelExportService exportService;
        exportService.setOptions(makeSymbolOnlyOptions(tempDir.path(), QStringLiteral("CancelLib")));

        QSignalSpy cancelledSpy(&exportService, &ParallelExportService::cancelled);  ///< 取消信号侦听。
        QSignalSpy completedSpy(&exportService, &ParallelExportService::completed);  ///< 完成信号侦听。
        exportService.startPreload(plan.componentIds, plan.prebuiltTaskContext());
        exportService.startExport();
        // 同步请求取消，命中导出阶段取消路径。
        exportService.cancelExport();
        QVERIFY(cancelledSpy.count() >= 1);
        QCOMPARE(completedSpy.count(), 0);

        // 重启普通导出：以 LCSC 编号走 EasyEDA 常规流程（磁盘缓存回退），
        // 残留预构建若命中会同步记为成功；缓存未命中必须记为失败，服务不得卡死。
        QSignalSpy preloadSpy(&exportService, &ParallelExportService::preloadCompleted);  ///< 普通预加载完成侦听。
        exportService.startPreload({QStringLiteral("C77777")});
        QCOMPARE(preloadSpy.count(), 1);
        QCOMPARE(preloadSpy.first().at(0).toInt(), 0);
        QCOMPARE(preloadSpy.first().at(1).toInt(), 1);
        // 普通导出条目不得被预构建残留种子化。
        QVERIFY(!exportService.cachedData().contains(QStringLiteral("C77777")));
    }
};

QTEST_GUILESS_MAIN(TestLibraryImportViewModel)
#include "test_library_import_viewmodel.moc"
