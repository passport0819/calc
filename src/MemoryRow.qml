import QtQuick

// MC MR M+ M− MS M▾, the memory keys above the keypad. M▾ opens the memory
// list; it is hidden while the side pane already shows the memory.
Item {
    id: row

    property var engine
    property bool showListKey: true
    // Programmer shows only MS and M▾, like Windows.
    property bool compact: false
    // Standard's notepad: MS, M+ and M− take the result of the line with the
    // cursor, MR writes the value into the text.
    property bool notepadMode: false
    readonly property bool lineHasNumber: notepadMode && notepad.current.state === "ok"
                                          && !notepad.current.hasUnit && notepad.current.number !== ""

    signal openList()

    readonly property var keys: (compact ? [
        {c: "MS", t: "MS", n: qsTr("Memory store")}
    ] : [
        {c: "MC", t: "MC", n: qsTr("Clear all memory")},
        {c: "MR", t: "MR", n: qsTr("Memory recall")},
        {c: "M+", t: "M+", n: qsTr("Memory add")},
        {c: "M-", t: "M−", n: qsTr("Memory subtract")},
        {c: "MS", t: "MS", n: qsTr("Memory store")}
    ]).concat(showListKey ? [{c: "memlist", t: "M▾", n: qsTr("Open memory flyout")}] : [])

    readonly property real cellWidth: width / Math.max(1, keys.length)

    Repeater {
        model: row.keys

        CalcKey {
            required property var modelData
            required property int index
            command: modelData.c
            text: modelData.t
            Accessible.name: modelData.n
            kind: "flat"
            textScale: 1.05
            x: index * row.cellWidth
            width: row.cellWidth
            height: row.height
            enabled: {
                if (!row.engine)
                    return false
                if (command === "memlist")
                    return row.engine.memory.length > 0 && !row.engine.error
                if (row.notepadMode) {
                    if (command === "MC" || command === "MR")
                        return row.engine.memory.length > 0
                    return row.lineHasNumber
                }
                return row.engine.disabledCommands.indexOf(command) < 0
            }
            onClicked: {
                if (command === "memlist")
                    row.openList()
                else if (row.notepadMode)
                    notepad.memoryKey(command, -1)
                else
                    row.engine.memoryAction(command, -1)
            }
        }
    }
}
