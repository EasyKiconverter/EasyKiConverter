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
        standaloneTip.text = "显示 EasyKiConverter 自身的下载速度。0 B/s 也可能表示正在读取缓存、转换模型或写入文件。";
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
        y: 0
        width: 860
        height: 40
        appVersion: "3.1.16"
        networkStatsController: networkStatsController
    }

    // 窄窗口 + 长 Nightly 版本号，用于边界校验；与 titleBar 错开避免事件互相拦截。
    TitleBar {
        id: narrowTitleBar
        y: 60
        width: 320
        height: 40
        appVersion: "3.1.16-dev.20261229.1801+git.bcebc3c647ad"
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
        // 各用例自备文案，避免英文用例残留污染中文换行断言。
        standaloneTip.text = "显示 EasyKiConverter 自身的下载速度。0 B/s 也可能表示正在读取缓存、转换模型或写入文件。";
        standaloneTip.visible = true;
        tryCompare(standaloneTip, "visible", true);
        verify(standaloneTip.contentItem.wrapMode === Text.WordWrap);
        verify(standaloneTip.contentItem.width <= standaloneTip.maxTextWidth + 1, "text width must stay within maxTextWidth, actual=" + standaloneTip.contentItem.width);
        verify(standaloneTip.width <= standaloneTip.maxTextWidth + 80, "tooltip chrome width must stay bounded, actual=" + standaloneTip.width);
        verify(standaloneTip.contentItem.implicitHeight > AppStyle.fontSizes.xs * 2, "long Chinese text should occupy multiple lines");
        verify(standaloneTip.contentItem.truncated === false, "Chinese long text must not be elided");
        standaloneTip.visible = false;
    }

    function test_englishTextDisplays() {
        // 各用例自备文案，避免污染后续用例。
        standaloneTip.text = "Shows EasyKiConverter download speed. 0 B/s may also mean cache reads, model conversion, or file writes.";
        standaloneTip.visible = true;
        tryCompare(standaloneTip, "visible", true);
        verify(standaloneTip.contentItem.text.length > 0);
        verify(standaloneTip.width > 0 && standaloneTip.height > 0);
        verify(standaloneTip.contentItem.truncated === false, "English long text must not be elided");
        verify(standaloneTip.contentItem.height >= standaloneTip.contentItem.paintedHeight - 1, "tooltip must fit all rendered lines");
        standaloneTip.visible = false;
    }

    function test_speedHoverShowsThemedTooltip() {
        AppStyle.isDarkMode = false;
        var speed = findByName(titleBar, "networkDownloadSpeed");
        verify(speed !== null, "speed text must exist");
        verify(speed.visible === true, "speed visible when stats controller present");
        var speedMouse = findByName(titleBar, "speedMouseArea");
        verify(speedMouse !== null, "speed mouse area must exist");
        var tip = findTooltipFor(speed);
        verify(tip !== null, "themed tooltip attached");
        var showCount = 0;
        var onVisibleChanged = function () {
            if (tip.visible)
                showCount += 1;
        };
        tip.visibleChanged.connect(onVisibleChanged);

        // 真实悬停进入网速区域，记录从移入到可见的实际耗时。
        var startedAt = Date.now();
        hoverItem(speed);
        tryVerify(function () {
            return tip.visible === true;
        }, 2000);
        var elapsed = Date.now() - startedAt;
        console.log("speed-tooltip show elapsed=" + elapsed + "ms showCount=" + showCount);
        verify(tip.visible === true);
        // 只允许一层 500ms 延迟；若叠加成 1000ms 会在此失败。
        verify(elapsed >= 350, "tooltip must honor hover delay, elapsed=" + elapsed);
        verify(elapsed < 900, "tooltip must not double-wait hover delay, elapsed=" + elapsed);
        compare(tip.text, qsTr("显示 EasyKiConverter 自身的下载速度。0 B/s 也可能表示正在读取缓存、转换模型或写入文件。"));
        verify(Qt.colorEqual(tip.background.color, AppStyle.colors.surface), "themed surface");
        verify(Qt.colorEqual(tip.contentItem.color, AppStyle.colors.textPrimary), "themed text");
        compare(tip.hoverDelay, 500);
        compare(showCount, 1, "tooltip shown exactly once per hover");

        // 移出后提示隐藏。
        leaveItem(speed);
        tryCompare(tip, "visible", false);
        tip.visibleChanged.disconnect(onVisibleChanged);
    }

    function test_rapidHoverDoesNotStick() {
        var speed = findByName(titleBar, "networkDownloadSpeed");
        var tip = findTooltipFor(speed);
        verify(tip !== null);
        // 快速进入后立刻离开：观察时间必须超过原定显示延迟，全程不得出现提示。
        hoverItem(speed);
        leaveItem(speed);
        var sawVisible = false;
        var deadline = Date.now() + tip.hoverDelay + 300;
        while (Date.now() < deadline) {
            if (tip.visible) {
                sawVisible = true;
                break;
            }
            wait(20);
        }
        verify(!sawVisible, "rapid leave must cancel pending tooltip, sawVisible=" + sawVisible);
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

    function test_longVersionYieldsToSpeedAndWindowControls() {
        var version = findByName(narrowTitleBar, "titleVersion");
        var speed = findByName(narrowTitleBar, "networkDownloadSpeed");
        var controls = findByName(narrowTitleBar, "titleWindowControls");
        var originalWidth = narrowTitleBar.width;
        var originalVersion = narrowTitleBar.appVersion;
        try {
            narrowTitleBar.width = 740;
            narrowTitleBar.appVersion = originalVersion + "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
            tryCompare(version, "truncated", true);
            tryVerify(function () {
                return version.x + version.width <= speed.x && speed.x + speed.width <= controls.x && controls.x + controls.width <= narrowTitleBar.width;
            });
            verify(version.text.indexOf(narrowTitleBar.appVersion) >= 0);
        } finally {
            narrowTitleBar.appVersion = originalVersion;
            narrowTitleBar.width = originalWidth;
        }
    }

    function test_tooltipStaysWithinWindow() {
        // 真实窗口与标题栏同时缩到项目最小宽度 740，贴近右缘时检查 Qt 是否回收提示框。
        var previousWindowWidth = testCase.width;
        var previousBarWidth = narrowTitleBar.width;
        testCase.width = 740;
        narrowTitleBar.width = 740;
        tryCompare(narrowTitleBar, "width", 740);
        var speed = findByName(narrowTitleBar, "networkDownloadSpeed");
        verify(speed !== null, "narrow speed text must exist");
        // 标题栏宽度会同步改变，内部 RowLayout 的位置要等下一轮布局。
        tryVerify(function () {
            return speed.mapToItem(testCase, speed.width, 0).x <= testCase.width;
        }, 2000, "speed text must fit after resizing");
        // 网速文字必须仍落在可见窗口内，才有边界回收意义。
        var speedLeft = speed.mapToItem(testCase, 0, 0).x;
        var speedRight = speed.mapToItem(testCase, speed.width, 0).x;
        verify(speedLeft >= 0 && speedRight <= testCase.width, "speed text must stay inside window, left=" + speedLeft + " right=" + speedRight);
        var tip = findTooltipFor(speed);
        verify(tip !== null);
        hoverItem(speed);
        tryVerify(function () {
            return tip && tip.visible;
        }, 2000);
        // Popup 不是 Item，用 contentItem 映射到窗口坐标。
        var topLeft = tip.contentItem.mapToItem(testCase, -tip.leftPadding, -tip.topPadding);
        var bottomRight = tip.contentItem.mapToItem(testCase, tip.width - tip.leftPadding, tip.height - tip.topPadding);
        var left = Math.min(topLeft.x, bottomRight.x);
        var right = Math.max(topLeft.x, bottomRight.x);
        var top = Math.min(topLeft.y, bottomRight.y);
        var bottom = Math.max(topLeft.y, bottomRight.y);
        console.log("tooltip bounds left=" + left + " right=" + right + " top=" + top + " bottom=" + bottom + " window=" + testCase.width + "x" + testCase.height + " truncated=" + tip.contentItem.truncated);
        verify(left >= -2, "tooltip must not overflow window left edge, left=" + left);
        verify(right <= testCase.width + 2, "tooltip must not overflow window right edge, right=" + right + " windowW=" + testCase.width);
        verify(top >= -2, "tooltip must not overflow window top edge, top=" + top);
        verify(bottom <= testCase.height + 2, "tooltip must not overflow window bottom edge, bottom=" + bottom);
        verify(tip.contentItem.width <= tip.maxTextWidth + 1, "text width must wrap within max width");
        verify(tip.contentItem.truncated === false, "tooltip text must not be elided at window edge");
        leaveItem(speed);
        testCase.width = previousWindowWidth;
        narrowTitleBar.width = previousBarWidth;
    }

    function test_tooltipClampsToRightEdge() {
        // 将 tipHost 贴到窗口右侧，使默认居中位置越界，验证提示被回收进窗口。
        var previousHostX = tipHost.x;
        var previousHostY = tipHost.y;
        tipHost.x = Math.max(0, testCase.width - tipHost.width);
        tipHost.y = 200;
        standaloneTip.hovered = true;
        standaloneTip.visible = true;
        tryCompare(standaloneTip, "visible", true);
        var topLeft = standaloneTip.contentItem.mapToItem(testCase, -standaloneTip.leftPadding, -standaloneTip.topPadding);
        var bottomRight = standaloneTip.contentItem.mapToItem(testCase, standaloneTip.width - standaloneTip.leftPadding, standaloneTip.height - standaloneTip.topPadding);
        var left = Math.min(topLeft.x, bottomRight.x);
        var right = Math.max(topLeft.x, bottomRight.x);
        var defaultAbsoluteX = tipHost.x + standaloneTip.resolvedX;
        console.log("right-edge tipHost.x=" + tipHost.x + " defaultX=" + defaultAbsoluteX + " actualLeft=" + left + " actualRight=" + right + " windowW=" + testCase.width);
        verify(defaultAbsoluteX + standaloneTip.width > testCase.width || right <= testCase.width + 2, "fixture should stress right edge or already fit");
        verify(right <= testCase.width + 2, "tooltip must be clamped inside window right edge, right=" + right);
        verify(left >= -2, "tooltip must stay inside window left edge, left=" + left);
        standaloneTip.visible = false;
        standaloneTip.hovered = false;
        tipHost.x = previousHostX;
        tipHost.y = previousHostY;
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
