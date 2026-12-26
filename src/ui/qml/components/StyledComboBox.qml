import QtQuick
import QtQuick.Controls
import QtQuick.Shapes
import "../styles"

// 目标格式和版本选择共用的下拉框，沿用应用主题和焦点反馈。
ComboBox {
    id: control
    font.pixelSize: AppStyle.fontSizes.sm
    padding: 0
    implicitHeight: 44
    opacity: enabled ? 1 : 0.65
    background: Rectangle {
        color: AppStyle.colors.surface
        border.color: control.activeFocus || control.hovered ? AppStyle.colors.borderFocus : AppStyle.colors.border
        border.width: AppStyle.borderWidths.thin
        radius: AppStyle.radius.md
        Behavior on border.color {
            ColorAnimation {
                duration: AppStyle.durations.fast
            }
        }
    }

    contentItem: Text {
        leftPadding: AppStyle.spacing.md
        rightPadding: control.indicator.width + AppStyle.spacing.md
        text: control.displayText
        font: control.font
        color: AppStyle.colors.textPrimary
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }

    indicator: Shape {
        id: arrow
        x: control.width - width - AppStyle.spacing.md
        y: control.topPadding + (control.availableHeight - height) / 2
        width: 12
        height: 8
        rotation: control.popup.visible ? 180 : 0
        Behavior on rotation {
            NumberAnimation {
                duration: AppStyle.durations.fast
            }
        }

        ShapePath {
            strokeWidth: 0
            fillColor: AppStyle.colors.textSecondary
            PathMove {
                x: 0
                y: 0
            }
            PathLine {
                x: arrow.width / 2
                y: arrow.height
            }
            PathLine {
                x: arrow.width
                y: 0
            }
            PathLine {
                x: 0
                y: 0
            }
        }
    }

    delegate: ItemDelegate {
        width: control.width - control.popup.padding * 2
        height: 40
        highlighted: control.highlightedIndex === index
        contentItem: Text {
            text: modelData[control.textRole]
            font: control.font
            color: AppStyle.colors.textPrimary
            verticalAlignment: Text.AlignVCenter
            leftPadding: AppStyle.spacing.md
            elide: Text.ElideRight
        }

        background: Rectangle {
            color: parent.highlighted || parent.hovered ? AppStyle.colors.infoSurface : "transparent"
            radius: AppStyle.radius.sm
        }
    }

    popup: Popup {
        y: control.height - 1
        width: control.width
        padding: AppStyle.spacing.xs
        implicitHeight: Math.min(optionsList.contentHeight, 9 * 40) + 2 * padding
        contentItem: ListView {
            id: optionsList
            clip: true
            model: control.popup.visible ? control.delegateModel : null
            currentIndex: control.highlightedIndex
            ScrollBar.vertical: ScrollBar {
                policy: ScrollBar.AsNeeded
            }
        }

        background: Rectangle {
            color: AppStyle.colors.surface
            border.color: AppStyle.colors.border
            border.width: AppStyle.borderWidths.thin
            radius: AppStyle.radius.md
        }
    }
}
