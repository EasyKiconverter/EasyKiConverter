import QtQuick
import QtQuick.Layouts
import EasyKiconverter_Cpp_Version.src.ui.qml.styles 1.0

/**
 * 输入工作区：按输入目标切换真实卡片。
 * EasyEDA 在线元件 → 输入卡片 + 元件列表；文件库 → 符号库导入卡片。
 * 主窗口与集成测试共用本组件，避免复制可见性逻辑。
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
    EasyedaInputCard {
        Layout.fillWidth: true
        visible: root.showComponentInput
        componentListController: root.componentListController
        onOpenBomFileDialog: root.openBomFileDialog()
    }

    // 符号库导入
    LibraryImportCard {
        id: libraryImportCardItem
        objectName: "libraryImportCard"
        Layout.fillWidth: true
        visible: root.showLibraryImport
        importController: root.importController
        exportSettingsController: root.exportSettingsController
        exportProgressController: root.exportProgressController
        onOpenImportFileDialog: root.openImportFileDialog()
    }

    // 元件列表
    ComponentListCard {
        id: componentListCardItem
        objectName: "componentListCard"
        Layout.fillWidth: true
        visible: root.showComponentInput
        componentListController: root.componentListController
        exportProgressController: root.exportProgressController
        isExporting: root.exportProgressController ? root.exportProgressController.isExporting : false
    }
}
