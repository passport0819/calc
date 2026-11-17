import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// Every keyboard shortcut, opened with F1 or ?.
Popup {
    id: help

    parent: Overlay.overlay
    modal: true
    dim: true
    focus: false
    padding: 12
    closePolicy: Popup.CloseOnPressOutside | Popup.CloseOnEscape
    width: Math.min(parent ? parent.width - 16 : 400, theme.fontSize * 40)
    height: Math.min(parent ? parent.height - 16 : 600, theme.fontSize * 52)
    x: parent ? (parent.width - width) / 2 : 0
    y: parent ? (parent.height - height) / 2 : 0
    Material.roundedScale: theme.radius

    background: Rectangle {
        color: theme.surface
        radius: Math.min(8, theme.radius)
        border.width: theme.borderWidth
        border.color: Qt.rgba(theme.borderColor.r, theme.borderColor.g, theme.borderColor.b, theme.normalBorderAlpha)
    }

    readonly property var sections: [
        {title: qsTr("Everywhere"), rows: [
            ["Alt+1 … Alt+4", qsTr("Standard, Scientific, Programmer, Date calculation")],
            ["Ctrl+C / Ctrl+V", qsTr("Copy / paste the number")],
            ["Ctrl+H", qsTr("History")],
            ["F1, ?", qsTr("This list")],
            ["Esc", qsTr("Close a menu, otherwise clear")]
        ]},
        {title: qsTr("Standard (notepad)"), rows: [
            [qsTr("Type"), qsTr("A calculation per line, German or English: 5 kg in lb, 19 % von 340")],
            ["Rent = 850", qsTr("Names a result for the lines below: Rent × 12")],
            ["100 € in $", qsTr("Currencies with the converter's rates; the date of the rates shows beside the result")],
            [qsTr("Sentence"), qsTr("Not understood? Leave the line and an AI rewrites it; its reading shows beside the result (Settings → AI for sentences)")],
            ["Enter", qsTr("New line")],
            ["Ctrl+C / Ctrl+V / Ctrl+Z", qsTr("Copy, paste, undo text")],
            ["# …", qsTr("A comment; a line without numbers is a note")],
            ["F1", qsTr("This list (? is typed in the notepad)")]
        ]},
        {title: qsTr("Scientific"), rows: [
            ["0–9 . ,", qsTr("Digits and decimal point")],
            ["+ − * /", qsTr("Add, subtract, multiply, divide")],
            ["Enter, =", qsTr("Equals")],
            ["Esc / Delete / Backspace", qsTr("C / CE / delete last digit")],
            ["F9", qsTr("Change sign")],
            ["%  R  @  Q", qsTr("Percent (Mod in Scientific), 1/x, square root, square")],
            ["Ctrl+M P Q R L", qsTr("Memory: MS, M+, M−, MR, MC")],
            ["Ctrl+Shift+D", qsTr("Clear history")],
            ["( )", qsTr("Parentheses")],
            ["^ Y / Ctrl+Y", qsTr("xʸ / ʸ√x")],
            ["S O T", qsTr("sin cos tan (Shift: inverse, Ctrl: hyperbolic)")],
            ["L / N / Ctrl+N", qsTr("log / ln / eˣ")],
            ["G / Ctrl+G", qsTr("2ˣ / 10ˣ")],
            ["#  B  !  |", qsTr("x³, ∛x, n!, |x|")],
            ["P / Shift+E", qsTr("π / e")],
            ["X  V  M", qsTr("exp, F-E, →dms")],
            ["F3 F4 F5", qsTr("Degrees, radians, gradians")]
        ]},
        {title: qsTr("Programmer"), rows: [
            ["A–F", qsTr("Hex digits")],
            ["F5 F6 F7 F8", qsTr("HEX, DEC, OCT, BIN")],
            ["F12 F2 F3 F4", qsTr("QWORD, DWORD, WORD, BYTE")],
            ["& | ^ ~", qsTr("AND, OR, XOR, NOT")],
            [". \\", qsTr("NAND, NOR")],
            ["< >", qsTr("Shift left, shift right")],
            ["%", qsTr("Modulo")]
        ]}
    ]

    contentItem: Flickable {
        objectName: "helpContent"
        clip: true
        contentWidth: width
        contentHeight: column.implicitHeight
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

        Column {
            id: column
            width: parent.width
            spacing: 4

            Label {
                text: qsTr("Keyboard shortcuts")
                color: theme.foreground
                font.pixelSize: Math.round(theme.fontSize * 1.4)
                font.weight: Font.DemiBold
                bottomPadding: 4
            }

            Repeater {
                model: help.sections
                Column {
                    required property var modelData
                    width: column.width
                    spacing: 2
                    Label {
                        text: modelData.title
                        color: theme.accent
                        font.pixelSize: Math.round(theme.fontSize * 1.1)
                        font.weight: Font.DemiBold
                        topPadding: 8
                    }
                    Repeater {
                        model: modelData.rows
                        Row {
                            required property var modelData
                            width: column.width
                            spacing: 8
                            Label {
                                width: parent.width * 0.4
                                text: modelData[0]
                                color: theme.foreground
                                font.pixelSize: theme.fontSize
                                wrapMode: Text.Wrap
                            }
                            Label {
                                width: parent.width * 0.6 - 8
                                text: modelData[1]
                                color: theme.muted
                                font.pixelSize: theme.fontSize
                                wrapMode: Text.Wrap
                            }
                        }
                    }
                }
            }
        }
    }
}
