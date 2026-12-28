import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import EasyKiconverter_Cpp_Version.src.ui.qml.styles 1.0

/**
 * EasyEDA 元件输入卡片：手动 LCSC 编号与 BOM 导入两种模式。
 * 由 InputWorkspaceArea 在输入目标为在线元件时展示。
 */
Card {
    id: root
    property var componentListController
    signal openBomFileDialog
    property int inputMode: 0
    Layout.fillWidth: true
    title: qsTranslate("MainWindow", "元器件添加方式")
    ColumnLayout {
        width: parent.width
        spacing: AppStyle.spacing.lg
        // 滑块式模式切换
        Rectangle {
            Layout.fillWidth: true
            height: 36
            radius: AppStyle.radius.sm
            color: AppStyle.isDarkMode ? Qt.rgba(255, 255, 255, 0.06) : Qt.rgba(0, 0, 0, 0.06)
            // 滑块指示器
            Rectangle {
                width: parent.width / 2
                height: parent.height - 4
                anchors.verticalCenter: parent.verticalCenter
                radius: AppStyle.radius.sm - 1
                color: AppStyle.colors.surface
                border.width: AppStyle.borderWidths.thin
                border.color: AppStyle.colors.border
                x: inputMode === 0 ? 2 : parent.width / 2
                Behavior on x {
                    NumberAnimation {
                        duration: 200
                        easing.type: Easing.OutQuart
                    }
                }
            }

            Row {
                anchors.fill: parent
                anchors.margins: 2
                Repeater {
                    model: [qsTranslate("MainWindow", "手动添加元器件"), qsTranslate("MainWindow", "通过BOM表导入元器件")]
                    Item {
                        width: parent.width / 2
                        height: parent.height
                        Text {
                            anchors.centerIn: parent
                            text: modelData
                            font.pixelSize: AppStyle.fontSizes.xs
                            font.bold: index === inputMode
                            color: index === inputMode ? AppStyle.colors.primary : AppStyle.colors.textSecondary
                            Behavior on color {
                                ColorAnimation {
                                    duration: 200
                                }
                            }
                        }

                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            onClicked: inputMode = index
                        }
                    }
                }
            }
        }

        // 单个元器件输入 / BOM 导入（带横向滑动切换）
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: inputMode === 0 ? singleInputColumn.implicitHeight : bomImportColumn.implicitHeight
            clip: true
            Behavior on Layout.preferredHeight {
                NumberAnimation {
                    duration: 200
                    easing.type: Easing.OutQuart
                }
            }
            // 单个元器件输入
            ColumnLayout {
                id: singleInputColumn
                width: parent.width
                spacing: AppStyle.spacing.sm
                opacity: inputMode === 0 ? 1 : 0
                x: inputMode === 0 ? 0 : -20
                visible: opacity > 0 || inputMode === 0
                Behavior on opacity {
                    NumberAnimation {
                        duration: AppStyle.durations.fast
                    }
                }
                Behavior on x {
                    NumberAnimation {
                        duration: AppStyle.durations.fast
                        easing.type: Easing.OutCubic
                    }
                }

                RowLayout {
                    width: parent.width
                    spacing: 12
                    TextField {
                        id: componentInput
                        objectName: "componentInputField"
                        Layout.fillWidth: true
                        placeholderText: qsTranslate("MainWindow", "输入LCSC元件编号 (例如: C2040)")
                        font.pixelSize: AppStyle.fontSizes.md
                        color: AppStyle.colors.textPrimary
                        placeholderTextColor: AppStyle.colors.textSecondary
                        Component.onCompleted: {
                            Qt.callLater(function () {
                                // 仅在卡片可交互时抢占焦点，避免隐藏/收起中的输入框偷走键盘焦点。
                                if (componentInput.visible && componentInput.enabled && root.enabled)
                                    forceActiveFocus();
                            });
                        }
                        background: Rectangle {
                            color: componentInput.enabled ? AppStyle.colors.surface : AppStyle.colors.background
                            border.color: componentInput.focus ? AppStyle.colors.borderFocus : AppStyle.colors.border
                            border.width: componentInput.focus ? 2 : 1
                            radius: AppStyle.radius.md
                            Behavior on border.color {
                                ColorAnimation {
                                    duration: AppStyle.durations.fast
                                }
                            }
                            Behavior on border.width {
                                NumberAnimation {
                                    duration: AppStyle.durations.fast
                                }
                            }
                        }
                        onAccepted: {
                            if (componentInput.text.length > 0) {
                                root.componentListController.addComponent(componentInput.text);
                                componentInput.text = "";
                            }
                        }
                    }

                    ModernButton {
                        text: qsTranslate("MainWindow", "添加")
                        iconName: "add"
                        enabled: componentInput.text.length > 0
                        onClicked: {
                            if (componentInput.text.length > 0) {
                                root.componentListController.addComponent(componentInput.text);
                                componentInput.text = "";
                            }
                        }
                    }

                    ModernButton {
                        text: qsTranslate("MainWindow", "粘贴")
                        iconName: "folder"
                        backgroundColor: AppStyle.colors.textSecondary
                        hoverColor: AppStyle.colors.textPrimary
                        pressedColor: AppStyle.colors.textPrimary
                        onClicked: {
                            root.componentListController.pasteFromClipboard();
                        }
                    }
                }
            }

            // BOM 导入（拖拽式卡片）
            ColumnLayout {
                id: bomImportColumn
                width: parent.width
                spacing: AppStyle.spacing.sm
                opacity: inputMode === 1 ? 1 : 0
                x: inputMode === 1 ? 0 : 20
                visible: opacity > 0 || inputMode === 1
                Behavior on opacity {
                    NumberAnimation {
                        duration: AppStyle.durations.fast
                    }
                }
                Behavior on x {
                    NumberAnimation {
                        duration: AppStyle.durations.fast
                        easing.type: Easing.OutCubic
                    }
                }

                property bool hasFile: root.componentListController && root.componentListController.bomFilePath && root.componentListController.bomFilePath.length > 0
                property string fileName: hasFile ? root.componentListController.bomFilePath.split("/").pop() : ""
                property string bomResult: root.componentListController ? root.componentListController.bomResult : ""
                // 文件选择区域
                Rectangle {
                    Layout.fillWidth: true
                    Layout.minimumHeight: 100
                    radius: AppStyle.radius.md
                    color: {
                        if (bomImportColumn.hasFile)
                            return AppStyle.isDarkMode ? Qt.rgba(34, 197, 94, 0.08) : Qt.rgba(34, 197, 94, 0.06);
                        return AppStyle.isDarkMode ? Qt.rgba(255, 255, 255, 0.03) : Qt.rgba(0, 0, 0, 0.02);
                    }
                    border.width: bomImportColumn.hasFile ? 2 : 0
                    border.color: bomImportColumn.hasFile ? AppStyle.colors.success : "transparent"
                    Behavior on border.color {
                        ColorAnimation {
                            duration: AppStyle.durations.fast
                        }
                    }
                    Behavior on color {
                        ColorAnimation {
                            duration: AppStyle.durations.fast
                        }
                    }

                    // 虚线边框（未选择文件时显示）
                    Canvas {
                        id: dashBorder
                        anchors.fill: parent
                        visible: !bomImportColumn.hasFile
                        opacity: bomDropArea.containsMouse ? 0.8 : 0.4
                        onPaint: {
                            var ctx = getContext("2d");
                            ctx.clearRect(0, 0, width, height);
                            ctx.strokeStyle = bomDropArea.containsMouse ? AppStyle.colors.primary : AppStyle.colors.textSecondary;
                            ctx.lineWidth = 1.5;
                            ctx.setLineDash([6, 4]);
                            var r = AppStyle.radius.md;
                            ctx.beginPath();
                            ctx.roundedRect(1, 1, width - 2, height - 2, r, r);
                            ctx.stroke();
                        }
                        Connections {
                            target: bomDropArea
                            // 鼠标状态变化时重绘 BOM 拖放区域边框。
                            function onContainsMouseChanged() {
                                dashBorder.requestPaint();
                            }
                        }
                    }

                    ColumnLayout {
                        anchors.centerIn: parent
                        spacing: AppStyle.spacing.sm
                        // 文件图标
                        Text {
                            Layout.alignment: Qt.AlignHCenter
                            text: bomImportColumn.hasFile ? "📄" : "📁"
                            font.pixelSize: 28
                        }
                        // 文件名或提示文字
                        Text {
                            Layout.alignment: Qt.AlignHCenter
                            text: {
                                if (bomImportColumn.hasFile)
                                    return bomImportColumn.fileName;
                                return qsTranslate("MainWindow", "点击选择 BOM 文件");
                            }
                            font.pixelSize: AppStyle.fontSizes.sm
                            font.bold: bomImportColumn.hasFile
                            color: bomImportColumn.hasFile ? AppStyle.colors.textPrimary : AppStyle.colors.textSecondary
                            elide: Text.ElideMiddle
                            Layout.maximumWidth: parent.parent.width - AppStyle.spacing.xl * 2
                        }
                        // 解析结果
                        Text {
                            Layout.alignment: Qt.AlignHCenter
                            text: {
                                if (bomImportColumn.bomResult && bomImportColumn.bomResult.length > 0)
                                    return bomImportColumn.bomResult;
                                if (bomImportColumn.hasFile)
                                    return qsTranslate("MainWindow", "文件已就绪");
                                return qsTranslate("MainWindow", "支持格式: .xlsx, .csv, .txt");
                            }
                            font.pixelSize: AppStyle.fontSizes.xs
                            color: {
                                if (bomImportColumn.bomResult && bomImportColumn.bomResult.length > 0)
                                    return AppStyle.colors.success;
                                if (bomImportColumn.hasFile)
                                    return AppStyle.colors.success;
                                return AppStyle.colors.textSecondary;
                            }
                            opacity: 0.8
                        }
                    }

                    MouseArea {
                        id: bomDropArea
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.openBomFileDialog()
                    }
                }
            }
        }
    }
}
