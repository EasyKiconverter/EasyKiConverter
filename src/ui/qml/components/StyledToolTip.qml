import QtQuick
import QtQuick.Controls
import QtQuick.Effects
import EasyKiconverter_Cpp_Version.src.ui.qml.styles 1.0

/**
 * @brief 统一应用主题的悬停提示组件。
 *
 * 基于 Qt Quick Controls ToolTip 封装背景、文字、边框、圆角、阴影与换行，
 * 深浅色主题均复用 AppStyle，支持动态主题切换与长文本自适应。
 */
ToolTip {
    id: styledToolTip
    objectName: "styledToolTip"
    /** 悬停触发延迟（毫秒），标题栏默认 500ms。 */
    property int hoverDelay: 500
    /** 是否处于悬停命中状态，由外部 MouseArea 写入。 */
    property bool hovered: false
    /** 提示内容最大宽度（像素），超长文本自动换行。 */
    property real maxTextWidth: 320
    /** 提示相对锚定控件的水平偏移。 */
    property real offsetX: 0
    /** 提示相对锚定控件的垂直偏移；默认显示在控件下方，避免顶部窗口边缘裁剪。 */
    property real offsetY: 6
    visible: false
    delay: hoverDelay
    timeout: -1
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside | Popup.CloseOnReleaseOutside
    // 显式控制延迟显示：快速移出不会弹出提示。
    onHoveredChanged: {
        if (hovered) {
            hoverDelayTimer.restart();
        } else {
            hoverDelayTimer.stop();
            styledToolTip.close();
        }
    }
    Timer {
        id: hoverDelayTimer
        interval: styledToolTip.hoverDelay
        repeat: false
        onTriggered: {
            if (styledToolTip.hovered)
                styledToolTip.open();
        }
    }

    /** 计算提示框水平位置，尽量保持在父项下方居中。 */
    readonly property real resolvedX: parent ? (parent.width - width) / 2 + offsetX : offsetX
    /** 计算提示框垂直位置，默认位于父项下方。 */
    readonly property real resolvedY: parent ? parent.height + offsetY : offsetY

    x: Math.max(0, resolvedX)
    y: resolvedY

    background: Rectangle {
        color: AppStyle.colors.surface
        radius: AppStyle.radius.md
        border.width: AppStyle.borderWidths.thin
        border.color: AppStyle.colors.border
        layer.enabled: true
        layer.effect: MultiEffect {
            shadowEnabled: true
            shadowBlur: 8
            shadowColor: AppStyle.isDarkMode ? "#00000088" : "#33000000"
            shadowVerticalOffset: 2
        }
    }

    // 显式限定宽度，保证长文本换行且提示框不无限拉长。
    width: Math.min(contentItem.implicitWidth, maxTextWidth) + leftPadding + rightPadding

    contentItem: Text {
        text: styledToolTip.text
        color: AppStyle.colors.textPrimary
        font.pixelSize: AppStyle.fontSizes.xs
        wrapMode: Text.WordWrap
        maximumLineCount: 6
        elide: Text.ElideRight
        width: styledToolTip.maxTextWidth
    }

    enter: Transition {
        NumberAnimation {
            property: "opacity"
            from: 0.0
            to: 1.0
            duration: AppStyle.durations.fast
            easing.type: AppStyle.easings.easeOut
        }
    }

    exit: Transition {
        NumberAnimation {
            property: "opacity"
            from: 1.0
            to: 0.0
            duration: AppStyle.durations.fast
            easing.type: AppStyle.easings.easeIn
        }
    }
}
