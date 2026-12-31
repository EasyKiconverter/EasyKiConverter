import QtQuick
import QtQuick.Layouts
import "../styles"

/**
 * 输入目标 / 导出目标共用的格式选择器。
 * 统一标签、下拉框与描述条样式，保证两侧目标选择体验一致。
 */
ColumnLayout {
    id: root
    /** 选择器上方标签文本，例如"输入目标"或"导出目标"。 */
    property string labelText: ""
    /** 下拉框数据源，每项含 displayName 字段。 */
    property var items: []
    /** 当前选中索引。 */
    property int currentIndex: -1
    /** 当前选中项的说明文本。 */
    property string description: ""
    /** 选中项变化信号，参数为新索引。 */
    signal selected(int index)
    spacing: AppStyle.spacing.sm

    Text {
        Layout.fillWidth: true
        text: root.labelText
        font.pixelSize: AppStyle.fontSizes.sm
        font.bold: true
        color: AppStyle.colors.textPrimary
    }

    StyledComboBox {
        Layout.fillWidth: true
        Layout.preferredHeight: 44
        model: root.items
        textRole: "displayName"
        currentIndex: root.currentIndex
        onActivated: function (index) {
            root.selected(index);
        }
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: AppStyle.spacing.sm
        visible: root.description.length > 0
        Rectangle {
            Layout.preferredWidth: 3
            Layout.fillHeight: true
            Layout.minimumHeight: 20
            radius: 2
            color: AppStyle.colors.primary
        }

        Text {
            Layout.fillWidth: true
            text: root.description
            font.pixelSize: AppStyle.fontSizes.xs
            color: AppStyle.colors.textSecondary
            wrapMode: Text.WordWrap
        }
    }
}
