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
        function installVersion(version) {
            requestedInstall = version;
            return "busy";
        }
        property QtObject download: QtObject {
            property bool installerReady: false
            property int bytesPerSecond: 1048576
            property int remainingSeconds: 75
            property int rechecks: 0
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
        function downloadVersion(version) {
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
}
