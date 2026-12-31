import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import QtQuick.Window
import QtQuick.Effects
import QtQml.Models
import "styles"
import "components"
import EasyKiconverter_Cpp_Version 1.0

Item {
    id: window
    focus: true
    // 连接到 ViewModel
    property var componentListController: componentListViewModel
    property var exportSettingsController: exportSettingsViewModel
    property var exportProgressController: exportProgressViewModel
    property var exportTargetController: exportTargetModel
    property var importSourceController: importSourceModel
    property var themeController: themeSettingsViewModel
    property var updateChecker: updateCheckerService
    // 升级准备期间暂停工作区交互，更新中心本身仍可取消准备。
    readonly property bool updateLocked: !!updateChecker && !!updateChecker.session && updateChecker.session.locked
    onUpdateLockedChanged: {
        if (updateLocked && updateChecker.session.state === "Preparing" && !updateDialog.visible)
            updateDialog.open();
    }
    // 对话框引用（供 SidebarPanel 等子组件访问）
    property alias outputFolderDialog: outputFolderDialog
    property alias cacheFolderDialog: cacheFolderDialog
    property alias bomFileDialog: bomFileDialog
    // 窗口状态属性
    readonly property bool isMaximized: Window.window ? (Window.window.visibility === Window.Maximized || Window.window.visibility === Window.FullScreen) : false
    readonly property int windowRadius: isMaximized ? 0 : AppStyle.radius.lg
    readonly property int calculatedMinimumWindowWidth: ResponsiveHelper.minimumWindowWidth
    // 响应式布局模式
    readonly property bool isSidebarMode: ResponsiveHelper.isAtLeastMedium
    property bool sidebarCollapsed: false
    // 交互状态
    // 输入目标内容类型：component=在线元件，library=文件库
    readonly property string inputContentKind: importSourceModel ? importSourceModel.currentContentKind : "component"
    // 是否展示 EasyEDA 元件输入卡片（手动编号 / BOM）；仅 component 类型为真
    readonly property bool showComponentInput: importSourceModel ? importSourceModel.showComponentInput : false
    // 是否展示符号库导入卡片；仅 library 类型为真
    readonly property bool showLibraryImport: importSourceModel ? importSourceModel.showLibraryImport : false
    // 滚动跟踪（用于 compact 模式下的 sticky bar）
    property bool compactScrolledPastThreshold: false
    // 紧凑布局中悬浮进度栏的当前透明度。
    property real stickyBarOpacity: 0
    readonly property bool compactStickyActive: {
        var pc = window.exportProgressController;
        return !window.isSidebarMode && window.compactScrolledPastThreshold && pc && (pc.isExporting || pc.hasCompletedExport);
    }
    // 返回当前工作区使用的主滚动视图。
    function mainFlickable() {
        return workspaceFlickable;
    }

    // 将目标滚动位置限制在有效内容范围内。
    function clampScroll(targetY) {
        var flickable = mainFlickable();
        if (!flickable) {
            return 0;
        }
        var maxY = Math.max(0, flickable.contentHeight - flickable.height);
        return Math.max(0, Math.min(maxY, targetY));
    }

    // 停止当前滚动并回到工作区顶部。
    function scrollToTop() {
        var flickable = mainFlickable();
        if (flickable) {
            flickable.cancelFlick();
            flickable.contentY = 0;
        }
    }

    // 侧边栏恢复后异步重置工作区滚动位置。
    function resetWorkspaceAfterSidebarRestore() {
        if (window.isSidebarMode && !window.sidebarCollapsed) {
            Qt.callLater(scrollToTop);
        }
    }

    onIsSidebarModeChanged: resetWorkspaceAfterSidebarRestore()
    onSidebarCollapsedChanged: resetWorkspaceAfterSidebarRestore()
    // 将工作区滚动到内容底部。
    function scrollToBottom() {
        var flickable = mainFlickable();
        if (flickable) {
            flickable.contentY = clampScroll(flickable.contentHeight);
        }
    }

    // 按页面增量滚动工作区。
    function scrollPage(deltaPages) {
        var flickable = mainFlickable();
        if (flickable) {
            flickable.contentY = clampScroll(flickable.contentY + flickable.height * deltaPages);
        }
    }
    // 当前语言标识（从 LanguageManager 获取初始值）
    property string currentLanguage: LanguageManager ? (LanguageManager.instance ? LanguageManager.instance().currentLanguage : "zh_CN") : "zh_CN"
    // 监听 LanguageManager 的语言切换信号
    Connections {
        target: LanguageManager && LanguageManager.instance ? LanguageManager.instance() : null
        // 语言管理器切换语言后更新窗口当前语言标识。
        function onLanguageChanged(language) {
            currentLanguage = language;
        }
    }
    Shortcut {
        sequence: "Home"
        context: Qt.ApplicationShortcut
        onActivated: scrollToTop()
    }

    Shortcut {
        sequence: "End"
        context: Qt.ApplicationShortcut
        onActivated: scrollToBottom()
    }

    Shortcut {
        sequence: "PageUp"
        context: Qt.ApplicationShortcut
        onActivated: scrollPage(-1)
    }

    Shortcut {
        sequence: "PgUp"
        context: Qt.ApplicationShortcut
        onActivated: scrollPage(-1)
    }

    Shortcut {
        sequence: "PageDown"
        context: Qt.ApplicationShortcut
        onActivated: scrollPage(1)
    }

    Shortcut {
        sequence: "PgDown"
        context: Qt.ApplicationShortcut
        onActivated: scrollPage(1)
    }

    Keys.onPressed: event => {
        if (event.key === Qt.Key_PageUp) {
            scrollPage(-1);
            event.accepted = true;
        } else if (event.key === Qt.Key_PageDown) {
            scrollPage(1);
            event.accepted = true;
        }
    }

    // 绑定 AppStyle.isDarkMode 到 themeController.isDarkMode
    Binding {
        target: AppStyle
        property: "isDarkMode"
        value: themeController ? themeController.isDarkMode : false
    }
    // 将窗口实际尺寸写入 ResponsiveHelper，驱动断点系统
    Binding {
        target: ResponsiveHelper
        property: "windowWidth"
        value: window.width
    }

    Binding {
        target: ResponsiveHelper
        property: "windowHeight"
        value: window.height
    }
    // 从 FolderDialog URL 中提取本地路径（由后端 QUrl 处理编码和 UNC 主机）
    function urlToLocalPath(url) {
        if (!url || !fileUtils)
            return "";
        return fileUtils.urlToLocalPath(url);
    }

    // 将本地路径转换为 FolderDialog 所需的 file URL（由后端完整编码）。
    function localPathToFileUrl(path) {
        if (!path || !fileUtils)
            return "";
        return fileUtils.localPathToFileUrl(path);
    }

    // BOM 文件选择对话框
    FileDialog {
        id: bomFileDialog
        title: qsTr("选择 BOM 文件")
        nameFilters: ["Supported files (*.txt *.csv *.xlsx *.xls)", "Text files (*.txt)", "CSV files (*.csv)", "Excel files (*.xlsx *.xls)", "All files (*.*)"]
        onAccepted: {
            if (!window.updateLocked)
                componentListController.selectBomFile(selectedFile);
        }
    }
    // 保持所有路径都来自显式选择，切换文件库来源时清除上批结果。
    property var libraryFiles: []
    property string footprintFolder: ""
    property string modelFolder: ""
    readonly property bool kicadInput: !!importSourceController && (importSourceController.currentSourceId === "kicad-footprint" || importSourceController.currentSourceId === "kicad-symbol-lib")

    function refreshLibrary() {
        if (!libraryImportViewModel)
            return;
        var paths = libraryFiles.slice();
        if (footprintFolder)
            paths.push(footprintFolder);
        if (paths.length)
            libraryImportViewModel.importWithModels(paths, modelFolder);
        else
            libraryImportViewModel.clearResults();
    }

    Connections {
        target: window.importSourceController
        function onCurrentSourceChanged() {
            window.libraryFiles = [];
            window.footprintFolder = "";
            window.modelFolder = "";
            if (libraryImportViewModel)
                libraryImportViewModel.clearResults();
            if (window.exportProgressController && !window.exportProgressController.isExporting)
                window.exportProgressController.resetExport();
            window.scrollToTop();
        }
    }

    FolderDialog {
        id: footprintFolderDialog
        title: qsTranslate("MainWindow", "选择 KiCad 封装库（.pretty）")
        onAccepted: {
            window.footprintFolder = window.urlToLocalPath(selectedFolder);
            window.refreshLibrary();
        }
    }

    FolderDialog {
        id: modelFolderDialog
        title: qsTranslate("MainWindow", "选择 3D 模型目录")
        onAccepted: {
            window.modelFolder = window.urlToLocalPath(selectedFolder);
            window.refreshLibrary();
        }
    }

    // 允许同一批次选择符号库与独立封装。

    FileDialog {
        id: libraryImportFileDialog
        title: qsTranslate("MainWindow", "选择库文件")
        fileMode: FileDialog.OpenFiles
        nameFilters: {
            var filters = importSourceModel ? importSourceModel.nameFilters.slice() : [];
            if (window.kicadInput)
                filters.unshift("KiCad (*.kicad_sym *.kicad_mod)");
            filters.push(qsTranslate("MainWindow", "所有文件 (*.*)"));
            return filters;
        }
        onAccepted: {
            var paths = [];
            for (var i = 0; i < selectedFiles.length; ++i)
                paths.push(urlToLocalPath(selectedFiles[i]));
            window.libraryFiles = paths;
            window.refreshLibrary();
        }
    }
    // 输出路径选择对话框
    FolderDialog {
        id: outputFolderDialog
        title: qsTr("选择输出目录")
        currentFolder: {
            var p = exportSettingsController ? exportSettingsController.outputPath : "";
            return localPathToFileUrl(p);
        }
        onAccepted: {
            var localPath = urlToLocalPath(selectedFolder);
            console.log("[FolderDialog] output selectedFolder:", selectedFolder, "→ localPath:", localPath);
            if (localPath && !window.updateLocked) {
                exportSettingsController.setOutputPath(localPath);
            }
        }
    }

    FolderDialog {
        id: cacheFolderDialog
        title: qsTr("选择缓存目录")
        currentFolder: {
            var p = exportSettingsController ? exportSettingsController.cacheDir : "";
            return localPathToFileUrl(p);
        }
        onAccepted: {
            var localPath = urlToLocalPath(selectedFolder);
            console.log("[FolderDialog] cache selectedFolder:", selectedFolder, "→ localPath:", localPath);
            if (localPath && !window.updateLocked) {
                exportSettingsController.setCacheDir(localPath);
            }
        }
    }

    // 主容器
    Rectangle {
        id: mainContainer
        anchors.fill: parent
        color: "transparent"
        radius: AppStyle.radius.lg
        // GPU 渲染背景（替代 Canvas）
        Image {
            id: bgSource
            visible: false
            source: "qrc:/qt/qml/EasyKiconverter_Cpp_Version/resources/imgs/background.jpg"
            asynchronous: true
            cache: true
        }

        Image {
            id: backgroundImage
            anchors.fill: parent
            source: bgSource.source
            fillMode: Image.PreserveAspectCrop
            visible: bgSource.status === Image.Ready
            layer.enabled: true
            layer.effect: MultiEffect {
                maskEnabled: true
                maskSource: bgMask
            }
        }

        ShaderEffectSource {
            id: bgMask
            sourceItem: bgMaskRect
            visible: false
            live: window.isMaximized !== undefined
        }

        Rectangle {
            id: bgMaskRect
            width: mainContainer.width
            height: mainContainer.height
            radius: windowRadius
            visible: false
        }

        // 背景填充（图片未加载时的纯色背景）
        Rectangle {
            anchors.fill: parent
            color: AppStyle.colors.background
            radius: windowRadius
            z: -1
            Behavior on color {
                ColorAnimation {
                    duration: AppStyle.durations.themeSwitch
                    easing.type: AppStyle.easings.easeOut
                }
            }
        }
        // 半透明遮罩层（确保内容可读性）
        Rectangle {
            anchors.fill: parent
            color: AppStyle.isDarkMode ? AppStyle.overlayMask.dark : AppStyle.overlayMask.light
            opacity: AppStyle.isDarkMode ? AppStyle.overlayMask.opacityDark : AppStyle.overlayMask.opacityLight
            radius: windowRadius
            enabled: false  // 不拦截鼠标事件
            Behavior on color {
                ColorAnimation {
                    duration: AppStyle.durations.themeSwitch
                    easing.type: AppStyle.easings.easeOut
                }
            }
            Behavior on opacity {
                NumberAnimation {
                    duration: AppStyle.durations.themeSwitch
                    easing.type: AppStyle.easings.easeOut
                }
            }
        }

        // 自定义标题栏
        TitleBar {
            id: titleBar
            windowRadius: window.windowRadius
            windowController: Window.window ? Window.window.windowController : null
            networkStatsController: window.exportProgressController
            appVersion: window.updateChecker ? window.updateChecker.currentVersion : ""
            onVersionClicked: updateDialog.openCenter()
        }

        UpdateDialog {
            id: updateDialog
            updateChecker: window.updateChecker
        }

        // 主布局：侧边栏 + 工作区
        RowLayout {
            id: mainLayout
            enabled: !window.updateLocked
            anchors.top: titleBar.bottom
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            spacing: 0
            // ==================== 侧边栏控制面板 ====================
            Loader {
                id: sidebarLoader
                z: 1
                active: window.isSidebarMode
                Layout.preferredWidth: {
                    if (!active)
                        return 0;
                    return window.sidebarCollapsed ? 48 : ResponsiveHelper.sidebarWidth;
                }
                Layout.fillHeight: true
                Behavior on Layout.preferredWidth {
                    NumberAnimation {
                        duration: 280
                        easing.type: Easing.OutQuart
                    }
                }
                sourceComponent: Component {
                    SidebarPanel {
                        collapsed: window.sidebarCollapsed
                        onToggleCollapsed: window.sidebarCollapsed = !window.sidebarCollapsed
                        onRequestOutputFolderDialog: outputFolderDialog.open()
                        onRequestCacheFolderDialog: cacheFolderDialog.open()
                    }
                }
            }

            // ==================== 工作区（始终可见） ====================
            Flickable {
                id: workspaceFlickable
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                contentWidth: width
                contentHeight: workspaceContentItem.implicitHeight
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar {
                    policy: ScrollBar.AlwaysOff
                }

                onContentYChanged: {
                    window.updateCompactScrollState();
                }

                Item {
                    id: workspaceContentItem
                    width: workspaceFlickable.width
                    implicitHeight: workspaceColumn.implicitHeight
                    ColumnLayout {
                        id: workspaceColumn
                        width: Math.max(0, Math.min(parent.width - ResponsiveHelper.contentMargin * 2, ResponsiveHelper.contentMaxWidth))
                        anchors.horizontalCenter: parent.horizontalCenter
                        spacing: ResponsiveHelper.cardSpacing
                        // 头部区域
                        HeaderSection {
                            Layout.fillWidth: true
                            themeController: window.themeController
                            componentListController: window.componentListController
                        }

                        UpdateBanner {
                            Layout.fillWidth: true
                            updateChecker: window.updateChecker
                            onOpenCenter: updateDialog.openCenter()
                        }

                        ImportSourceSelector {
                            Layout.fillWidth: true
                            visible: !window.isSidebarMode
                            enabled: !window.exportProgressController || !window.exportProgressController.isExporting
                            sourceModel: window.importSourceController
                        }

                        // 输入工作区：按输入目标切换 EasyEDA / 符号库卡片
                        InputWorkspaceArea {
                            id: inputWorkspaceArea
                            Layout.fillWidth: true
                            importSourceModel: window.importSourceController
                            importController: libraryImportViewModel
                            componentListController: window.componentListController
                            exportSettingsController: window.exportSettingsController
                            exportProgressController: window.exportProgressController
                            footprintFolder: window.footprintFolder
                            modelFolder: window.modelFolder
                            onOpenImportFileDialog: libraryImportFileDialog.open()
                            onPickFootprints: footprintFolderDialog.open()
                            onPickModels: modelFolderDialog.open()
                            onClearFootprints: {
                                window.footprintFolder = "";
                                window.refreshLibrary();
                            }
                            onClearModels: {
                                window.modelFolder = "";
                                window.refreshLibrary();
                            }
                            onOpenBomFileDialog: bomFileDialog.open()
                        }

                        // ==================== 工作区内容（始终可见） ====================
                        // 转换进度
                        ExportProgressCard {
                            Layout.fillWidth: true
                            exportProgressController: window.exportProgressController
                            visible: window.exportProgressController ? (window.exportProgressController.isExporting || window.exportProgressController.progress > 0) : false
                        }

                        // 转换结果
                        ExportResultsCard {
                            Layout.fillWidth: true
                            exportProgressController: window.exportProgressController
                        }

                        // 导出统计
                        ExportStatisticsCard {
                            Layout.fillWidth: true
                            exportProgressController: window.exportProgressController
                            exportSettingsController: window.exportSettingsController
                        }

                        // 导出设置
                        Loader {
                            id: compactSettingsLoader
                            Layout.fillWidth: true
                            active: !window.isSidebarMode
                            sourceComponent: ExportSettingsBaseCard {
                                exportSettingsController: window.exportSettingsController
                                exportTargetModel: window.exportTargetController
                                importSourceModel: window.importSourceController
                            }
                        }

                        Connections {
                            target: compactSettingsLoader.item
                            // 打开输出目录选择对话框。
                            function onOpenOutputFolderDialog() {
                                outputFolderDialog.open();
                            }
                            // 打开缓存目录选择对话框。
                            function onOpenCacheFolderDialog() {
                                cacheFolderDialog.open();
                            }
                        }

                        // 导出按钮组
                        Loader {
                            id: compactButtonsLoader
                            Layout.fillWidth: true
                            active: !window.isSidebarMode
                            sourceComponent: ExportButtonsSection {
                                exportProgressController: window.exportProgressController
                                exportSettingsController: window.exportSettingsController
                                exportTargetModel: window.exportTargetController
                                componentListController: window.componentListController
                                currentLanguage: window.currentLanguage
                                easyedaSourceActive: window.showComponentInput
                            }
                        }

                        // 底部间距（为 sticky bar 预留空间）
                        Item {
                            Layout.preferredHeight: window.compactStickyActive ? 80 : ResponsiveHelper.contentMargin
                        }
                    }
                }
            }
        }

        // ==================== Compact 模式浮动操作栏 ====================
        Rectangle {
            id: stickyActionBar
            enabled: !window.updateLocked
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: 64
            color: AppStyle.isDarkMode ? Qt.rgba(15 / 255, 23 / 255, 42 / 255, 0.95) : Qt.rgba(255, 255, 255, 0.95)
            visible: window.compactStickyActive
            opacity: window.stickyBarOpacity
            z: 500
            // 顶部边框
            Rectangle {
                anchors.top: parent.top
                width: parent.width
                height: 1
                color: AppStyle.colors.border
            }

            layer.enabled: true
            layer.effect: MultiEffect {
                shadowEnabled: true
                shadowBlur: 0.6
                shadowColor: AppStyle.isDarkMode ? "#80000000" : "#20000000"
                shadowVerticalOffset: -4
                shadowHorizontalOffset: 0
            }

            Behavior on opacity {
                NumberAnimation {
                    duration: AppStyle.durations.fast
                    easing.type: AppStyle.easings.easeOut
                }
            }

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: ResponsiveHelper.contentMargin
                anchors.rightMargin: ResponsiveHelper.contentMargin
                spacing: AppStyle.spacing.md
                Text {
                    text: {
                        var lang = window.currentLanguage;
                        var pc = window.exportProgressController;
                        if (pc && pc.isExporting)
                            return qsTranslate("MainWindow", "正在转换...");
                        return qsTranslate("MainWindow", "转换完成");
                    }
                    font.pixelSize: AppStyle.fontSizes.sm
                    color: AppStyle.colors.textSecondary
                    Layout.alignment: Qt.AlignVCenter
                }

                // 进度条
                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 6
                    Layout.alignment: Qt.AlignVCenter
                    radius: 3
                    color: AppStyle.colors.border
                    visible: window.exportProgressController ? window.exportProgressController.isExporting : false
                    Rectangle {
                        width: parent.width * (window.exportProgressController ? window.exportProgressController.progress / 100 : 0)
                        height: parent.height
                        radius: 3
                        color: AppStyle.colors.primary
                        Behavior on width {
                            NumberAnimation {
                                duration: 100
                            }
                        }
                    }
                }

                // 打开目录按钮
                ModernButton {
                    objectName: "stickyOpenFolderButton"
                    text: qsTranslate("MainWindow", "打开目录")
                    iconName: "folder"
                    font.pixelSize: AppStyle.fontSizes.sm
                    backgroundColor: AppStyle.colors.primary
                    hoverColor: AppStyle.colors.primaryHover
                    pressedColor: AppStyle.colors.primaryPressed
                    visible: window.exportProgressController ? window.exportProgressController.hasCompletedExport : false
                    onClicked: {
                        if (window.exportProgressController) {
                            window.exportProgressController.openLastExportedFolder();
                        }
                    }
                }

                // 停止按钮
                ModernButton {
                    objectName: "stickyStopButton"
                    text: (window.exportProgressController && window.exportProgressController.isStopping) ? qsTranslate("MainWindow", "停止中") : qsTranslate("MainWindow", "停止")
                    iconName: "close"
                    font.pixelSize: AppStyle.fontSizes.sm
                    Layout.preferredHeight: 40
                    backgroundColor: AppStyle.colors.danger
                    hoverColor: AppStyle.colors.dangerDark
                    pressedColor: AppStyle.colors.dangerDark
                    visible: window.exportProgressController ? window.exportProgressController.isExporting : false
                    enabled: window.exportProgressController ? !window.exportProgressController.isStopping : false
                    onClicked: {
                        if (window.exportProgressController) {
                            window.exportProgressController.cancelExport();
                        }
                    }
                }
            }
        }
    }

    // 底部进度指示条（2px 全局进度，z: -1 避免遮挡 resize 手柄）
    Rectangle {
        anchors.bottom: parent.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        height: 2
        z: -1
        color: "transparent"
        visible: window.exportProgressController ? (window.exportProgressController.isExporting || window.exportProgressController.progress > 0) : false
        Rectangle {
            width: parent.width * ((window.exportProgressController ? window.exportProgressController.progress : 0) / 100)
            height: parent.height
            color: {
                var pc = window.exportProgressController;
                if (pc && pc.isExporting)
                    return AppStyle.colors.warning;
                if (pc && pc.failureCount > 0)
                    return AppStyle.colors.danger;
                return AppStyle.colors.success;
            }
            Behavior on width {
                NumberAnimation {
                    duration: 150
                }
            }
            Behavior on color {
                ColorAnimation {
                    duration: 300
                }
            }
        }
    }

    // 窗口边缘调整大小手柄
    WindowResizeHandles {
        isMaximized: window.isMaximized
    }

    // ==================== 辅助函数 ====================
    // Compact 模式滚动状态跟踪（用于 sticky bar 显示/隐藏）
    function updateCompactScrollState() {
        var flickable = mainFlickable();
        if (!flickable || window.isSidebarMode) {
            compactScrolledPastThreshold = false;
            stickyBarOpacity = 0;
            return;
        }
        // 仅在内容确实可滚动且超过阈值时激活
        var canScroll = flickable.contentHeight > flickable.height + 10;
        var scrolled = canScroll && flickable.contentY > 200;
        if (scrolled !== compactScrolledPastThreshold) {
            compactScrolledPastThreshold = scrolled;
            stickyBarOpacity = scrolled ? 1 : 0;
        }
    }
}
