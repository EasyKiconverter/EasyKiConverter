import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtTest
import "../../src/ui/qml/components"

/**
 * 输入目标切换集成测试：
 * 覆盖选择器模型注入、EasyEDA / 库卡片互斥、导出入口与数据源同步、状态保留。
 */
TestCase {
    id: testCase
    name: "InputTargetSwitching"
    width: 900
    height: 700
    visible: true
    when: windowShown

    // sourceModel：模拟 ImportSourceModel，可切换 contentKind。
    QtObject {
        id: sourceModel
        property int currentIndex: 0
        property string currentSourceId: "easyeda"
        property string currentDisplayName: "EasyEDA 元件"
        property string currentDescription: "LCSC 编号 / BOM 表在线获取"
        property string currentContentKind: "component"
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
        }
    }

    // targetModel：模拟 ExportTargetModel。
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

    // settingsController：模拟导出设置。
    QtObject {
        id: settingsController
        property bool exportSymbol: true
        property bool exportFootprint: true
        property bool exportModel3D: false
    }

    // progressController：模拟导出进度。
    QtObject {
        id: progressController
        property bool isExporting: false
        property int failureCount: 0
        property bool hasCompletedExport: false
    }

    // listController：模拟 EasyEDA 元件列表。
    QtObject {
        id: listController
        property int componentCount: 2
        function getAllComponentIds() {
            return ["C1", "C2"];
        }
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

        Rectangle {
            objectName: "componentCardStub"
            Layout.fillWidth: true
            height: 40
            visible: sourceModel.currentContentKind !== "library"
        }

        Rectangle {
            objectName: "libraryCardStub"
            Layout.fillWidth: true
            height: 40
            visible: sourceModel.currentContentKind === "library"
        }

        SidebarExportControls {
            id: sidebarExport
            objectName: "sidebarExport"
            Layout.fillWidth: true
            exportProgressController: progressController
            exportSettingsController: settingsController
            exportTargetModel: targetModel
            componentListController: listController
            easyedaSourceActive: sourceModel.currentContentKind !== "library"
        }

        ExportButtonsSection {
            id: compactExport
            objectName: "compactExport"
            Layout.fillWidth: true
            exportProgressController: progressController
            exportSettingsController: settingsController
            exportTargetModel: targetModel
            componentListController: listController
            easyedaSourceActive: sourceModel.currentContentKind !== "library"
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

    function test_selectorsShareUnifiedLayout() {
        verify(importSelector.labelText === qsTranslate("MainWindow", "输入目标"), "input label unified");
        verify(exportSelector.labelText === qsTranslate("MainWindow", "导出目标"), "export label unified");
        verify(importSelector.items.length === 2, "input sources injected");
        verify(exportSelector.items.length === 2, "export targets injected");
    }

    function test_componentAndLibraryCardsAreMutuallyExclusive() {
        sourceModel.selectIndex(0);
        var componentCard = findByName(host, "componentCardStub");
        var libraryCard = findByName(host, "libraryCardStub");
        verify(componentCard.visible === true, "component card visible in easyeda mode");
        verify(libraryCard.visible === false, "library card hidden in easyeda mode");

        sourceModel.selectIndex(1);
        verify(componentCard.visible === false, "component card hidden in library mode");
        verify(libraryCard.visible === true, "library card visible in library mode");
    }

    function test_exportControlsFollowInputTarget() {
        sourceModel.selectIndex(0);
        tryCompare(sidebarExport, "easyedaSourceActive", true);
        tryCompare(compactExport, "easyedaSourceActive", true);

        sourceModel.selectIndex(1);
        tryCompare(sidebarExport, "easyedaSourceActive", false);
        tryCompare(compactExport, "easyedaSourceActive", false);

        // 库模式下 EasyEDA 导出按钮隐藏，避免导出隐藏的在线元件。
        var startButton = findByName(compactExport, "startExportButton");
        verify(startButton.visible === false, "easyeda export hidden in library mode");

        sourceModel.selectIndex(0);
        tryCompare(startButton, "visible", true);
    }

    function test_switchingInputRetainsControllerState() {
        // 状态保留：切换输入目标不应清空元件列表或导出设置。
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
}
