import QtQuick
import QtQuick.Controls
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

    // ===== 背景主窗口（可滚动工作区 + 可被滚轮修改的控件） =====
    Item {
        id: mainWindow
        anchors.fill: parent

        // 后台可滚动内容：足够高以产生滚动条
        Flickable {
            id: mainFlickable
            objectName: "mainFlickable"
            anchors.fill: parent
            contentWidth: width
            contentHeight: 2400
            boundsBehavior: Flickable.StopAtBounds
            clip: true
            interactive: true

            Rectangle {
                width: mainFlickable.width
                height: 2400
                color: "#f0f0f0"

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
            function openLog() {}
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
        function ignoreUpdate() {}
        function openSystemUpdate() {
            return true;
        }
        function checkForUpdates() {
            checking = false;
        }
        property string historyStatus: "idle"
        function loadRecentVersions() {}
        property var recentVersions: [{
                "version": "3.1.17",
                "assetUrl": "https://example.com/p",
                "releaseUrl": "https://example.com/r",
                "size": 1048576,
                "canInstall": true,
                "downloadOnly": false,
                "notes": "notes",
                "publishedAt": "2026-01-01",
                "current": false
            }]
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
    function resetBackgroundState() {
        mainFlickable.contentY = 200;
        bgComboBox.currentIndex = 0;
        bgSpinBox.value = 10;
        bgSlider.value = 50;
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
            "combo": bgComboBox.currentIndex,
            "spin": bgSpinBox.value,
            "slider": bgSlider.value
        };
    }

    function compareBackgroundUnchanged(before, tag) {
        compare(mainFlickable.contentY, before.contentY, tag + ": 主窗口 contentY 被改变");
        compare(bgComboBox.currentIndex, before.combo, tag + ": 后台 ComboBox 被改变");
        compare(bgSpinBox.value, before.spin, tag + ": 后台 SpinBox 被改变");
        compare(bgSlider.value, before.slider, tag + ": 后台 Slider 被改变");
    }

    function init() {
        closeUpdateCenter();
        if (confirmDialog.visible)
            confirmDialog.close();
        if (exitDialog.visible)
            exitDialog.close();
        resetBackgroundState();
    }

    function cleanup() {
        closeUpdateCenter();
        if (confirmDialog.visible)
            confirmDialog.close();
        if (exitDialog.visible)
            exitDialog.close();
    }

    // ===== 测试用例 =====

    // 场景 01：更新中心内部滚动正常，主窗口保持不变
    function test_01_dialogScrollsAndMainStays() {
        openUpdateCenter();
        const mainBefore = mainFlickable.contentY;
        const dlgScroll = findChild(updateDialog, "updateScroll");
        verify(dlgScroll !== null, "未找到 updateScroll");
        const canScroll = dlgScroll.contentHeight > dlgScroll.height + 2;
        // 先滚到中部，再向上滚动，确保有可滚动余量
        if (canScroll)
            dlgScroll.contentY = Math.min(dlgScroll.contentHeight - dlgScroll.height, 80);
        wait(30);
        const dlgBefore = dlgScroll.contentY;

        // 在更新中心滚动区域中部向上滚动
        mouseWheel(dlgScroll, dlgScroll.width / 2, dlgScroll.height / 2, 0, 240);
        wait(50);

        // 主窗口不得被滚动
        compare(mainFlickable.contentY, mainBefore, "场景01: 主窗口 contentY 不应变化");
        // 对话框内部滚动必须有效（防止测试控件本身不可滚导致假阳性）
        if (canScroll)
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
        mouseWheel(updateDialog, updateDialog.width / 2, updateDialog.height / 2, 0, -240);
        mouseWheel(updateDialog, updateDialog.width / 2, updateDialog.height / 2, 0, -240);
        mouseWheel(updateDialog, updateDialog.width / 2, updateDialog.height / 2, 0, -240);
        wait(50);
        compareBackgroundUnchanged(before, "场景02");
    }

    // 场景 03：更新中心滚动到底部后继续向下滚动
    function test_03_scrollPastBottomDoesNotAffectMain() {
        openUpdateCenter();
        const dlgScroll = findChild(updateDialog, "updateScroll");
        verify(dlgScroll !== null);
        dlgScroll.contentY = Math.max(0, dlgScroll.contentHeight - dlgScroll.height);
        wait(30);

        const before = snapshotBackground();
        mouseWheel(updateDialog, updateDialog.width / 2, updateDialog.height / 2, 0, 240);
        mouseWheel(updateDialog, updateDialog.width / 2, updateDialog.height / 2, 0, 240);
        mouseWheel(updateDialog, updateDialog.width / 2, updateDialog.height / 2, 0, 240);
        wait(50);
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
        openUpdateCenter();
        const dlgScroll = findChild(updateDialog, "updateScroll");
        verify(dlgScroll !== null);
        // 强制短内容：若内容本就短于视口则直接验证
        const canScroll = dlgScroll.contentHeight > dlgScroll.height + 2;
        const before = snapshotBackground();
        mouseWheel(updateDialog, updateDialog.width / 2, updateDialog.height / 2, 0, -240);
        mouseWheel(updateDialog, updateDialog.width / 2, updateDialog.height / 2, 0, 240);
        wait(50);
        compareBackgroundUnchanged(before, "场景05 canScroll=" + canScroll);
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
    function test_07_backgroundControlsUnchanged() {
        openUpdateCenter();
        // 先把后台控件设为非默认值，便于检测穿透
        bgComboBox.currentIndex = 2;
        bgSpinBox.value = 33;
        bgSlider.value = 77;
        const before = snapshotBackground();

        // 在对话框与遮罩多处滚动
        mouseWheel(updateDialog, updateDialog.width / 2, updateDialog.height / 2, 0, -120);
        mouseWheel(updateDialog, 10, 10, 0, 120);
        mouseWheel(updateDialog, updateDialog.width - 10, updateDialog.height / 2, 0, -120);
        wait(50);
        compareBackgroundUnchanged(before, "场景07");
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
        mouseWheel(exitDialog, exitDialog.width / 2, exitDialog.height / 2, 0, -240);
        mouseWheel(exitDialog, 8, 8, 0, 240);
        mouseWheel(exitDialog, exitDialog.width - 8, exitDialog.height / 2, 0, -240);
        wait(50);
        compareBackgroundUnchanged(before, "场景12");
        exitDialog.close();
        tryCompare(exitDialog, "visible", false, 1000);
    }
}
