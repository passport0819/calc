import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// A light-dismiss panel under a button (Trigonometry, Function, Bitwise, Bit
// shift, the calendar). Typing keeps going to the calculator while it is
// open, and Escape is handled by the window. 0.15.0: it takes the keyboard
// while open (PopupKeys), only so that a screen reader hears it open and its
// name; every key goes on to where it went before.
Popup {
    id: flyout

    // The button it opens under; the flyout stays inside the window.
    property Item anchorItem
    property real preferredWidth: 320
    // What a screen reader calls it ("Trigonometry").
    property string name
    // Where its keys go: the window's key handler, or the field it belongs
    // to (the calendar's date field, which moves in it with the arrows).
    property Item keyTarget: null
    // What a screen reader says while the keyboard is in it; the calendar
    // names the day the arrows have reached.
    property string keysName: name
    // Whether the keyboard is in it.
    readonly property bool keysHere: popupKeys.activeFocus

    parent: Overlay.overlay
    focus: true
    modal: false
    padding: 6
    closePolicy: Popup.CloseOnPressOutside | Popup.CloseOnEscape
    Material.roundedScale: theme.radius

    // It closes at once instead of fading out like other Material popups: a
    // fading flyout still took clicks, so a double click on "sin" applied it
    // twice and a quick click on a key under the flyout hit the flyout.
    exit: null

    width: Math.min(preferredWidth, (parent ? parent.width : preferredWidth) - 8)
    // Placed when it opens, from where the button is at that moment.
    onAboutToShow: place()
    onHeightChanged: if (visible) place()

    // Like Windows, a light-dismiss flyout closes when the window changes
    // size; otherwise it could stay behind away from its button, or outside
    // the window altogether.
    Connections {
        target: flyout.parent
        function onWidthChanged() { flyout.close() }
        function onHeightChanged() { flyout.close() }
    }

    // A press on the opener closes the open flyout before the opener sees
    // the press (it is a press outside the flyout). The opener's click must
    // then leave it closed instead of opening it again. justClosed is true
    // only until the event that closed the flyout has been handled, so the
    // opener reacts at once to any later click, after Escape or after an
    // entry was chosen too.
    property bool justClosed: false
    property bool pressClosedIt: false
    onClosed: {
        justClosed = true
        Qt.callLater(() => flyout.justClosed = false)
    }
    Connections {
        target: flyout.anchorItem
        ignoreUnknownSignals: true
        function onPressedChanged() {
            if (flyout.anchorItem.pressed)
                flyout.pressClosedIt = flyout.visible || flyout.justClosed
        }
    }

    function toggle() {
        const wasOpen = visible || pressClosedIt
        pressClosedIt = false
        if (wasOpen)
            close()
        else
            open()
    }

    function place() {
        if (!anchorItem || !parent)
            return
        const p = anchorItem.mapToItem(parent, 0, 0)
        x = Math.max(4, Math.min(p.x, parent.width - width - 4))
        const below = p.y + anchorItem.height + 2
        // Opens above the button when there is no room below.
        y = below + height > parent.height - 4 ? Math.max(4, p.y - height - 2) : below
    }

    background: Rectangle {
        color: theme.surface
        radius: Math.min(8, theme.radius)
        border.width: theme.borderWidth
        border.color: Qt.rgba(theme.borderColor.r, theme.borderColor.g, theme.borderColor.b, theme.normalBorderAlpha)

        PopupKeys {
            id: popupKeys
            popup: flyout
            target: flyout.keyTarget ?? ApplicationWindow.window?.typingTarget ?? null
            name: flyout.keysName
        }
    }
}
