import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// The memory list, newest first. Clicking an item recalls it; MC, M+ and M−
// under each item act on that item alone. Windows shows them on hover only;
// here they stay visible, so they can be found without the mouse over the item.
// Greyed out while the display shows an error.
Item {
    id: root

    property var engine

    signal recalled()

    readonly property bool usable: engine && !engine.error
    // In Standard mode a recalled value goes into the notepad's text.
    readonly property bool notepadMode: engine === calc && session.mode === "standard"

    ListView {
        id: list
        objectName: "memoryList"
        anchors.fill: parent
        anchors.bottomMargin: clearKey.height + 8
        clip: true
        model: root.engine ? root.engine.memory : []
        boundsBehavior: Flickable.StopAtBounds
        opacity: root.usable ? 1 : 0.35
        ScrollBar.vertical: ScrollBar { objectName: "memoryScrollBar"; policy: ScrollBar.AsNeeded }
        FastWheel { view: list; row: list.count > 0 ? list.contentHeight / list.count : 40 }

        delegate: AbstractButton {
            id: item
            required property var modelData
            required property int index

            objectName: "memory_" + index
            width: ListView.view.width
            focusPolicy: Qt.NoFocus
            hoverEnabled: true
            enabled: root.usable
            padding: 8
            // The scroll bar lies over the items' right edge and takes clicks
            // even while it is faded out, so keep the buttons clear of it.
            rightPadding: 8 + (list.ScrollBar.vertical ? list.ScrollBar.vertical.width : 0)
            Accessible.role: Accessible.Button
            Accessible.name: qsTr("Memory item %1").arg(modelData)

            background: Rectangle {
                radius: Math.min(4, theme.radius)
                color: item.down ? Qt.rgba(theme.controlColor.r, theme.controlColor.g, theme.controlColor.b, theme.pressedFillAlpha)
                     : item.hovered ? Qt.rgba(theme.controlColor.r, theme.controlColor.g, theme.controlColor.b, theme.hoverFillAlpha)
                     : "transparent"
            }

            contentItem: Column {
                spacing: 4
                Label {
                    width: parent.width
                    height: Math.round(theme.fontSize * 2.2)
                    text: item.modelData
                    color: theme.foreground
                    font.pixelSize: Math.round(theme.fontSize * 1.8)
                    font.weight: Font.DemiBold
                    fontSizeMode: Text.HorizontalFit
                    minimumPixelSize: 6
                    horizontalAlignment: Text.AlignRight
                    verticalAlignment: Text.AlignVCenter
                }
                Row {
                    anchors.right: parent.right
                    spacing: 4
                    height: Math.round(theme.fontSize * 2)
                    Repeater {
                        model: [
                            {c: "MC", t: "MC", n: qsTr("Clear memory item %1")},
                            {c: "M+", t: "M+", n: qsTr("Add to memory item %1")},
                            {c: "M-", t: "M−", n: qsTr("Subtract from memory item %1")}
                        ]
                        CalcKey {
                            required property var modelData
                            objectName: "mem_" + modelData.c + "_" + item.index
                            command: modelData.c
                            text: modelData.t
                            // Names the value too, since every item has these three.
                            Accessible.name: modelData.n.arg(item.modelData)
                            kind: "op"
                            textScale: 1
                            width: Math.round(theme.fontSize * 3.2)
                            height: Math.round(theme.fontSize * 2)
                            enabled: !root.notepadMode || command === "MC" || (notepad.current.state === "ok"
                                     && !notepad.current.hasUnit && notepad.current.number !== "")
                            onClicked: root.notepadMode ? notepad.memoryKey(command, item.index)
                                                        : root.engine.memoryAction(command, item.index)
                        }
                    }
                }
            }

            onClicked: {
                if (root.notepadMode)
                    notepad.memoryKey("MR", index)
                else
                    root.engine.memoryAction("MR", index)
                root.recalled()
            }
        }
    }

    Label {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: 12
        visible: list.count === 0
        text: qsTr("There's nothing saved in memory")
        color: theme.foreground
        font.pixelSize: Math.round(theme.fontSize * 1.1)
        wrapMode: Text.Wrap
    }

    CalcKey {
        id: clearKey
        command: "memoryclear"
        kind: "flat"
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: 4
        width: Math.round(theme.fontSize * 3)
        height: Math.round(theme.fontSize * 3)
        visible: list.count > 0
        enabled: root.usable
        Accessible.name: qsTr("Clear all memory")
        contentItem: Item {
            Glyph { anchors.centerIn: parent; name: "trash"; width: theme.fontSize * 1.5; height: width }
        }
        onClicked: root.engine.memoryAction("MC", -1)
    }
}
