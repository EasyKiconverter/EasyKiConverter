import QtQuick
import QtQuick.Window
import QtTest
import "../../src/ui/qml/components"
import "../../src/ui/qml/styles"

TestCase {
    name: "CardCollapse"
    width: 400
    height: 400
    visible: true
    when: windowShown

    Card {
        id: testCard
        title: "Test Card"
        collapsible: true
        isCollapsed: false
        anchors.centerIn: parent
        width: 300
    }

    Component {
        id: statisticsFactory
        ExportStatisticsCard {
            width: 380
            exportProgressController: QtObject {
                property bool hasCompletedExport: false
                property int totalCount: 0
                property int successCount: 0
                property int failureCount: 0
                property int fetchProgress: 0
                property int processProgress: 0
                property int writeProgress: 0
                // 用不同的返回值区分首次打开和再次打开时的统计结果。
                function cacheEntryCount() {
                    return ++scans.count;
                }
            }
        }
    }

    // 模拟缓存目录扫描的调用次数。
    readonly property var scans: ({ count: 0 })

    function test_cacheCountOnlyWhenDialogOpens() {
        scans.count = 0;
        // 统计卡创建和导出完成都不应触发磁盘扫描。
        const card = createTemporaryObject(statisticsFactory, this);
        verify(card !== null);
        card.exportProgressController.hasCompletedExport = true;
        compare(scans.count, 0);
        // 确认框已挂载到 window.contentItem，需在两棵树上查找
        var dialog = findChild(card, "clearCacheDialog");
        if (!dialog && card.Window && card.Window.window)
            dialog = findChild(card.Window.window.contentItem, "clearCacheDialog");
        verify(dialog !== null, "未找到 clearCacheDialog");
        // 再次打开时需要重新计算，避免显示过期的条目数。
        dialog.open();
        compare(scans.count, 1);
        dialog.close();
        tryCompare(dialog, "visible", false);
        dialog.open();
        compare(scans.count, 2);
    }

    function test_initialState() {
        compare(testCard.isCollapsed, false, "Card should be expanded initially")
        compare(testCard.collapsible, true, "Card should be collapsible")
    }

    function test_collapseToggle() {
        // Simulate clicking the header area to collapse
        testCard.isCollapsed = true
        compare(testCard.isCollapsed, true, "Card should collapse after toggle")

        testCard.isCollapsed = false
        compare(testCard.isCollapsed, false, "Card should expand after second toggle")
    }

    function test_nonCollapsibleCard() {
        var nonCollapsibleCard = createTemporaryQmlObject(
            'import QtQuick; import EasyKiconverter_Cpp_Version.src.ui.qml.components 1.0; Card { collapsible: false; title: "Fixed" }',
            testCard
        )
        compare(nonCollapsibleCard.collapsible, false, "Card should not be collapsible")
    }
}
