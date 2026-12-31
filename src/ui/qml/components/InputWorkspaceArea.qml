import QtQuick
import QtQuick.Layouts
import EasyKiconverter_Cpp_Version.src.ui.qml.styles 1.0

/**
 * 输入工作区：按输入目标切换真实卡片。
 * EasyEDA 在线元件 → 输入卡片 + 元件列表；文件库 → 符号库导入卡片。
 * 卡片展开/收起沿用项目高度过渡方案（animatedHeight + clip + AppStyle.durations）。
 * 收起动画期间通过 enabled 立即切断交互并释放焦点，主窗口与集成测试共用本组件。
 */
ColumnLayout {
    id: root
    /** 输入目标模型（ImportSourceModel）。 */
    property var importSourceModel
    /** 符号库导入控制器（LibraryImportViewModel）。 */
    property var importController
    /** EasyEDA 元件列表控制器（ComponentListViewModel）。 */
    property var componentListController
    /** 导出设置控制器。 */
    property var exportSettingsController
    /** 导出进度控制器。 */
    property var exportProgressController
    /** 请求打开库文件选择对话框。 */
    signal openImportFileDialog
    property string footprintFolder: ""
    property string modelFolder: ""
    signal pickFootprints
    signal pickModels
    signal clearFootprints
    signal clearModels
    /** 请求打开 BOM 文件选择对话框。 */
    signal openBomFileDialog
    spacing: ResponsiveHelper.cardSpacing

    /** 是否展示 EasyEDA 元件输入卡片；仅 component 类型为真。 */
    readonly property bool showComponentInput: importSourceModel ? importSourceModel.showComponentInput : false
    /** 是否展示符号库导入卡片；仅 library 类型为真。 */
    readonly property bool showLibraryImport: importSourceModel ? importSourceModel.showLibraryImport : false

    // EasyEDA 元件输入（手动编号 / BOM）
    // FocusScope + enabled：收起动画期间立即拒绝输入并释放键盘焦点。
    // 动画挂在普通属性 animatedHeight 上（勿挂 Layout 附加属性），收起结束后强制归零消除残差。
    FocusScope {
        id: easyedaInputReveal
        objectName: "easyedaInputReveal"
        Layout.fillWidth: true
        Layout.minimumHeight: 0
        clip: true
        /** 是否处于展开态。 */
        readonly property bool revealed: root.showComponentInput
        /** 动画中的展开高度；收起目标为 0。 */
        property real animatedHeight: revealed ? easyedaInputCard.implicitHeight : 0
        enabled: revealed
        Layout.preferredHeight: animatedHeight
        Layout.maximumHeight: animatedHeight
        visible: revealed || height > 0
        Behavior on animatedHeight {
            NumberAnimation {
                duration: AppStyle.durations.slow
                easing.type: AppStyle.easings.easeOut
            }
        }

        EasyedaInputCard {
            id: easyedaInputCard
            width: parent.width
            height: implicitHeight
            componentListController: root.componentListController
            onOpenBomFileDialog: root.openBomFileDialog()
        }
    }

    // 符号库导入
    FocusScope {
        id: libraryImportReveal
        objectName: "libraryImportReveal"
        Layout.fillWidth: true
        Layout.minimumHeight: 0
        clip: true
        /** 是否处于展开态。 */
        readonly property bool revealed: root.showLibraryImport
        /** 动画中的展开高度；收起目标为 0。 */
        property real animatedHeight: revealed ? libraryImportCardItem.implicitHeight : 0
        enabled: revealed
        Layout.preferredHeight: animatedHeight
        Layout.maximumHeight: animatedHeight
        visible: revealed || height > 0
        Behavior on animatedHeight {
            NumberAnimation {
                duration: AppStyle.durations.slow
                easing.type: AppStyle.easings.easeOut
            }
        }

        LibraryImportCard {
            id: libraryImportCardItem
            objectName: "libraryImportCard"
            width: parent.width
            height: implicitHeight
            importController: root.importController
            exportSettingsController: root.exportSettingsController
            exportProgressController: root.exportProgressController
            sourceId: root.importSourceModel ? root.importSourceModel.currentSourceId : ""
            footprintFolder: root.footprintFolder
            modelFolder: root.modelFolder
            onOpenImportFileDialog: root.openImportFileDialog()
            onPickFootprints: root.pickFootprints()
            onPickModels: root.pickModels()
            onClearFootprints: root.clearFootprints()
            onClearModels: root.clearModels()
        }
    }

    // 元件列表
    FocusScope {
        id: componentListReveal
        objectName: "componentListReveal"
        Layout.fillWidth: true
        Layout.minimumHeight: 0
        clip: true
        /** 是否处于展开态。 */
        readonly property bool revealed: root.showComponentInput
        /** 动画中的展开高度；收起目标为 0。 */
        property real animatedHeight: revealed ? componentListCardItem.implicitHeight : 0
        enabled: revealed
        Layout.preferredHeight: animatedHeight
        Layout.maximumHeight: animatedHeight
        visible: revealed || height > 0
        Behavior on animatedHeight {
            NumberAnimation {
                duration: AppStyle.durations.slow
                easing.type: AppStyle.easings.easeOut
            }
        }

        ComponentListCard {
            id: componentListCardItem
            objectName: "componentListCard"
            width: parent.width
            height: implicitHeight
            componentListController: root.componentListController
            exportProgressController: root.exportProgressController
            isExporting: root.exportProgressController ? root.exportProgressController.isExporting : false
        }
    }
}
