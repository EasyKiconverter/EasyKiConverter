import QtQuick
import QtQuick.Controls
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
        width: 320
        height: 240
        visible: false
    }

    WindowPersistenceManager {
        id: persistence
        window: testWindow
        configService: null
    }

    function test_computeKeepsCursorRatio() {
        // 最大化 1600x900，点击标题栏 x=400（比例 0.25），还原尺寸 800x600
        // 光标屏幕坐标 = 0 + 400 = 400（假设最大化 x=0）
        var geom = persistence.computeTitleBarDragRestore(400, 10, 400, 10, 1600, 800, 600);
        compare(geom.width, 800, "应恢复为窗口化宽度");
        compare(geom.height, 600, "应恢复为窗口化高度");
        // 还原后 x + mouseX = 400 => x = 400 - 800 * 0.25 = 200
        compare(geom.x, 200, "应按标题栏相对比例水平定位");
        // y + mouseY = 10 => y = 10 - 10 = 0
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
        // currentWidth=0 时比例回退 0.5
        var geom = persistence.computeTitleBarDragRestore(400, 10, 0, 10, 0, 800, 600);
        compare(geom.x, 0, "currentWidth 为 0 时按中心比例定位");
        compare(geom.y, 0, "竖直方向应贴住光标");
    }
}
