import QtQuick
import QtQuick.Controls
import QtQuick.Window
import QtTest
import "../../src/ui/qml/styles"
import "../../src/ui/qml/components"

/**
 * 模态对话框滚轮事件隔离回归测试。
 *
 * 场景覆盖：
 * - 更新中心内部滚动正常，且不改变主窗口滚动位置
 * - 滚动边界处继续滚轮不传递到主窗口
 * - 对话框标题/按钮/空白区域滚轮不影响后台
 * - 不可滚动内容滚轮不传播
 * - 遮罩区域滚轮不影响后台
 * - 后台 ComboBox / SpinBox / Slider 数值保持
 * - 关闭后主窗口滚轮恢复
 * - 连续开关对话框无输入泄漏
 */
TestCase {
    id: testCase
    name: "ModalWheelIsolation"
    width: 800
    height: 600
    visible: true
    when: windowShown

    // 默认窗口高度，cleanup 时恢复，避免某个用例改高度后影响后续用例。
    readonly property int defaultHeight: 600

    // ===== 背景主窗口（可滚动工作区 + 可被滚轮修改的控件） =====
    Item {
        id: mainWindow
        anchors.fill: parent

        // 后台可滚动内容：足够高以产生滚动条，且比视口更宽以覆盖横向滚轮
        Flickable {
            id: mainFlickable
            objectName: "mainFlickable"
            anchors.fill: parent
            contentWidth: 1600
            contentHeight: 2400
            boundsBehavior: Flickable.StopAtBounds
            clip: true
            interactive: true

            Rectangle {
                width: 1600
                height: 2400
                color: "#f0f0f0"

                // 直接观察横向滚轮是否到达背景，避免依赖各平台 Flickable 的惯性滚动策略。
                WheelHandler {
                    id: horizontalProbe
                    target: null
                    orientation: Qt.Horizontal
                    property int received: 0
                    onWheel: function (event) {
                        if (!event.angleDelta.x)
                            return;
                        received++;
                        mainFlickable.contentX = Math.max(0, Math.min(mainFlickable.contentWidth - mainFlickable.width, mainFlickable.contentX - event.angleDelta.x / 4));
                        event.accepted = true;
                    }
                }

                Text {
                    id: mainScrollProbe
                    objectName: "mainScrollProbe"
                    x: 16
                    y: 16
                    text: "main-content"
                }
            }
        }

        // 后台可被滚轮改变的控件
        Item {
            id: backgroundControls
            objectName: "backgroundControls"
            anchors.left: parent.left
            anchors.top: parent.top
            anchors.margins: 24
            width: 220
            height: 120
            z: 2

            ComboBox {
                id: bgComboBox
                objectName: "bgComboBox"
                anchors.top: parent.top
                width: parent.width
                model: ["A", "B", "C", "D", "E", "F", "G", "H"]
                currentIndex: 0
            }

            SpinBox {
                id: bgSpinBox
                objectName: "bgSpinBox"
                anchors.top: bgComboBox.bottom
                anchors.topMargin: 8
                width: parent.width
                from: 0
                to: 100
                value: 10
            }

            Slider {
                id: bgSlider
                objectName: "bgSlider"
                anchors.top: bgSpinBox.bottom
                anchors.topMargin: 8
                width: parent.width
                from: 0
                to: 100
                value: 50
            }

            // 滚轮探针：位于控件之上，用于证明落点确实能收到滚轮（防假阳性）
            property int comboWheelCount: 0
            property int spinWheelCount: 0
            property int sliderWheelCount: 0

            MouseArea {
                id: comboWheelProbe
                objectName: "comboWheelProbe"
                anchors.top: parent.top
                width: parent.width
                height: bgComboBox.height
                z: 1
                onWheel: function (wheel) {
                    backgroundControls.comboWheelCount++;
                    if (wheel.angleDelta.y < 0 && bgComboBox.currentIndex < bgComboBox.count - 1)
                        bgComboBox.currentIndex++;
                    else if (wheel.angleDelta.y > 0 && bgComboBox.currentIndex > 0)
                        bgComboBox.currentIndex--;
                    wheel.accepted = true;
                }
            }

            MouseArea {
                id: spinWheelProbe
                objectName: "spinWheelProbe"
                anchors.top: bgComboBox.bottom
                anchors.topMargin: 8
                width: parent.width
                height: bgSpinBox.height
                z: 1
                onWheel: function (wheel) {
                    backgroundControls.spinWheelCount++;
                    if (wheel.angleDelta.y < 0 && bgSpinBox.value < bgSpinBox.to)
                        bgSpinBox.value++;
                    else if (wheel.angleDelta.y > 0 && bgSpinBox.value > bgSpinBox.from)
                        bgSpinBox.value--;
                    wheel.accepted = true;
                }
            }

            MouseArea {
                id: sliderWheelProbe
                objectName: "sliderWheelProbe"
                anchors.top: bgSpinBox.bottom
                anchors.topMargin: 8
                width: parent.width
                height: bgSlider.height
                z: 1
                onWheel: function (wheel) {
                    backgroundControls.sliderWheelCount++;
                    if (wheel.angleDelta.y < 0 && bgSlider.value < bgSlider.to)
                        bgSlider.value++;
                    else if (wheel.angleDelta.y > 0 && bgSlider.value > bgSlider.from)
                        bgSlider.value--;
                    wheel.accepted = true;
                }
            }
        }
    }

    // ===== 模态对话框（真实 SliderDialogBase / UpdateDialog 结构） =====
    UpdateDialog {
        id: updateDialog
        objectName: "updateDialog"
        anchors.fill: parent
        updateChecker: fakeUpdateChecker
    }

    QtObject {
        id: fakeUpdateChecker
        property bool checking: false
        property bool hasUpdate: true
        property bool autoCheckEnabled: true
        property string statusText: "update_available"
        property string currentVersion: "3.1.16"
        property string latestVersion: "3.1.17"
        property string releaseName: "EasyKiConverter 3.1.17"
        property string releaseUrl: "https://example.com/release"
        property string latestReleasePageUrl: "https://example.com/latest"
        property string assetUrl: "https://example.com/package"
        property string error: ""
        property bool trustedChannel: true
        property bool canAutoInstall: true
        property string distribution: "installer"
        property string architecture: "x86_64"
        property string channel: "stable"
        property bool autoDownload: false
        property bool installOnExit: false
        property bool dismissed: false
        property string installResult: ""
        property QtObject session: QtObject {
            property bool waiting: false
            property bool locked: false
            property bool committing: false
            property bool hasLog: true
            property string state: "Idle"
            property string reason: "None"
            property string scheduleMode: ""
            property string result: ""
            property string pendingVersion: ""
            function openLog() {
            }
            function cancel() {
                waiting = false;
                locked = false;
                state = "Cancelled";
            }
            function acknowledge() {
                result = "";
            }
        }
        function scheduleInstall(version, mode) {
            session.waiting = true;
            return "";
        }
        function installVersion(version) {
            return installResult;
        }
        function ignoreUpdate() {
        }
        function openSystemUpdate() {
            return true;
        }
        function checkForUpdates() {
            checking = false;
        }
        property string historyStatus: "idle"
        function loadRecentVersions() {
        }
        property var recentVersions: [
            {
                "version": "3.1.17",
                "assetUrl": "https://example.com/p",
                "releaseUrl": "https://example.com/r",
                "size": 1048576,
                "canInstall": true,
                "downloadOnly": false,
                "notes": "notes",
                "publishedAt": "2026-01-01",
                "current": false
            }
        ]
        property QtObject download: QtObject {
            property bool installerReady: true
            property int bytesPerSecond: 1024
            property int remainingSeconds: 10
            property int rechecks: 0
            property string folder: "file:///tmp/ekc-test"
            property bool active: ["downloading", "paused", "verifying"].includes(state)
            function pause() {
                state = "paused";
            }
            function resume() {
                state = "downloading";
            }
            function revalidate() {
                rechecks++;
            }
            property string state: "idle"
            property string version: ""
            property int received: 0
            property int total: 100
            function cancel() {
                state = "idle";
            }
        }
    }

    // ===== 辅助函数 =====
    // 构造指定数量的版本条目，用于控制更新中心内部滚动内容长度。
    function buildVersions(count) {
        const rows = [];
        for (var i = 0; i < count; ++i) {
            rows.push({
                "version": "3.2." + i,
                "assetUrl": "https://example.com/p" + i,
                "releaseUrl": "https://example.com/r" + i,
                "size": 1048576,
                "canInstall": true,
                "downloadOnly": false,
                "notes": "notes-" + i,
                "publishedAt": "2026-01-01",
                "current": false
            });
        }
        return rows;
    }

    function resetBackgroundState() {
        mainFlickable.cancelFlick();
        mainFlickable.contentY = 200;
        mainFlickable.contentX = 100;
        bgComboBox.currentIndex = 0;
        bgSpinBox.value = 10;
        bgSlider.value = 50;
        backgroundControls.comboWheelCount = 0;
        backgroundControls.spinWheelCount = 0;
        backgroundControls.sliderWheelCount = 0;
    }

    function openUpdateCenter() {
        updateDialog.openCenter();
        tryCompare(updateDialog, "visible", true);
        // 等待打开动画结束，避免动画期间采样不稳定
        wait(400);
    }

    function closeUpdateCenter() {
        if (updateDialog.visible)
            updateDialog.closeWithAnimation();
        tryCompare(updateDialog, "visible", false, 1000);
        wait(50);
    }

    function snapshotBackground() {
        return {
            "contentY": mainFlickable.contentY,
            "contentX": mainFlickable.contentX,
            "horizontalEvents": horizontalProbe.received,
            "combo": bgComboBox.currentIndex,
            "spin": bgSpinBox.value,
            "slider": bgSlider.value
        };
    }

    function compareBackgroundUnchanged(before, tag) {
        compare(mainFlickable.contentY, before.contentY, tag + ": 主窗口 contentY 被改变");
        compare(mainFlickable.contentX, before.contentX, tag + ": 主窗口 contentX 被改变");
        compare(horizontalProbe.received, before.horizontalEvents, tag + ": 横向滚轮传到了后台");
        compare(bgComboBox.currentIndex, before.combo, tag + ": 后台 ComboBox 被改变");
        compare(bgSpinBox.value, before.spin, tag + ": 后台 SpinBox 被改变");
        compare(bgSlider.value, before.slider, tag + ": 后台 Slider 被改变");
    }

    function closeStatsConfirm() {
        const host = statsCard.Window.window ? statsCard.Window.window.contentItem : statsHost;
        const clearDialog = findChild(host, "clearCacheDialog");
        if (clearDialog && clearDialog.visible)
            clearDialog.close();
    }

    function init() {
        closeUpdateCenter();
        if (confirmDialog.visible)
            confirmDialog.close();
        if (exitDialog.visible)
            exitDialog.close();
        closeStatsConfirm();
        fakeUpdateChecker.recentVersions = buildVersions(1);
        height = defaultHeight;
        resetBackgroundState();
    }

    function cleanup() {
        closeUpdateCenter();
        if (confirmDialog.visible)
            confirmDialog.close();
        if (exitDialog.visible)
            exitDialog.close();
        closeStatsConfirm();
        fakeUpdateChecker.recentVersions = buildVersions(1);
        // 无论用例是否中途失败，都恢复默认窗口高度
        height = defaultHeight;
    }

    // ===== 测试用例 =====

    // 场景 01：更新中心内部滚动正常，主窗口保持不变
    function test_01_dialogScrollsAndMainStays() {
        // 准备长内容，确保内部可滚动
        fakeUpdateChecker.recentVersions = buildVersions(8);
        openUpdateCenter();
        const mainBefore = mainFlickable.contentY;
        const dlgScroll = findChild(updateDialog, "updateScroll");
        verify(dlgScroll !== null, "未找到 updateScroll");
        const canScroll = dlgScroll.contentHeight > dlgScroll.height + 2;
        verify(canScroll, "场景01: 长内容应可滚动 contentHeight=" + dlgScroll.contentHeight + " height=" + dlgScroll.height);
        // 先滚到中部，再向上滚动，确保有可滚动余量
        dlgScroll.contentY = Math.min(dlgScroll.contentHeight - dlgScroll.height, 80);
        wait(30);
        const dlgBefore = dlgScroll.contentY;

        // 在更新中心滚动区域中部向上滚动
        mouseWheel(dlgScroll, dlgScroll.width / 2, dlgScroll.height / 2, 0, 240);
        wait(50);

        // 主窗口不得被滚动
        compare(mainFlickable.contentY, mainBefore, "场景01: 主窗口 contentY 不应变化");
        // 对话框内部滚动必须有效（防止测试控件本身不可滚导致假阳性）
        verify(dlgScroll.contentY < dlgBefore, "场景01: 对话框内部应向上滚动 before=" + dlgBefore + " after=" + dlgScroll.contentY);
    }

    // 场景 02：更新中心滚动到顶部后继续向上滚动
    function test_02_scrollPastTopDoesNotAffectMain() {
        openUpdateCenter();
        const dlgScroll = findChild(updateDialog, "updateScroll");
        verify(dlgScroll !== null);
        dlgScroll.contentY = 0;
        wait(30);

        const before = snapshotBackground();
        const dlgBefore = dlgScroll.contentY;
        // 顶部继续向上滚（+240），内层必须停在 0，外层不得响应
        mouseWheel(dlgScroll, dlgScroll.width / 2, dlgScroll.height / 2, 0, 240);
        mouseWheel(dlgScroll, dlgScroll.width / 2, dlgScroll.height / 2, 0, 240);
        mouseWheel(dlgScroll, dlgScroll.width / 2, dlgScroll.height / 2, 0, 240);
        wait(50);
        compare(dlgScroll.contentY, dlgBefore, "场景02: 内层应停在顶部边界");
        compareBackgroundUnchanged(before, "场景02");
    }

    // 场景 03：更新中心滚动到底部后继续向下滚动
    function test_03_scrollPastBottomDoesNotAffectMain() {
        openUpdateCenter();
        const dlgScroll = findChild(updateDialog, "updateScroll");
        verify(dlgScroll !== null);
        const maxY = Math.max(0, dlgScroll.contentHeight - dlgScroll.height);
        dlgScroll.contentY = maxY;
        wait(30);

        const before = snapshotBackground();
        const dlgBefore = dlgScroll.contentY;
        // 底部继续向下滚（-240），内层必须停在底部边界，外层不得响应
        mouseWheel(dlgScroll, dlgScroll.width / 2, dlgScroll.height / 2, 0, -240);
        mouseWheel(dlgScroll, dlgScroll.width / 2, dlgScroll.height / 2, 0, -240);
        mouseWheel(dlgScroll, dlgScroll.width / 2, dlgScroll.height / 2, 0, -240);
        wait(50);
        compare(dlgScroll.contentY, dlgBefore, "场景03: 内层应停在底部边界");
        compareBackgroundUnchanged(before, "场景03");
    }

    // 场景 04：鼠标位于标题、按钮、空白区域
    function test_04_titleAndButtonsDoNotLeakWheel() {
        openUpdateCenter();
        const before = snapshotBackground();

        // 标题区域（对话框上部）
        mouseWheel(updateDialog, updateDialog.width / 2, 40, 0, -240);
        // 按钮区域（对话框下部）
        mouseWheel(updateDialog, updateDialog.width / 2, updateDialog.height - 40, 0, 240);
        // 对话框边缘空白
        mouseWheel(updateDialog, 8, updateDialog.height / 2, 0, -240);
        wait(50);
        compareBackgroundUnchanged(before, "场景04");
    }

    // 场景 05：内容不足以产生滚动条时滚轮不传播
    function test_05_shortContentDoesNotLeakWheel() {
        // 准备短内容，并加高窗口使滚动视口容纳全部内容
        fakeUpdateChecker.recentVersions = [];
        height = 1100;
        wait(150);
        openUpdateCenter();
        const dlgScroll = findChild(updateDialog, "updateScroll");
        verify(dlgScroll !== null);
        const canScroll = dlgScroll.contentHeight > dlgScroll.height + 2;
        verify(!canScroll, "场景05: 短内容不应可滚动 contentHeight=" + dlgScroll.contentHeight + " height=" + dlgScroll.height);
        const before = snapshotBackground();

        // 每个方向滚完就检查一次，避免一正一反抵消
        mouseWheel(dlgScroll, dlgScroll.width / 2, dlgScroll.height / 2, 0, -240);
        wait(30);
        compareBackgroundUnchanged(before, "场景05-下");
        mouseWheel(dlgScroll, dlgScroll.width / 2, dlgScroll.height / 2, 0, 240);
        wait(30);
        compareBackgroundUnchanged(before, "场景05-上");
        mouseWheel(updateDialog, updateDialog.width / 2, updateDialog.height / 2, 240, 0);
        wait(30);
        compareBackgroundUnchanged(before, "场景05-横正");
        mouseWheel(updateDialog, updateDialog.width / 2, updateDialog.height / 2, -240, 0);
        wait(30);
        compareBackgroundUnchanged(before, "场景05-横负");
    }

    // 场景 06：遮罩区域滚轮不影响后台
    function test_06_overlayWheelDoesNotAffectMain() {
        openUpdateCenter();
        const before = snapshotBackground();
        // 遮罩区域：对话框左侧/右侧（dialogBox 宽度受限，两侧为遮罩）
        mouseWheel(updateDialog, 8, 8, 0, -240);
        mouseWheel(updateDialog, updateDialog.width - 8, updateDialog.height - 8, 0, 240);
        mouseWheel(updateDialog, updateDialog.width - 8, 8, 0, -240);
        wait(50);
        compareBackgroundUnchanged(before, "场景06");
    }

    // 场景 07：后台 ComboBox / SpinBox / Slider 不被修改
    // 先在对话框关闭时逐个滚动控件中心，用探针确认落点能收到滚轮且值会变（防假阳性），
    // 再打开对话框对相同落点重测，探针计数与值都必须保持不变。
    function test_07_backgroundControlsUnchanged() {
        resetBackgroundState();
        verify(!updateDialog.visible);

        // 基线：对话框关闭时，控件中心的滚轮必须被探针捕获并改变值
        mouseWheel(bgComboBox, bgComboBox.width / 2, bgComboBox.height / 2, 0, -120);
        wait(30);
        compare(backgroundControls.comboWheelCount, 1, "基线: ComboBox 探针应收到 1 次滚轮");
        verify(bgComboBox.currentIndex !== 0, "基线: ComboBox 应能被滚轮改变 after=" + bgComboBox.currentIndex);

        mouseWheel(bgSpinBox, bgSpinBox.width / 2, bgSpinBox.height / 2, 0, -120);
        wait(30);
        compare(backgroundControls.spinWheelCount, 1, "基线: SpinBox 探针应收到 1 次滚轮");
        verify(bgSpinBox.value !== 10, "基线: SpinBox 应能被滚轮改变 after=" + bgSpinBox.value);

        mouseWheel(bgSlider, bgSlider.width / 2, bgSlider.height / 2, 0, -120);
        wait(30);
        compare(backgroundControls.sliderWheelCount, 1, "基线: Slider 探针应收到 1 次滚轮");
        verify(bgSlider.value !== 50, "基线: Slider 应能被滚轮改变 after=" + bgSlider.value);

        // 打开对话框后对相同落点重测，探针计数与值都不得变化
        const before = snapshotBackground();
        const comboCount = backgroundControls.comboWheelCount;
        const spinCount = backgroundControls.spinWheelCount;
        const sliderCount = backgroundControls.sliderWheelCount;
        openUpdateCenter();
        mouseWheel(bgComboBox, bgComboBox.width / 2, bgComboBox.height / 2, 0, -120);
        mouseWheel(bgSpinBox, bgSpinBox.width / 2, bgSpinBox.height / 2, 0, -120);
        mouseWheel(bgSlider, bgSlider.width / 2, bgSlider.height / 2, 0, -120);
        // 对话框与遮罩区域同样不得泄漏
        mouseWheel(updateDialog, updateDialog.width / 2, updateDialog.height / 2, 0, -120);
        mouseWheel(updateDialog, 10, 10, 0, 120);
        wait(50);
        compareBackgroundUnchanged(before, "场景07");
        compare(backgroundControls.comboWheelCount, comboCount, "场景07: ComboBox 探针计数被改变");
        compare(backgroundControls.spinWheelCount, spinCount, "场景07: SpinBox 探针计数被改变");
        compare(backgroundControls.sliderWheelCount, sliderCount, "场景07: Slider 探针计数被改变");
    }

    // 场景 08：关闭后主窗口滚轮恢复正常
    function test_08_closeRestoresMainWheel() {
        openUpdateCenter();
        closeUpdateCenter();

        const before = mainFlickable.contentY;
        // 关闭后在主窗口向上滚动应生效
        mouseWheel(mainFlickable, mainFlickable.width / 2, 100, 0, 240);
        wait(50);
        verify(mainFlickable.contentY < before, "场景08: 关闭后主窗口应能滚动 before=" + before + " after=" + mainFlickable.contentY);
    }

    // 场景 09：连续快速开关，无输入泄漏或遮罩残留
    function test_09_repeatedOpenClose() {
        for (var i = 0; i < 5; ++i) {
            openUpdateCenter();
            const before = snapshotBackground();
            mouseWheel(updateDialog, updateDialog.width / 2, updateDialog.height / 2, 0, -120);
            wait(20);
            compareBackgroundUnchanged(before, "场景09 第" + i + "次打开");
            closeUpdateCenter();
        }
        // 最终仍能滚动主窗口
        const y0 = mainFlickable.contentY;
        mouseWheel(mainFlickable, mainFlickable.width / 2, 100, 0, 240);
        wait(50);
        verify(mainFlickable.contentY < y0, "场景09: 反复开关后主窗口滚轮应恢复");
    }

    // 场景 10：对话框内部滚动到边界，事件不得越过模态边界
    function test_10_nestedScrollBoundary() {
        openUpdateCenter();
        const dlgScroll = findChild(updateDialog, "updateScroll");
        verify(dlgScroll !== null);

        // 从顶部滚到底再回顶，全程主窗口不动
        const before = snapshotBackground();
        dlgScroll.contentY = 0;
        for (var i = 0; i < 10; ++i) {
            mouseWheel(updateDialog, updateDialog.width / 2, updateDialog.height / 2, 0, 240);
            wait(10);
        }
        for (var j = 0; j < 10; ++j) {
            mouseWheel(updateDialog, updateDialog.width / 2, updateDialog.height / 2, 0, -240);
            wait(10);
        }
        wait(50);
        compareBackgroundUnchanged(before, "场景10");
    }

    // 基线保护：确认后台 Flickable 本身可响应滚轮，防止假阳性
    function test_00_backgroundFlickableCanScroll() {
        resetBackgroundState();
        verify(!updateDialog.visible);
        const before = mainFlickable.contentY;
        // 正 angleDelta 表示向上滚动，contentY 应减小
        mouseWheel(mainFlickable, mainFlickable.width / 2, 200, 0, 240);
        wait(50);
        verify(mainFlickable.contentY < before, "基线: 后台 Flickable 应能向上滚动 before=" + before + " after=" + mainFlickable.contentY);
    }

    // ===== 其他继承 SliderDialogBase 的模态对话框 =====
    ConfirmDialog {
        id: confirmDialog
        objectName: "confirmDialog"
        anchors.fill: parent
    }

    ExitDialog {
        id: exitDialog
        objectName: "exitDialog"
        anchors.fill: parent
    }

    // 场景 11：ConfirmDialog 打开时滚轮不穿透
    function test_11_confirmDialogIsolatesWheel() {
        resetBackgroundState();
        confirmDialog.open();
        tryCompare(confirmDialog, "visible", true);
        wait(400);
        const before = snapshotBackground();
        mouseWheel(confirmDialog, confirmDialog.width / 2, confirmDialog.height / 2, 0, -240);
        mouseWheel(confirmDialog, 8, 8, 0, 240);
        mouseWheel(confirmDialog, confirmDialog.width - 8, confirmDialog.height - 8, 0, -240);
        wait(50);
        compareBackgroundUnchanged(before, "场景11");
        confirmDialog.close();
        tryCompare(confirmDialog, "visible", false, 1000);
    }

    // 场景 12：ExitDialog 打开时滚轮不穿透
    function test_12_exitDialogIsolatesWheel() {
        resetBackgroundState();
        exitDialog.open();
        tryCompare(exitDialog, "visible", true);
        wait(400);
        const before = snapshotBackground();

        // 纵向滚轮：对话框内与遮罩（无 overlay 时为框外空白）
        mouseWheel(exitDialog, exitDialog.width / 2, exitDialog.height / 2, 0, -240);
        wait(30);
        compareBackgroundUnchanged(before, "场景12-纵-框内");
        mouseWheel(exitDialog, 8, 8, 0, 240);
        wait(30);
        compareBackgroundUnchanged(before, "场景12-纵-框外");

        // 纯横向滚轮：ExitDialog 无 overlay，最容易漏掉根层拦截
        mouseWheel(exitDialog, exitDialog.width / 2, exitDialog.height / 2, 240, 0);
        wait(30);
        compare(mainFlickable.contentX, before.contentX, "场景12-横-框内 contentX 被改变");
        mouseWheel(exitDialog, 8, exitDialog.height / 2, -240, 0);
        wait(30);
        compare(mainFlickable.contentX, before.contentX, "场景12-横-框外 contentX 被改变");
        compareBackgroundUnchanged(before, "场景12");

        exitDialog.close();
        tryCompare(exitDialog, "visible", false, 1000);
    }

    // 场景 13：横向滚轮在模态边界内同样被隔离（单向滚动后即检查，避免一正一反抵消）
    function test_13_horizontalWheelIsolation() {
        // 基线：对话框关闭时横向滚轮应能改变 contentX
        resetBackgroundState();
        verify(!updateDialog.visible);
        const x0 = mainFlickable.contentX;
        const previousEvents = horizontalProbe.received;
        mouseWheel(mainFlickable, mainFlickable.width / 2, 100, 240, 0);
        tryCompare(horizontalProbe, "received", previousEvents + 1);
        verify(mainFlickable.contentX !== x0, "基线: 横向滚轮应能改变 contentX before=" + x0 + " after=" + mainFlickable.contentX);

        // 恢复到已知位置后再测隔离
        resetBackgroundState();
        const before = snapshotBackground();
        openUpdateCenter();

        // 每次单向滚动后立即检查 contentX
        mouseWheel(updateDialog, updateDialog.width / 2, updateDialog.height / 2, 240, 0);
        wait(30);
        compare(mainFlickable.contentX, before.contentX, "场景13-正向 contentX 被改变");
        mouseWheel(updateDialog, updateDialog.width / 2, updateDialog.height / 2, -240, 0);
        wait(30);
        compare(mainFlickable.contentX, before.contentX, "场景13-负向 contentX 被改变");
        mouseWheel(updateDialog, 8, 8, 240, 0);
        wait(30);
        compare(mainFlickable.contentX, before.contentX, "场景13-遮罩正向 contentX 被改变");
        mouseWheel(updateDialog, updateDialog.width - 8, updateDialog.height - 8, -240, 0);
        wait(30);
        compare(mainFlickable.contentX, before.contentX, "场景13-遮罩负向 contentX 被改变");
        compareBackgroundUnchanged(before, "场景13");
    }

    // ===== ExportStatisticsCard 内嵌 ConfirmDialog（真实统计卡片） =====
    QtObject {
        id: statsController
        property bool hasCompletedExport: true
        property bool isExporting: false
        property int totalCount: 10
        property int successCount: 8
        property int failureCount: 2
        property string fetchProgress: "100"
        property string processProgress: "100"
        property string writeProgress: "100"
        property int symbolSuccessCount: 8
        property int footprintSuccessCount: 8
        property int model3DSuccessCount: 0
        property int previewSuccessCount: 0
        property int datasheetSuccessCount: 0
        property string cacheDirUrl: "file:///tmp/ekc-test"
        function cacheEntryCount() {
            return 3;
        }
        function clearCache() {
        }
        function openLastExportedFolder() {
        }
    }

    QtObject {
        id: statsSettingsController
        property bool debugMode: false
    }

    Item {
        id: statsHost
        anchors.fill: parent
        ExportStatisticsCard {
            id: statsCard
            objectName: "statsCard"
            width: 360
            height: 200
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.margins: 16
            exportProgressController: statsController
            exportSettingsController: statsSettingsController
        }
    }

    // 场景 14：统计卡片确认框挂载到窗口后，卡片外滚轮也不泄漏
    function test_14_statsCardConfirmDialogIsolatesWholeWindow() {
        resetBackgroundState();
        // 确认框已挂载到 window.contentItem，从 contentItem 树查找
        const host = statsCard.Window.window ? statsCard.Window.window.contentItem : statsHost;
        const clearDialog = findChild(host, "clearCacheDialog");
        verify(clearDialog !== null, "未找到 clearCacheDialog");
        clearDialog.open();
        tryCompare(clearDialog, "visible", true);
        wait(400);

        const before = snapshotBackground();
        // 对话框内部 / 遮罩 / 卡片外空白区域滚动都不得影响主窗口
        mouseWheel(clearDialog, clearDialog.width / 2, clearDialog.height / 2, 0, -240);
        mouseWheel(clearDialog, 8, 8, 0, 240);
        // 卡片外（主窗口其余区域）——对话框挂到 window.contentItem 后应同样隔离
        mouseWheel(mainFlickable, mainFlickable.width - 40, mainFlickable.height - 40, 0, -240);
        mouseWheel(mainFlickable, mainFlickable.width / 2, 20, 240, 0);
        wait(50);
        compareBackgroundUnchanged(before, "场景14");

        clearDialog.close();
        tryCompare(clearDialog, "visible", false, 1000);
    }
}
