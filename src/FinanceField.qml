import QtQuick
import QtQuick.Controls
import QtQuick.Templates as T

// One number field of the finance page, drawn like the other controls. It
// is a tab stop and takes typing itself (digits, a decimal comma or point,
// pasted text); the finance model reads the text, so the field never
// changes what was typed. Ctrl+C without a selection copies the main
// result, like Ctrl+C on the other pages.
T.TextField {
    id: field

    // The model's key for this field ("loan.amount").
    property string key
    readonly property bool tabStop: true

    objectName: "field_" + key.replace(".", "_")
    text: finance.inputs[key] ?? ""
    onTextEdited: finance.setInput(key, text)
    // 0.12.0: Enter puts the calculation shown into the sheet shown.
    onAccepted: if (ApplicationWindow.window) ApplicationWindow.window.keepCalculation()

    activeFocusOnTab: true
    hoverEnabled: true
    selectByMouse: true
    inputMethodHints: Qt.ImhFormattedNumbersOnly | Qt.ImhNoPredictiveText
    font.family: theme.fontFamily
    font.pixelSize: Math.round(theme.fontSize * 1.1)
    color: theme.foreground
    selectionColor: theme.accent
    selectedTextColor: theme.accentForeground
    verticalAlignment: TextInput.AlignVCenter
    leftPadding: 8
    rightPadding: 8
    topPadding: 0
    bottomPadding: 0
    implicitWidth: Math.round(theme.fontSize * 8)
    implicitHeight: Math.round(theme.fontSize * 2.8)
    Accessible.role: Accessible.EditableText

    Keys.onPressed: (event) => {
        if (event.matches(StandardKey.Copy) && field.selectedText === "" && ApplicationWindow.window) {
            ApplicationWindow.window.copyNumber()
            event.accepted = true
        }
    }

    Label {
        objectName: "placeholder"
        x: field.leftPadding
        width: field.width - field.leftPadding - field.rightPadding
        height: field.height
        visible: field.text === "" && field.placeholderText !== ""
        text: field.placeholderText
        color: theme.muted
        font: field.font
        elide: Text.ElideRight
        verticalAlignment: Text.AlignVCenter
    }

    background: Rectangle {
        radius: Math.min(4, theme.radius)
        color: Qt.rgba(theme.controlColor.r, theme.controlColor.g, theme.controlColor.b,
                       field.hovered ? theme.hoverFillAlpha : theme.normalFillAlpha)
        border.width: field.activeFocus ? Math.max(2, theme.borderWidth) : theme.borderWidth
        border.color: field.activeFocus ? theme.accent
                    : Qt.rgba(theme.borderColor.r, theme.borderColor.g, theme.borderColor.b,
                              field.hovered ? theme.hoverBorderAlpha : theme.normalBorderAlpha)
    }
}
