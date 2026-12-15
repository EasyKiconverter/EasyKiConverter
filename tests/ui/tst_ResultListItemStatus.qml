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
        compare(statusBadge.badgeColor("pending").toString(), AppStyle.colors.warning.toString());
        compare(statusBadge.badgeColor("in_progress").toString(), AppStyle.colors.warning.toString());
        compare(statusBadge.badgeColor("prepared").toString(), AppStyle.colors.warning.toString());
        compare(statusBadge.badgeColor("skipped").toString(), AppStyle.colors.warning.toString());
        compare(statusBadge.badgeColor("failed").toString(), AppStyle.colors.danger.toString());
        compare(statusBadge.statusText("cached", false), qsTr("使用缓存导出"));
        compare(statusBadge.statusText("reused", false), qsTr("已保留已有文件"));
        compare(statusBadge.statusText("prepared", false), qsTr("已解析，等待写入库文件"));
        compare(statusBadge.statusText("no_model", false), qsTr("无 3D 模型"));
    }
}
