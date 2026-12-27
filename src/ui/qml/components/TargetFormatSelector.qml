import QtQuick
import QtQuick.Layouts
import "../styles"

ColumnLayout {
    id: root
    property var targetModel
    property string currentDescription: targetModel ? descriptionFor(targetModel.currentTargetId) : ""
    spacing: AppStyle.spacing.sm
    function descriptionFor(targetId) {
        if (targetId === "kicad")
            return qsTranslate("MainWindow", ".kicad_sym / .kicad_mod");
        if (targetId === "altium")
            return qsTranslate("MainWindow", ".SchLib / .PcbLib");
        if (targetId === "horizon")
            return qsTranslate("MainWindow", "Horizon EDA 原生 Pool：导出后自动更新官方索引并注册到 Horizon；已运行的 Horizon 需要重新加载或重启。");
        if (targetId === "xpedition")
            return qsTranslate("MainWindow", "_Symbols.zip / _Footprints.zip");
        if (targetId === "pads")
            return qsTranslate("MainWindow", ".c/.p/.d 符号、器件和 PCB 封装");
        if (targetId === "eagle")
            return qsTranslate("MainWindow", ".lbr 符号、封装和器件");
        if (targetId === "pcad")
            return qsTranslate("MainWindow", ".lia 原理图和 PCB 库");
        if (targetId === "cadstar")
            return qsTranslate("MainWindow", ".lib 符号、封装和器件");
        if (targetId === "allegro")
            return qsTranslate("MainWindow", "符号、封装导入包和 3D 数据");
        if (targetId === "orcad")
            return qsTranslate("MainWindow", "OrCAD XML 符号库（封装名称关联）");
        return "";
    }

    Text {
        Layout.fillWidth: true
        text: qsTranslate("MainWindow", "目标格式")
        font.pixelSize: AppStyle.fontSizes.sm
        font.bold: true
        color: AppStyle.colors.textPrimary
    }

    StyledComboBox {
        Layout.fillWidth: true
        Layout.preferredHeight: 44
        model: root.targetModel ? root.targetModel.availableTargets : []
        textRole: "displayName"
        currentIndex: root.targetModel ? root.targetModel.currentIndex : -1
        onActivated: function (index) {
            if (root.targetModel)
                root.targetModel.currentIndex = index;
        }
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: AppStyle.spacing.sm
        visible: root.currentDescription.length > 0
        Rectangle {
            Layout.preferredWidth: 3
            Layout.fillHeight: true
            Layout.minimumHeight: 20
            radius: 2
            color: AppStyle.colors.primary
        }

        Text {
            Layout.fillWidth: true
            text: root.currentDescription
            font.pixelSize: AppStyle.fontSizes.xs
            color: AppStyle.colors.textSecondary
            wrapMode: Text.WordWrap
        }
    }
}
