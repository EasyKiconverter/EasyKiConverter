import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Shapes
import EasyKiconverter_Cpp_Version.src.ui.qml.styles 1.0

ColumnLayout {
    id: root
    property var sourceModel
    property string currentDescription: sourceModel ? sourceModel.currentDescription : ""
    spacing: AppStyle.spacing.sm

    Text {
        Layout.fillWidth: true
        text: qsTranslate("MainWindow", "输入格式")
        font.pixelSize: AppStyle.fontSizes.sm
        font.bold: true
        color: AppStyle.colors.textPrimary
    }

    ComboBox {
        id: sourceCombo
        Layout.fillWidth: true
        Layout.preferredHeight: 44
        model: root.sourceModel ? root.sourceModel.availableSources : []
        textRole: "displayName"
        currentIndex: root.sourceModel ? root.sourceModel.currentIndex : -1
        font.pixelSize: AppStyle.fontSizes.sm
        onActivated: function (index) {
            if (root.sourceModel)
                root.sourceModel.currentIndex = index;
        }

        background: Rectangle {
            color: AppStyle.colors.surface
            border.color: sourceCombo.activeFocus || sourceCombo.hovered ? AppStyle.colors.borderFocus : AppStyle.colors.border
            border.width: AppStyle.borderWidths.thin
            radius: AppStyle.radius.md
            Behavior on border.color {
                ColorAnimation {
                    duration: 150
                }
            }
        }

        contentItem: Text {
            leftPadding: AppStyle.spacing.md
            rightPadding: sourceCombo.indicator.width + AppStyle.spacing.md
            text: sourceCombo.displayText
            font: sourceCombo.font
            color: AppStyle.colors.textPrimary
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }

        indicator: Shape {
            id: sourceIndicator
            x: sourceCombo.width - width - sourceCombo.rightPadding
            y: sourceCombo.topPadding + (sourceCombo.availableHeight - height) / 2
            width: 12
            height: 8
            rotation: sourceCombo.popup.visible ? 180 : 0
            Behavior on rotation {
                NumberAnimation {
                    duration: 150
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
                    x: sourceIndicator.width / 2
                    y: sourceIndicator.height
                }
                PathLine {
                    x: sourceIndicator.width
                    y: 0
                }
                PathLine {
                    x: 0
                    y: 0
                }
            }
        }

        delegate: ItemDelegate {
            width: sourceCombo.width
            height: 40
            contentItem: Text {
                text: modelData.displayName
                font.pixelSize: AppStyle.fontSizes.sm
                color: AppStyle.colors.textPrimary
                verticalAlignment: Text.AlignVCenter
                leftPadding: AppStyle.spacing.md
                elide: Text.ElideRight
            }

            background: Rectangle {
                color: parent.highlighted ? (AppStyle.isDarkMode ? "#334155" : "#e2e8f0") : "transparent"
            }
        }

        popup: Popup {
            y: sourceCombo.height - 1
            width: sourceCombo.width
            padding: 0
            implicitHeight: Math.min(sourceListView.contentHeight, 9 * 40)
            contentItem: ListView {
                id: sourceListView
                clip: true
                model: sourceCombo.popup.visible ? sourceCombo.delegateModel : null
                currentIndex: sourceCombo.highlightedIndex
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
