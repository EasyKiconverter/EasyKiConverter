import QtQuick
import QtQuick.Controls
import QtQuick.Window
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
    // 延迟只由 ToolTip.delay 负责：open() 会按 delay 显示，避免再叠加 Timer。
    delay: hoverDelay
    timeout: -1
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside | Popup.CloseOnReleaseOutside
    onHoveredChanged: {
        if (hovered)
            styledToolTip.open();
        else
            styledToolTip.close();
    }

    /** 计算提示框水平位置，尽量保持在父项下方居中。 */
    readonly property real resolvedX: parent ? (parent.width - width) / 2 + offsetX : offsetX
    /** 计算提示框垂直位置，默认位于父项下方。 */
    readonly property real resolvedY: parent ? parent.height + offsetY : offsetY

    /** 父项在窗口内容坐标中的位置，用于边缘避让。 */
    readonly property point parentInWindow: {
        if (!parent || !parent.Window.window)
            return Qt.point(0, 0);
        return parent.mapToItem(parent.Window.window.contentItem, 0, 0);
    }

    // 水平方向做窗口内夹取，靠右/靠左时自动回收到可见区域。
    x: {
        if (!parent || !parent.Window.window)
            return Math.max(0, resolvedX);
        var absoluteX = parentInWindow.x + resolvedX;
        var clampedAbsolute = Math.max(0, Math.min(absoluteX, parent.Window.window.width - width));
        return clampedAbsolute - parentInWindow.x;
    }
    y: resolvedY

    background: Rectangle {
        color: AppStyle.colors.surface
        radius: AppStyle.radius.md
        border.width: AppStyle.borderWidths.thin
        border.color: AppStyle.colors.border
        layer.enabled: true
        layer.effect: MultiEffect {
            shadowEnabled: true
            // shadowBlur 取值范围 0~1，使用默认强度，避免按像素误填。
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
        // 按实际字体和行数扩展高度，避免高缩放下截断末行。
        textFormat: Text.PlainText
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
