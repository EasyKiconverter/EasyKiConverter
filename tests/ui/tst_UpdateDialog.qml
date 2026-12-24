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
        function installVersion(version) {
            requestedInstall = version
            return "busy"
        }
        property QtObject download: QtObject {
            property bool installerReady: false
            property string state: "idle"
            property string version: ""
            property int received: 25
            property int total: 100
            function cancel() { state = "cancelled" }
        }
        function downloadVersion(version) {
            download.version = version
            download.state = "downloading"
        }
        property string historyStatus: "idle"
        property var recentVersions: []
        function loadRecentVersions() {
            historyStatus = "ready"
            recentVersions = [
                {version: "3.1.13", size: 100, assetUrl: "https://example.com/package"},
                {version: "3.1.12", current: true},
                {version: "3.1.11", older: true}
            ]
        }
        property bool changedAutoCheck: false
        function checkForUpdates() { checkCount++ }
        function setAutoCheckEnabled(enabled) { changedAutoCheck = true; autoCheckEnabled = enabled }
    }

    UpdateDialog {
        id: dialog
        updateChecker: updateChecker
    }

    function findByObjectName(item, objectName) {
        if (!item)
            return null
        if (item.objectName === objectName)
            return item
        var children = item.children || []
        if (children.length === 0 && item.contentItem)
            children = [item.contentItem]
        for (var i = 0; i < children.length; ++i) {
            var child = findByObjectName(children[i], objectName)
            if (child)
                return child
        }
        return null
    }

    function init() {
        dialog.close()
        updateChecker.statusText = "update_available"
        updateChecker.checking = false
        updateChecker.hasUpdate = true
        updateChecker.checkCount = 0
        updateChecker.requestedInstall = ""
        updateChecker.download.installerReady = false
        updateChecker.download.state = "idle"
        updateChecker.historyStatus = "idle"
        updateChecker.recentVersions = []
        wait(0)
    }

    function test_versionControlsFollowTheme() {
        const previous = AppStyle.isDarkMode
        try {
            dialog.open()
            const history = findByObjectName(dialog, "historyLoadButton")
            history.clicked()
            const picker = findByObjectName(dialog, "versionPicker")
            const action = findByObjectName(dialog, "selectedVersionButton")
            const progress = findByObjectName(dialog, "downloadProgress")
            for (const dark of [false, true]) {
                AppStyle.isDarkMode = dark
                compare(history.backgroundColor, AppStyle.colors.infoSurface)
                compare(picker.background.color, AppStyle.colors.surface)
                compare(picker.background.radius, AppStyle.radius.md)
                compare(picker.popup.background.color, AppStyle.colors.surface)
                compare(action.backgroundColor, AppStyle.colors.primary)
                compare(progress.color, AppStyle.colors.border)
            }
            picker.popup.open()
            tryCompare(picker.popup, "visible", true)
            compare(picker.displayText, "3.1.13")
            picker.popup.close()
            action.clicked()
            compare(action.backgroundColor, AppStyle.colors.danger)
            action.clicked()
        } finally {
            AppStyle.isDarkMode = previous
        }
    }

    function test_versionDialogOpensFromVersionContext() {
        dialog.open()
        tryCompare(dialog, "visible", true)
        verify(findByObjectName(dialog, "dialogUpdateActionButton") !== null)
        verify(findByObjectName(dialog, "dialogViewReleaseButton") !== null)
    }

    function test_selectRecentVersionWithoutUpdating() {
        dialog.open()
        const picker = findByObjectName(dialog, "versionPicker")
        const hint = findByObjectName(dialog, "versionActionHint")
        const action = findByObjectName(dialog, "selectedVersionButton")
        compare(picker.count, 0)
        findByObjectName(dialog, "historyLoadButton").clicked()
        tryCompare(picker, "count", 3)
        compare(action.text, "下载更新包")
        picker.currentIndex = 1
        verify(hint.text.indexOf("重装") >= 0)
        picker.currentIndex = 2
        verify(hint.text.indexOf("备份") >= 0)
        compare(action.text, "发布页")
        compare(updateChecker.checkCount, 0)
    }

    function test_targetDetailsAndFallback() {
        dialog.open()
        findByObjectName(dialog, "historyLoadButton").clicked()
        const action = findByObjectName(dialog, "selectedVersionButton")
        const hint = findByObjectName(dialog, "versionActionHint")
        const picker = findByObjectName(dialog, "versionPicker")
        updateChecker.recentVersions = [
            {version: "3.1.11", older: true, size: 1048576, fileName: "old.exe", published: "2026-12-01", assetUrl: "https://example.com/old.exe"},
            {version: "3.1.12", current: true, size: 100, assetUrl: "https://example.com/current.exe"},
            {version: "3.1.10", older: true, downloadReason: "rateLimited"},
            {version: "3.1.9", downloadReason: "identity"},
            {version: "3.1.8", downloadReason: "metadata", assetUrl: "https://example.com/package"}
        ]
        picker.currentIndex = 0
        compare(action.text, "下载旧版")
        compare(findByObjectName(dialog, "versionPackageDetails").text, "2026-12-01 · old.exe · 1.0 MiB")
        picker.currentIndex = 1
        compare(action.text, "下载重装包")
        picker.currentIndex = 2
        compare(action.text, "发布页")
        verify(hint.text.includes("限流") && hint.text.includes("备份"))
        picker.currentIndex = 3
        verify(hint.text.includes("安装类型"))
        picker.currentIndex = 4
        compare(action.text, "浏览器下载")
        verify(hint.text.includes("校验"))
    }

    function test_downloadCanBeCancelledAndRetried() {
        dialog.open()
        findByObjectName(dialog, "historyLoadButton").clicked()
        const action = findByObjectName(dialog, "selectedVersionButton")
        const picker = findByObjectName(dialog, "versionPicker")
        action.clicked()
        compare(updateChecker.download.version, "3.1.13")
        compare(action.text, "取消下载")
        compare(picker.enabled, false)
        compare(findByObjectName(dialog, "downloadProgress").value, 0.25)
        action.clicked()
        compare(updateChecker.download.state, "cancelled")
        compare(picker.enabled, true)
        action.clicked()
        updateChecker.download.state = "complete"
        compare(action.text, "打开文件夹")
        picker.currentIndex = 1
        compare(action.text, "发布页")
    }

    function test_installRequiresMatchingTargetAndConfirmation() {
        dialog.open()
        findByObjectName(dialog, "historyLoadButton").clicked()
        const picker = findByObjectName(dialog, "versionPicker")
        const start = findByObjectName(dialog, "installVersionButton")
        const confirm = findByObjectName(dialog, "confirmInstallButton")
        const hint = findByObjectName(dialog, "versionActionHint")
        updateChecker.download.version = "3.1.13"
        updateChecker.download.state = "complete"
        compare(dialog.installTarget, "")
        updateChecker.download.installerReady = true
        compare(dialog.installTarget, "3.1.13")
        start.clicked()
        verify(hint.text.includes("3.1.13"))
        compare(updateChecker.requestedInstall, "")
        start.clicked()
        verify(!dialog.confirmingInstall)
        start.clicked()
        picker.currentIndex = 1
        compare(dialog.installTarget, "")
        picker.currentIndex = 0
        verify(!dialog.confirmingInstall)
        start.clicked()
        confirm.clicked()
        compare(updateChecker.requestedInstall, "3.1.13")
        verify(hint.text.includes("导出"))
        verify(!dialog.confirmingInstall)
    }

    function test_manualCheckUsesUpdateService() {
        dialog.open()
        var action = findByObjectName(dialog, "dialogUpdateActionButton")
        verify(action !== null)
        action.clicked()
        compare(updateChecker.checkCount, 1)
    }

    function test_failedCheckProvidesReleasePageAction() {
        updateChecker.statusText = "failed"
        updateChecker.hasUpdate = false
        dialog.open()
        var releaseButton = findByObjectName(dialog, "dialogOpenLatestReleaseButton")
        verify(releaseButton !== null)
    }

    function test_cancelCanOpenDialogAgain() {
        dialog.open()
        var closeButton = findByObjectName(dialog, "closeUpdateDialogButton")
        verify(closeButton !== null)
        closeButton.clicked()
        tryCompare(dialog, "visible", false, 500)
        dialog.open()
        tryCompare(dialog, "visible", true)
    }
}
