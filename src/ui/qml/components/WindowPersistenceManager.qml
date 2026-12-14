import QtQuick
import QtQuick.Controls
import QtQuick.Window

QtObject {
    id: persistence
    required property ApplicationWindow window
    property var configService
    property real normalX: window.x
    property real normalY: window.y
    property real normalWidth: window.width
    property real normalHeight: window.height
    property bool stateTransitionInProgress: false
    property bool pendingNormalRestore: false
    // 记录最近一次是否处于最大化/全屏；最小化时保留该标记，避免关闭时丢失状态
    property bool expandedState: false

    // 最大化与全屏在本应用中语义相同，统一视为“展开”
    function isExpandedVisibility() {
        if (!window) {
            return false;
        }
        return window.visibility === Window.Maximized || window.visibility === Window.FullScreen;
    }

    function updateNormalGeometry(x, y, width, height) {
        normalX = x;
        normalY = y;
        normalWidth = width;
        normalHeight = height;
    }

    function captureNormalGeometry() {
        if (!window) {
            return;
        }

        updateNormalGeometry(window.x, window.y, window.width, window.height);
    }

    function clampGeometry() {
        if (!window) {
            return;
        }

        const screen = window.screen;
        if (!screen) {
            return;
        }

        const bounds = screen.availableGeometry;
        if (!bounds) {
            return;
        }
        if (window.width > bounds.width) {
            window.width = bounds.width;
        }
        if (window.height > bounds.height) {
            window.height = bounds.height;
        }
        if (window.x < bounds.x) {
            window.x = bounds.x;
        }
        if (window.y < bounds.y) {
            window.y = bounds.y;
        }
        if (window.x + window.width > bounds.x + bounds.width) {
            window.x = bounds.x + bounds.width - window.width;
        }
        if (window.y + window.height > bounds.y + bounds.height) {
            window.y = bounds.y + bounds.height - window.height;
        }
    }

    function persistGeometry() {
        if (!configService || !window) {
            return;
        }

        // 最小化时 visibility 已不是 Maximized/FullScreen，需用 expandedState 保留“下次启动是否展开”
        const isExpanded = isExpandedVisibility() || (window.visibility === Window.Minimized && expandedState);
        const isSpecialState = isExpanded || window.visibility === Window.Minimized;
        const widthToSave = isSpecialState ? normalWidth : window.width;
        const heightToSave = isSpecialState ? normalHeight : window.height;
        const xToSave = isSpecialState ? normalX : window.x;
        const yToSave = isSpecialState ? normalY : window.y;
        configService.setWindowState({
            x: Math.round(xToSave),
            y: Math.round(yToSave),
            width: Math.round(widthToSave),
            height: Math.round(heightToSave),
            maximized: isExpanded
        });
    }

    function beginStateTransition() {
        stateTransitionInProgress = true;
    }

    function requestRestoreNormalWindow() {
        if (!window) {
            return;
        }

        pendingNormalRestore = true;
        beginStateTransition();
        // 全屏/最大化退出后回到窗口化，并恢复进入前的尺寸
        window.showNormal();
    }

    // 计算最大化/全屏标题栏拖动时，还原为窗口化后的几何位置。
    // 保持光标在标题栏上的相对水平位置，竖直方向贴住光标，避免还原后窗口“跳走”。
    function computeTitleBarDragRestore(screenX, screenY, mouseX, mouseY, currentWidth, restoreWidth, restoreHeight) {
        const width = Math.max(restoreWidth, 1);
        const height = Math.max(restoreHeight, 1);
        const ratioX = currentWidth > 0 ? (mouseX / currentWidth) : 0.5;
        return {
            x: Math.round(screenX - width * ratioX),
            y: Math.round(screenY - mouseY),
            width: width,
            height: height
        };
    }

    // 标题栏按下拖动：若窗口处于最大化/全屏，先恢复到窗口化尺寸并落到光标下，再启动系统拖动。
    // 之前直接 startSystemMove 会在 Windows 上拖动仍保持最大化尺寸，无法恢复窗口化。
    function beginTitleBarDrag(mouseX, mouseY) {
        if (!window) {
            return false;
        }

        if (!isExpandedVisibility()) {
            window.startSystemMove();
            return true;
        }

        const screenX = window.x + mouseX;
        const screenY = window.y + mouseY;
        let restoreWidth = normalWidth > 0 ? normalWidth : (window.defaultWidth > 0 ? window.defaultWidth : 900);
        let restoreHeight = normalHeight > 0 ? normalHeight : (window.defaultHeight > 0 ? window.defaultHeight : 680);

        const geometry = computeTitleBarDragRestore(screenX, screenY, mouseX, mouseY, window.width, restoreWidth, restoreHeight);

        pendingNormalRestore = false;
        beginStateTransition();
        window.showNormal();
        // showNormal 的 visibility 回调可能清掉过渡标记，这里重新进入过渡，避免宽高变化回写 normal 尺寸。
        beginStateTransition();

        window.x = geometry.x;
        window.y = geometry.y;
        window.width = geometry.width;
        window.height = geometry.height;
        clampGeometry();
        updateNormalGeometry(window.x, window.y, window.width, window.height);
        expandedState = false;
        stateTransitionInProgress = false;
        window.startSystemMove();
        return true;
    }

    property Connections windowConnections: Connections {
        target: persistence.window
        function onXChanged() {
            if (persistence.window.visibility === Window.Windowed && !persistence.stateTransitionInProgress) {
                persistence.normalX = persistence.window.x;
            }
        }

        function onYChanged() {
            if (persistence.window.visibility === Window.Windowed && !persistence.stateTransitionInProgress) {
                persistence.normalY = persistence.window.y;
            }
        }

        function onWidthChanged() {
            if (persistence.window.visibility === Window.Windowed && !persistence.stateTransitionInProgress) {
                persistence.normalWidth = persistence.window.width;
            }
        }

        function onHeightChanged() {
            if (persistence.window.visibility === Window.Windowed && !persistence.stateTransitionInProgress) {
                persistence.normalHeight = persistence.window.height;
            }
        }

        function onVisibilityChanged() {
            if (persistence.window.visibility === Window.Windowed && persistence.pendingNormalRestore) {
                persistence.window.x = Math.round(persistence.normalX);
                persistence.window.y = Math.round(persistence.normalY);
                persistence.window.width = Math.round(persistence.normalWidth);
                persistence.window.height = Math.round(persistence.normalHeight);
                persistence.clampGeometry();
                persistence.pendingNormalRestore = false;
                persistence.expandedState = false;
            } else if (persistence.window.visibility !== Window.Windowed) {
                persistence.pendingNormalRestore = false;
            }

            // 最大化与全屏都记为 expanded；回到窗口化时清除；最小化时保留
            if (persistence.isExpandedVisibility()) {
                persistence.expandedState = true;
            } else if (persistence.window.visibility === Window.Windowed) {
                persistence.expandedState = false;
            }

            persistence.stateTransitionInProgress = false;
            persistence.persistGeometry();
        }

        function onScreenChanged() {
            persistence.clampGeometry();
        }
    }
}
