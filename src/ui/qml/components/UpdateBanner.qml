import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../styles"

Rectangle {
    id: updateBanner
    property var updateChecker
    readonly property bool failed: !!updateChecker && updateChecker.statusText === "failed"
    radius: AppStyle.radius.lg
    color: AppStyle.colors.surface
    border.width: AppStyle.borderWidths.thin
    border.color: AppStyle.colors.border
    visible: updateChecker ? (updateChecker.checking || (updateChecker.hasUpdate && !updateChecker.dismissed) || updateChecker.statusText === "failed") : false
    implicitHeight: visible ? bannerLayout.implicitHeight + AppStyle.spacing.lg * 2 : 0
    Behavior on implicitHeight {
        NumberAnimation {
            duration: 220
            easing.type: Easing.OutCubic
        }
    }

    RowLayout {
        id: bannerLayout
        anchors.fill: parent
        anchors.margins: AppStyle.spacing.lg
        spacing: AppStyle.spacing.lg
        Rectangle {
            Layout.preferredWidth: 4
            Layout.preferredHeight: 42
            radius: width / 2
            color: updateBanner.failed ? AppStyle.colors.danger : AppStyle.colors.primary
        }

        Rectangle {
            Layout.preferredWidth: 36
            Layout.preferredHeight: 36
            radius: width / 2
            color: updateBanner.failed ? Qt.alpha(AppStyle.colors.danger, 0.12) : AppStyle.colors.infoSurface
            Text {
                anchors.centerIn: parent
                text: updateBanner.failed ? "!" : "i"
                color: updateBanner.failed ? AppStyle.colors.danger : AppStyle.colors.primary
                font.pixelSize: AppStyle.fontSizes.lg
                font.bold: true
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 4
            Text {
                text: updateChecker && updateChecker.checking ? qsTranslate("MainWindow", "正在检查更新") : updateBanner.failed ? qsTranslate("MainWindow", "更新检查失败") : qsTranslate("MainWindow", "发现新版本 %1").arg(updateChecker ? updateChecker.latestVersion : "")
                color: AppStyle.colors.textPrimary
                font.pixelSize: AppStyle.fontSizes.md
                font.bold: true
            }

            Text {
                text: updateChecker && updateChecker.checking ? qsTranslate("MainWindow", "正在从 GitHub 获取最新发布信息...") : updateBanner.failed ? (updateChecker.rateLimited ? qsTranslate("MainWindow", "GitHub 暂时限制了更新检查，请稍后重试。") : qsTranslate("MainWindow", "请检查网络连接后重试。")) : updateChecker && updateChecker.releaseName && updateChecker.releaseName.length > 0 ? qsTranslate("MainWindow", "当前版本 %1，最新发布：%2").arg(updateChecker.currentVersion).arg(updateChecker.releaseName) : qsTranslate("MainWindow", "当前版本 %1，可前往 GitHub 查看发布说明。").arg(updateChecker ? updateChecker.currentVersion : "")
                color: AppStyle.colors.textSecondary
                font.pixelSize: AppStyle.fontSizes.sm
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
        }

        RowLayout {
            Layout.alignment: Qt.AlignVCenter
            spacing: AppStyle.spacing.xs
            ModernButton {
                objectName: "updateActionButton"
                text: updateBanner.failed ? qsTranslate("MainWindow", "重试") : (updateChecker && updateChecker.assetUrl ? qsTranslate("MainWindow", "下载更新包") : qsTranslate("MainWindow", "打开 Release 页面"))
                Layout.preferredHeight: 36
                backgroundColor: updateBanner.failed ? AppStyle.colors.infoSurface : AppStyle.colors.primary
                hoverColor: updateBanner.failed ? AppStyle.colors.infoLight : AppStyle.colors.primaryHover
                pressedColor: updateBanner.failed ? AppStyle.colors.infoBorder : AppStyle.colors.primaryPressed
                textColor: updateBanner.failed ? AppStyle.colors.textPrimary : "white"
                onClicked: {
                    if (updateBanner.failed) {
                        updateChecker.checkForUpdates();
                    } else if (updateChecker) {
                        Qt.openUrlExternally(updateChecker.assetUrl || updateChecker.releaseUrl);
                    }
                }
            }

            Button {
                objectName: "remindLaterButton"
                text: qsTranslate("MainWindow", "稍后提醒")
                visible: updateChecker && updateChecker.hasUpdate
                padding: AppStyle.spacing.sm
                contentItem: Text {
                    text: parent.text
                    color: AppStyle.colors.textSecondary
                    font.pixelSize: AppStyle.fontSizes.xs
                    verticalAlignment: Text.AlignVCenter
                    horizontalAlignment: Text.AlignHCenter
                }
                background: Rectangle {
                    color: parent.hovered ? AppStyle.colors.background : "transparent"
                    border.color: parent.hovered ? AppStyle.colors.borderHover : "transparent"
                    border.width: AppStyle.borderWidths.thin
                    radius: AppStyle.radius.sm
                }
                onClicked: {
                    if (updateChecker)
                        updateChecker.dismissUpdate();
                }
            }

            Button {
                objectName: "ignoreVersionButton"
                text: qsTranslate("MainWindow", "忽略此版本")
                visible: updateChecker && updateChecker.hasUpdate
                padding: AppStyle.spacing.sm
                contentItem: Text {
                    text: parent.text
                    color: AppStyle.colors.textSecondary
                    font.pixelSize: AppStyle.fontSizes.xs
                    verticalAlignment: Text.AlignVCenter
                    horizontalAlignment: Text.AlignHCenter
                }
                background: Rectangle {
                    color: parent.hovered ? AppStyle.colors.background : "transparent"
                    border.color: parent.hovered ? AppStyle.colors.borderHover : "transparent"
                    border.width: AppStyle.borderWidths.thin
                    radius: AppStyle.radius.sm
                }
                onClicked: {
                    if (updateChecker)
                        updateChecker.ignoreUpdate();
                }
            }
        }
    }
}
