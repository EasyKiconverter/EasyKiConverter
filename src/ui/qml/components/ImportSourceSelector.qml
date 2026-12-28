import QtQuick
import QtQuick.Layouts
import "../styles"

/**
 * 输入目标选择器：复用 FormatSelector，风格与导出目标选择器一致。
 */
FormatSelector {
    id: root
    property var sourceModel
    labelText: qsTranslate("MainWindow", "输入目标")
    items: sourceModel ? sourceModel.availableSources : []
    currentIndex: sourceModel ? sourceModel.currentIndex : -1
    description: sourceModel ? sourceModel.currentDescription : ""
    onSelected: function (index) {
        if (root.sourceModel)
            root.sourceModel.currentIndex = index;
    }
}
