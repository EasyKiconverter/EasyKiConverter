import QtQuick 2.15
import QtTest 1.15
import "../../src/ui/qml/components"

TestCase {
    id: testCase
    name: "LibraryImportCard"
    width: 900
    height: 700
    visible: true
    when: windowShown

    QtObject {
        id: importController
        property var importResults: []
        property var fileResults: []
        property var diagnostics: []
        property string statusMessage: ""
        property int importedSymbolCount: importResults.length
        property int failedFileCount: 0
        property int selectedCount: 0
        property bool isImporting: false
        property int selectResultCalls: 0
        property int selectAllCalls: 0
        property int exportCalls: 0

        function setResultSelected(index, selected) {
            selectResultCalls += 1;
            var next = importResults.slice();
            next[index] = Object.assign({}, next[index], {
                "selected": selected
            });
            importResults = next;
            selectedCount = next.filter(function (item) {
                return item.selected === true;
            }).length;
        }

        function selectAllResults(selected) {
            selectAllCalls += 1;
            var next = importResults.map(function (item) {
                return Object.assign({}, item, {
                    "selected": selected
                });
            });
            importResults = next;
            selectedCount = selected ? next.length : 0;
        }

        function startExportSelected(settings) {
            exportCalls += 1;
        }
    }

    QtObject {
        id: settingsController
    }

    LibraryImportCard {
        id: card
        width: parent.width
        importController: importController
        exportSettingsController: settingsController
    }

    SignalSpy {
        id: importDialogSpy
        target: card
        signalName: "openImportFileDialog"
    }

    SignalSpy {
        id: buttonPressedSpy
        signalName: "pressed"
    }

    SignalSpy {
        id: buttonReleasedSpy
        signalName: "released"
    }

    SignalSpy {
        id: buttonClickedSpy
        signalName: "clicked"
    }

    function findByObjectName(item, objectName) {
        if (item.objectName === objectName)
            return item;

        for (var i = 0; i < item.children.length; ++i) {
            var child = findByObjectName(item.children[i], objectName);
            if (child)
                return child;
        }

        return null;
    }

    function resetController() {
        importController.importResults = [
            {
                "index": 0,
                "name": "GOLDEN_SYMBOL",
                "componentId": "GOLDEN_SYMBOL",
                "sourceFile": "/tmp/golden_symbol_library.kicad_sym",
                "selected": true
            },
            {
                "index": 1,
                "name": "RESISTOR_SYM",
                "componentId": "RESISTOR_SYM",
                "sourceFile": "/tmp/other_lib.kicad_sym",
                "selected": true
            }
        ];
        importController.fileResults = [
            {
                "filePath": "/tmp/golden_symbol_library.kicad_sym",
                "fileName": "golden_symbol_library.kicad_sym",
                "ok": true,
                "importerId": "kicad-symbol-lib",
                "symbolCount": 1,
                "errorCount": 0,
                "warningCount": 0
            },
            {
                "filePath": "/tmp/bad.txt",
                "fileName": "bad.txt",
                "ok": false,
                "importerId": "",
                "symbolCount": 0,
                "errorCount": 1,
                "warningCount": 0
            }
        ];
        importController.diagnostics = [
            {
                "severity": "error",
                "filePath": "/tmp/bad.txt",
                "line": 1,
                "entity": "",
                "message": "无法识别的库文件格式"
            }
        ];
        importController.statusMessage = "导入 2 个符号（失败文件 1）";
        importController.failedFileCount = 1;
        importController.selectedCount = 2;
        importController.isImporting = false;
        importController.selectResultCalls = 0;
        importController.selectAllCalls = 0;
        importController.exportCalls = 0;
        importDialogSpy.clear();
    }

    function init() {
        resetController();
        // 结果列表注入后卡片会重新布局，等待控件几何稳定再执行点击类用例。
        tryCompare(card, "visible", true);
        // Card 入场含 opacity/scale 动画，动画未结束时 Linux 可能无法命中真实点击区域。
        tryCompare(card, "opacity", 1);
        tryCompare(card, "scale", 1.0);
    }

    /** 判断控件中心点是否落在所有 clip 祖先的可见区域内。 */
    function isUnclipped(item) {
        for (var parent = item.parent; parent; parent = parent.parent) {
            if (!parent.clip)
                continue;
            var localPoint = item.mapToItem(parent, item.width / 2, item.height / 2);
            if (!parent.contains(localPoint))
                return false;
        }
        return true;
    }

    /** 等待控件具备可点击几何：可见、启用、非零尺寸且未被裁剪。 */
    function waitForInteractiveHit(item) {
        tryVerify(function () {
            return item.visible && item.enabled && item.opacity > 0.99 && item.width > 0 && item.height > 0 && isUnclipped(item);
        }, 2000);
        var localPoint = item.mapToItem(card, item.width / 2, item.height / 2);
        var scenePoint = item.mapToItem(null, item.width / 2, item.height / 2);
        console.log("interactive-hit objectName=" + item.objectName + " w=" + item.width + " h=" + item.height + " enabled=" + item.enabled + " visible=" + item.visible + " opacity=" + item.opacity + " unclipped=" + isUnclipped(item) + " centerInCard=" + localPoint.x + "," + localPoint.y + " centerInScene=" + scenePoint.x + "," + scenePoint.y + " card.height=" + card.height + " card.opacity=" + card.opacity + " card.scale=" + card.scale);
        verify(item.enabled, "control must be enabled before click");
        verify(item.visible, "control must be visible before click");
        verify(item.width > 0 && item.height > 0, "control must have non-zero size before click");
        verify(isUnclipped(item), "control must be inside visible clip region before click");
    }

    function test_kicadFolderControls() {
        card.sourceId = "kicad-footprint";
        var footprints = findByObjectName(card, "chooseFootprints");
        var models = findByObjectName(card, "chooseModels");
        verify(footprints && footprints.visible);
        verify(models && models.visible);
        card.sourceId = "altium-schlib";
        verify(!findByObjectName(card, "chooseModels"));
        card.sourceId = "";
    }

    /** 在控件中心发送真实按下/抬起序列，避免一次 mouseClick 在部分平台丢边沿。 */
    function clickCenter(item) {
        var x = item.width / 2;
        var y = item.height / 2;
        mousePress(item, x, y);
        wait(20);
        mouseRelease(item, x, y);
    }

    function test_importButtonEmitsFileDialogSignal() {
        var button = findByObjectName(card, "libraryImportButton");
        verify(button !== null, "import button should be discoverable");
        buttonPressedSpy.target = button;
        buttonReleasedSpy.target = button;
        buttonClickedSpy.target = button;
        buttonPressedSpy.clear();
        buttonReleasedSpy.clear();
        buttonClickedSpy.clear();
        waitForInteractiveHit(button);
        clickCenter(button);
        console.log("import-button spies pressed=" + buttonPressedSpy.count + " released=" + buttonReleasedSpy.count + " clicked=" + buttonClickedSpy.count + " openImportFileDialog=" + importDialogSpy.count);

        compare(importDialogSpy.count, 1);
    }

    function test_componentRowLabel() {
        importController.importResults = [
            {
                "kind": "component",
                "name": "PART_TEST",
                "index": 0,
                "selected": true,
                "sourceFile": "parts.lib",
                "modelCount": 2
            }
        ];
        tryVerify(function () {
            var label = findByObjectName(card, "libraryEntryLabel");
            return label && label.text === qsTranslate("MainWindow", "器件 · %1").arg("PART_TEST") + "  ·  3D × 2";
        }, 1000);
    }

    function test_resultRowsBindNamesAndToggleSelection() {
        tryCompare(card, "importedSymbolCount", 2);
        verify(card.resultItems[0].name === "GOLDEN_SYMBOL", "first symbol name should bind");
        verify(card.resultItems[1].name === "RESISTOR_SYM", "second symbol name should bind");

        var checkBox = findByObjectName(card, "libraryResultCheckBox");
        verify(checkBox !== null, "result checkbox should be discoverable");
        verify(checkBox.checked === true, "checkbox should reflect selected state");
        verify(checkBox.height > 0, "checkbox should be interactable");

        // 模拟真实交互序列：先变更 checked 再发射 toggled（QML AbstractButton 的 toggled 无参数）。
        checkBox.checked = false;
        checkBox.toggled();
        compare(importController.selectResultCalls, 1);
        compare(importController.selectedCount, 1);
    }

    function test_selectAllAndExportSelected() {
        var selectAll = findByObjectName(card, "librarySelectAllCheckBox");
        verify(selectAll !== null, "select all checkbox should be discoverable");
        verify(selectAll.checked === true, "select all checked while all selected");

        // 结果列表刷新时卡片会展开，等全选框脱离裁剪区域后再点击。
        waitForInteractiveHit(selectAll);
        clickCenter(selectAll);
        compare(importController.selectAllCalls, 1);
        compare(importController.selectedCount, 0);

        var exportButton = findByObjectName(card, "libraryExportButton");
        verify(exportButton !== null, "export button should be discoverable");
        verify(exportButton.enabled === false, "export disabled while nothing selected");

        importController.selectAllResults(true);
        tryCompare(exportButton, "enabled", true);
        waitForInteractiveHit(exportButton);
        clickCenter(exportButton);
        compare(importController.exportCalls, 1);
    }

    function test_partialFailureStatusIsVisible() {
        tryCompare(card, "statusMessage", "导入 2 个符号（失败文件 1）");
        compare(card.failedFileCount, 1);
        verify(card.fileItems.length === 2, "file results should expose partial success detail");
        verify(card.diagnosticItems.length === 1, "diagnostics should be exposed");
    }
}
