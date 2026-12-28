import QtQuick
import QtQuick.Layouts
import EasyKiconverter_Cpp_Version.src.ui.qml.styles 1.0

/**
 * 输入工作区：按输入目标切换真实卡片。
 * EasyEDA 在线元件 → 输入卡片 + 元件列表；文件库 → 符号库导入卡片。
 * 卡片展开/收起沿用项目高度过渡方案（Layout.preferredHeight + clip + AppStyle.durations）。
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
    /** 请求打开 BOM 文件选择对话框。 */
    signal openBomFileDialog
    spacing: ResponsiveHelper.cardSpacing

    /** 是否展示 EasyEDA 元件输入卡片；仅 component 类型为真。 */
    readonly property bool showComponentInput: importSourceModel ? importSourceModel.showComponentInput : false
    /** 是否展示符号库导入卡片；仅 library 类型为真。 */
    readonly property bool showLibraryImport: importSourceModel ? importSourceModel.showLibraryImport : false

    // EasyEDA 元件输入（手动编号 / BOM）
    // FocusScope + enabled：收起动画期间立即拒绝输入并释放键盘焦点。
    FocusScope {
        objectName: "easyedaInputReveal"
        Layout.fillWidth: true
        clip: true
        readonly property bool revealed: root.showComponentInput
        enabled: revealed
        Layout.preferredHeight: revealed ? easyedaInputCard.implicitHeight : 0
        visible: Layout.preferredHeight > 0
        Behavior on Layout.preferredHeight {
            NumberAnimation {
                duration: AppStyle.durations.normal
                easing.type: AppStyle.easings.easeOut
            }
        }

        EasyedaInputCard {
            id: easyedaInputCard
            width: parent.width
            componentListController: root.componentListController
            onOpenBomFileDialog: root.openBomFileDialog()
        }
    }

    // 符号库导入
    FocusScope {
        objectName: "libraryImportReveal"
        Layout.fillWidth: true
        clip: true
        readonly property bool revealed: root.showLibraryImport
        enabled: revealed
        Layout.preferredHeight: revealed ? libraryImportCardItem.implicitHeight : 0
        visible: Layout.preferredHeight > 0
        Behavior on Layout.preferredHeight {
            NumberAnimation {
                duration: AppStyle.durations.normal
                easing.type: AppStyle.easings.easeOut
            }
        }

        LibraryImportCard {
            id: libraryImportCardItem
            objectName: "libraryImportCard"
            width: parent.width
            importController: root.importController
            exportSettingsController: root.exportSettingsController
            exportProgressController: root.exportProgressController
            onOpenImportFileDialog: root.openImportFileDialog()
        }
    }

    // 元件列表
    FocusScope {
        objectName: "componentListReveal"
        Layout.fillWidth: true
        clip: true
        readonly property bool revealed: root.showComponentInput
        enabled: revealed
        Layout.preferredHeight: revealed ? componentListCardItem.implicitHeight : 0
        visible: Layout.preferredHeight > 0
        Behavior on Layout.preferredHeight {
            NumberAnimation {
                duration: AppStyle.durations.normal
                easing.type: AppStyle.easings.easeOut
            }
        }

        ComponentListCard {
            id: componentListCardItem
            objectName: "componentListCard"
            width: parent.width
            componentListController: root.componentListController
            exportProgressController: root.exportProgressController
            isExporting: root.exportProgressController ? root.exportProgressController.isExporting : false
        }
    }
}
