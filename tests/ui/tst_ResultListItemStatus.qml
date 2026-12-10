import QtQuick
import QtTest
import "../../src/ui/qml/components"
import "../../src/ui/qml/styles"

TestCase {
    name: "ResultListItemStatus"

    ResultListItem {
        id: statusBadge
        visible: false
    }

    function test_cached_and_reused_status_colors() {
        compare(statusBadge.badgeColor("cached").toString(), AppStyle.colors.info.toString());
        compare(statusBadge.badgeColor("reused").toString(), AppStyle.colors.info.toString());
        compare(statusBadge.badgeColor("skipped").toString(), AppStyle.colors.textSecondary.toString());
        compare(statusBadge.badgeColor("failed").toString(), AppStyle.colors.danger.toString());
        compare(statusBadge.statusText("cached", false), qsTr("使用缓存导出"));
        compare(statusBadge.statusText("reused", false), qsTr("已保留已有文件"));
    }
}
