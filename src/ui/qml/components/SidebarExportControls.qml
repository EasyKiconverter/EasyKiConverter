import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../styles"

Rectangle {
    id: root
    property var exportProgressController
    property var exportSettingsController
    property var exportTargetModel
    property var componentListController
    // 在线元件源是否激活；库输入模式下隐藏 EasyEDA 专属导出操作。
    property bool easyedaSourceActive: true
    readonly property bool isExporting: exportProgressController ? exportProgressController.isExporting : false
    readonly property int failureCount: exportProgressController ? exportProgressController.failureCount : 0
    readonly property bool hasCompletedExport: exportProgressController ? exportProgressController.hasCompletedExport : false
    implicitHeight: controlColumn.implicitHeight + AppStyle.spacing.lg * 2
    color: AppStyle.isDarkMode ? Qt.rgba(30 / 255, 41 / 255, 59 / 255, 0.5) : Qt.rgba(241 / 255, 245 / 255, 249 / 255, 0.5)
    ColumnLayout {
        id: controlColumn
        anchors.fill: parent
        anchors.margins: AppStyle.spacing.lg
        spacing: AppStyle.spacing.md
        RowLayout {
            Layout.fillWidth: true
            spacing: AppStyle.spacing.md
            // 开始导出属 EasyEDA 专属入口；取消不随输入目标隐藏。
            ModernButton {
                Layout.fillWidth: true
                Layout.preferredHeight: 44
                visible: root.easyedaSourceActive
                text: {
                    if (root.isExporting)
                        return qsTranslate("MainWindow", "导出中");
                    if (root.failureCount > 0)
                        return qsTranslate("MainWindow", "重试失败");
                    return qsTranslate("MainWindow", "开始导出");
                }
                backgroundColor: root.failureCount > 0 ? AppStyle.colors.warning : AppStyle.colors.primary
                enabled: {
                    if (root.isExporting)
                        return false;
                    if (!root.componentListController || root.componentListController.componentCount <= 0)
                        return false;
                    if (!root.exportSettingsController)
                        return false;
                    return root.exportSettingsController.exportSymbol || root.exportSettingsController.exportFootprint || root.exportSettingsController.exportModel3D;
                }
                onClicked: {
                    var pc = root.exportProgressController;
                    var sc = root.exportSettingsController;
                    var lc = root.componentListController;
                    if (pc && pc.failureCount > 0) {
                        pc.retryFailedComponents();
                    } else if (pc && sc && lc) {
                        pc.startExportFromSettings(lc.getAllComponentIds(), sc);
                    }
                }

                ToolTip.visible: hovered && !enabled
                ToolTip.text: {
                    if (root.isExporting)
                        return qsTranslate("MainWindow", "正在导出中...");
                    if (!root.componentListController || root.componentListController.componentCount <= 0)
                        return qsTranslate("MainWindow", "请先添加元器件");
                    if (!root.exportSettingsController)
                        return "";
                    if (!root.exportSettingsController.exportSymbol && !root.exportSettingsController.exportFootprint && !root.exportSettingsController.exportModel3D)
                        return qsTranslate("MainWindow", "请至少选择一种导出类型");
                    return "";
                }
                ToolTip.delay: 600
            }

            ModernButton {
                visible: root.isExporting
                Layout.preferredWidth: 80
                Layout.preferredHeight: 44
                iconName: "close"
                backgroundColor: AppStyle.colors.danger
                onClicked: {
                    if (root.exportProgressController)
                        root.exportProgressController.cancelExport();
                }
            }
        }

        ModernButton {
            Layout.fillWidth: true
            Layout.preferredHeight: 36
            visible: root.hasCompletedExport
            text: qsTranslate("MainWindow", "打开导出目录")
            iconName: "folder"
            backgroundColor: AppStyle.colors.textSecondary
            onClicked: {
                if (root.exportProgressController)
                    root.exportProgressController.openLastExportedFolder();
            }
        }
    }
}
