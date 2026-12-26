import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../styles"

/** 更新中心仅展示服务状态。确认安装时只传版本与时机，不能传入可执行路径。 */
SliderDialogBase {
    id: root
    property var updateChecker
    readonly property var session: updateChecker && updateChecker.session ? updateChecker.session : null
    readonly property var transfer: updateChecker && updateChecker.download ? updateChecker.download : null
    readonly property var versions: updateChecker && updateChecker.recentVersions ? updateChecker.recentVersions : []
    readonly property string historyStatus: updateChecker && updateChecker.historyStatus ? updateChecker.historyStatus : "idle"
    readonly property bool locked: !!session && session.locked
    readonly property bool waiting: !!session && session.waiting
    readonly property bool trusted: !!updateChecker && !!updateChecker.trustedChannel
    readonly property bool downloading: !!transfer && transfer.state === "downloading"
    readonly property bool paused: !!transfer && transfer.state === "paused"
    readonly property bool verifying: !!transfer && transfer.state === "verifying"
    readonly property bool activeTransfer: downloading || paused || verifying || (!!transfer && transfer.active)
    readonly property bool busy: locked || waiting || activeTransfer || historyStatus === "loading"
    readonly property bool managed: !!updateChecker && updateChecker.distribution === "msix"
    readonly property bool systemEntry: managed || (trusted && updateChecker.distribution === "dmg" && updateChecker.channel === "stable" && updateChecker.hasUpdate && !updateChecker.canAutoInstall && verifiedLatest())
    readonly property bool selectable: !!updateChecker && !busy && !updateChecker.checking
    readonly property string transferVersion: transfer && transfer.version ? transfer.version : ""
    property string installTarget: ""
    property string installError: ""
    property string confirmMode: ""
    readonly property bool confirmingInstall: confirmMode !== ""
    property bool showNotes: false

    hasOverlay: true
    dialogBox.width: Math.min(580, Math.max(0, width - AppStyle.spacing.xxl))
    title: qsTranslate("MainWindow", "更新中心")
    message: ""
    // 标题栏和更新通知共用入口，返回已有下载时不清空版本选择。
    function openCenter() {
        if (!visible)
            open();
        if (updateChecker && !busy && historyStatus === "idle" && versions.length === 0) {
            if (!updateChecker.checking && !updateChecker.latestVersion)
                updateChecker.checkForUpdates();
            updateChecker.loadRecentVersions();
        }
    }
    function verifiedLatest() {
        const rows = updateChecker.recentVersions;
        for (let i = 0; i < rows.length; ++i) {
            if (rows[i].version === updateChecker.latestVersion)
                return !!rows[i].assetUrl;
        }
        return false;
    }
    function resetInstall() {
        confirmMode = "";
        installError = "";
    }
    function ask(mode) {
        if (!installTarget || busy)
            return;
        installError = "";
        confirmMode = mode;
    }
    function timeText(seconds) {
        if (seconds < 0 || !Number.isFinite(seconds))
            return qsTranslate("MainWindow", "估算中");
        return Math.floor(seconds / 60) + ":" + String(seconds % 60).padStart(2, "0");
    }
    function sizeText(bytes) {
        return bytes < 1048576 ? (bytes / 1024).toFixed(1) + " KiB" : (bytes / 1048576).toFixed(1) + " MiB";
    }
    function resultText(result) {
        switch (result) {
        case "completed":
            return qsTranslate("MainWindow", "更新成功，当前版本 %1。").arg(updateChecker.currentVersion);
        case "cancelled":
            return qsTranslate("MainWindow", "安装已取消，保留已下载的文件。");
        case "rolledBack":
            return qsTranslate("MainWindow", "新版本启动失败，已恢复原版本。");
        case "preparing":
        case "installing":
        case "restarting":
            return qsTranslate("MainWindow", "正在确认更新结果。");
        default:
            return qsTranslate("MainWindow", "升级未完成。请查看日志，备份配置后从发布页下载修复。");
        }
    }
    function reasonText(reason) {
        switch (reason) {
        case "busy":
        case "Busy":
            return qsTranslate("MainWindow", "请等待验证或导出结束，并关闭其他运行实例。");
        case "Timeout":
            return qsTranslate("MainWindow", "安装助手响应超时，应用仍在运行。");
        case "Trust":
            return qsTranslate("MainWindow", "签名或发布者验证失败，已阻止安装。");
        case "Storage":
            return qsTranslate("MainWindow", "无法保存，请检查下载目录和可用空间。");
        case "Permission":
            return qsTranslate("MainWindow", "未获得安装权限，请检查系统授权。");
        case "Compatibility":
            return qsTranslate("MainWindow", "此分发类型暂不支持应用内安装。");
        case "Network":
            return qsTranslate("MainWindow", "请检查网络连接后重试。");
        case "invalid":
        case "Invalid":
            return qsTranslate("MainWindow", "安装包已失效，请刷新后重新下载。");
        default:
            return qsTranslate("MainWindow", "无法启动安装，请重新下载或打开文件夹手动安装。");
        }
    }
    onInstallTargetChanged: resetInstall()
    onBusyChanged: {
        if (busy)
            resetInstall();
    }
    onVisibleChanged: {
        resetInstall();
        if (visible && !busy && transfer && transfer.state === "complete")
            transfer.revalidate();
    }
    // 固定关闭入口，长版本说明、校验状态和选项在中部滚动。
    buttonSpecs: [
        {
            text: locked ? (session.committing ? qsTranslate("MainWindow", "正在交接…") : qsTranslate("MainWindow", "取消安装")) : downloading ? qsTranslate("MainWindow", "在后台继续") : qsTranslate("MainWindow", "关闭"),
            color: AppStyle.colors.textSecondary,
            objectName: "closeUpdateDialogButton",
            action: function () {
                if (root.locked) {
                    if (!root.session.committing)
                        root.session.cancel();
                    return;
                }
                root.closeWithAnimation();
            }
        }
    ]

    component Detail: Text {
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        font.pixelSize: AppStyle.fontSizes.sm
        color: AppStyle.colors.textSecondary
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        horizontalAlignment: Text.AlignLeft
    }

    component Action: ModernButton {
        property bool primary: false
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        Layout.preferredWidth: 1
        implicitHeight: Math.max(38, contentItem.implicitHeight + AppStyle.spacing.md)
        backgroundColor: primary ? AppStyle.colors.primary : AppStyle.colors.infoSurface
        hoverColor: primary ? AppStyle.colors.primaryHover : AppStyle.colors.infoLight
        pressedColor: primary ? AppStyle.colors.primaryPressed : AppStyle.colors.infoBorder
        disabledColor: AppStyle.colors.background
        textColor: !enabled ? AppStyle.colors.textDisabled : primary ? "white" : AppStyle.colors.textPrimary
        font.pixelSize: AppStyle.fontSizes.sm
        contentItem: Text {
            text: parent.text
            color: parent.textColor
            font: parent.font
            textFormat: Text.PlainText
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            wrapMode: Text.Wrap
        }
    }

    component Actions: GridLayout {
        Layout.fillWidth: true
        columns: width < 350 ? 1 : 2
        columnSpacing: AppStyle.spacing.sm
        rowSpacing: AppStyle.spacing.sm
        uniformCellWidths: true
    }

    mainContentSource: Flickable {
        id: scroll
        objectName: "updateScroll"
        implicitHeight: Math.max(88, Math.min(contentHeight, root.height - 284))
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        contentHeight: body.implicitHeight + AppStyle.spacing.sm
        contentWidth: width
        flickableDirection: Flickable.VerticalFlick
        ScrollBar.vertical: ScrollBar {
            policy: ScrollBar.AsNeeded
        }
        readonly property var item: versionPicker.selected
        readonly property bool sameTarget: !!item && !!root.transfer && item.version === root.transferVersion
        readonly property bool complete: sameTarget && root.transfer.state === "complete"
        readonly property bool downloadOnly: !!item && item.downloadOnly === true && !root.trusted && !root.managed
        readonly property bool downloadable: !!item && (downloadOnly || (root.trusted && !!item.assetUrl)) && item.size > 0 && !!root.transfer
        readonly property bool canInstall: complete && root.trusted && !downloadOnly && downloadable && item.canInstall === true && !root.managed && (root.updateChecker.distribution !== "installer" || root.transfer.installerReady)
        function revealProgress() {
            const top = actionHint.mapToItem(body, 0, 0).y - AppStyle.spacing.sm;
            contentY = Math.max(0, Math.min(top, contentHeight - height));
        }
        function downloadSelected() {
            if (!downloadable || !root.selectable)
                return;
            root.resetInstall();
            if (downloadOnly)
                root.updateChecker.downloadOnly(item.version);
            else
                root.updateChecker.downloadVersion(item.version);
        }
        Binding {
            target: root
            property: "installTarget"
            value: scroll.canInstall ? root.transferVersion : ""
        }

        ColumnLayout {
            id: body
            width: Math.max(0, scroll.width - AppStyle.spacing.md)
            spacing: AppStyle.spacing.md
            Detail {
                objectName: "currentDistribution"
                text: {
                    const checker = root.updateChecker;
                    if (!checker)
                        return "";
                    const type = checker.distribution;
                    const label = type === "installer" ? qsTranslate("MainWindow", "安装版") : type === "portable" ? qsTranslate("MainWindow", "便携版") : type ? type.toUpperCase() : qsTranslate("MainWindow", "分发类型未知");
                    return [qsTranslate("MainWindow", "当前版本 %1").arg(checker.currentVersion), label, checker.architecture].filter(Boolean).join(" · ");
                }
            }
            Detail {
                objectName: "checkStatus"
                font.bold: true
                font.pixelSize: AppStyle.fontSizes.md
                color: root.updateChecker && root.updateChecker.statusText === "failed" ? AppStyle.colors.danger : AppStyle.colors.textPrimary
                text: {
                    if (!root.updateChecker)
                        return "";
                    const latest = root.updateChecker.latestVersion;
                    switch (root.updateChecker.statusText) {
                    case "checking":
                        return qsTranslate("MainWindow", "正在检查更新");
                    case "failed":
                        return qsTranslate("MainWindow", "更新检查失败");
                    case "up_to_date":
                        return qsTranslate("MainWindow", "已是最新版本") + " · " + latest;
                    case "ignored":
                        return qsTranslate("MainWindow", "已忽略当前版本") + " · " + latest;
                    case "update_available":
                        return qsTranslate("MainWindow", "发现新版本 %1").arg(latest);
                    default:
                        return qsTranslate("MainWindow", "尚未检查");
                    }
                }
            }
            Detail {
                visible: !!root.updateChecker && root.updateChecker.statusText === "failed"
                text: root.updateChecker && root.updateChecker.rateLimited ? qsTranslate("MainWindow", "GitHub 暂时限制了更新检查，请稍后重试。") : qsTranslate("MainWindow", "请检查网络连接后重试。")
            }
            Detail {
                objectName: "resultMessage"
                visible: !!root.session && !!root.session.result
                text: visible ? root.resultText(root.session.result) : ""
                color: root.session && root.session.result === "completed" ? AppStyle.colors.success : AppStyle.colors.textPrimary
                font.bold: true
            }
            Actions {
                visible: !!root.session && !!root.session.result
                Action {
                    objectName: "repairReleaseButton"
                    visible: !!root.session && ["recoveryRequired", "failed", "rolledBack"].includes(root.session.result)
                    text: qsTranslate("MainWindow", "打开 Release 页面")
                    onClicked: Qt.openUrlExternally(root.updateChecker.latestReleasePageUrl)
                }
                Action {
                    objectName: "dismissResult"
                    text: qsTranslate("MainWindow", "知道了")
                    onClicked: root.session.acknowledge()
                }
                Action {
                    visible: !!root.session && root.session.hasLog
                    text: qsTranslate("MainWindow", "查看升级日志")
                    onClicked: root.session.openLog()
                }
            }
            Actions {
                StyledComboBox {
                    objectName: "updateChannel"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.preferredWidth: 1
                    Layout.preferredHeight: 40
                    enabled: root.selectable
                    Accessible.name: qsTranslate("MainWindow", "更新通道")
                    textRole: "title"
                    valueRole: "channel"
                    model: [
                        {
                            title: qsTranslate("MainWindow", "正式版 · Stable"),
                            channel: "stable"
                        },
                        {
                            title: qsTranslate("MainWindow", "测试版 · Beta"),
                            channel: "beta"
                        },
                        {
                            title: qsTranslate("MainWindow", "夜间版 · Nightly"),
                            channel: "nightly"
                        }
                    ]
                    currentIndex: !root.updateChecker ? 0 : root.updateChecker.channel === "nightly" ? 2 : root.updateChecker.channel === "beta" ? 1 : 0
                    onActivated: index => root.updateChecker.channel = model[index].channel
                }
                Action {
                    objectName: "dialogUpdateActionButton"
                    primary: !versionPicker.visible
                    enabled: root.selectable
                    text: root.updateChecker && root.updateChecker.statusText === "failed" ? qsTranslate("MainWindow", "重试") : qsTranslate("MainWindow", "检查更新")
                    onClicked: {
                        if (!root.selectable)
                            return;
                        // 两个查询共享同一请求，即使关闭自动下载也需要校验手动更新目标。
                        root.updateChecker.checkForUpdates();
                        root.updateChecker.loadRecentVersions();
                    }
                }
            }
            Actions {
                visible: !!root.updateChecker && (root.updateChecker.hasUpdate || root.updateChecker.statusText === "failed" || root.systemEntry)
                Action {
                    objectName: "dialogDownloadUpdateButton"
                    visible: !!root.updateChecker && root.updateChecker.hasUpdate && root.updateChecker.statusText !== "failed" && scroll.downloadable && scroll.item.version === root.updateChecker.latestVersion && !scroll.item.older && !scroll.item.current && !root.managed && !root.systemEntry && !root.busy && !root.confirmingInstall && (!scroll.complete || scroll.canInstall)
                    enabled: root.selectable
                    primary: true
                    text: scroll.canInstall ? qsTranslate("MainWindow", "安装并重启") : qsTranslate("MainWindow", "下载更新包")
                    onClicked: {
                        if (!visible || !enabled)
                            return;
                        if (scroll.canInstall)
                            root.ask("now");
                        else
                            scroll.downloadSelected();
                        // 顶部快捷入口操作后显示进度或二次确认，不让用户在小窗口中寻找下一步。
                        Qt.callLater(scroll.revealProgress);
                    }
                }
                Action {
                    objectName: "dialogViewReleaseButton"
                    visible: !!root.updateChecker && root.updateChecker.hasUpdate && root.updateChecker.statusText !== "failed" && !scroll.downloadable && !root.verifiedLatest() && !root.busy
                    text: qsTranslate("MainWindow", "打开 Release 页面")
                    onClicked: Qt.openUrlExternally(root.updateChecker.releaseUrl)
                }
                Action {
                    objectName: "dialogOpenLatestReleaseButton"
                    visible: !!root.updateChecker && root.updateChecker.statusText === "failed"
                    text: qsTranslate("MainWindow", "打开 Release 页面")
                    onClicked: Qt.openUrlExternally(root.updateChecker.releaseUrl || root.updateChecker.latestReleasePageUrl)
                }
                Action {
                    objectName: "ignoreCurrentVersion"
                    visible: !!root.updateChecker && root.updateChecker.hasUpdate && !root.updateChecker.dismissed
                    text: qsTranslate("MainWindow", "忽略此版本")
                    onClicked: root.updateChecker.ignoreUpdate()
                }
                Action {
                    objectName: "systemUpdateButton"
                    visible: root.systemEntry
                    enabled: root.selectable
                    text: qsTranslate("MainWindow", "打开系统更新")
                    onClicked: {
                        if (!root.updateChecker.openSystemUpdate())
                            root.installError = "Compatibility";
                    }
                }
            }
            Rectangle {
                Layout.fillWidth: true
                implicitHeight: AppStyle.borderWidths.thin
                color: AppStyle.colors.border
            }
            Actions {
                columns: !versionPicker.visible || width < 350 ? 1 : 2
                StyledComboBox {
                    id: versionPicker
                    objectName: "versionPicker"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.preferredHeight: 40
                    visible: root.versions.length > 0
                    enabled: root.selectable
                    model: root.versions
                    textRole: "version"
                    Accessible.name: qsTranslate("MainWindow", "目标版本")
                    readonly property var selected: currentIndex >= 0 && currentIndex < root.versions.length ? root.versions[currentIndex] : null
                    // 从后台下载或已恢复的记录回到正在处理的目标，不触发新下载。
                    readonly property int restoredIndex: root.transferVersion ? root.versions.findIndex(row => row.version === root.transferVersion) : -1
                    onRestoredIndexChanged: {
                        if (restoredIndex >= 0)
                            currentIndex = restoredIndex;
                    }
                    onCurrentIndexChanged: {
                        root.resetInstall();
                        root.showNotes = false;
                    }
                }
                Action {
                    objectName: "historyLoadButton"
                    enabled: root.selectable
                    text: {
                        if (root.historyStatus === "loading")
                            return qsTranslate("MainWindow", "正在加载版本…");
                        if (root.historyStatus === "failed")
                            return qsTranslate("MainWindow", "重新加载版本列表");
                        if (root.historyStatus === "empty")
                            return qsTranslate("MainWindow", "暂无版本，刷新");
                        return versionPicker.visible ? qsTranslate("MainWindow", "刷新") : qsTranslate("MainWindow", "最近版本");
                    }
                    onClicked: root.updateChecker.loadRecentVersions()
                }
            }
            Detail {
                visible: !!scroll.item && scroll.item.version.length > 16
                text: scroll.item ? qsTranslate("MainWindow", "目标版本") + "  " + scroll.item.version : ""
            }
            Detail {
                objectName: "versionPackageDetails"
                visible: text.length > 0
                text: {
                    const row = scroll.item;
                    if (!row)
                        return "";
                    const size = row.size > 0 ? root.sizeText(row.size) : "";
                    return [row.published, row.fileName, size].filter(Boolean).join(" · ");
                }
            }
            Detail {
                objectName: "sessionMessage"
                color: root.session && root.session.state === "Failed" ? AppStyle.colors.danger : AppStyle.colors.textPrimary
                visible: text.length > 0
                text: {
                    if (!root.session)
                        return "";
                    if (root.waiting)
                        return (root.session.scheduleMode === "exit" ? qsTranslate("MainWindow", "将在退出时安装 %1。") : qsTranslate("MainWindow", "将在任务完成后安装 %1。")).arg(root.session.pendingVersion);
                    if (root.locked)
                        return qsTranslate("MainWindow", "正在准备安装 %1，请等待系统授权。").arg(root.session.pendingVersion);
                    if (root.session.state === "Failed" && root.session.reason !== "Network" && !(scroll.sameTarget && ["storage", "invalid", "invalidated"].includes(root.transfer.state)))
                        return root.reasonText(root.session.reason);
                    return "";
                }
            }
            Detail {
                id: actionHint
                objectName: "versionActionHint"
                visible: text.length > 0
                color: {
                    if (root.installError || (scroll.sameTarget && ["invalid", "invalidated", "network", "storage"].includes(root.transfer.state)))
                        return AppStyle.colors.danger;
                    if (scroll.item && (scroll.item.older || scroll.item.channelChange))
                        return AppStyle.isDarkMode ? AppStyle.colors.warning : AppStyle.colors.warningDark;
                    return AppStyle.colors.textSecondary;
                }
                text: {
                    if (root.installError)
                        return root.reasonText(root.installError);
                    if (root.verifying)
                        return qsTranslate("MainWindow", "正在校验文件大小和 SHA-256…");
                    if (root.downloading)
                        return qsTranslate("MainWindow", "正在下载 %1 / %2 MiB").arg((root.transfer.received / 1048576).toFixed(1)).arg((root.transfer.total / 1048576).toFixed(1));
                    if (root.paused)
                        return qsTranslate("MainWindow", "下载已暂停。");
                    if (!scroll.item || root.waiting || root.locked)
                        return "";
                    const warning = scroll.item.older ? qsTranslate("MainWindow", "回退到旧版前请备份配置。旧版可能无法读取新版数据。") : scroll.item.current ? qsTranslate("MainWindow", "将重装当前版本。") : "";
                    const change = scroll.item.channelChange ? qsTranslate("MainWindow", "将切换更新通道，请确认兼容性。") : "";
                    let notice = "";
                    if (scroll.sameTarget) {
                        switch (root.transfer.state) {
                        case "complete":
                            if (root.confirmingInstall) {
                                const timing = root.confirmMode === "tasks" ? qsTranslate("MainWindow", "将在任务完成后安装 %1。") : root.confirmMode === "exit" ? qsTranslate("MainWindow", "将在退出时安装 %1。") : qsTranslate("MainWindow", "将立即安装 %1。");
                                notice = timing.arg(root.installTarget) + " " + qsTranslate("MainWindow", "安装后将重启应用，请先保存工作并核对系统授权提示。");
                            } else
                                notice = qsTranslate("MainWindow", "文件大小和 SHA-256 校验通过。");
                            break;
                        case "invalidated":
                            notice = root.reasonText("Invalid");
                            break;
                        case "invalid":
                            notice = qsTranslate("MainWindow", "下载来源或文件校验异常，已丢弃文件。");
                            break;
                        case "network":
                            notice = qsTranslate("MainWindow", "下载中断，请检查网络后重试。");
                            break;
                        case "storage":
                            notice = root.reasonText("Storage");
                            break;
                        case "cancelled":
                            notice = qsTranslate("MainWindow", "下载已取消，可重新下载。");
                            break;
                        }
                    }
                    if (!notice) {
                        switch (scroll.item.downloadReason) {
                        case "downloadOnly":
                            notice = qsTranslate("MainWindow", "仅校验文件大小和 SHA-256，未验证发布者。下载后请手动核对，不会自动安装。");
                            break;
                        case "trust":
                            notice = qsTranslate("MainWindow", "缺少可信签名或验证未通过，无法自动安装。请从发布页手动下载并核对发布者。");
                            break;
                        case "rateLimited":
                            notice = qsTranslate("MainWindow", "GitHub 接口限流，请从发布页下载或稍后刷新。");
                            break;
                        case "identity":
                            notice = qsTranslate("MainWindow", "无法识别安装类型，请在发布页选择适用的软件包。");
                            break;
                        case "unmatched":
                            notice = qsTranslate("MainWindow", "未匹配到适用的安装包，请查看发布页。");
                            break;
                        case "metadata":
                            notice = qsTranslate("MainWindow", "无法在应用内校验此包，浏览器下载后请核对文件。");
                            break;
                        case "platform":
                            notice = qsTranslate("MainWindow", "请通过系统管理的更新入口安装。");
                            break;
                        default:
                            if (!warning && !change)
                                notice = qsTranslate("MainWindow", "选择下载后可关闭窗口，任务将在后台继续。");
                        }
                    }
                    return [warning, change, notice].filter(Boolean).join("\n");
                }
            }
            Rectangle {
                id: progressTrack
                objectName: "downloadProgress"
                Layout.fillWidth: true
                Layout.preferredHeight: AppStyle.spacing.sm
                visible: root.downloading || root.paused
                radius: height / 2
                color: AppStyle.colors.border
                readonly property real value: visible && root.transfer && root.transfer.total > 0 ? Math.min(1, Math.max(0, root.transfer.received / root.transfer.total)) : 0
                Accessible.role: Accessible.ProgressBar
                Accessible.name: Math.round(value * 100) + "%"
                Rectangle {
                    height: parent.height
                    width: parent.width * progressTrack.value
                    radius: parent.radius
                    color: AppStyle.colors.primary
                }
            }
            Detail {
                objectName: "transferStats"
                visible: progressTrack.visible
                text: {
                    if (!root.transfer)
                        return "";
                    const percent = Math.round(progressTrack.value * 100) + "%";
                    if (!root.downloading)
                        return percent;
                    return [percent, root.sizeText(root.transfer.bytesPerSecond) + "/s", qsTranslate("MainWindow", "剩余 %1").arg(root.timeText(root.transfer.remainingSeconds))].join(" · ");
                }
            }
            Actions {
                visible: !!scroll.item || root.activeTransfer || root.waiting || root.locked
                columns: width < 350 || !(pause.visible || external.visible) ? 1 : 2
                Action {
                    id: pause
                    objectName: "pauseTransfer"
                    primary: true
                    visible: root.downloading || root.paused
                    text: root.paused ? qsTranslate("MainWindow", "继续下载") : qsTranslate("MainWindow", "暂停下载")
                    onClicked: root.paused ? root.transfer.resume() : root.transfer.pause()
                }
                Action {
                    objectName: "selectedVersionButton"
                    visible: !root.waiting && !root.locked && !root.confirmingInstall
                    enabled: !root.verifying && (!!scroll.item || root.downloading || root.paused)
                    backgroundColor: root.downloading || root.paused ? AppStyle.colors.danger : AppStyle.colors.primary
                    hoverColor: root.downloading || root.paused ? AppStyle.colors.dangerDark : AppStyle.colors.primaryHover
                    pressedColor: root.downloading || root.paused ? AppStyle.colors.dangerDark : AppStyle.colors.primaryPressed
                    primary: true
                    text: {
                        if (root.verifying)
                            return qsTranslate("MainWindow", "正在校验…");
                        if (root.downloading || root.paused)
                            return qsTranslate("MainWindow", "取消下载");
                        if (scroll.complete)
                            return qsTranslate("MainWindow", "打开文件夹");
                        if (!scroll.downloadOnly && (!scroll.item || !scroll.item.assetUrl || !root.trusted))
                            return qsTranslate("MainWindow", "发布页");
                        if (!scroll.downloadable)
                            return qsTranslate("MainWindow", "浏览器下载");
                        if (scroll.sameTarget && ["invalidated", "invalid", "storage"].includes(root.transfer.state))
                            return qsTranslate("MainWindow", "重新下载");
                        if (scroll.sameTarget && root.transfer.state === "network")
                            return qsTranslate("MainWindow", "重试");
                        if (scroll.item.older)
                            return qsTranslate("MainWindow", "下载旧版");
                        if (scroll.item.current)
                            return qsTranslate("MainWindow", "下载重装包");
                        return qsTranslate("MainWindow", "下载更新包");
                    }
                    onClicked: {
                        if (!enabled || root.locked || root.waiting)
                            return;
                        if (root.downloading || root.paused)
                            root.transfer.cancel();
                        else if (scroll.complete) {
                            root.transfer.revalidate();
                            Qt.openUrlExternally(root.transfer.folder);
                        } else if (scroll.downloadable) {
                            scroll.downloadSelected();
                        } else
                            Qt.openUrlExternally(root.trusted && scroll.item.assetUrl || scroll.item.releaseUrl);
                    }
                }
                Action {
                    id: external
                    objectName: "manualReleaseButton"
                    visible: !!scroll.item && (!!scroll.item.assetUrl || (scroll.downloadOnly && !!scroll.item.releaseUrl)) && !root.busy && !root.confirmingInstall
                    text: qsTranslate("MainWindow", "发布页")
                    onClicked: Qt.openUrlExternally(scroll.item.releaseUrl)
                }
                Action {
                    objectName: "cancelSchedule"
                    visible: root.waiting || (!!root.session && root.session.state === "Preparing" && !root.session.committing)
                    text: root.waiting ? qsTranslate("MainWindow", "取消预约") : qsTranslate("MainWindow", "取消安装")
                    onClicked: root.session.cancel()
                }
            }
            Actions {
                visible: root.installTarget.length > 0 && !root.busy
                Action {
                    objectName: "confirmInstallButton"
                    visible: root.confirmingInstall
                    primary: true
                    text: root.confirmMode === "now" ? qsTranslate("MainWindow", "确认退出并安装") : qsTranslate("MainWindow", "确认预约")
                    onClicked: {
                        if (!root.confirmingInstall || !root.installTarget || root.busy)
                            return;
                        const mode = root.confirmMode;
                        root.confirmMode = "";
                        root.installError = mode === "now" ? root.updateChecker.installVersion(root.installTarget) : root.updateChecker.scheduleInstall(root.installTarget, mode);
                    }
                }
                Action {
                    objectName: "installVersionButton"
                    primary: !root.confirmingInstall
                    text: root.confirmingInstall ? qsTranslate("ExitDialog", "取消") : qsTranslate("MainWindow", "安装并重启")
                    onClicked: root.confirmingInstall ? root.resetInstall() : root.ask("now")
                }
                Action {
                    objectName: "installLater"
                    visible: !root.confirmingInstall
                    text: qsTranslate("MainWindow", "稍后安装")
                    onClicked: root.closeWithAnimation()
                }
                Action {
                    objectName: "installAfterTasks"
                    visible: !root.confirmingInstall
                    text: qsTranslate("MainWindow", "任务完成后安装")
                    onClicked: root.ask("tasks")
                }
                Action {
                    objectName: "installOnExit"
                    visible: !root.confirmingInstall
                    text: qsTranslate("MainWindow", "退出时安装")
                    onClicked: root.ask("exit")
                }
            }
            Detail {
                visible: !!scroll.item && scroll.complete && !scroll.canInstall
                text: qsTranslate("MainWindow", "自动安装不可用，请在安装前独立核对发布者。")
            }
            Action {
                objectName: "toggleReleaseNotes"
                visible: !!scroll.item && !!scroll.item.notes
                text: root.showNotes ? qsTranslate("MainWindow", "收起更新说明") : qsTranslate("MainWindow", "查看更新说明")
                onClicked: root.showNotes = !root.showNotes
            }
            Detail {
                objectName: "releaseNotes"
                visible: root.showNotes && text.length > 0
                text: scroll.item && root.showNotes ? scroll.item.notes || "" : ""
                lineHeight: 1.2
            }
            Rectangle {
                Layout.fillWidth: true
                implicitHeight: AppStyle.borderWidths.thin
                color: AppStyle.colors.border
            }
            SidebarToggleRow {
                objectName: "autoCheckToggle"
                label: qsTranslate("MainWindow", "启动时自动检查")
                checked: !!root.updateChecker && root.updateChecker.autoCheckEnabled
                enabled: !!root.updateChecker && !root.locked
                onToggled: checked => root.updateChecker.setAutoCheckEnabled(checked)
            }
            SidebarToggleRow {
                objectName: "autoDownloadToggle"
                label: qsTranslate("MainWindow", "自动下载更新")
                enabled: root.trusted && !root.managed && !!root.updateChecker.distribution && !root.locked
                opacity: enabled ? 1 : 0.65
                checked: !!root.updateChecker && root.updateChecker.autoDownload
                onToggled: checked => root.updateChecker.autoDownload = checked
            }
            SidebarToggleRow {
                objectName: "installExitToggle"
                label: qsTranslate("MainWindow", "退出时自动安装")
                enabled: root.trusted && !!root.updateChecker.canAutoInstall && !root.locked
                opacity: enabled ? 1 : 0.65
                checked: !!root.updateChecker && root.updateChecker.installOnExit
                onToggled: checked => root.updateChecker.installOnExit = checked
            }
            Detail {
                visible: !root.trusted && !root.managed
                text: qsTranslate("MainWindow", "当前通道未配置可信签名，仅支持手动下载。")
            }
            Detail {
                visible: root.trusted && !root.managed && !!root.updateChecker && !root.updateChecker.canAutoInstall && !scroll.complete
                text: qsTranslate("MainWindow", "自动安装不可用，请在安装前独立核对发布者。")
            }
            Action {
                objectName: "openUpdateLog"
                visible: !!root.session && root.session.hasLog && !root.session.result
                text: qsTranslate("MainWindow", "查看升级日志")
                onClicked: root.session.openLog()
            }
        }
    }
}
