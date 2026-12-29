import QtQuick 2.15
import QtTest 1.15
import "../../src/ui/qml/components"
import EasyKiconverter_Cpp_Version.src.ui.qml.styles 1.0

/**
 * 统一主题悬停提示回归测试：真实 StyledToolTip 与 TitleBar 网速控件。
 */
TestCase {
    id: testCase
    name: "StyledToolTip"
    width: 900
    height: 700
    visible: true
    when: windowShown

    /** 网速控制器替身，驱动标题栏网速文案。 */
    QtObject {
        id: networkStatsController
        property double networkReceivedBytes: 0
    }

    /** 保存主题状态，避免污染其他用例。 */
    property bool originalDarkMode: false

    function initTestCase() {
        originalDarkMode = AppStyle.isDarkMode;
    }

    function cleanupTestCase() {
        AppStyle.isDarkMode = originalDarkMode;
    }

    function init() {
        AppStyle.isDarkMode = false;
        networkStatsController.networkReceivedBytes = 0;
    }

    function cleanup() {
        AppStyle.isDarkMode = originalDarkMode;
    }

    /** 在控件上发送真实悬停移动事件。 */
    function hoverItem(item) {
        mouseMove(item, item.width / 2, item.height / 2);
    }

    /** 将鼠标移出控件。 */
    function leaveItem(item) {
        mouseMove(item, -50, -50);
    }

    // 独立 StyledToolTip 实例，用于主题与换行几何断言。
    Item {
        id: tipHost
        width: 200
        height: 40
        StyledToolTip {
            id: standaloneTip
            parent: tipHost
            text: "显示 EasyKiConverter 自身的下载速度。0 B/s 也可能表示正在读取缓存、转换模型或写入文件。"
            hoverDelay: 50
            maxTextWidth: 220
        }
    }

    // 真实标题栏 + 网速控件。
    TitleBar {
        id: titleBar
        width: 860
        height: 40
        appVersion: "3.1.16"
        networkStatsController: networkStatsController
    }

    function test_standaloneTipUsesAppStyleSurface() {
        AppStyle.isDarkMode = false;
        standaloneTip.visible = true;
        tryCompare(standaloneTip, "visible", true);
        verify(Qt.colorEqual(standaloneTip.background.color, AppStyle.colors.surface), "light surface color");
        verify(Qt.colorEqual(standaloneTip.contentItem.color, AppStyle.colors.textPrimary), "light text color");
        verify(standaloneTip.background.radius === AppStyle.radius.md);
        standaloneTip.visible = false;
    }

    function test_darkThemeUpdatesWhileVisible() {
        AppStyle.isDarkMode = true;
        standaloneTip.visible = true;
        tryCompare(standaloneTip, "visible", true);
        verify(Qt.colorEqual(standaloneTip.background.color, AppStyle.colors.surface), "dark surface color");
        verify(Qt.colorEqual(standaloneTip.contentItem.color, AppStyle.colors.textPrimary), "dark text color");
        // 显示期间切换回浅色，提示应立即跟随主题。
        AppStyle.isDarkMode = false;
        verify(Qt.colorEqual(standaloneTip.background.color, AppStyle.colors.surface), "switched light surface");
        verify(Qt.colorEqual(standaloneTip.contentItem.color, AppStyle.colors.textPrimary), "switched light text");
        standaloneTip.visible = false;
    }

    function test_longTextWrapsWithinMaxWidth() {
        AppStyle.isDarkMode = false;
        standaloneTip.visible = true;
        tryCompare(standaloneTip, "visible", true);
        verify(standaloneTip.contentItem.wrapMode === Text.WordWrap);
        verify(standaloneTip.contentItem.width <= standaloneTip.maxTextWidth + 1, "text width must stay within maxTextWidth, actual=" + standaloneTip.contentItem.width);
        verify(standaloneTip.width <= standaloneTip.maxTextWidth + 80, "tooltip chrome width must stay bounded, actual=" + standaloneTip.width);
        verify(standaloneTip.contentItem.implicitHeight > AppStyle.fontSizes.xs * 2, "long Chinese text should occupy multiple lines");
        standaloneTip.visible = false;
    }

    function test_englishTextDisplays() {
        standaloneTip.text = "Shows EasyKiConverter download speed. 0 B/s may also mean cache reads, model conversion, or file writes.";
        standaloneTip.visible = true;
        tryCompare(standaloneTip, "visible", true);
        verify(standaloneTip.contentItem.text.length > 0);
        verify(standaloneTip.width > 0 && standaloneTip.height > 0);
        standaloneTip.visible = false;
    }

    function test_speedHoverShowsThemedTooltip() {
        AppStyle.isDarkMode = false;
        var speed = findByName(titleBar, "networkDownloadSpeed");
        verify(speed !== null, "speed text must exist");
        verify(speed.visible === true, "speed visible when stats controller present");
        var speedMouse = findByName(titleBar, "speedMouseArea");
        verify(speedMouse !== null, "speed mouse area must exist");

        // 真实悬停进入网速区域。
        hoverItem(speed);
        tryVerify(function () {
            return findTooltipFor(speed) !== null && findTooltipFor(speed).visible === true;
        }, 1500);
        var tip = findTooltipFor(speed);
        verify(tip !== null && tip.visible === true);
        compare(tip.text, qsTr("显示 EasyKiConverter 自身的下载速度。0 B/s 也可能表示正在读取缓存、转换模型或写入文件。"));
        verify(Qt.colorEqual(tip.background.color, AppStyle.colors.surface), "themed surface");
        verify(Qt.colorEqual(tip.contentItem.color, AppStyle.colors.textPrimary), "themed text");
        compare(tip.hoverDelay, 500);

        // 移出后提示隐藏。
        leaveItem(speed);
        tryCompare(tip, "visible", false);
    }

    function test_rapidHoverDoesNotStick() {
        var speed = findByName(titleBar, "networkDownloadSpeed");
        var tip = findTooltipFor(speed);
        verify(tip !== null);
        // 快速进入后立刻离开，不应残留可见提示。
        hoverItem(speed);
        leaveItem(speed);
        wait(200);
        verify(tip.visible === false, "tooltip must not stick after rapid leave");
    }

    function test_zeroSpeedStillShowsExplanation() {
        networkStatsController.networkReceivedBytes = 0;
        wait(50);
        var speed = findByName(titleBar, "networkDownloadSpeed");
        verify(speed.text.indexOf("0 B") >= 0 || speed.text.length > 0, "speed text still present at 0 B/s");
        hoverItem(speed);
        var tip = findTooltipFor(speed);
        tryVerify(function () {
            return tip && tip.visible;
        }, 1500);
        verify(tip.text.indexOf("0 B/s") >= 0);
        leaveItem(speed);
    }

    function test_tooltipDoesNotStealFocus() {
        var speed = findByName(titleBar, "networkDownloadSpeed");
        var tip = findTooltipFor(speed);
        hoverItem(speed);
        tryVerify(function () {
            return tip && tip.visible;
        }, 1500);
        verify(!tip.activeFocus, "tooltip must not take active focus");
        verify(tip.focus === false, "tooltip must not request focus");
        leaveItem(speed);
    }

    function test_tooltipStaysWithinWindow() {
        var speed = findByName(titleBar, "networkDownloadSpeed");
        var tip = findTooltipFor(speed);
        hoverItem(speed);
        tryVerify(function () {
            return tip && tip.visible;
        }, 1500);
        verify(tip.x >= 0, "tooltip must not overflow left edge, x=" + tip.x);
        verify(tip.x + tip.width <= titleBar.width + 2, "tooltip must stay within title bar width, right=" + (tip.x + tip.width) + " barW=" + titleBar.width);
        leaveItem(speed);
    }

    /** 按 objectName 递归查找控件；Popup 类对象挂在 data/resources 而非 children。 */
    function findByName(item, objectName) {
        if (!item)
            return null;
        if (item.objectName === objectName)
            return item;
        var lists = [item.children, item.data, item.resources];
        for (var l = 0; l < lists.length; ++l) {
            var list = lists[l];
            if (!list)
                continue;
            for (var i = 0; i < list.length; ++i) {
                var child = findByName(list[i], objectName);
                if (child)
                    return child;
            }
        }
        return null;
    }

    /** 查找挂在指定控件上的 StyledToolTip。 */
    function findTooltipFor(item) {
        return findByName(item, "styledToolTip");
    }
}
