import QtQuick
import QtTest
import "../../src/ui/qml/styles"
import "../../src/ui/qml/components"

TestCase {
    name: "UpdateDialog"
    width: 720
    height: 480
    visible: true
    when: windowShown

    QtObject {
        id: updateChecker
        property bool checking: false
        property bool hasUpdate: true
        property bool autoCheckEnabled: true
        property string statusText: "update_available"
        property string currentVersion: "3.1.12"
        property string latestVersion: "3.1.13"
        property string releaseName: "EasyKiConverter 3.1.13"
        property string releaseUrl: "https://example.com/release"
        property string latestReleasePageUrl: "https://github.com/EasyKiconverter/EasyKiConverter/releases/latest"
        property string assetUrl: "https://example.com/package"
        property string error: ""
        property int checkCount: 0
        property string requestedInstall: ""
        property bool trustedChannel: true
        property bool canAutoInstall: true
        property string distribution: "installer"
        property string architecture: "x86_64"
        property string channel: "stable"
        property bool autoDownload: false
        property bool installOnExit: false
        property bool dismissed: false
        property string requestedMode: ""
        property QtObject session: QtObject {
            property bool waiting: false
            property bool locked: false
            property bool committing: false
            property bool hasLog: true
            property string state: "Idle"
            property string reason: "None"
            property string scheduleMode: ""
            property string result: ""
            property string pendingVersion: ""
            property int logs: 0
            function openLog() {
                logs++;
            }
            function cancel() {
                waiting = false;
                locked = false;
                state = "Cancelled";
            }
            function acknowledge() {
                result = "";
            }
        }
        function scheduleInstall(version, mode) {
            requestedInstall = version;
            requestedMode = mode;
            session.waiting = true;
            session.pendingVersion = version;
            session.scheduleMode = mode;
            session.state = "WaitingForTasks";
            return "";
        }
        function ignoreUpdate() {
            dismissed = true;
        }
        function openSystemUpdate() {
            return true;
        }
        property string installResult: "busy"
        function installVersion(version) {
            requestedInstall = version;
            return installResult;
        }
        property QtObject download: QtObject {
            property bool installerReady: false
            property int bytesPerSecond: 1048576
            property int remainingSeconds: 75
            property int rechecks: 0
            property string folder: "file:///tmp/ekc-updates"
            property bool active: ["downloading", "paused", "verifying"].includes(state)
            function pause() {
                state = "paused";
            }
            function resume() {
                state = "downloading";
            }
            function revalidate() {
                rechecks++;
            }
            property string state: "idle"
            property string version: ""
            property int received: 25
            property int total: 100
            function cancel() {
                state = "cancelled";
            }
        }
        property int manualCalls: 0
        function downloadOnly(version) {
            manualCalls++;
            download.version = version;
            download.state = "downloading";
        }
        property int downloadCalls: 0
        function downloadVersion(version) {
            downloadCalls++;
            download.version = version;
            download.state = "downloading";
        }
        property string historyStatus: "idle"
        property var recentVersions: []
        function loadRecentVersions() {
            historyStatus = "ready";
            recentVersions = [
                {
                    version: "3.1.13",
                    size: 100,
                    canInstall: true,
                    assetUrl: "https://example.com/package"
                },
                {
                    version: "3.1.12",
                    current: true
                },
                {
                    version: "3.1.11",
                    older: true
                }
            ];
        }
        property bool changedAutoCheck: false
        function checkForUpdates() {
            checkCount++;
        }
        function setAutoCheckEnabled(enabled) {
            changedAutoCheck = true;
            autoCheckEnabled = enabled;
        }
    }

    UpdateDialog {
        id: dialog
        updateChecker: updateChecker
    }

    function findByObjectName(item, objectName) {
        if (!item)
            return null;
        if (item.objectName === objectName)
            return item;
        var children = item.children || [];
        if (children.length === 0 && item.contentItem)
            children = [item.contentItem];
        for (var i = 0; i < children.length; ++i) {
            var child = findByObjectName(children[i], objectName);
            if (child)
                return child;
        }
        return null;
    }

    function init() {
        dialog.close();
        updateChecker.statusText = "update_available";
        updateChecker.checking = false;
        updateChecker.hasUpdate = true;
        updateChecker.checkCount = 0;
        updateChecker.channel = "stable";
        updateChecker.trustedChannel = true;
        updateChecker.distribution = "installer";
        updateChecker.dismissed = false;
        updateChecker.requestedMode = "";
        updateChecker.session.committing = false;
        updateChecker.session.waiting = false;
        updateChecker.session.locked = false;
        updateChecker.session.state = "Idle";
        updateChecker.session.reason = "None";
        updateChecker.session.result = "";
        updateChecker.session.logs = 0;
        updateChecker.download.version = "";
        updateChecker.download.rechecks = 0;
        updateChecker.requestedInstall = "";
        updateChecker.download.installerReady = false;
        updateChecker.download.state = "idle";
        updateChecker.download.received = 25;
        updateChecker.download.total = 100;
        updateChecker.download.bytesPerSecond = 1048576;
        updateChecker.download.remainingSeconds = 75;
        updateChecker.manualCalls = 0;
        updateChecker.downloadCalls = 0;
        updateChecker.installResult = "busy";
        updateChecker.historyStatus = "idle";
        updateChecker.recentVersions = [];
        wait(0);
    }

    function test_versionControlsFollowTheme() {
        const previous = AppStyle.isDarkMode;
        try {
            dialog.open();
            const history = findByObjectName(dialog, "historyLoadButton");
            history.clicked();
            const picker = findByObjectName(dialog, "versionPicker");
            const action = findByObjectName(dialog, "selectedVersionButton");
            const progress = findByObjectName(dialog, "downloadProgress");
            for (const dark of [false, true]) {
                AppStyle.isDarkMode = dark;
                compare(history.backgroundColor, AppStyle.colors.infoSurface);
                compare(picker.background.color, AppStyle.colors.surface);
                compare(picker.background.radius, AppStyle.radius.md);
                compare(picker.popup.background.color, AppStyle.colors.surface);
                compare(action.backgroundColor, AppStyle.colors.primary);
                compare(progress.color, AppStyle.colors.border);
            }
            picker.popup.open();
            tryCompare(picker.popup, "visible", true);
            compare(picker.displayText, "3.1.13");
            picker.popup.close();
            action.clicked();
            compare(action.backgroundColor, AppStyle.colors.danger);
            action.clicked();
        } finally {
            AppStyle.isDarkMode = previous;
        }
    }

    function test_versionDialogOpensFromVersionContext() {
        dialog.open();
        tryCompare(dialog, "visible", true);
        verify(findByObjectName(dialog, "dialogUpdateActionButton") !== null);
        verify(findByObjectName(dialog, "dialogViewReleaseButton") !== null);
    }

    function test_selectRecentVersionWithoutUpdating() {
        dialog.open();
        const picker = findByObjectName(dialog, "versionPicker");
        const hint = findByObjectName(dialog, "versionActionHint");
        const action = findByObjectName(dialog, "selectedVersionButton");
        compare(picker.count, 0);
        findByObjectName(dialog, "historyLoadButton").clicked();
        tryCompare(picker, "count", 3);
        compare(action.text, "下载更新包");
        picker.currentIndex = 1;
        verify(hint.text.indexOf("重装") >= 0);
        picker.currentIndex = 2;
        verify(hint.text.indexOf("备份") >= 0);
        compare(action.text, "发布页");
        compare(updateChecker.checkCount, 0);
    }

    function test_targetDetailsAndFallback() {
        dialog.open();
        findByObjectName(dialog, "historyLoadButton").clicked();
        const action = findByObjectName(dialog, "selectedVersionButton");
        const hint = findByObjectName(dialog, "versionActionHint");
        const picker = findByObjectName(dialog, "versionPicker");
        updateChecker.recentVersions = [
            {
                version: "3.1.11",
                older: true,
                size: 1048576,
                fileName: "old.exe",
                published: "2026-12-01",
                assetUrl: "https://example.com/old.exe"
            },
            {
                version: "3.1.12",
                current: true,
                size: 100,
                assetUrl: "https://example.com/current.exe"
            },
            {
                version: "3.1.10",
                older: true,
                downloadReason: "rateLimited"
            },
            {
                version: "3.1.9",
                downloadReason: "identity"
            },
            {
                version: "3.1.8",
                downloadReason: "metadata",
                assetUrl: "https://example.com/package"
            }
        ];
        picker.currentIndex = 0;
        compare(action.text, "下载旧版");
        compare(findByObjectName(dialog, "versionPackageDetails").text, "2026-12-01 · old.exe · 1.0 MiB");
        picker.currentIndex = 1;
        compare(action.text, "下载重装包");
        picker.currentIndex = 2;
        compare(action.text, "发布页");
        verify(hint.text.includes("限流") && hint.text.includes("备份"));
        picker.currentIndex = 3;
        verify(hint.text.includes("安装类型"));
        picker.currentIndex = 4;
        compare(action.text, "浏览器下载");
        verify(hint.text.includes("校验"));
    }

    function test_downloadCanBeCancelledAndRetried() {
        dialog.open();
        findByObjectName(dialog, "historyLoadButton").clicked();
        const action = findByObjectName(dialog, "selectedVersionButton");
        const picker = findByObjectName(dialog, "versionPicker");
        action.clicked();
        compare(updateChecker.download.version, "3.1.13");
        compare(action.text, "取消下载");
        compare(picker.enabled, false);
        compare(findByObjectName(dialog, "downloadProgress").value, 0.25);
        action.clicked();
        compare(updateChecker.download.state, "cancelled");
        compare(picker.enabled, true);
        action.clicked();
        updateChecker.download.state = "complete";
        compare(action.text, "打开文件夹");
        picker.currentIndex = 1;
        compare(action.text, "发布页");
    }

    function test_installRequiresMatchingTargetAndConfirmation() {
        dialog.open();
        findByObjectName(dialog, "historyLoadButton").clicked();
        const picker = findByObjectName(dialog, "versionPicker");
        const start = findByObjectName(dialog, "installVersionButton");
        const confirm = findByObjectName(dialog, "confirmInstallButton");
        const hint = findByObjectName(dialog, "versionActionHint");
        updateChecker.download.version = "3.1.13";
        updateChecker.download.state = "complete";
        compare(dialog.installTarget, "");
        updateChecker.download.installerReady = true;
        compare(dialog.installTarget, "3.1.13");
        start.clicked();
        verify(hint.text.includes("3.1.13"));
        compare(updateChecker.requestedInstall, "");
        start.clicked();
        verify(!dialog.confirmingInstall);
        start.clicked();
        picker.currentIndex = 1;
        compare(dialog.installTarget, "");
        picker.currentIndex = 0;
        verify(!dialog.confirmingInstall);
        start.clicked();
        confirm.clicked();
        compare(updateChecker.requestedInstall, "3.1.13");
        verify(hint.text.includes("导出"));
        verify(!dialog.confirmingInstall);
    }

    function test_rereleasedArtifactRevokesInstallTarget() {
        dialog.open();
        findByObjectName(dialog, "historyLoadButton").clicked();
        const action = field("selectedVersionButton");
        updateChecker.download.version = "3.1.13";
        updateChecker.download.state = "complete";
        updateChecker.download.installerReady = true;
        compare(dialog.installTarget, "3.1.13");
        field("installVersionButton").clicked();
        verify(dialog.confirmingInstall);
        // 同版本制品重新发布后下载失效，安装授权与确认必须自动清空。
        updateChecker.download.state = "invalidated";
        compare(dialog.installTarget, "");
        verify(!dialog.confirmingInstall);
        compare(action.text, "重新下载");
        action.clicked();
        compare(updateChecker.download.state, "downloading");
    }

    function field(name) {
        const control = findByObjectName(dialog, name);
        verify(control !== null, name);
        return control;
    }

    function readCatalog(url) {
        // XmlListModel 解析 .ts 的 context 列表（该实现的 XPath 仅支持单层展开）。
        return Qt.createQmlObject("import QtQuick\nimport QtQml.XmlListModel 6.0\nXmlListModel {\n    source: " + JSON.stringify(String(url)) + "\n    query: \"/TS/context\"\n    XmlListModelRole { name: \"ctxName\"; elementName: \"name\" }\n}", dialog);
    }

    function readMessageSample(url) {
        // 取目录中首个 context 的 message 样本，核对 source/translation 条目非空。
        return Qt.createQmlObject("import QtQuick\nimport QtQml.XmlListModel 6.0\nXmlListModel {\n    source: " + JSON.stringify(String(url)) + "\n    query: \"/TS/context/message\"\n    XmlListModelRole { name: \"src\"; elementName: \"source\" }\n    XmlListModelRole { name: \"tr\"; elementName: \"translation\" }\n}", dialog);
    }

    function waitCatalogReady(model) {
        tryCompare(model, "status", 1, 3000);
    }

    function collectContextNames(model, rep) {
        rep.model = model;
        wait(0);
        const names = [];
        for (let i = 0; i < rep.count; ++i)
            names.push(rep.itemAt(i).ctxName);
        return names;
    }

    function tryReadText(url) {
        // QML_XHR_ALLOW_FILE_READ=1 时可读本地 .ts，用于键级翻译核对。
        const xhr = new XMLHttpRequest();
        xhr.open("GET", url, false);
        xhr.send();
        return xhr.responseText || "";
    }

    function catalogTranslation(catalogText, source) {
        const marker = "<source>" + source + "</source>";
        const at = catalogText.indexOf(marker);
        if (at < 0)
            return "";
        const tail = catalogText.slice(at + marker.length, at + marker.length + 500);
        const begin = tail.indexOf("<translation");
        if (begin < 0)
            return "";
        const openEnd = tail.indexOf(">", begin);
        const close = tail.indexOf("</translation>", openEnd);
        if (openEnd < 0 || close < 0)
            return "";
        return tail.slice(openEnd + 1, close);
    }

    function startDownloadForSelected() {
        dialog.open();
        field("historyLoadButton").clicked();
        field("selectedVersionButton").clicked();
        compare(updateChecker.download.state, "downloading");
    }

    function test_checkStatesAndTrust() {
        dialog.open();
        updateChecker.checking = true;
        updateChecker.statusText = "checking";
        verify(field("checkStatus").text.includes("正在"));
        verify(!field("dialogUpdateActionButton").enabled);
        updateChecker.checking = false;
        updateChecker.statusText = "up_to_date";
        verify(field("checkStatus").text.includes("最新"));
        updateChecker.statusText = "update_available";
        verify(field("checkStatus").text.includes("3.1.13"));
        field("ignoreCurrentVersion").clicked();
        verify(updateChecker.dismissed);
        updateChecker.trustedChannel = false;
        updateChecker.recentVersions = [
            {
                version: "3.1.13",
                size: 100,
                canInstall: false,
                downloadReason: "trust"
            }
        ];
        compare(field("selectedVersionButton").text, "发布页");
        verify(field("versionActionHint").text.includes("签名"));
        verify(!field("autoDownloadToggle").enabled);
        verify(!field("installExitToggle").enabled);
        updateChecker.distribution = "dmg";
        verify(!field("systemUpdateButton").visible);
        updateChecker.trustedChannel = true;
        updateChecker.canAutoInstall = false;
        verify(!field("systemUpdateButton").visible);
        updateChecker.recentVersions = [
            {
                version: "3.1.13",
                assetUrl: "https://example.invalid/signed.dmg"
            }
        ];
        verify(field("systemUpdateButton").visible);
        updateChecker.canAutoInstall = true;
        updateChecker.trustedChannel = false;
        updateChecker.distribution = "msix";
        verify(field("systemUpdateButton").visible);
    }

    function test_channelsAndPreferences() {
        dialog.open();
        const channels = field("updateChannel");
        compare(channels.currentIndex, 0);
        channels.activated(1);
        compare(updateChecker.channel, "beta");
        channels.activated(2);
        compare(updateChecker.channel, "nightly");
        channels.activated(0);
        compare(updateChecker.channel, "stable");
        field("autoDownloadToggle").toggled(true);
        verify(updateChecker.autoDownload);
        field("installExitToggle").toggled(true);
        verify(updateChecker.installOnExit);
        field("autoDownloadToggle").toggled(false);
        field("installExitToggle").toggled(false);
        verify(!updateChecker.autoDownload);
        verify(!updateChecker.installOnExit);
    }

    function test_preparingAllowsCancelUntilCommit() {
        dialog.open();
        updateChecker.session.state = "Preparing";
        updateChecker.session.locked = true;
        verify(!field("historyLoadButton").enabled);
        verify(field("cancelSchedule").visible);
        updateChecker.session.committing = true;
        verify(!field("cancelSchedule").visible);
        field("closeUpdateDialogButton").clicked();
        verify(updateChecker.session.locked);
        updateChecker.session.committing = false;
        field("closeUpdateDialogButton").clicked();
        verify(!updateChecker.session.locked);
        compare(updateChecker.session.state, "Cancelled");
    }

    function test_activeTransferAndRecovery() {
        dialog.open();
        field("historyLoadButton").clicked();
        field("selectedVersionButton").clicked();
        verify(field("transferStats").text.includes("1.0 MiB/s"));
        verify(field("transferStats").text.includes("1:15"));
        field("pauseTransfer").clicked();
        compare(updateChecker.download.state, "paused");
        dialog.close();
        compare(updateChecker.download.state, "paused");
        dialog.open();
        compare(field("pauseTransfer").text, "继续下载");
        verify(!field("historyLoadButton").enabled);
        field("pauseTransfer").clicked();
        compare(updateChecker.download.state, "downloading");
        updateChecker.download.state = "verifying";
        verify(field("versionActionHint").text.includes("校验"));
        verify(!field("selectedVersionButton").enabled);
        updateChecker.download.state = "complete";
        dialog.close();
        dialog.open();
        compare(updateChecker.download.rechecks, 1);
        updateChecker.download.state = "invalidated";
        compare(field("selectedVersionButton").text, "重新下载");
        field("selectedVersionButton").clicked();
        compare(updateChecker.download.state, "downloading");
    }

    function test_installModesAndRecovery() {
        dialog.open();
        for (const mode of ["tasks", "exit"]) {
            updateChecker.recentVersions = [
                {
                    version: "3.1.11",
                    size: 100,
                    canInstall: true,
                    older: true,
                    channelChange: true,
                    assetUrl: "https://example.com/package"
                }
            ];
            updateChecker.download.version = "3.1.11";
            updateChecker.download.state = "complete";
            updateChecker.download.installerReady = true;
            field(mode === "tasks" ? "installAfterTasks" : "installOnExit").clicked();
            verify(field("versionActionHint").text.includes("备份"));
            verify(field("versionActionHint").text.includes("通道"));
            field("confirmInstallButton").clicked();
            compare(updateChecker.requestedMode, mode);
            compare(updateChecker.requestedInstall, "3.1.11");
            verify(!field("versionPicker").enabled);
            verify(field("cancelSchedule").visible);
            field("cancelSchedule").clicked();
            verify(!updateChecker.session.waiting);
        }
        updateChecker.session.state = "Failed";
        updateChecker.session.reason = "Timeout";
        verify(field("sessionMessage").text.includes("超时"));
        updateChecker.session.result = "recoveryRequired";
        verify(field("resultMessage").text.includes("修复"));
        field("openUpdateLog").clicked();
        compare(updateChecker.session.logs, 1);
        updateChecker.session.result = "completed";
        verify(field("resultMessage").text.includes("成功"));
        field("dismissResult").clicked();
        compare(updateChecker.session.result, "");
    }

    function test_reinstallAndInternationalLongText() {
        dialog.open();
        updateChecker.recentVersions = [
            {
                version: "3.1.12",
                current: true,
                size: 100,
                canInstall: true,
                assetUrl: "https://example.com/package",
                notes: "<b>更新说明</b> " + "Long multilingual release notes 中文说明 ".repeat(80)
            }
        ];
        updateChecker.download.version = "3.1.12";
        updateChecker.download.state = "complete";
        updateChecker.download.installerReady = true;
        field("installVersionButton").clicked();
        verify(field("versionActionHint").text.includes("重装"));
        field("installVersionButton").clicked();
        field("toggleReleaseNotes").clicked();
        compare(field("releaseNotes").textFormat, Text.PlainText);
        const originalWidth = width;
        const originalHeight = height;
        try {
            for (const size of [[380, 440], [720, 480], [1100, 750]]) {
                width = size[0];
                height = size[1];
                wait(0);
                verify(dialog.dialogBox.width <= width);
                verify(dialog.dialogBox.height <= height);
                const contents = field("updateScroll");
                verify(contents.contentHeight > contents.height);
                verify(field("releaseNotes").width <= contents.width);
                verify(field("releaseNotes").lineCount > 1);
            }
        } finally {
            width = originalWidth;
            height = originalHeight;
        }
    }

    function test_manualCheckUsesUpdateService() {
        dialog.open();
        var action = findByObjectName(dialog, "dialogUpdateActionButton");
        verify(action !== null);
        action.clicked();
        compare(updateChecker.checkCount, 1);
    }

    function test_unsignedPackageOnlyDownloadsAfterClick() {
        updateChecker.trustedChannel = false;
        updateChecker.historyStatus = "ready";
        updateChecker.recentVersions = [
            {
                version: "3.1.13",
                size: 100,
                downloadOnly: true,
                downloadReason: "downloadOnly",
                canInstall: true
            }
        ];
        dialog.openCenter();
        compare(updateChecker.downloadCalls, 0);
        const action = field("selectedVersionButton");
        compare(action.text, "下载更新包");
        verify(field("versionActionHint").text.includes("未验证发布者"));
        action.clicked();
        compare(updateChecker.manualCalls, 1);
        compare(updateChecker.downloadCalls, 0);
        updateChecker.download.installerReady = true;
        updateChecker.download.state = "complete";
        compare(action.text, "打开文件夹");
        verify(!field("installVersionButton").visible);
        verify(!field("installOnExit").visible);
        verify(!field("dialogDownloadUpdateButton").visible);
        compare(updateChecker.requestedInstall, "");
    }

    function test_centerDownloadsAndConfirmsInsideApp() {
        dialog.openCenter();
        tryCompare(dialog, "visible", true);
        const action = field("dialogDownloadUpdateButton");
        verify(action.visible);
        verify(!field("dialogViewReleaseButton").visible);
        compare(updateChecker.downloadCalls, 0);
        action.clicked();
        compare(updateChecker.downloadCalls, 1);
        compare(updateChecker.download.version, updateChecker.latestVersion);
        verify(!action.visible);
        updateChecker.download.installerReady = true;
        updateChecker.download.state = "complete";
        tryCompare(action, "visible", true);
        action.clicked();
        compare(updateChecker.requestedInstall, "");
        verify(field("confirmInstallButton").visible);
        field("confirmInstallButton").clicked();
        compare(updateChecker.requestedInstall, updateChecker.latestVersion);
    }

    function test_manualCheckRefreshesInstallableTargets() {
        dialog.open();
        compare(updateChecker.recentVersions.length, 0);
        field("dialogUpdateActionButton").clicked();
        compare(updateChecker.recentVersions.length, 3);
        const picker = field("versionPicker");
        picker.currentIndex = 2;
        verify(!field("dialogDownloadUpdateButton").visible);
        dialog.openCenter();
        compare(picker.currentIndex, 2);
        picker.currentIndex = 0;
        updateChecker.trustedChannel = false;
        verify(!field("dialogDownloadUpdateButton").visible);
        compare(updateChecker.downloadCalls, 0);
    }

    function test_failedCheckProvidesReleasePageAction() {
        updateChecker.statusText = "failed";
        updateChecker.hasUpdate = false;
        dialog.open();
        var releaseButton = findByObjectName(dialog, "dialogOpenLatestReleaseButton");
        verify(releaseButton !== null);
    }

    function test_cancelCanOpenDialogAgain() {
        dialog.open();
        var closeButton = findByObjectName(dialog, "closeUpdateDialogButton");
        verify(closeButton !== null);
        closeButton.clicked();
        tryCompare(dialog, "visible", false, 500);
        dialog.open();
        tryCompare(dialog, "visible", true);
    }

    function test_actionButtonsAcrossTransferStates() {
        dialog.open();
        field("historyLoadButton").clicked();
        const action = field("selectedVersionButton");
        const pause = field("pauseTransfer");
        const start = field("installVersionButton");
        const confirm = field("confirmInstallButton");
        // idle：可下载，无暂停/安装按钮。
        compare(action.text, "下载更新包");
        verify(action.visible && action.enabled);
        verify(!pause.visible);
        verify(!start.visible);
        verify(!confirm.visible);
        compare(field("closeUpdateDialogButton").text, "关闭");
        // downloading：取消入口 + 后台继续关闭文案，安装入口隐藏。
        action.clicked();
        compare(updateChecker.download.state, "downloading");
        compare(action.text, "取消下载");
        verify(pause.visible);
        compare(pause.text, "暂停下载");
        verify(!start.visible);
        compare(field("closeUpdateDialogButton").text, "在后台继续");
        verify(!field("versionPicker").enabled);
        // paused：继续/取消仍可用。
        pause.clicked();
        compare(updateChecker.download.state, "paused");
        compare(pause.text, "继续下载");
        compare(action.text, "取消下载");
        compare(field("closeUpdateDialogButton").text, "关闭");
        // verifying：主操作禁用且显示校验中。
        updateChecker.download.state = "verifying";
        verify(!pause.visible);
        compare(action.text, "正在校验…");
        verify(!action.enabled);
        verify(!start.visible);
        // complete：打开文件夹 + 安装入口。
        updateChecker.download.state = "complete";
        updateChecker.download.installerReady = true;
        compare(dialog.installTarget, "3.1.13");
        compare(action.text, "打开文件夹");
        verify(start.visible);
        compare(start.text, "安装并重启");
        verify(field("installLater").visible);
        verify(field("installAfterTasks").visible);
        verify(field("installOnExit").visible);
        verify(!confirm.visible);
        // invalidated：撤销安装并回到重新下载。
        updateChecker.download.state = "invalidated";
        compare(dialog.installTarget, "");
        verify(!start.visible);
        compare(action.text, "重新下载");
        verify(action.enabled);
        // network：重试入口。
        updateChecker.download.state = "network";
        compare(action.text, "重试");
        // storage：重新下载入口。
        updateChecker.download.state = "storage";
        compare(action.text, "重新下载");
        // invalid：校验异常后重新下载。
        updateChecker.download.state = "invalid";
        compare(action.text, "重新下载");
        // cancelled：回到普通下载文案，提示可重新下载。
        updateChecker.download.state = "cancelled";
        compare(action.text, "下载更新包");
        verify(field("versionActionHint").text.includes("下载已取消"));
    }

    function test_closeDuringDownloadRestoresWithoutRedownload() {
        dialog.open();
        field("historyLoadButton").clicked();
        compare(updateChecker.downloadCalls, 0);
        field("selectedVersionButton").clicked();
        compare(updateChecker.downloadCalls, 1);
        compare(updateChecker.download.version, "3.1.13");
        // 下载中关闭走后台继续文案，服务状态保持。
        compare(field("closeUpdateDialogButton").text, "在后台继续");
        field("closeUpdateDialogButton").clicked();
        tryCompare(dialog, "visible", false, 500);
        compare(updateChecker.download.state, "downloading");
        dialog.open();
        tryCompare(dialog, "visible", true);
        wait(0);
        compare(updateChecker.download.state, "downloading");
        compare(updateChecker.downloadCalls, 1);
        compare(field("pauseTransfer").text, "暂停下载");
        compare(field("versionPicker").currentIndex, 0);
        compare(field("versionPicker").currentText.indexOf("3.1.13") >= 0, true);
    }

    function test_transferProgressMirrorsService() {
        startDownloadForSelected();
        const progress = field("downloadProgress");
        const hint = field("versionActionHint");
        const stats = field("transferStats");
        updateChecker.download.total = 120 * 1048576;
        updateChecker.download.received = 30 * 1048576;
        compare(progress.value, 0.25);
        verify(hint.text.includes("30.0"));
        verify(hint.text.includes("120.0"));
        verify(stats.text.includes("25%"));
        updateChecker.download.received = 90 * 1048576;
        compare(progress.value, 0.75);
        verify(hint.text.includes("90.0"));
        verify(stats.text.includes("75%"));
        verify(stats.text.includes("1.0 MiB/s"));
        verify(stats.text.includes("1:15"));
        updateChecker.download.pause();
        verify(stats.text.includes("75%"));
        verify(!stats.text.includes("MiB/s"));
    }

    function test_pauseResumeCancelRetryCycle() {
        startDownloadForSelected();
        const pause = field("pauseTransfer");
        const action = field("selectedVersionButton");
        pause.clicked();
        compare(updateChecker.download.state, "paused");
        compare(pause.text, "继续下载");
        pause.clicked();
        compare(updateChecker.download.state, "downloading");
        compare(pause.text, "暂停下载");
        action.clicked();
        compare(updateChecker.download.state, "cancelled");
        verify(field("versionActionHint").text.includes("下载已取消"));
        compare(updateChecker.downloadCalls, 1);
        action.clicked();
        compare(updateChecker.downloadCalls, 2);
        compare(updateChecker.download.state, "downloading");
    }

    function test_networkAndStorageErrorsProvideRetryEntry() {
        startDownloadForSelected();
        const action = field("selectedVersionButton");
        const hint = field("versionActionHint");
        updateChecker.download.state = "network";
        verify(hint.text.includes("下载中断"));
        verify(hint.text.includes("网络"));
        compare(action.text, "重试");
        action.clicked();
        compare(updateChecker.downloadCalls, 2);
        compare(updateChecker.download.state, "downloading");
        updateChecker.download.state = "storage";
        verify(hint.text.includes("无法保存"));
        compare(action.text, "重新下载");
        action.clicked();
        compare(updateChecker.downloadCalls, 3);
        updateChecker.download.state = "invalid";
        verify(hint.text.includes("校验异常"));
        compare(action.text, "重新下载");
        // 会话安装失败但传输态是 storage 时，安装失败文案由传输提示承担。
        updateChecker.session.state = "Failed";
        updateChecker.session.reason = "Storage";
        compare(field("sessionMessage").text, "");
    }

    function test_downgradeAndReinstallConfirmRiskNotices() {
        dialog.open();
        updateChecker.recentVersions = [
            {
                version: "3.1.11",
                older: true,
                size: 100,
                canInstall: true,
                assetUrl: "https://example.com/package"
            }
        ];
        updateChecker.download.version = "3.1.11";
        updateChecker.download.state = "complete";
        updateChecker.download.installerReady = true;
        wait(0);
        verify(field("versionActionHint").text.includes("备份"));
        field("installVersionButton").clicked();
        verify(dialog.confirmingInstall);
        compare(field("confirmInstallButton").text, "确认退出并安装");
        verify(field("versionActionHint").text.includes("将立即安装"));
        verify(field("versionActionHint").text.includes("重启"));
        field("installVersionButton").clicked();
        verify(!dialog.confirmingInstall);
        updateChecker.recentVersions = [
            {
                version: "3.1.12",
                current: true,
                size: 100,
                canInstall: true,
                assetUrl: "https://example.com/package"
            }
        ];
        updateChecker.download.version = "3.1.12";
        updateChecker.download.state = "complete";
        updateChecker.download.installerReady = true;
        wait(0);
        verify(field("versionActionHint").text.includes("重装"));
        field("installAfterTasks").clicked();
        verify(dialog.confirmingInstall);
        compare(field("confirmInstallButton").text, "确认预约");
        verify(field("versionActionHint").text.includes("将在任务完成后安装"));
        field("confirmInstallButton").clicked();
        compare(updateChecker.requestedInstall, "3.1.12");
        compare(updateChecker.requestedMode, "tasks");
    }

    function test_waitingInstallShowsScheduleMessage() {
        dialog.open();
        field("historyLoadButton").clicked();
        updateChecker.download.version = "3.1.13";
        updateChecker.download.state = "complete";
        updateChecker.download.installerReady = true;
        wait(0);
        field("installOnExit").clicked();
        field("confirmInstallButton").clicked();
        verify(updateChecker.session.waiting);
        verify(field("sessionMessage").text.includes("将在退出时安装"));
        verify(field("sessionMessage").text.includes("3.1.13"));
        verify(field("cancelSchedule").visible);
        verify(!field("versionPicker").enabled);
        field("cancelSchedule").clicked();
        verify(!updateChecker.session.waiting);
        updateChecker.session.waiting = true;
        updateChecker.session.scheduleMode = "tasks";
        updateChecker.session.pendingVersion = "3.1.13";
        updateChecker.session.state = "WaitingForTasks";
        wait(0);
        verify(field("sessionMessage").text.includes("将在任务完成后安装"));
        verify(field("cancelSchedule").visible);
        updateChecker.session.waiting = false;
        updateChecker.session.locked = true;
        updateChecker.session.pendingVersion = "3.1.13";
        wait(0);
        verify(field("sessionMessage").text.includes("正在准备安装"));
    }

    function test_failedInstallShowsRecoveryEntries() {
        dialog.open();
        field("historyLoadButton").clicked();
        const reasonExpect = {
            "Timeout": "超时",
            "Trust": "签名",
            "Storage": "下载目录",
            "Permission": "权限",
            "Compatibility": "分发类型",
            "invalid": "失效",
            "Busy": "导出"
        };
        for (const reason in reasonExpect) {
            updateChecker.session.state = "Failed";
            updateChecker.session.reason = reason;
            verify(field("sessionMessage").text.includes(reasonExpect[reason]), reason);
        }
        // Network 失败由传输区提示，会话区不重复展示。
        updateChecker.session.reason = "Network";
        compare(field("sessionMessage").text, "");
        for (const result of ["failed", "recoveryRequired", "rolledBack"]) {
            updateChecker.session.result = result;
            verify(field("repairReleaseButton").visible, result);
            verify(field("resultMessage").text.length > 0, result);
        }
        updateChecker.session.result = "completed";
        verify(!field("repairReleaseButton").visible);
        verify(field("resultMessage").text.includes("成功"));
        field("dismissResult").clicked();
        compare(updateChecker.session.result, "");
        // 安装启动失败写入 installError，提示可恢复入口文案。
        updateChecker.session.state = "Idle";
        updateChecker.download.version = "3.1.13";
        updateChecker.download.state = "complete";
        updateChecker.download.installerReady = true;
        updateChecker.installResult = "Trust";
        wait(0);
        compare(dialog.installTarget, "3.1.13");
        field("installVersionButton").clicked();
        verify(dialog.confirmingInstall);
        field("confirmInstallButton").clicked();
        verify(field("versionActionHint").text.includes("签名"));
    }

    function test_recoveryOutcomeUsesLocalizedGuidance() {
        dialog.open();
        // 使用已经加载的目录区分语言，独立核对失败提示不能宣称已恢复旧版。
        const english = dialog.title === "Update center";
        compare(dialog.title, english ? "Update center" : "更新中心");
        const message = field("resultMessage"); // 安装事务的最终结果。
        const repair = field("repairReleaseButton"); // 需要用户处理时提供的修复入口。
        updateChecker.session.state = "RecoveryRequired";
        updateChecker.session.result = "recoveryRequired";
        compare(message.text, english ? "Update incomplete. Check the log, back up your settings and download the installer from the release page to repair the app." : "升级未完成。请查看日志，备份配置后从发布页下载修复。");
        verify(repair.visible);
        updateChecker.session.state = "RolledBack";
        updateChecker.session.result = "rolledBack";
        compare(message.text, english ? "The new version could not start. The previous version has been restored." : "新版本启动失败，已恢复原版本。");
        verify(repair.visible);
        updateChecker.session.state = "Completed";
        updateChecker.session.result = "completed";
        compare(message.text, english ? "Update successful. You are running 3.1.12." : "更新成功，当前版本 3.1.12。");
        verify(!repair.visible);
        field("dismissResult").clicked();
        verify(!message.visible);
    }

    function test_updateTranslationCatalogsCoverKeyStrings() {
        const enUrl = Qt.resolvedUrl("../../resources/translations/translations_easykiconverter_en.ts");
        const zhUrl = Qt.resolvedUrl("../../resources/translations/translations_easykiconverter_zh_CN.ts");
        // 文件存在由 XmlListModel 解析就绪证明；避免 CWD 相对断言导致测试工作目录依赖。
        const en = readCatalog(enUrl);
        const zh = readCatalog(zhUrl);
        waitCatalogReady(en);
        waitCatalogReady(zh);
        compare(en.count, zh.count);
        verify(en.count >= 20, "en contexts " + en.count);
        const rep = contextNameRepeater;
        const enNames = collectContextNames(en, rep);
        const zhNames = collectContextNames(zh, rep);
        verify(enNames.indexOf("MainWindow") >= 0, "en MainWindow context");
        verify(zhNames.indexOf("MainWindow") >= 0, "zh MainWindow context");
        const keys = ["更新中心", "下载更新包", "暂停下载", "继续下载", "取消下载", "重新下载", "重试", "确认预约", "安装并重启", "安装包已失效，请刷新后重新下载。", "下载中断，请检查网络后重试。", "无法保存，请检查下载目录和可用空间。", "回退到旧版前请备份配置。旧版可能无法读取新版数据。", "将重装当前版本。", "将在任务完成后安装 %1。", "将在退出时安装 %1。"];
        for (const key of keys) {
            verify(qsTranslate("MainWindow", key).length > 0, "qsTranslate " + key);
        }
        verify(qsTranslate("MainWindow", "将在任务完成后安装 %1。").arg("3.1.13").includes("3.1.13"));
        // 键级双语翻译非空：本地 XHR 可读时强校验；否则用目录结构 + 消息样本证明翻译条目非空。
        const enText = tryReadText(enUrl);
        const zhText = tryReadText(zhUrl);
        if (enText.length > 0 && zhText.length > 0) {
            for (const key of keys) {
                verify(catalogTranslation(enText, key).length > 0, "en missing " + key);
                verify(catalogTranslation(zhText, key).length > 0, "zh missing " + key);
            }
        } else {
            const enSample = readMessageSample(enUrl);
            const zhSample = readMessageSample(zhUrl);
            waitCatalogReady(enSample);
            waitCatalogReady(zhSample);
            verify(enSample.count > 0 && zhSample.count > 0, "message samples");
            sampleRepeater.model = enSample;
            wait(0);
            verify(sampleRepeater.count > 0);
            for (let i = 0; i < Math.min(5, sampleRepeater.count); ++i) {
                const row = sampleRepeater.itemAt(i);
                verify(row.src.length > 0, "en sample source " + i);
                verify(row.tr.length > 0, "en sample translation " + i);
            }
            sampleRepeater.model = zhSample;
            wait(0);
            // zh_CN 源语言即显示语言，部分条目 translation 为空（unfinished）属预期。
            for (let i = 0; i < Math.min(5, sampleRepeater.count); ++i) {
                const row = sampleRepeater.itemAt(i);
                verify(row.src.length > 0, "zh sample source " + i);
            }
        }
    }

    Repeater {
        id: contextNameRepeater
        Item {
            property string ctxName: model.ctxName
        }
    }

    Repeater {
        id: sampleRepeater
        Item {
            property string src: model.src
            property string tr: model.tr
        }
    }

    function test_themeBindingsForStatusAndHintColors() {
        const previous = AppStyle.isDarkMode;
        try {
            dialog.open();
            field("historyLoadButton").clicked();
            updateChecker.recentVersions = [
                {
                    version: "3.1.11",
                    older: true,
                    size: 100,
                    canInstall: true,
                    assetUrl: "https://example.com/package"
                }
            ];
            wait(0);
            for (const dark of [false, true]) {
                AppStyle.isDarkMode = dark;
                const hint = field("versionActionHint");
                compare(hint.color, dark ? AppStyle.colors.warning : AppStyle.colors.warningDark);
                updateChecker.statusText = "failed";
                wait(0);
                compare(field("checkStatus").color, AppStyle.colors.danger);
                updateChecker.statusText = "update_available";
                wait(0);
                compare(field("checkStatus").color, AppStyle.colors.textPrimary);
                updateChecker.download.version = "3.1.11";
                updateChecker.download.state = "complete";
                updateChecker.download.installerReady = true;
                wait(0);
                compare(field("selectedVersionButton").backgroundColor, AppStyle.colors.primary);
                updateChecker.download.state = "downloading";
                wait(0);
                compare(field("selectedVersionButton").backgroundColor, AppStyle.colors.danger);
                compare(field("downloadProgress").color, AppStyle.colors.border);
            }
        } finally {
            AppStyle.isDarkMode = previous;
        }
    }

    function test_longVersionNameDetailStaysInScroll() {
        dialog.open();
        // 长版本名触发“目标版本”详情行；长说明与小窗裁剪由 test_reinstallAndInternationalLongText 覆盖。
        updateChecker.recentVersions = [
            {
                version: "3.1.13-beta.1+build.1234567890.very.long.target",
                size: 1048576,
                canInstall: true,
                assetUrl: "https://example.com/package"
            }
        ];
        wait(0);
        field("versionPicker").currentIndex = 0;
        wait(0);
        const details = field("versionPackageDetails");
        verify(details.text.indexOf("1.0 MiB") >= 0, "details " + details.text);
        const originalWidth = width;
        try {
            width = 380;
            wait(0);
            const contents = field("updateScroll");
            verify(details.width <= contents.width + 2, "details width " + details.width + " scroll " + contents.width);
            verify(field("versionPicker").width <= contents.width + 40, "picker " + field("versionPicker").width);
            verify(dialog.dialogBox.width <= width, "dialogBox " + dialog.dialogBox.width);
        } finally {
            width = originalWidth;
        }
    }
}
