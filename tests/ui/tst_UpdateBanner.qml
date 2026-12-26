import QtQuick
import QtTest
import "../../src/ui/qml/styles"
import "../../src/ui/qml/components"

TestCase {
    name: "UpdateBanner"
    width: 720
    height: 120
    visible: true
    when: windowShown

    QtObject {
        id: updateChecker
        property var session: null
        property var download: null
        property bool checking: false
        property bool hasUpdate: true
        property bool dismissed: false
        property string statusText: "update_available"
        property string currentVersion: "3.1.12"
        property string latestVersion: "3.1.13"
        property string releaseName: "EasyKiConverter 3.1.13"
        property string releaseUrl: "https://example.com/release"
        property string assetUrl: "https://example.com/package"
        property string error: ""
        property int dismissCount: 0
        property int ignoreCount: 0
        property int checkCount: 0
        function dismissUpdate() {
            dismissCount++;
        }
        function ignoreUpdate() {
            ignoreCount++;
        }
        function checkForUpdates() {
            checkCount++;
        }
    }

    UpdateBanner {
        id: banner
        width: parent.width
        updateChecker: updateChecker
    }

    function init() {
        updateChecker.session = null;
        updateChecker.download = null;
        updateChecker.checking = false;
        updateChecker.hasUpdate = true;
        updateChecker.dismissed = false;
        updateChecker.statusText = "update_available";
        updateChecker.assetUrl = "https://example.com/package";
        updateChecker.error = "";
        updateChecker.dismissCount = 0;
        updateChecker.ignoreCount = 0;
        updateChecker.checkCount = 0;
        wait(0);
    }

    function findByObjectName(item, objectName) {
        if (!item)
            return null;
        if (item.objectName === objectName)
            return item;
        for (var i = 0; i < item.children.length; ++i) {
            var child = findByObjectName(item.children[i], objectName);
            if (child)
                return child;
        }
        return null;
    }

    function button(name) {
        var result = findByObjectName(banner, name);
        verify(result !== null, name + " should be discoverable");
        return result;
    }

    function test_updateActionsAreVisible() {
        compare(banner.visible, true);
        compare(button("remindLaterButton").visible, true);
        compare(button("ignoreVersionButton").visible, true);
    }

    function test_remindLaterAndIgnoreCallService() {
        button("remindLaterButton").clicked();
        button("ignoreVersionButton").clicked();
        compare(updateChecker.dismissCount, 1);
        compare(updateChecker.ignoreCount, 1);
    }

    function test_matchingPackageChangesActionLabel() {
        compare(button("updateActionButton").text, "下载更新包");
        updateChecker.assetUrl = "";
        compare(button("updateActionButton").text, "打开 Release 页面");
    }

    SignalSpy {
        id: centerSpy
        target: banner
        signalName: "openCenter"
    }

    function test_backgroundTransferAndResultNotification() {
        centerSpy.clear();
        updateChecker.hasUpdate = false;
        updateChecker.session = {
            result: "",
            waiting: false,
            locked: false,
            state: "Downloading"
        };
        updateChecker.download = {
            state: "downloading",
            version: "3.1.14"
        };
        compare(banner.visible, true);
        verify(button("updateBannerTitle").text.includes("3.1.14"));
        button("updateActionButton").clicked();
        compare(centerSpy.count, 1);
        updateChecker.download = null;
        updateChecker.session = {
            result: "completed",
            waiting: false,
            locked: false,
            state: "Completed"
        };
        verify(button("updateBannerTitle").text.includes("成功"));
        compare(button("ignoreVersionButton").visible, false);
        updateChecker.session = {
            result: "rolledBack",
            waiting: false,
            locked: false,
            state: "RolledBack"
        };
        verify(button("updateBannerTitle").text.includes("恢复"));
        updateChecker.session = {
            result: "recoveryRequired",
            waiting: false,
            locked: false,
            state: "RecoveryRequired"
        };
        verify(button("updateBannerTitle").text.includes("修复"));
        updateChecker.session = {
            result: "",
            waiting: true,
            locked: false,
            state: "WaitingForTasks",
            pendingVersion: "3.1.15"
        };
        verify(button("updateBannerTitle").text.includes("3.1.15"));
    }

    function test_failedStateShowsRetry() {
        updateChecker.hasUpdate = false;
        updateChecker.statusText = "failed";
        updateChecker.error = "offline";
        wait(0);
        compare(button("updateActionButton").text, "重试");
        button("updateActionButton").clicked();
        compare(updateChecker.checkCount, 1);
    }

    function readCatalog(url) {
        // XmlListModel 解析 .ts 的 context 列表。
        return Qt.createQmlObject("import QtQuick\nimport QtQml.XmlListModel 6.0\nXmlListModel {\n    source: " + JSON.stringify(String(url)) + "\n    query: \"/TS/context\"\n    XmlListModelRole { name: \"ctxName\"; elementName: \"name\" }\n}", banner);
    }

    function readMessageSample(url) {
        // 取目录中首个 context 的 message 样本，核对 source/translation 非空。
        return Qt.createQmlObject("import QtQuick\nimport QtQml.XmlListModel 6.0\nXmlListModel {\n    source: " + JSON.stringify(String(url)) + "\n    query: \"/TS/context/message\"\n    XmlListModelRole { name: \"src\"; elementName: \"source\" }\n    XmlListModelRole { name: \"tr\"; elementName: \"translation\" }\n}", banner);
    }

    function waitCatalogReady(model) {
        tryCompare(model, "status", 1, 3000);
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

    function test_transferStateSummariesStayInSync() {
        updateChecker.hasUpdate = false;
        // 生产中 session 始终存在；仅 download 时动作键仍是下载文案，打开入口仍走更新中心。
        updateChecker.session = {
            result: "",
            waiting: false,
            locked: false,
            state: "Downloading",
            pendingVersion: "3.1.14"
        };
        const cases = [
            {
                state: "paused",
                expect: "下载已暂停",
                problem: false
            },
            {
                state: "downloading",
                expect: "正在下载 3.1.14",
                problem: false
            },
            {
                state: "verifying",
                expect: "正在校验",
                problem: false
            },
            {
                state: "complete",
                expect: "已下载 3.1.14",
                problem: false
            },
            {
                state: "invalidated",
                expect: "安装包已失效",
                problem: true
            },
            {
                state: "invalid",
                expect: "下载未完成",
                problem: true
            },
            {
                state: "network",
                expect: "下载未完成",
                problem: true
            },
            {
                state: "storage",
                expect: "下载未完成",
                problem: true
            }
        ];
        for (const item of cases) {
            updateChecker.download = {
                state: item.state,
                version: "3.1.14"
            };
            wait(0);
            compare(banner.visible, true, item.state);
            verify(button("updateBannerTitle").text.includes(item.expect), item.state + " -> " + button("updateBannerTitle").text);
            compare(button("updateActionButton").text, "更新中心", item.state);
            if (item.problem)
                compare(banner.accent, AppStyle.colors.danger, item.state);
            else
                compare(banner.accent, AppStyle.colors.primary, item.state);
        }
        // 无 session 对象时动作键回落为下载文案，点击仍打开更新中心。
        updateChecker.session = null;
        updateChecker.download = {
            state: "downloading",
            version: "3.1.14"
        };
        wait(0);
        compare(button("updateActionButton").text, "下载更新包");
    }

    function test_waitingAndResultRecoverySummaries() {
        updateChecker.hasUpdate = false;
        updateChecker.session = {
            result: "",
            waiting: true,
            locked: false,
            state: "WaitingForTasks",
            pendingVersion: "3.1.15",
            scheduleMode: "tasks"
        };
        wait(0);
        verify(button("updateBannerTitle").text.includes("已预约安装 3.1.15"));
        updateChecker.session = {
            result: "",
            waiting: false,
            locked: true,
            state: "Preparing",
            pendingVersion: "3.1.15",
            scheduleMode: ""
        };
        wait(0);
        verify(button("updateBannerTitle").text.includes("正在准备安装 3.1.15"));
        updateChecker.session = {
            result: "failed",
            waiting: false,
            locked: false,
            state: "Failed",
            reason: "Timeout",
            pendingVersion: "3.1.15"
        };
        wait(0);
        verify(button("updateBannerTitle").text.includes("修复"));
        compare(banner.accent, AppStyle.colors.danger);
        updateChecker.session = {
            result: "completed",
            waiting: false,
            locked: false,
            state: "Completed",
            pendingVersion: "3.1.15"
        };
        wait(0);
        compare(banner.accent, AppStyle.colors.success);
        verify(button("updateBannerTitle").text.includes("成功"));
        compare(button("dismissUpdateResult").visible, true);
    }

    function test_recoveryOverridesCompletedTransferAndCheckFailure() {
        const previous = AppStyle.isDarkMode; // 测试结束恢复全局主题。
        try {
            updateChecker.statusText = "failed";
            updateChecker.download = {
                state: "complete",
                version: "3.1.14"
            };
            updateChecker.session = {
                result: "recoveryRequired",
                waiting: false,
                locked: false,
                state: "RecoveryRequired"
            };
            const action = button("updateActionButton"); // 查看恢复详情，不能触发检查重试。
            const english = qsTranslate("MainWindow", "更新中心") === "Update center"; // 核对当前目录中的实际文案。
            for (const dark of [false, true]) {
                AppStyle.isDarkMode = dark;
                compare(button("updateBannerTitle").text, english ? "Update incomplete. Repair required." : "升级未完成，需要修复。");
                compare(banner.accent, AppStyle.colors.danger);
                compare(action.text, english ? "Update center" : "更新中心");
                verify(button("dismissUpdateResult").visible);
                verify(!button("ignoreVersionButton").visible);
                centerSpy.clear();
                action.clicked();
                compare(centerSpy.count, 1);
                compare(updateChecker.checkCount, 0);
            }
        } finally {
            AppStyle.isDarkMode = previous;
        }
    }

    function test_themeAccentAndSurfaceFollowAppStyle() {
        const previous = AppStyle.isDarkMode;
        try {
            for (const dark of [false, true]) {
                AppStyle.isDarkMode = dark;
                wait(0);
                compare(banner.color, AppStyle.colors.surface);
                compare(banner.border.color, AppStyle.colors.border);
                compare(button("updateActionButton").backgroundColor, AppStyle.colors.primary);
                updateChecker.hasUpdate = false;
                updateChecker.statusText = "failed";
                updateChecker.error = "offline";
                wait(0);
                compare(banner.accent, AppStyle.colors.danger);
                compare(button("updateActionButton").backgroundColor, AppStyle.colors.infoSurface);
                updateChecker.statusText = "update_available";
                updateChecker.hasUpdate = true;
                updateChecker.error = "";
                wait(0);
                compare(banner.accent, AppStyle.colors.primary);
            }
        } finally {
            AppStyle.isDarkMode = previous;
        }
    }

    function test_translationCatalogsCoverBannerKeys() {
        const enUrl = Qt.resolvedUrl("../../resources/translations/translations_easykiconverter_en.ts");
        const zhUrl = Qt.resolvedUrl("../../resources/translations/translations_easykiconverter_zh_CN.ts");
        // 文件存在由 XmlListModel 解析就绪证明；避免 CWD 相对断言导致测试工作目录依赖。
        const en = readCatalog(enUrl);
        const zh = readCatalog(zhUrl);
        waitCatalogReady(en);
        waitCatalogReady(zh);
        compare(en.count, zh.count);
        bannerNameRepeater.model = en;
        wait(0);
        let sawMainWindow = false;
        for (let i = 0; i < bannerNameRepeater.count; ++i) {
            if (bannerNameRepeater.itemAt(i).ctxName === "MainWindow")
                sawMainWindow = true;
        }
        verify(sawMainWindow, "en MainWindow context");
        const keys = ["稍后提醒", "忽略此版本", "更新中心", "知道了", "重试", "下载更新包", "正在下载 %1", "已下载 %1", "安装包已失效，请刷新后重新下载。", "已预约安装 %1", "更新成功，当前版本 %1。"];
        for (const key of keys)
            verify(qsTranslate("MainWindow", key).length > 0, "qsTranslate " + key);
        verify(qsTranslate("MainWindow", "已下载 %1").arg("3.1.14").includes("3.1.14"));
        const enText = tryReadText(enUrl);
        const zhText = tryReadText(zhUrl);
        if (enText.length > 0 && zhText.length > 0) {
            for (const key of keys) {
                verify(catalogTranslation(enText, key).length > 0, "en missing " + key);
                verify(catalogTranslation(zhText, key).length > 0, "zh missing " + key);
            }
        } else {
            const sample = readMessageSample(enUrl);
            waitCatalogReady(sample);
            sampleRepeater.model = sample;
            wait(0);
            verify(sampleRepeater.count > 0);
            for (let i = 0; i < Math.min(5, sampleRepeater.count); ++i) {
                verify(sampleRepeater.itemAt(i).src.length > 0, "en sample source " + i);
                verify(sampleRepeater.itemAt(i).tr.length > 0, "en sample translation " + i);
            }
            const zhSample = readMessageSample(zhUrl);
            waitCatalogReady(zhSample);
            sampleRepeater.model = zhSample;
            wait(0);
            for (let i = 0; i < Math.min(5, sampleRepeater.count); ++i)
                verify(sampleRepeater.itemAt(i).src.length > 0, "zh sample source " + i);
        }
    }

    Repeater {
        id: bannerNameRepeater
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

    function test_narrowBannerKeepsTitleAndActions() {
        const originalWidth = width;
        try {
            for (const w of [360, 480, 720]) {
                width = w;
                compare(banner.width, w);
                verify(banner.visible);
                verify(banner.implicitHeight > 0);
                const title = button("updateBannerTitle");
                const action = button("updateActionButton");
                // 列数切换后，等待外层网格及嵌套布局均刷新，避免读到前一帧宽度。
                tryVerify(() => title.width > 0 && title.mapToItem(banner, title.width, 0).x <= w && action.width > 0 && action.mapToItem(banner, action.width, 0).x <= w);
                verify(title.text.length > 0);
                verify(title.width <= w, "title width " + title.width + " > " + w);
                verify(action.width <= w, "action width " + action.width + " > " + w);
                verify(button("remindLaterButton").visible);
                verify(button("ignoreVersionButton").visible);
            }
            // 最窄尺寸仍应换行且按钮可点。
            width = 320;
            const narrowTitle = button("updateBannerTitle"); // 验证标题实际右边界在横幅内。
            tryVerify(() => narrowTitle.width > 0 && narrowTitle.mapToItem(banner, narrowTitle.width, 0).x <= width);
            verify(button("updateBannerTitle").text.length > 0);
            verify(button("updateBannerTitle").implicitHeight > 0);
            verify(button("updateActionButton").visible);
            verify(button("remindLaterButton").visible);
        } finally {
            width = originalWidth;
        }
    }
}
