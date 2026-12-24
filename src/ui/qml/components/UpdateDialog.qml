import QtQuick
import QtQuick.Layouts
import "../styles"

/**
 * @brief 使用项目统一滑块对话框样式显示版本信息和更新操作。
 *
 * 版本号位于标题栏，因此更新相关操作集中在此对话框中，侧边栏只保留导出设置。
 */
SliderDialogBase {
    id: root
    hasOverlay: true
    title: qsTranslate("MainWindow", "版本更新")
    message: updateChecker ? qsTranslate("MainWindow", "当前版本 %1").arg(updateChecker.currentVersion) : ""
    property var updateChecker
    // 历史查询独立于自动检查，只有用户主动展开才联网。
    readonly property string historyStatus: updateChecker && updateChecker.historyStatus ? updateChecker.historyStatus : "idle"
    readonly property var versions: updateChecker && updateChecker.recentVersions ? updateChecker.recentVersions : []
    // 下载由服务持有，关闭对话框不会销毁任务。
    readonly property var transfer: updateChecker && updateChecker.download ? updateChecker.download : null
    readonly property bool downloading: transfer !== null && transfer.state === "downloading"
    // 确认只绑定当前下载，关闭窗口、刷新或切换版本都会撤销。
    property bool confirmingInstall: false
    property string installError: ""
    property string installTarget: ""
    function resetInstall() {
        confirmingInstall = false;
        installError = "";
    }
    onInstallTargetChanged: resetInstall()
    onVisibleChanged: resetInstall()
    buttonSpecs: [
        {
            text: updateChecker && updateChecker.statusText === "failed" ? qsTranslate("MainWindow", "重试") : qsTranslate("MainWindow", "检查更新"),
            color: updateChecker && updateChecker.statusText === "failed" ? AppStyle.colors.warning : AppStyle.colors.primary,
            objectName: "dialogUpdateActionButton",
            action: function () {
                if (updateChecker)
                    updateChecker.checkForUpdates();
            }
        },
        {
            isSeparator: true,
            visible: updateChecker && updateChecker.hasUpdate
        },
        {
            text: qsTranslate("MainWindow", "打开 Release 页面"),
            color: AppStyle.colors.textSecondary,
            objectName: "dialogViewReleaseButton",
            visible: updateChecker && updateChecker.hasUpdate,
            action: function () {
                if (updateChecker) {
                    Qt.openUrlExternally(updateChecker.releaseUrl);
                    root.close();
                }
            }
        },
        {
            isSeparator: true,
            visible: updateChecker && updateChecker.statusText === "failed"
        },
        {
            text: qsTranslate("MainWindow", "打开 Release 页面"),
            color: AppStyle.colors.textSecondary,
            objectName: "dialogOpenLatestReleaseButton",
            visible: updateChecker && updateChecker.statusText === "failed",
            action: function () {
                if (updateChecker) {
                    var url = updateChecker.releaseUrl && updateChecker.releaseUrl.length > 0 ? updateChecker.releaseUrl : updateChecker.latestReleasePageUrl;
                    Qt.openUrlExternally(url);
                    root.close();
                }
            }
        },
        {
            isSeparator: true,
            visible: updateChecker && updateChecker.hasUpdate
        },
        {
            text: qsTranslate("ExitDialog", "取消"),
            color: AppStyle.colors.textSecondary,
            objectName: "closeUpdateDialogButton",
            action: function () {
                root.closeWithAnimation();
            }
        }
    ]
    mainContentSource: ColumnLayout {
        Binding {
            target: root
            property: "installTarget"
            value: root.transfer && root.transfer.state === "complete" && root.transfer.installerReady && versionPicker.selected && versionPicker.selected.version === root.transfer.version ? root.transfer.version : ""
        }
        spacing: AppStyle.spacing.md
        Text {
            Layout.fillWidth: true
            text: {
                if (!root.updateChecker)
                    return "";
                if (root.updateChecker.statusText === "checking")
                    return qsTranslate("MainWindow", "正在检查更新");
                if (root.updateChecker.statusText === "failed")
                    return qsTranslate("MainWindow", "更新检查失败");
                if (root.updateChecker.statusText === "up_to_date")
                    return qsTranslate("MainWindow", "已是最新版本");
                if (root.updateChecker.statusText === "ignored")
                    return qsTranslate("MainWindow", "已忽略当前版本");
                if (root.updateChecker.statusText === "update_available")
                    return qsTranslate("MainWindow", "发现新版本 %1").arg(root.updateChecker.latestVersion);
                return qsTranslate("MainWindow", "尚未检查");
            }
            color: root.updateChecker && root.updateChecker.statusText === "failed" ? AppStyle.colors.danger : AppStyle.colors.textPrimary
            font.pixelSize: AppStyle.fontSizes.md
            font.bold: true
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
        }

        Text {
            Layout.fillWidth: true
            visible: !!root.updateChecker && root.updateChecker.statusText === "failed"
            text: root.updateChecker && root.updateChecker.rateLimited ? qsTranslate("MainWindow", "GitHub 暂时限制了更新检查，请稍后重试。") : qsTranslate("MainWindow", "请检查网络连接后重试。")
            color: AppStyle.colors.textSecondary
            font.pixelSize: AppStyle.fontSizes.sm
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: AppStyle.spacing.sm
            ModernButton {
                objectName: "historyLoadButton"
                Layout.preferredHeight: 40
                implicitWidth: contentItem.implicitWidth + AppStyle.spacing.lg * 2
                font.pixelSize: AppStyle.fontSizes.sm
                backgroundColor: AppStyle.colors.infoSurface
                hoverColor: AppStyle.colors.infoLight
                pressedColor: AppStyle.colors.infoBorder
                disabledColor: AppStyle.colors.background
                textColor: enabled ? AppStyle.colors.textPrimary : AppStyle.colors.textSecondary
                Layout.fillWidth: !versionPicker.visible
                enabled: !!root.updateChecker && !root.downloading && root.historyStatus !== "loading"
                text: {
                    if (root.historyStatus === "loading")
                        return qsTranslate("MainWindow", "正在加载版本…");
                    if (root.historyStatus === "failed")
                        return qsTranslate("MainWindow", "重新加载版本列表");
                    if (root.historyStatus === "empty")
                        return qsTranslate("MainWindow", "暂无正式版，刷新");
                    return versionPicker.visible ? qsTranslate("MainWindow", "刷新") : qsTranslate("MainWindow", "最近的正式版本");
                }
                onClicked: root.updateChecker.loadRecentVersions()
            }
            StyledComboBox {
                id: versionPicker
                objectName: "versionPicker"
                Layout.fillWidth: true
                Layout.minimumWidth: 90
                Layout.preferredHeight: 40
                visible: root.versions.length > 0
                enabled: !root.downloading
                model: root.versions
                textRole: "version"
                // 只允许用户点击操作按钮后打开所选版本，切换选项本身不下载。
                readonly property var selected: currentIndex >= 0 && currentIndex < root.versions.length ? root.versions[currentIndex] : null
            }
            ModernButton {
                objectName: "selectedVersionButton"
                Layout.preferredHeight: 40
                implicitWidth: contentItem.implicitWidth + AppStyle.spacing.md * 2
                font.pixelSize: AppStyle.fontSizes.sm
                backgroundColor: root.downloading ? AppStyle.colors.danger : AppStyle.colors.primary
                hoverColor: root.downloading ? AppStyle.colors.dangerDark : AppStyle.colors.primaryHover
                pressedColor: root.downloading ? AppStyle.colors.dangerDark : AppStyle.colors.primaryPressed
                visible: versionPicker.visible
                enabled: !!versionPicker.selected
                // 完成后仅打开文件夹，不直接执行下载的文件。
                readonly property bool sameTarget: !!versionPicker.selected && !!root.transfer && root.transfer.version === versionPicker.selected.version
                text: {
                    if (root.downloading)
                        return qsTranslate("MainWindow", "取消下载");
                    if (sameTarget && root.transfer.state === "complete")
                        return qsTranslate("MainWindow", "打开文件夹");
                    if (!versionPicker.selected || !versionPicker.selected.assetUrl)
                        return qsTranslate("MainWindow", "发布页");
                    if (!(versionPicker.selected.size > 0) || !root.transfer)
                        return qsTranslate("MainWindow", "浏览器下载");
                    if (versionPicker.selected.older)
                        return qsTranslate("MainWindow", "下载旧版");
                    if (versionPicker.selected.current)
                        return qsTranslate("MainWindow", "下载重装包");
                    return qsTranslate("MainWindow", "下载更新包");
                }
                onClicked: {
                    if (root.downloading)
                        root.transfer.cancel();
                    else if (sameTarget && root.transfer.state === "complete")
                        Qt.openUrlExternally(root.transfer.folder);
                    else if (versionPicker.selected.size > 0 && root.transfer)
                        root.updateChecker.downloadVersion(versionPicker.selected.version);
                    else
                        Qt.openUrlExternally(versionPicker.selected.assetUrl || versionPicker.selected.releaseUrl);
                }
            }
        }
        Text {
            objectName: "versionPackageDetails"
            Layout.fillWidth: true
            visible: text.length > 0 && !root.downloading
            textFormat: Text.PlainText
            wrapMode: Text.WrapAnywhere
            horizontalAlignment: Text.AlignHCenter
            color: AppStyle.colors.textSecondary
            font.pixelSize: AppStyle.fontSizes.sm
            text: {
                const item = versionPicker.selected;
                if (!item)
                    return "";
                const size = item.size > 0 ? (item.size / 1048576).toFixed(1) + " MiB" : "";
                return [item.published, item.fileName, size].filter(value => !!value).join(" · ");
            }
        }
        Rectangle {
            id: progressTrack
            Layout.preferredHeight: AppStyle.spacing.sm
            radius: height / 2
            color: AppStyle.colors.border
            Accessible.role: Accessible.ProgressBar
            Accessible.name: Math.round(value * 100) + "%"
            Rectangle {
                height: parent.height
                width: parent.width * progressTrack.value
                radius: parent.radius
                color: AppStyle.colors.primary
            }
            objectName: "downloadProgress"
            Layout.fillWidth: true
            visible: root.downloading
            readonly property real value: root.downloading && root.transfer.total > 0 ? root.transfer.received / root.transfer.total : 0
        }
        RowLayout {
            Layout.fillWidth: true
            visible: root.installTarget.length > 0
            spacing: AppStyle.spacing.sm
            ModernButton {
                objectName: "confirmInstallButton"
                Layout.fillWidth: true
                Layout.preferredHeight: 40
                visible: root.confirmingInstall
                backgroundColor: AppStyle.colors.warning
                text: qsTranslate("MainWindow", "确认退出并安装")
                onClicked: {
                    if (!root.confirmingInstall || !root.installTarget)
                        return;
                    root.confirmingInstall = false;
                    root.installError = root.updateChecker.installVersion(root.installTarget);
                }
            }
            ModernButton {
                objectName: "installVersionButton"
                Layout.fillWidth: true
                Layout.preferredHeight: 40
                text: root.confirmingInstall ? qsTranslate("ExitDialog", "取消") : qsTranslate("MainWindow", "安装并重启");
                onClicked: {
                    root.installError = "";
                    root.confirmingInstall = !root.confirmingInstall;
                }
            }
        }
        Text {
            objectName: "versionActionHint"
            Layout.fillWidth: true
            visible: !!versionPicker.selected
            wrapMode: Text.WordWrap
            horizontalAlignment: Text.AlignHCenter
            font.pixelSize: AppStyle.fontSizes.sm
            color: {
                if (versionPicker.selected && root.transfer && root.transfer.version === versionPicker.selected.version) {
                    if (["invalid", "network", "storage"].includes(root.transfer.state))
                        return AppStyle.colors.danger;
                    if (root.transfer.state === "complete")
                        return AppStyle.colors.success;
                }
                return versionPicker.selected && versionPicker.selected.older ? (AppStyle.isDarkMode ? AppStyle.colors.warning : AppStyle.colors.warningDark) : AppStyle.colors.textSecondary;
            }
            text: {
                if (!versionPicker.selected)
                    return "";
                if (root.transfer && root.transfer.version === versionPicker.selected.version) {
                    switch (root.transfer.state) {
                    case "downloading":
                        return qsTranslate("MainWindow", "正在下载 %1 / %2 MiB").arg((root.transfer.received / 1048576).toFixed(1)).arg((root.transfer.total / 1048576).toFixed(1));
                    case "complete":
                        if (root.installError === "busy")
                            return qsTranslate("MainWindow", "请等待验证或导出任务结束后再安装。");
                        if (root.installError)
                            return qsTranslate("MainWindow", "无法启动安装，请重新下载或打开文件夹手动安装。");
                        if (root.confirmingInstall)
                            return qsTranslate("MainWindow", "将退出并安装 %1，成功后自动重启应用。请保存工作、备份配置并核对系统授权提示中的发布者。").arg(root.installTarget);
                        return qsTranslate("MainWindow", "文件大小和 SHA-256 校验通过。请自行确认发布者后安装。");
                    case "invalid":
                        return qsTranslate("MainWindow", "下载来源或文件校验异常，已丢弃文件。");
                    case "network":
                        return qsTranslate("MainWindow", "下载中断，请检查网络后重试。");
                    case "storage":
                        return qsTranslate("MainWindow", "无法保存，请检查下载目录和可用空间。");
                    case "cancelled":
                        return qsTranslate("MainWindow", "下载已取消，可重新下载。");
                    }
                }
                const warning = versionPicker.selected.older ? qsTranslate("MainWindow", "回退到旧版前请备份配置。旧版可能无法读取新版数据。") : "";
                let reason = "";
                switch (versionPicker.selected.downloadReason) {
                case "rateLimited":
                    reason = qsTranslate("MainWindow", "GitHub 接口限流，请从发布页下载或稍后刷新。");
                    break;
                case "identity":
                    reason = qsTranslate("MainWindow", "无法识别安装类型，请在发布页选择安装版或便携版。");
                    break;
                case "unmatched":
                    reason = qsTranslate("MainWindow", "未匹配到适用的安装包，请查看发布页。");
                    break;
                case "metadata":
                    reason = qsTranslate("MainWindow", "无法在应用内校验此包，浏览器下载后请核对文件。");
                    break;
                case "platform":
                    reason = qsTranslate("MainWindow", "请在发布页下载适用于当前系统的软件包。");
                    break;
                }
                if (reason || warning)
                    return [reason, warning].filter(value => !!value).join("\n");
                if (versionPicker.selected.current)
                    return qsTranslate("MainWindow", "当前版本，可下载后手动重装。");
                return qsTranslate("MainWindow", "可下载后手动升级。");
            }
        }
    }

    extraContentSource: SidebarToggleRow {
        label: qsTranslate("MainWindow", "启动时自动检查")
        checked: root.updateChecker ? root.updateChecker.autoCheckEnabled : false
        onToggled: checked => {
            if (root.updateChecker)
                root.updateChecker.setAutoCheckEnabled(checked);
        }
    }
}
