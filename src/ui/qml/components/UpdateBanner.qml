import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../styles"

/** 结果、后台操作与检查共用一个横幅，避免同时弹出多个提示。 */
Rectangle {
    id: updateBanner
    property var updateChecker
    signal openCenter
    readonly property var session: updateChecker && updateChecker.session ? updateChecker.session : null
    readonly property var transfer: updateChecker && updateChecker.download ? updateChecker.download : null
    readonly property string result: session && session.result ? session.result : ""
    readonly property bool job: !!session && (session.waiting || session.locked)
    readonly property bool showTransfer: !!transfer && ["downloading", "paused", "verifying", "invalidated", "complete", "network", "storage", "invalid"].includes(transfer.state)
    readonly property bool preparationFailed: !!session && session.state === "Failed" && session.reason !== "Network"
    readonly property bool showCenter: !!result || job || showTransfer || preparationFailed
    readonly property bool failed: !showCenter && !!updateChecker && updateChecker.statusText === "failed"
    readonly property bool notify: !showCenter && !!updateChecker && updateChecker.hasUpdate && !updateChecker.dismissed && !updateChecker.checking
    readonly property bool problem: failed || ["failed", "recoveryRequired", "rolledBack"].includes(result) || (!result && (preparationFailed || (showTransfer && ["invalid", "invalidated", "network", "storage"].includes(transfer.state))))
    readonly property color accent: problem ? AppStyle.colors.danger : result === "completed" ? AppStyle.colors.success : AppStyle.colors.primary
    radius: AppStyle.radius.lg
    color: AppStyle.colors.surface
    border.width: AppStyle.borderWidths.thin
    border.color: AppStyle.colors.border
    visible: !!updateChecker && (showCenter || updateChecker.checking || notify || failed)
    implicitHeight: visible ? bannerLayout.implicitHeight + AppStyle.spacing.lg * 2 : 0
    Behavior on implicitHeight {
        NumberAnimation {
            duration: 220
            easing.type: Easing.OutCubic
        }
    }

    function summary() {
        if (result) {
            switch (result) {
            case "completed":
                return qsTranslate("MainWindow", "更新成功，当前版本 %1。").arg(updateChecker.currentVersion);
            case "rolledBack":
                return qsTranslate("MainWindow", "新版本启动失败，已恢复原版本。");
            case "cancelled":
                return qsTranslate("MainWindow", "安装已取消，保留已下载的文件。");
            case "preparing":
            case "installing":
            case "restarting":
                return qsTranslate("MainWindow", "正在确认更新结果。");
            default:
                return qsTranslate("MainWindow", "升级未完成，需要修复。");
            }
        }
        if (job)
            return (session.waiting ? qsTranslate("MainWindow", "已预约安装 %1") : qsTranslate("MainWindow", "正在准备安装 %1")).arg(session.pendingVersion);
        if (preparationFailed)
            return qsTranslate("MainWindow", "安装未完成");
        if (showTransfer) {
            switch (transfer.state) {
            case "paused":
                return qsTranslate("MainWindow", "下载已暂停。");
            case "downloading":
                return qsTranslate("MainWindow", "正在下载 %1").arg(transfer.version);
            case "verifying":
                return qsTranslate("MainWindow", "正在校验文件大小和 SHA-256…");
            case "complete":
                return qsTranslate("MainWindow", "已下载 %1").arg(transfer.version);
            case "invalidated":
                return qsTranslate("MainWindow", "安装包已失效，请刷新后重新下载。");
            default:
                return qsTranslate("MainWindow", "下载未完成");
            }
        }
        if (updateChecker && updateChecker.checking)
            return qsTranslate("MainWindow", "正在检查更新");
        return failed ? qsTranslate("MainWindow", "更新检查失败") : qsTranslate("MainWindow", "发现新版本 %1").arg(updateChecker ? updateChecker.latestVersion : "");
    }

    component Link: ModernButton {
        Layout.preferredHeight: 36
        implicitWidth: contentItem.implicitWidth + AppStyle.spacing.md
        backgroundColor: "transparent"
        hoverColor: AppStyle.colors.background
        pressedColor: AppStyle.colors.infoSurface
        textColor: AppStyle.colors.textSecondary
        font.pixelSize: AppStyle.fontSizes.xs
    }

    GridLayout {
        id: bannerLayout
        anchors.fill: parent
        anchors.margins: AppStyle.spacing.lg
        columns: width < 600 ? 1 : 2
        columnSpacing: AppStyle.spacing.lg
        rowSpacing: AppStyle.spacing.sm
        RowLayout {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            spacing: AppStyle.spacing.md
            Rectangle {
                Layout.preferredWidth: 4
                Layout.fillHeight: true
                Layout.minimumHeight: 36
                radius: width / 2
                color: updateBanner.accent
            }
            ColumnLayout {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                spacing: AppStyle.spacing.xs
                Text {
                    objectName: "updateBannerTitle"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    text: updateBanner.summary()
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    color: AppStyle.colors.textPrimary
                    font.pixelSize: AppStyle.fontSizes.md
                    font.bold: true
                }
                Text {
                    visible: !updateBanner.showCenter || updateBanner.problem
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    textFormat: Text.PlainText
                    text: {
                        if (updateBanner.showCenter)
                            return qsTranslate("MainWindow", "请在更新中心查看详情。");
                        if (updateChecker && updateChecker.checking)
                            return qsTranslate("MainWindow", "正在从 GitHub 获取最新发布信息...");
                        if (updateBanner.failed)
                            return updateChecker.rateLimited ? qsTranslate("MainWindow", "GitHub 暂时限制了更新检查，请稍后重试。") : qsTranslate("MainWindow", "请检查网络连接后重试。");
                        if (updateChecker && updateChecker.releaseName)
                            return qsTranslate("MainWindow", "当前版本 %1，最新发布：%2").arg(updateChecker.currentVersion).arg(updateChecker.releaseName);
                        return qsTranslate("MainWindow", "当前版本 %1，可前往 GitHub 查看发布说明。").arg(updateChecker ? updateChecker.currentVersion : "");
                    }
                    color: AppStyle.colors.textSecondary
                    font.pixelSize: AppStyle.fontSizes.sm
                    wrapMode: Text.Wrap
                }
            }
        }

        GridLayout {
            Layout.alignment: Qt.AlignVCenter | Qt.AlignLeft
            columns: bannerLayout.width < 368 ? 1 : 3
            rowSpacing: AppStyle.spacing.xs
            columnSpacing: AppStyle.spacing.xs
            ModernButton {
                objectName: "updateActionButton"
                text: {
                    if (updateBanner.failed)
                        return qsTranslate("MainWindow", "重试");
                    if (updateBanner.session)
                        return qsTranslate("MainWindow", "更新中心");
                    return updateChecker && updateChecker.assetUrl ? qsTranslate("MainWindow", "下载更新包") : qsTranslate("MainWindow", "打开 Release 页面");
                }
                Layout.preferredHeight: 36
                implicitWidth: contentItem.implicitWidth + AppStyle.spacing.xxl
                backgroundColor: updateBanner.failed ? AppStyle.colors.infoSurface : AppStyle.colors.primary
                hoverColor: updateBanner.failed ? AppStyle.colors.infoLight : AppStyle.colors.primaryHover
                pressedColor: updateBanner.failed ? AppStyle.colors.infoBorder : AppStyle.colors.primaryPressed
                textColor: updateBanner.failed ? AppStyle.colors.textPrimary : "white"
                onClicked: {
                    if (updateBanner.failed)
                        updateChecker.checkForUpdates();
                    else
                        updateBanner.openCenter();
                }
            }
            Link {
                objectName: "remindLaterButton"
                text: qsTranslate("MainWindow", "稍后提醒")
                visible: updateBanner.notify
                onClicked: updateChecker.dismissUpdate()
            }
            Link {
                objectName: "ignoreVersionButton"
                text: qsTranslate("MainWindow", "忽略此版本")
                visible: updateBanner.notify
                onClicked: updateChecker.ignoreUpdate()
            }
            Link {
                objectName: "dismissUpdateResult"
                visible: !!updateBanner.result
                text: qsTranslate("MainWindow", "知道了")
                onClicked: updateBanner.session.acknowledge()
            }
        }
    }
}
