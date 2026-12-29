import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import EasyKiconverter_Cpp_Version.src.ui.qml.styles 1.0

Card {
    id: libraryImportCard
    // 外部依赖
    property var importController
    property var exportSettingsController
    property var exportProgressController
    // 信号：请求打开库文件选择对话框
    signal openImportFileDialog
    property string sourceId: ""
    property string footprintFolder: ""
    property string modelFolder: ""
    readonly property bool kicadInput: sourceId === "kicad-symbol-lib" || sourceId === "kicad-footprint"
    signal pickFootprints
    signal pickModels
    signal clearFootprints
    signal clearModels

    readonly property var resultItems: importController ? importController.importResults : []
    readonly property var fileItems: importController ? importController.fileResults : []
    readonly property var diagnosticItems: importController ? importController.diagnostics : []
    readonly property string statusMessage: importController ? importController.statusMessage : ""
    readonly property int importedSymbolCount: importController ? importController.importedSymbolCount : 0
    readonly property int failedFileCount: importController ? importController.failedFileCount : 0
    readonly property int selectedCount: importController ? importController.selectedCount : 0
    readonly property bool isExporting: exportProgressController ? exportProgressController.isExporting : false

    title: kicadInput ? qsTranslate("MainWindow", "KiCad 库文件") : qsTranslate("MainWindow", "库文件导入")
    enabled: !isExporting && !(importController && importController.isImporting)

    // 文件选择与附加目录分开，支持只选符号、只选封装以及混合批次。
    Repeater {
        model: libraryImportCard.kicadInput ? 2 : 0
        RowLayout {
            id: folderRow
            required property int index
            readonly property string folder: folderRow.index === 0 ? libraryImportCard.footprintFolder : libraryImportCard.modelFolder
            Layout.fillWidth: true
            spacing: AppStyle.spacing.md
            ModernButton {
                objectName: folderRow.index === 0 ? "chooseFootprints" : "chooseModels"
                iconName: "folder"
                text: folderRow.index === 0 ? qsTranslate("MainWindow", "封装库") : qsTranslate("MainWindow", "3D 模型")
                onClicked: folderRow.index === 0 ? libraryImportCard.pickFootprints() : libraryImportCard.pickModels()
            }
            Text {
                Layout.fillWidth: true
                text: folderRow.folder || (folderRow.index === 0 ? qsTranslate("MainWindow", "可选，选择 .pretty 目录批量导入封装") : qsTranslate("MainWindow", "可选，按封装引用的文件名匹配 STEP、STP 和 WRL"))
                elide: Text.ElideMiddle
                font.pixelSize: AppStyle.fontSizes.sm
                color: folderRow.folder ? AppStyle.colors.textPrimary : AppStyle.colors.textSecondary
                ToolTip.visible: pathHover.hovered && truncated
                ToolTip.text: text
                HoverHandler {
                    id: pathHover
                }
            }
            ModernButton {
                visible: folderRow.folder.length > 0
                iconName: "close"
                text: qsTranslate("MainWindow", "移除")
                onClicked: folderRow.index === 0 ? libraryImportCard.clearFootprints() : libraryImportCard.clearModels()
            }
        }
    }

    // 导入按钮与状态提示
    RowLayout {
        Layout.fillWidth: true
        spacing: AppStyle.spacing.md

        ModernButton {
            objectName: "libraryImportButton"
            text: qsTranslate("MainWindow", "导入库文件")
            iconName: "upload"
            enabled: !(libraryImportCard.importController && libraryImportCard.importController.isImporting)
            onClicked: libraryImportCard.openImportFileDialog()
        }

        Text {
            Layout.fillWidth: true
            text: libraryImportCard.statusMessage
            font.pixelSize: AppStyle.fontSizes.sm
            color: {
                if (libraryImportCard.failedFileCount > 0 && libraryImportCard.importedSymbolCount > 0)
                    return AppStyle.colors.warning;
                if (libraryImportCard.importedSymbolCount > 0)
                    return AppStyle.colors.success;
                return AppStyle.colors.textSecondary;
            }
            elide: Text.ElideRight
            verticalAlignment: Text.AlignVCenter
        }
    }

    // 导入结果列表（符号名 + 选中集合）
    Text {
        Layout.fillWidth: true
        visible: libraryImportCard.resultItems.length > 0
        text: qsTranslate("MainWindow", "导入结果（%1 个条目，已选 %2）").arg(libraryImportCard.importedSymbolCount).arg(libraryImportCard.selectedCount)
        font.pixelSize: AppStyle.fontSizes.sm
        font.bold: true
        color: AppStyle.colors.textPrimary
    }

    Rectangle {
        Layout.fillWidth: true
        Layout.preferredHeight: resultColumn.implicitHeight + AppStyle.spacing.md * 2
        visible: libraryImportCard.resultItems.length > 0
        radius: AppStyle.radius.md
        color: AppStyle.isDarkMode ? Qt.rgba(255, 255, 255, 0.03) : Qt.rgba(0, 0, 0, 0.02)
        border.width: AppStyle.borderWidths.thin
        border.color: AppStyle.colors.border

        ColumnLayout {
            id: resultColumn
            anchors.fill: parent
            anchors.margins: AppStyle.spacing.md
            spacing: AppStyle.spacing.sm

            Repeater {
                model: libraryImportCard.resultItems

                RowLayout {
                    Layout.fillWidth: true
                    spacing: AppStyle.spacing.sm

                    CheckBox {
                        id: resultCheckBox
                        objectName: "libraryResultCheckBox"
                        checked: modelData.selected === true
                        onToggled: {
                            if (libraryImportCard.importController)
                                libraryImportCard.importController.setResultSelected(modelData.index, resultCheckBox.checked);
                        }
                        indicator: Rectangle {
                            implicitWidth: 18
                            implicitHeight: 18
                            radius: AppStyle.radius.xs
                            color: resultCheckBox.checked ? AppStyle.colors.primary : "transparent"
                            border.color: resultCheckBox.checked ? AppStyle.colors.primary : AppStyle.colors.textSecondary
                            border.width: AppStyle.borderWidths.normal

                            Text {
                                anchors.centerIn: parent
                                text: "✓"
                                font.pixelSize: AppStyle.fontSizes.xs
                                color: AppStyle.colors.textOnPrimary
                                visible: resultCheckBox.checked
                            }
                        }
                        contentItem: Item {}
                    }

                    Text {
                        Layout.fillWidth: true
                        objectName: "libraryEntryLabel"
                        text: {
                            if (modelData.kind !== "component" && modelData.kind !== "footprint")
                                return qsTranslate("MainWindow", "符号 · %1").arg(modelData.name);
                            const label = modelData.kind === "component" ? qsTranslate("MainWindow", "器件 · %1") : qsTranslate("MainWindow", "封装 · %1");
                            return label.arg(modelData.name) + (modelData.modelCount ? "  ·  3D × " + modelData.modelCount : "");
                        }
                        font.pixelSize: AppStyle.fontSizes.sm
                        font.bold: true
                        color: AppStyle.colors.textPrimary
                        elide: Text.ElideRight
                    }

                    Text {
                        Layout.fillWidth: true
                        text: modelData.sourceFile !== undefined ? modelData.sourceFile.split("/").pop() : ""
                        font.pixelSize: AppStyle.fontSizes.xs
                        color: AppStyle.colors.textSecondary
                        horizontalAlignment: Text.AlignRight
                        elide: Text.ElideMiddle
                    }
                }
            }
        }
    }

    // 部分成功与诊断提示
    Text {
        Layout.fillWidth: true
        visible: libraryImportCard.fileItems.length > 0
        text: qsTranslate("MainWindow", "文件与诊断")
        font.pixelSize: AppStyle.fontSizes.sm
        font.bold: true
        color: AppStyle.colors.textPrimary
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: AppStyle.spacing.xs
        visible: libraryImportCard.fileItems.length > 0

        Repeater {
            model: libraryImportCard.fileItems

            RowLayout {
                Layout.fillWidth: true
                spacing: AppStyle.spacing.sm

                Rectangle {
                    Layout.preferredWidth: 3
                    Layout.preferredHeight: 16
                    radius: 2
                    color: modelData.ok ? AppStyle.colors.success : AppStyle.colors.danger
                }

                Text {
                    Layout.fillWidth: true
                    text: modelData.fileName + (modelData.ok ? qsTranslate("MainWindow", "：符号 %1，封装 %2").arg(modelData.symbolCount).arg(modelData.footprintCount || 0) : qsTranslate("MainWindow", "：导入失败"))
                    font.pixelSize: AppStyle.fontSizes.xs
                    color: modelData.ok ? AppStyle.colors.textSecondary : AppStyle.colors.danger
                    elide: Text.ElideRight
                }

                Text {
                    visible: modelData.errorCount > 0 || modelData.warningCount > 0
                    text: qsTranslate("MainWindow", "错误 %1 · 警告 %2").arg(modelData.errorCount).arg(modelData.warningCount)
                    font.pixelSize: AppStyle.fontSizes.xs
                    color: modelData.errorCount > 0 ? AppStyle.colors.danger : AppStyle.colors.warning
                }
            }
        }

        Repeater {
            model: libraryImportCard.diagnosticItems

            Text {
                Layout.fillWidth: true
                text: {
                    var prefix = modelData.severity === "error" ? qsTranslate("MainWindow", "[错误] ") : (modelData.severity === "warning" ? qsTranslate("MainWindow", "[警告] ") : qsTranslate("MainWindow", "[提示] "));
                    var location = modelData.line > 0 ? " (" + modelData.filePath.split("/").pop() + ":" + modelData.line + ")" : "";
                    return prefix + modelData.message + location;
                }
                font.pixelSize: AppStyle.fontSizes.xs
                color: modelData.severity === "error" ? AppStyle.colors.danger : (modelData.severity === "warning" ? AppStyle.colors.warning : AppStyle.colors.textSecondary)
                wrapMode: Text.WordWrap
                visible: modelData.severity !== "info"
            }
        }
    }

    // 全选与导出
    RowLayout {
        Layout.fillWidth: true
        spacing: AppStyle.spacing.md
        visible: libraryImportCard.resultItems.length > 0

        CheckBox {
            id: selectAllCheckBox
            objectName: "librarySelectAllCheckBox"
            text: qsTranslate("MainWindow", "全选")
            checked: libraryImportCard.selectedCount > 0 && libraryImportCard.selectedCount === libraryImportCard.importedSymbolCount
            onToggled: {
                if (libraryImportCard.importController)
                    libraryImportCard.importController.selectAllResults(selectAllCheckBox.checked);
            }
            font.pixelSize: AppStyle.fontSizes.sm
            contentItem: Text {
                text: selectAllCheckBox.text
                font: selectAllCheckBox.font
                color: AppStyle.colors.textPrimary
                verticalAlignment: Text.AlignVCenter
                leftPadding: selectAllCheckBox.indicator.width + selectAllCheckBox.spacing
            }
        }

        Item {
            Layout.fillWidth: true
        }

        ModernButton {
            objectName: "libraryExportButton"
            text: qsTranslate("MainWindow", "导出所选条目")
            iconName: "play"
            enabled: libraryImportCard.selectedCount > 0 && !libraryImportCard.isExporting
            onClicked: {
                if (libraryImportCard.importController)
                    libraryImportCard.importController.startExportSelected(libraryImportCard.exportSettingsController);
            }
        }
    }
}
