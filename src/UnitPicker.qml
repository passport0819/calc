import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// A drop-down of units (or the converter's and date mode's other choices),
// drawn flat like Windows. It never keeps the keyboard focus.
ComboBox {
    id: picker

    focusPolicy: Qt.NoFocus
    flat: true
    hoverEnabled: true
    font.pixelSize: Math.round(theme.fontSize * 1.1)
    Material.roundedScale: theme.radius
    Material.background: theme.surface
    Material.foreground: theme.foreground
    Material.accent: theme.accent
    implicitHeight: Math.round(theme.fontSize * 2.8)
    topInset: 0
    bottomInset: 0

    background: Rectangle {
        radius: Math.min(4, theme.radius)
        color: picker.pressed ? Qt.rgba(theme.controlColor.r, theme.controlColor.g, theme.controlColor.b, theme.pressedFillAlpha)
             : picker.hovered ? Qt.rgba(theme.controlColor.r, theme.controlColor.g, theme.controlColor.b, theme.hoverFillAlpha)
             : "transparent"
        border.width: picker.hovered ? theme.borderWidth : 0
        border.color: Qt.rgba(theme.borderColor.r, theme.borderColor.g, theme.borderColor.b, theme.hoverBorderAlpha)
    }

    // The ComboBox already keeps the arrow's room in its own rightPadding, so
    // the label adds none; reserving it twice left the small date pickers
    // (Years, Months, Days) no room at all for their number.
    contentItem: Label {
        leftPadding: 8
        text: picker.displayText
        color: theme.foreground
        font: picker.font
        elide: Text.ElideRight
        verticalAlignment: Text.AlignVCenter
    }

    popup.background: Rectangle {
        color: theme.surface
        radius: Math.min(8, theme.radius)
        border.width: theme.borderWidth
        border.color: Qt.rgba(theme.borderColor.r, theme.borderColor.g, theme.borderColor.b, theme.normalBorderAlpha)
    }
}
