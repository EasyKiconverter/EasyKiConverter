import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window
import EasyKiconverter_Cpp_Version.src.ui.qml.styles 1.0

Rectangle {
    id: titleBar
    // 外部属性
    property int windowRadius: 0
    property var windowController
    property string appVersion: ""
    property var networkStatsController
    property var speedSamples: []
    property double previousBytes: 0
    property double previousSampleTime: 0
    property double downloadBytesPerSecond: 0
    function resetNetworkSpeed() {
        speedSamples = [];
        downloadBytesPerSecond = 0;
        previousBytes = networkStatsController ? networkStatsController.networkReceivedBytes : 0;
        previousSampleTime = Date.now();
    }
    function sampleNetworkSpeed() {
        if (!networkStatsController)
            return;
        var now = Date.now();
        var bytes = networkStatsController.networkReceivedBytes;
        var elapsed = now - previousSampleTime;
        if (elapsed <= 0)
            return;
        var samples = speedSamples.slice();
        samples.push(Math.max(0, bytes - previousBytes) * 1000 / elapsed);
        if (samples.length > 3)
            samples.shift();
        speedSamples = samples;
        downloadBytesPerSecond = samples.reduce(function (sum, value) {
            return sum + value;
        }, 0) / samples.length;
        previousBytes = bytes;
        previousSampleTime = now;
    }
    function formattedNetworkSpeed() {
        var value = downloadBytesPerSecond;
        if (value >= 1048576)
            return (value / 1048576).toFixed(1) + " MiB/s";
        if (value >= 1024)
            return (value / 1024).toFixed(1) + " KiB/s";
        return Math.round(value) + " B/s";
    }
    onNetworkStatsControllerChanged: resetNetworkSpeed()
    Timer {
        interval: 1000
        repeat: true
        running: !!titleBar.networkStatsController
        onTriggered: titleBar.sampleNetworkSpeed()
    }
    signal versionClicked
    width: parent.width
    height: 38
    color: AppStyle.colors.surface
    topLeftRadius: windowRadius
    topRightRadius: windowRadius
    z: 1000
    // Bottom separator line
    Rectangle {
        anchors.bottom: parent.bottom
        width: parent.width
        height: 1
        color: AppStyle.colors.border
    }

    // 拖动区域
    MouseArea {
        anchors.fill: parent
        property point clickPos: "0,0"
        onPressed: mouse => {
            clickPos = Qt.point(mouse.x, mouse.y);
            // 最大化/全屏时先恢复窗口化尺寸再拖动，避免拖动后仍保持最大化尺寸
            if (titleBar.windowController && titleBar.windowController.persistenceManager) {
                titleBar.windowController.persistenceManager.beginTitleBarDrag(mouse.x, mouse.y);
            } else if (Window.window) {
                if (Window.window.visibility === Window.Maximized || Window.window.visibility === Window.FullScreen) {
                    Window.window.showNormal();
                    Qt.callLater(function () {
                        if (Window.window)
                            Window.window.startSystemMove();
                    });
                } else {
                    Window.window.startSystemMove();
                }
            }
        }
        onDoubleClicked: {
            if (titleBar.windowController) {
                titleBar.windowController.toggleMaximize();
            } else if (Window.window && (Window.window.visibility === Window.Maximized || Window.window.visibility === Window.FullScreen)) {
                Window.window.showNormal();
            } else if (Window.window) {
                Window.window.showFullScreen();
            }
        }
    }

    RowLayout {
        anchors.fill: parent
        spacing: 0
        // 图标
        Image {
            source: "qrc:/qt/qml/EasyKiconverter_Cpp_Version/resources/icons/app_icon.svg"
            Layout.preferredWidth: 20
            Layout.preferredHeight: 20
            Layout.leftMargin: 10
            fillMode: Image.PreserveAspectFit
            mipmap: true
        }

        // 标题
        Text {
            text: Qt.application.name === "EasyKiConverter Nightly" ? Qt.application.name : "EasyKiConverter"
            color: AppStyle.colors.textPrimary
            font.pixelSize: AppStyle.titleBar.fontSize
            font.bold: true
            Layout.leftMargin: 12
            Layout.alignment: Qt.AlignVCenter
        }

        // 在顶部左侧常驻显示构建时注入的当前版本。
        Text {
            id: versionText
            objectName: "titleVersion"
            // 长版本号优先收缩，为网速和窗口按钮保留空间。
            Layout.minimumWidth: 0
            Layout.fillWidth: true
            Layout.maximumWidth: implicitWidth
            elide: Text.ElideMiddle
            text: appVersion.length > 0 ? qsTr("v%1").arg(appVersion) : ""
            color: versionMouseArea.containsMouse ? AppStyle.colors.primary : AppStyle.colors.textSecondary
            font.pixelSize: AppStyle.fontSizes.xs
            Layout.leftMargin: 8
            Layout.alignment: Qt.AlignVCenter
            StyledToolTip {
                parent: versionText
                hovered: versionMouseArea.containsMouse
                text: versionText.truncated ? versionText.text + "\n" + qsTranslate("MainWindow", "版本更新") : qsTranslate("MainWindow", "版本更新")
                hoverDelay: 500
            }
            MouseArea {
                id: versionMouseArea
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: titleBar.versionClicked()
            }
        }

        Text {
            id: networkDownloadSpeedText
            objectName: "networkDownloadSpeed"
            visible: !!titleBar.networkStatsController
            text: qsTr("下载 %1").arg(titleBar.formattedNetworkSpeed())
            color: AppStyle.colors.textSecondary
            font.pixelSize: AppStyle.fontSizes.xs
            Layout.leftMargin: 12
            Layout.alignment: Qt.AlignVCenter
            StyledToolTip {
                parent: networkDownloadSpeedText
                hovered: speedMouseArea.containsMouse
                text: qsTr("显示 EasyKiConverter 自身的下载速度。0 B/s 也可能表示正在读取缓存、转换模型或写入文件。")
                hoverDelay: 500
                maxTextWidth: 320
            }
            MouseArea {
                id: speedMouseArea
                objectName: "speedMouseArea"
                anchors.fill: parent
                hoverEnabled: true
                acceptedButtons: Qt.NoButton
            }
        }

        Item {
            Layout.fillWidth: true
        }

        // 窗口控制按钮
        Row {
            objectName: "titleWindowControls"
            Layout.alignment: Qt.AlignRight
            // 最小化
            Button {
                width: 46
                height: 38
                flat: true
                icon.source: "qrc:/qt/qml/EasyKiconverter_Cpp_Version/resources/icons/minimize.svg"
                icon.color: "transparent"
                icon.width: 10
                icon.height: 10
                background: Rectangle {
                    color: parent.hovered ? (AppStyle.isDarkMode ? AppStyle.titleBar.hoverOverlayDark : AppStyle.titleBar.hoverOverlayLight) : "transparent"
                    Behavior on color {
                        ColorAnimation {
                            duration: 150
                        }
                    }
                }

                onClicked: {
                    if (titleBar.windowController) {
                        titleBar.windowController.requestMinimize();
                    } else if (Window.window) {
                        Window.window.showMinimized();
                    }
                }
            }

            // 最大化/还原
            Button {
                width: 46
                height: 38
                flat: true
                icon.source: "qrc:/qt/qml/EasyKiconverter_Cpp_Version/resources/icons/maximize.svg"
                icon.color: "transparent"
                icon.width: 10
                icon.height: 10
                background: Rectangle {
                    color: parent.hovered ? (AppStyle.isDarkMode ? AppStyle.titleBar.hoverOverlayDark : AppStyle.titleBar.hoverOverlayLight) : "transparent"
                    Behavior on color {
                        ColorAnimation {
                            duration: 150
                        }
                    }
                }

                onClicked: {
                    if (titleBar.windowController) {
                        titleBar.windowController.toggleMaximize();
                    } else if (Window.window && (Window.window.visibility === Window.Maximized || Window.window.visibility === Window.FullScreen)) {
                        Window.window.showNormal();
                    } else if (Window.window) {
                        Window.window.showFullScreen();
                    }
                }
            }

            // 关闭
            Button {
                width: 46
                height: 38
                flat: true
                icon.source: "qrc:/qt/qml/EasyKiconverter_Cpp_Version/resources/icons/close.svg"
                icon.color: hovered ? AppStyle.colors.textOnPrimary : "transparent"
                icon.width: 10
                icon.height: 10
                background: Rectangle {
                    color: parent.hovered ? AppStyle.titleBar.closeButton : "transparent"
                    Behavior on color {
                        ColorAnimation {
                            duration: 150
                        }
                    }
                }

                onClicked: {
                    if (titleBar.windowController) {
                        titleBar.windowController.requestClose();
                    } else {
                        Window.window.close();
                    }
                }
            }
        }
    }
}
