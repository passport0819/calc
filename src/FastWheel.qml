import QtQuick
import QtQuick.Controls

// The wheel for a list or the notepad. Qt's own views move a touchpad's
// small Wayland steps one to one in pixels or with a soft animation whose
// distance varies (a mouse wheel notch moved the history 29 to 62 px, less
// than one entry). Here a touchpad step counts four times and a mouse wheel
// notch moves three rows, at once and never beyond either end.
// Put it inside the Flickable or ListView it moves and name that view.
WheelHandler {
    id: handler

    // The view that moves (inside a view, the handler's parent is the
    // view's contentItem, so it is named, not found).
    required property Flickable view
    // The height of one row (an entry, a line of text).
    property real row: 40
    property real touchpadFactor: 4

    acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
    onWheel: event => {
        const v = handler.view
        const dy = event.pixelDelta.y !== 0 ? event.pixelDelta.y * handler.touchpadFactor
                                            : event.angleDelta.y / 120 * handler.row * 3
        const top = v.originY
        const bottom = Math.max(top, v.originY + v.contentHeight - v.height)
        v.contentY = Math.max(top, Math.min(bottom, v.contentY - dy))
        event.accepted = true
        // A scroll bar shows only while it is "active", and a view whose
        // contentY is set does not count as moving: say so here, and let
        // go a moment after the last step (the bar then fades by itself).
        const bar = v.ScrollBar.vertical
        if (bar) {
            bar.active = true
            handler.idle.restart()
        }
    }

    readonly property Timer idle: Timer {
        interval: 300
        onTriggered: {
            const bar = handler.view.ScrollBar.vertical
            if (bar)
                bar.active = bar.hovered || bar.pressed
        }
    }
}
