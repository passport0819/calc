import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// One calculator key, styled like an Omarchy shell control. It never takes
// keyboard focus, so typing keeps going to the window's key handler after a
// click (the old app lost the keyboard exactly here). Tab reaches the few
// that are tab stops (date fields, choices, the menu button); what they do
// not use themselves still goes to the window's key handler.
AbstractButton {
    id: key

    // The engine command this key sends; the key's objectName is derived from
    // it so tests and the geometry check can find every key.
    property string command
    // "digit" (stronger fill), "op", "accent" (the = key), "flat" (no fill
    // until hovered, for the memory row, flyout openers and toolbars).
    property string kind: "op"
    // Drawn in the accent, for toggles that are on (2nd, hyp, F-E, ...).
    property bool active: false
    // Text size relative to the theme's base size.
    property real textScale: kind === "digit" || kind === "accent" ? 1.5 : 1.3
    property color textColor: kind === "accent" || active ? theme.accentForeground : theme.foreground
    property int textAlignment: Text.AlignHCenter
    // Reached with Tab; Space and Enter press it.
    property bool tabStop: false
    // The frame that shows where the keyboard is.
    property bool ring: activeFocus
    // Small elements cap the corner radius, as Omarchy's controls do.
    readonly property bool small: kind === "flat" || height < theme.fontSize * 2.4

    objectName: "key_" + command
    // Fixed implicit size: the label's font follows the key's height, so the
    // key's size must not follow the label.
    implicitWidth: Math.round(theme.fontSize * 3.5)
    implicitHeight: Math.round(theme.fontSize * 2.6)
    focusPolicy: tabStop ? Qt.TabFocus : Qt.NoFocus
    Keys.enabled: tabStop
    Keys.forwardTo: tabStop && ApplicationWindow.window?.typingTarget ? [ApplicationWindow.window.typingTarget] : []
    Keys.onPressed: (event) => {
        if (key.handleKey(event)) {
            event.accepted = true
        } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
            event.accepted = true
            if (!event.isAutoRepeat)
                key.click()
        }
    }
    // For keys with more to do (DateField); true when it took the key.
    function handleKey(event) { return false }
    hoverEnabled: true
    padding: 0
    leftPadding: 4
    rightPadding: 4
    opacity: enabled ? 1 : 0.35
    Accessible.role: Accessible.Button
    Accessible.name: text

    function fill(alpha) {
        return Qt.rgba(theme.controlColor.r, theme.controlColor.g, theme.controlColor.b, alpha)
    }

    background: Rectangle {
        radius: Math.min(key.small ? Math.min(4, theme.radius) : theme.radius, key.height / 2)
        color: {
            if (key.kind === "accent" || key.active) {
                if (key.down)
                    return Qt.darker(theme.accent, 1.2)
                return key.hovered ? Qt.lighter(theme.accent, 1.1) : theme.accent
            }
            if (key.down)
                return key.fill(theme.pressedFillAlpha)
            if (key.hovered)
                return key.fill(theme.hoverFillAlpha)
            if (key.kind === "flat")
                return "transparent"
            return key.fill(theme.normalFillAlpha * (key.kind === "digit" ? 2 : 1))
        }
        border.width: key.ring ? Math.max(2, theme.borderWidth)
                    : key.kind === "flat" && !key.hovered ? 0 : theme.borderWidth
        border.color: key.ring || key.kind === "accent" || key.active
                      ? theme.accent
                      : Qt.rgba(theme.borderColor.r, theme.borderColor.g, theme.borderColor.b,
                                key.hovered ? theme.hoverBorderAlpha : theme.normalBorderAlpha)
    }

    contentItem: Label {
        objectName: "keylabel"
        text: key.text
        color: key.textColor
        font.family: theme.fontFamily
        font.pixelSize: Math.max(6, Math.round(Math.min(theme.fontSize * key.textScale, key.height * 0.55)))
        font.weight: key.kind === "digit" ? Font.DemiBold : Font.Normal
        // Shrinks instead of clipping when a key gets narrow.
        fontSizeMode: Text.Fit
        minimumPixelSize: 6
        horizontalAlignment: key.textAlignment
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideNone
        wrapMode: Text.NoWrap
    }
}
