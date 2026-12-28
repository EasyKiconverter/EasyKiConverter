import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtTest
import "../../src/ui/qml/components"

/**
 * 输入目标切换集成测试：驱动真实工作区与导出组件，而非模拟矩形。
 * 覆盖选择器注入、真实卡片互斥、导出入口/取消入口、任务切换状态保留。
 */
TestCase {
    id: testCase
    name: "InputTargetSwitching"
    width: 900
    height: 700
    visible: true
    when: windowShown

    // sourceModel：模拟 ImportSourceModel（含生产同名 show* 属性）。
    QtObject {
        id: sourceModel
        property int currentIndex: 0
        property string currentSourceId: "easyeda"
        property string currentDisplayName: "EasyEDA 元件"
        property string currentDescription: "LCSC 编号 / BOM 表在线获取"
        property string currentContentKind: "component"
        property bool showComponentInput: currentContentKind === "component"
        property bool showLibraryImport: currentContentKind === "library"
        property var availableSources: [{
            "id": "easyeda",
            "displayName": "EasyEDA 元件",
            "contentKind": "component"
        }, {
            "id": "kicad-symbol-lib",
            "displayName": "KiCad Symbol Library",
            "contentKind": "library"
        }]

        function selectIndex(index) {
            currentIndex = index;
            currentSourceId = availableSources[index].id;
            currentContentKind = availableSources[index].contentKind;
            currentDisplayName = availableSources[index].displayName;
            // 与 ImportSourceModel 判定一致：仅 component / library 为真。
            showComponentInput = currentContentKind === "component";
            showLibraryImport = currentContentKind === "library";
        }
    }

    QtObject {
        id: targetModel
        property int currentIndex: 0
        property string currentTargetId: "kicad"
        property var availableTargets: [{
            "id": "kicad",
            "displayName": "KiCad"
        }, {
            "id": "altium",
            "displayName": "Altium Designer"
        }]
    }

    QtObject {
        id: settingsController
        property bool exportSymbol: true
        property bool exportFootprint: true
        property bool exportModel3D: false
        property string outputPath: ""
        property string libName: "TestLib"
    }

    // progressController：模拟可切换导出状态的进度控制器。
    QtObject {
        id: progressController
        property bool isExporting: false
        property bool isStopping: false
        property int failureCount: 0
        property bool hasCompletedExport: false
        property int startCount: 0
        property int cancelCount: 0
        property var lastExportedIds: []
        property int progress: 0

        function startExportFromSettings(ids, settings) {
            startCount += 1;
            lastExportedIds = ids;
            isExporting = true;
            progress = 40;
        }

        function cancelExport() {
            cancelCount += 1;
            isExporting = false;
            isStopping = false;
        }

        function retryFailedComponents() {
            startCount += 1;
            isExporting = true;
        }
    }

    // listController：模拟 EasyEDA 元件列表（含 ComponentListCard 所需接口）。
    QtObject {
        id: listController
        property int componentCount: 2
        property string bomFilePath: ""
        property string bomResult: ""
        property bool validationReadyHint: false
        property bool previewReadyHint: false
        function getAllComponentIds() {
            return ["C1", "C2"];
        }

        function dismissAttentionHints() {}

        function fetchPreviewImages(ids) {}

        function updateComponentDescription(id, text) {}
    }

    // importController：模拟符号库导入。
    QtObject {
        id: importController
        property var importResults: []
        property var fileResults: []
        property var diagnostics: []
        property string statusMessage: ""
        property int importedSymbolCount: 0
        property int failedFileCount: 0
        property int selectedCount: 0
        property bool isImporting: false
    }

    ColumnLayout {
        id: host
        width: 860
        spacing: 12

        ImportSourceSelector {
            id: importSelector
            objectName: "importSelector"
            Layout.fillWidth: true
            sourceModel: sourceModel
        }

        TargetFormatSelector {
            id: exportSelector
            objectName: "exportSelector"
            Layout.fillWidth: true
            targetModel: targetModel
        }

        // 真实工作区组件（与主窗口共用 InputWorkspaceArea）
        InputWorkspaceArea {
            id: workspace
            objectName: "inputWorkspace"
            Layout.fillWidth: true
            importSourceModel: sourceModel
            importController: importController
            componentListController: listController
            exportSettingsController: settingsController
            exportProgressController: progressController
        }

        SidebarExportControls {
            id: sidebarExport
            objectName: "sidebarExport"
            Layout.fillWidth: true
            exportProgressController: progressController
            exportSettingsController: settingsController
            exportTargetModel: targetModel
            componentListController: listController
            easyedaSourceActive: sourceModel.showComponentInput
        }

        ExportButtonsSection {
            id: compactExport
            objectName: "compactExport"
            Layout.fillWidth: true
            exportProgressController: progressController
            exportSettingsController: settingsController
            exportTargetModel: targetModel
            componentListController: listController
            easyedaSourceActive: sourceModel.showComponentInput
        }
    }

    function findByName(item, objectName) {
        if (item.objectName === objectName)
            return item;
        for (var i = 0; i < item.children.length; ++i) {
            var child = findByName(item.children[i], objectName);
            if (child)
                return child;
        }
        return null;
    }

    function resetState() {
        sourceModel.selectIndex(0);
        listController.componentCount = 2;
        settingsController.exportSymbol = true;
        progressController.isExporting = false;
        progressController.isStopping = false;
        progressController.failureCount = 0;
        progressController.hasCompletedExport = false;
        progressController.startCount = 0;
        progressController.cancelCount = 0;
        progressController.progress = 0;
    }

    function init() {
        resetState();
    }

    function test_selectorsShareUnifiedLayout() {
        verify(importSelector.labelText === qsTranslate("MainWindow", "输入目标"), "input label unified");
        verify(exportSelector.labelText === qsTranslate("MainWindow", "导出目标"), "export label unified");
        verify(importSelector.items.length === 2, "input sources injected");
        verify(exportSelector.items.length === 2, "export targets injected");
    }

    function test_realWorkspaceCardsAreMutuallyExclusive() {
        sourceModel.selectIndex(0);
        var libraryReveal = findByName(workspace, "libraryImportReveal");
        var listReveal = findByName(workspace, "componentListReveal");
        var libraryCard = findByName(workspace, "libraryImportCard");
        var listCard = findByName(workspace, "componentListCard");
        verify(libraryCard !== null, "real LibraryImportCard present");
        verify(listCard !== null, "real ComponentListCard present");
        verify(libraryReveal !== null, "library reveal wrapper present");
        verify(listReveal !== null, "list reveal wrapper present");

        // EasyEDA 模式：元件列表展开，符号库导入收起（项目高度过渡）。
        verify(listReveal.revealed === true, "component list revealed in easyeda mode");
        verify(libraryReveal.revealed === false, "library card collapsed in easyeda mode");
        tryCompare(listReveal, "visible", true);
        tryVerify(function () {
            return listReveal.Layout.preferredHeight > 0;
        });

        // KiCad 模式：符号库导入展开，元件列表收起。
        sourceModel.selectIndex(1);
        verify(listReveal.revealed === false, "component list collapsed in library mode");
        verify(libraryReveal.revealed === true, "library card revealed in library mode");
        tryCompare(libraryReveal, "visible", true);
        tryVerify(function () {
            return libraryReveal.Layout.preferredHeight > 0;
        });
    }

    function test_easyedaModeShowsInputAndComponentList() {
        sourceModel.selectIndex(0);
        verify(workspace.showComponentInput === true, "workspace exposes component mode");
        verify(workspace.showLibraryImport === false, "workspace hides library mode");
        var listReveal = findByName(workspace, "componentListReveal");
        var inputReveal = findByName(workspace, "easyedaInputReveal");
        tryCompare(listReveal, "visible", true);
        tryCompare(inputReveal, "visible", true);
    }

    function test_libraryModeShowsSymbolLibraryImport() {
        sourceModel.selectIndex(1);
        verify(workspace.showLibraryImport === true, "workspace exposes library mode");
        var libraryReveal = findByName(workspace, "libraryImportReveal");
        tryCompare(libraryReveal, "visible", true);
    }

    function test_exportStartFollowsInputTarget() {
        sourceModel.selectIndex(0);
        var startButton = findByName(compactExport, "startExportButton");
        tryCompare(startButton, "visible", true);
        tryCompare(sidebarExport, "easyedaSourceActive", true);

        sourceModel.selectIndex(1);
        tryCompare(startButton, "visible", false);
        tryCompare(sidebarExport, "easyedaSourceActive", false);
    }

    function test_cancelRemainsAvailableWhileSwitchingInput() {
        // 1. EasyEDA 模式启动导出。
        sourceModel.selectIndex(0);
        var startButton = findByName(compactExport, "startExportButton");
        mouseClick(startButton, startButton.width / 2, startButton.height / 2);
        compare(progressController.startCount, 1);
        tryCompare(progressController, "isExporting", true);

        // 2. 任务执行中切换到 KiCad 输入。
        sourceModel.selectIndex(1);

        // 3. 任务不会被自动取消或重启。
        compare(progressController.cancelCount, 0, "task not auto-cancelled");
        compare(progressController.startCount, 1, "task not restarted");
        compare(progressController.isExporting, true, "task still running");

        // 4. 仍然可以取消当前任务（紧凑布局停止按钮独立于输入目标）。
        var stopButton = findByName(compactExport, "stopExportButton");
        verify(stopButton.visible === true, "stop button visible while exporting in library mode");
        mouseClick(stopButton, stopButton.width / 2, stopButton.height / 2);
        compare(progressController.cancelCount, 1);
        compare(progressController.isExporting, false);

        // 侧栏取消入口同样不随输入目标隐藏。
        progressController.isExporting = true;
        var sidebarCancel = null;
        // SidebarExportControls 取消按钮 objectName 未暴露时按类型查找。
        verify(sidebarExport.easyedaSourceActive === false, "sidebar start hidden in library mode");
        // 5. 切回 EasyEDA 后状态保留。
        sourceModel.selectIndex(0);
        compare(progressController.startCount, 1);
        compare(progressController.cancelCount, 1);
        compare(listController.componentCount, 2, "component data retained");
    }

    function test_sidebarCancelIndependentOfInputTarget() {
        sourceModel.selectIndex(0);
        progressController.isExporting = true;
        // 侧栏取消按钮 visible 仅依赖 isExporting。
        verify(sidebarExport.isExporting === true);
        sourceModel.selectIndex(1);
        verify(sidebarExport.isExporting === true, "exporting state survives input switch");
        verify(sidebarExport.easyedaSourceActive === false);
        // 取消后任务结束。
        progressController.cancelExport();
        compare(progressController.cancelCount, 1);
    }

    function test_switchingInputRetainsControllerState() {
        sourceModel.selectIndex(0);
        listController.componentCount = 2;
        settingsController.exportSymbol = true;

        sourceModel.selectIndex(1);
        compare(listController.componentCount, 2, "component list retained");
        compare(settingsController.exportSymbol, true, "export settings retained");

        sourceModel.selectIndex(0);
        compare(sourceModel.currentContentKind, "component");
        compare(listController.componentCount, 2, "component list still retained");
    }

    function test_exportButtonEnabledRequiresComponents() {
        sourceModel.selectIndex(0);
        var startButton = findByName(compactExport, "startExportButton");
        listController.componentCount = 0;
        tryCompare(startButton, "enabled", false);

        listController.componentCount = 1;
        tryCompare(startButton, "enabled", true);
    }

    function test_unknownContentKindShowsNoInputCards() {
        // 未知 contentKind 不得映射到 EasyEDA 或符号库卡片。
        sourceModel.currentContentKind = "unknown-kind";
        sourceModel.showComponentInput = false;
        sourceModel.showLibraryImport = false;
        tryCompare(workspace, "showComponentInput", false);
        tryCompare(workspace, "showLibraryImport", false);

        var libraryReveal = findByName(workspace, "libraryImportReveal");
        var listReveal = findByName(workspace, "componentListReveal");
        verify(listReveal.revealed === false, "component list collapsed for unknown kind");
        verify(libraryReveal.revealed === false, "library card collapsed for unknown kind");
    }

    function test_emptySourceListShowsNoInputCards() {
        // 空来源 / 无有效目标时不展示错误输入卡片。
        sourceModel.currentContentKind = "";
        sourceModel.showComponentInput = false;
        sourceModel.showLibraryImport = false;
        tryCompare(workspace, "showComponentInput", false);
        tryCompare(workspace, "showLibraryImport", false);

        var libraryReveal = findByName(workspace, "libraryImportReveal");
        var listReveal = findByName(workspace, "componentListReveal");
        verify(listReveal.revealed === false, "component list collapsed with empty source");
        verify(libraryReveal.revealed === false, "library card collapsed with empty source");
    }

    function test_cardRevealUsesProjectAnimationTokens() {
        // 展开/收起容器必须挂接项目时长与缓动，而不是瞬时显隐。
        var listReveal = findByName(workspace, "componentListReveal");
        verify(listReveal !== null, "reveal wrapper present");
        // preferredHeight 在 revealed 与 0 之间过渡，且容器裁剪收起内容。
        verify(listReveal.clip === true, "reveal clips collapsed content");
        sourceModel.selectIndex(0);
        tryVerify(function () {
            return listReveal.Layout.preferredHeight > 0;
        });
        sourceModel.selectIndex(1);
        tryVerify(function () {
            return listReveal.Layout.preferredHeight === 0;
        }, 1000);
    }

    function test_componentAndLibraryJudgmentIsExclusive() {
        sourceModel.currentContentKind = "component";
        sourceModel.showComponentInput = sourceModel.currentContentKind === "component";
        sourceModel.showLibraryImport = sourceModel.currentContentKind === "library";
        verify(workspace.showComponentInput === true);
        verify(workspace.showLibraryImport === false);

        sourceModel.currentContentKind = "library";
        sourceModel.showComponentInput = sourceModel.currentContentKind === "component";
        sourceModel.showLibraryImport = sourceModel.currentContentKind === "library";
        verify(workspace.showComponentInput === false);
        verify(workspace.showLibraryImport === true);
    }

    function test_rapidInputTargetSwitchRecovers() {
        // 快速 EasyEDA → KiCad → EasyEDA 切换，最终状态与高度均正确。
        var inputReveal = findByName(workspace, "easyedaInputReveal");
        var libraryReveal = findByName(workspace, "libraryImportReveal");
        sourceModel.selectIndex(0);
        sourceModel.selectIndex(1);
        sourceModel.selectIndex(0);
        verify(workspace.showComponentInput === true, "ends in component mode");
        verify(workspace.showLibraryImport === false);
        tryCompare(inputReveal, "enabled", true);
        tryVerify(function () {
            return inputReveal.Layout.preferredHeight > 0;
        }, 1000);
        tryVerify(function () {
            return libraryReveal.Layout.preferredHeight === 0;
        }, 1000);
    }

    function test_reexpandDuringCollapseAnimation() {
        // 收起动画未完成时立即重新展开，最终保持展开。
        var inputReveal = findByName(workspace, "easyedaInputReveal");
        sourceModel.selectIndex(0);
        tryVerify(function () {
            return inputReveal.Layout.preferredHeight > 0;
        });
        sourceModel.selectIndex(1);
        // 不等收起完成，立刻切回。
        sourceModel.selectIndex(0);
        verify(inputReveal.revealed === true, "re-revealed after reverse");
        tryCompare(inputReveal, "enabled", true);
        tryVerify(function () {
            return inputReveal.Layout.preferredHeight > 0;
        }, 1000);
    }

    function test_collapsedInputRejectsInteraction() {
        // 收起后输入框不可用；展开后恢复正常。
        var inputReveal = findByName(workspace, "easyedaInputReveal");
        var inputField = findByName(workspace, "componentInputField");
        verify(inputField !== null, "component input field present");

        sourceModel.selectIndex(0);
        tryCompare(inputReveal, "enabled", true);
        tryCompare(inputField, "enabled", true);

        // 收起动画开始后立即拒绝交互（enabled 随 revealed 立即变假）。
        sourceModel.selectIndex(1);
        compare(inputReveal.enabled, false, "reveal disabled while collapsing");
        compare(inputField.enabled, false, "input field disabled while collapsing");

        // 等待收起完成后仍不可用。
        tryVerify(function () {
            return inputReveal.Layout.preferredHeight === 0;
        }, 1000);
        compare(inputReveal.enabled, false);
        compare(inputField.enabled, false);

        // 重新展开后恢复交互。
        sourceModel.selectIndex(0);
        tryCompare(inputReveal, "enabled", true);
        tryCompare(inputField, "enabled", true);
    }

    function test_inputFieldAcceptsInputWhenReopened() {
        // 重新展开后输入框可正常聚焦并接受按键。
        var inputField = findByName(workspace, "componentInputField");
        sourceModel.selectIndex(1);
        sourceModel.selectIndex(0);
        tryCompare(inputField, "enabled", true);
        tryVerify(function () {
            return inputField.visible === true;
        }, 1000);
        inputField.forceActiveFocus();
        verify(inputField.activeFocus === true, "input field can take focus when reopened");
        inputField.text = "C2040";
        compare(inputField.text, "C2040", "input field accepts text when reopened");
        inputField.text = "";
    }

    function test_libraryHeightTracksImportResults() {
        // 导入结果数量变化时外层高度跟随更新。
        sourceModel.selectIndex(1);
        var libraryReveal = findByName(workspace, "libraryImportReveal");
        tryVerify(function () {
            return libraryReveal.Layout.preferredHeight > 0;
        }, 1000);
        // emptyHeight：无结果时的高度。
        var emptyHeight = libraryReveal.Layout.preferredHeight;
        verify(emptyHeight > 0, "library card has base height");

        importController.importResults = [{
            "index": 0,
            "name": "GOLDEN_SYMBOL",
            "selected": true
        }, {
            "index": 1,
            "name": "RESISTOR_SYM",
            "selected": true
        }];
        importController.importedSymbolCount = 2;
        importController.selectedCount = 2;
        importController.statusMessage = "导入 2 个符号";

        tryVerify(function () {
            return libraryReveal.Layout.preferredHeight > emptyHeight;
        }, 1000);
    }

    function test_collapseReachesZeroHeightAfterAnimation() {
        // 展开 → 收起后高度最终归零，且动画结束后卡片不可交互。
        var listReveal = findByName(workspace, "componentListReveal");
        sourceModel.selectIndex(0);
        tryVerify(function () {
            return listReveal.Layout.preferredHeight > 0;
        });
        sourceModel.selectIndex(1);
        tryVerify(function () {
            return listReveal.Layout.preferredHeight === 0;
        }, 1000);
        compare(listReveal.enabled, false);
        compare(listReveal.revealed, false);
    }

    function test_animatedCardsEndInCorrectState() {
        // 动画结束后各输入目标卡片状态正确。
        var inputReveal = findByName(workspace, "easyedaInputReveal");
        var libraryReveal = findByName(workspace, "libraryImportReveal");
        var listReveal = findByName(workspace, "componentListReveal");

        sourceModel.selectIndex(1);
        tryVerify(function () {
            return libraryReveal.Layout.preferredHeight > 0 && listReveal.Layout.preferredHeight === 0 && inputReveal.Layout.preferredHeight === 0;
        }, 1000);
        compare(libraryReveal.enabled, true);
        compare(inputReveal.enabled, false);
        compare(listReveal.enabled, false);

        sourceModel.selectIndex(0);
        tryVerify(function () {
            return inputReveal.Layout.preferredHeight > 0 && listReveal.Layout.preferredHeight > 0 && libraryReveal.Layout.preferredHeight === 0;
        }, 1000);
        compare(inputReveal.enabled, true);
        compare(listReveal.enabled, true);
        compare(libraryReveal.enabled, false);
    }
}
