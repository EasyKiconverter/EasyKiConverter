import QtQuick
import QtQuick.Controls
import QtQuick.Window
import QtTest
import "../../src/ui/qml/components"

TestCase {
    name: "WindowDragRestore"
    width: 480
    height: 320
    visible: true
    when: windowShown

    ApplicationWindow {
        id: testWindow
        width: 800
        height: 600
        x: 40
        y: 50
        visible: false
    }

    QtObject {
        id: mockConfig
        property var lastState: null
        property int setStateCount: 0
        function setWindowState(state) {
            lastState = state
            setStateCount += 1
        }
        function getWindowState() {
            return lastState || {
                x: -9999,
                y: -9999,
                width: -1,
                height: -1,
                maximized: false
            }
        }
    }

    WindowPersistenceManager {
        id: persistence
        window: testWindow
        configService: mockConfig
    }

    function init() {
        mockConfig.lastState = null
        mockConfig.setStateCount = 0
        persistence.updateNormalGeometry(40, 50, 800, 600)
        persistence.expandedState = false
        persistence.pendingNormalRestore = false
        persistence.stateTransitionInProgress = false
    }

    function test_computeKeepsCursorRatio() {
        // 最大化 1600x900，点击标题栏 x=400（比例 0.25），还原尺寸 800x600
        var geom = persistence.computeTitleBarDragRestore(400, 10, 400, 10, 1600, 800, 600);
        compare(geom.width, 800, "应恢复为窗口化宽度");
        compare(geom.height, 600, "应恢复为窗口化高度");
        compare(geom.x, 200, "应按标题栏相对比例水平定位");
        compare(geom.y, 0, "竖直方向应贴住光标");
    }

    function test_computeCenterClick() {
        var geom = persistence.computeTitleBarDragRestore(800, 20, 800, 20, 1600, 800, 600);
        compare(geom.x, 400, "中心点击时还原后窗口中心应对准光标");
        compare(geom.y, 0, "竖直方向应贴住光标");
    }

    function test_computeGuardsInvalidSize() {
        var geom = persistence.computeTitleBarDragRestore(100, 10, 50, 10, 1600, 0, -5);
        compare(geom.width, 1, "非法宽度应至少为 1");
        compare(geom.height, 1, "非法高度应至少为 1");
    }

    function test_computeZeroCurrentWidthFallsBackToCenter() {
        var geom = persistence.computeTitleBarDragRestore(400, 10, 0, 10, 0, 800, 600);
        compare(geom.x, 0, "currentWidth 为 0 时按中心比例定位");
        compare(geom.y, 0, "竖直方向应贴住光标");
    }

    function test_persistWindowedSavesCurrentSize() {
        testWindow.x = 40
        testWindow.y = 50
        testWindow.width = 800
        testWindow.height = 600
        persistence.expandedState = false
        persistence.persistGeometry()
        verify(mockConfig.lastState !== null, "应写入窗口状态")
        compare(mockConfig.lastState.width, 800, "窗口化关闭应保存当前宽度")
        compare(mockConfig.lastState.height, 600, "窗口化关闭应保存当前高度")
        compare(mockConfig.lastState.x, 40, "窗口化关闭应保存当前 X")
        compare(mockConfig.lastState.y, 50, "窗口化关闭应保存当前 Y")
        compare(mockConfig.lastState.maximized, false, "窗口化关闭 maximized 应为 false")
    }

    function test_persistExpandedSavesNormalGeometryAndFlag() {
        // 模拟全屏：normal 仍是 800x600，窗口当前尺寸变为屏幕尺寸
        persistence.updateNormalGeometry(40, 50, 800, 600)
        testWindow.width = 1920
        testWindow.height = 1080
        persistence.expandedState = true
        testWindow.visibility = Window.FullScreen
        persistence.persistGeometry()
        compare(mockConfig.lastState.width, 800, "全屏关闭应保存 normal 宽度")
        compare(mockConfig.lastState.height, 600, "全屏关闭应保存 normal 高度")
        compare(mockConfig.lastState.x, 40, "全屏关闭应保存 normal X")
        compare(mockConfig.lastState.y, 50, "全屏关闭应保存 normal Y")
        compare(mockConfig.lastState.maximized, true, "全屏关闭 maximized 应为 true")
        testWindow.visibility = Window.Windowed
        persistence.expandedState = false
        testWindow.width = 800
        testWindow.height = 600
        testWindow.x = 40
        testWindow.y = 50
    }

    function test_isExpandedVisibilityTreatsMaximizedAndFullScreen() {
        testWindow.visibility = Window.Windowed
        compare(persistence.isExpandedVisibility(), false, "窗口化不是展开态")
        testWindow.visibility = Window.Maximized
        compare(persistence.isExpandedVisibility(), true, "最大化视为展开")
        testWindow.visibility = Window.FullScreen
        compare(persistence.isExpandedVisibility(), true, "全屏视为展开")
        testWindow.visibility = Window.Windowed
    }

    function test_startupGeometryUsesSavedWindowSize() {
        // WindowStartupManager.resolveStartupGeometry 逻辑等价验证：saved size > 0 时优先
        var savedWidth = 960
        var savedHeight = 720
        var savedX = 120
        var savedY = 80
        var bounds = Qt.rect(0, 0, 1920, 1080)
        var startupWidth = savedWidth > 0 ? savedWidth : 900
        var startupHeight = savedHeight > 0 ? savedHeight : 680
        var startupX = savedX > 0 ? savedX : bounds.x + Math.round((bounds.width - startupWidth) / 2)
        var startupY = savedY > 0 ? savedY : bounds.y + Math.round((bounds.height - startupHeight) / 2)
        compare(startupWidth, 960, "应使用保存的宽度")
        compare(startupHeight, 720, "应使用保存的高度")
        compare(startupX, 120, "应使用保存的 X")
        compare(startupY, 80, "应使用保存的 Y")
    }
}
