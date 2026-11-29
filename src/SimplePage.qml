import QtQuick
import QtQuick.Layouts

// Simple mode: immediate execution (2 + 3 × 4 = 20) on Windows's 6 × 4
// keypad, as calc's Standard mode was before it became the notepad. It
// shares the engine with Scientific: the number, the memory and the history
// are the same in both.
Item {
    id: page

    property bool showMemoryListKey: true
    signal openMemoryList()
    signal displayMenuRequested(Item item, point position)

    function closePopups() { return false }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 4
        spacing: 4

        NumberDisplay {
            id: numberDisplay
            Layout.fillWidth: true
            Layout.preferredHeight: Math.round(Math.max(theme.fontSize * 5.5, Math.min(theme.fontSize * 12, page.height * 0.26)))
            expression: calc.expression
            value: calc.display
            onMenuRequested: (position) => page.displayMenuRequested(numberDisplay, position)
        }

        MemoryRow {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.round(theme.fontSize * 2.6)
            engine: calc
            showListKey: page.showMemoryListKey
            onOpenList: page.openMemoryList()
        }

        KeyPad {
            Layout.fillWidth: true
            Layout.fillHeight: true
            columns: 4
            engine: calc
            onActivated: (command) => calc.press(command)
            keys: [
                {c: "%", t: "%", n: qsTr("Percent")},
                {c: "CE", t: "CE", n: qsTr("Clear entry")},
                {c: "C", t: "C", n: qsTr("Clear")},
                {c: "back", t: "⌫", n: qsTr("Backspace")},
                {c: "inverse", t: "1/x", n: qsTr("Reciprocal")},
                {c: "square", t: "x²", n: qsTr("Square")},
                {c: "sqrt", t: "√x", n: qsTr("Square root")},
                {c: "/", t: "÷", n: qsTr("Divide by")},
                {c: "7", t: "7", n: qsTr("Seven"), k: "digit"},
                {c: "8", t: "8", n: qsTr("Eight"), k: "digit"},
                {c: "9", t: "9", n: qsTr("Nine"), k: "digit"},
                {c: "*", t: "×", n: qsTr("Multiply by")},
                {c: "4", t: "4", n: qsTr("Four"), k: "digit"},
                {c: "5", t: "5", n: qsTr("Five"), k: "digit"},
                {c: "6", t: "6", n: qsTr("Six"), k: "digit"},
                {c: "-", t: "−", n: qsTr("Minus")},
                {c: "1", t: "1", n: qsTr("One"), k: "digit"},
                {c: "2", t: "2", n: qsTr("Two"), k: "digit"},
                {c: "3", t: "3", n: qsTr("Three"), k: "digit"},
                {c: "+", t: "+", n: qsTr("Plus")},
                {c: "negate", t: "±", n: qsTr("Positive negative"), k: "digit"},
                {c: "0", t: "0", n: qsTr("Zero"), k: "digit"},
                {c: ".", t: ".", n: qsTr("Decimal separator"), k: "digit"},
                {c: "=", t: "=", n: qsTr("Equals"), k: "accent"}
            ]
        }
    }
}
