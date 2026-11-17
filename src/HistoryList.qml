import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// The calculation history of Standard and Scientific, newest first. Clicking
// an entry puts its expression and result back on screen. Notepad lines
// come in when they are finished (the cursor leaves them with a result).
Item {
    id: root

    signal recalled()

    ListView {
        id: list
        objectName: "historyList"
        anchors.fill: parent
        anchors.bottomMargin: clearKey.height + 8
        clip: true
        model: calc.history
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
        FastWheel { view: list; row: list.count > 0 ? list.contentHeight / list.count : 40 }

        delegate: AbstractButton {
            id: entry
            required property var modelData
            required property int index

            objectName: "history_" + index
            width: ListView.view.width
            focusPolicy: Qt.NoFocus
            hoverEnabled: true
            // A notepad result with a unit ("18.5 L") goes back into the
            // notepad only; Scientific's display holds plain numbers.
            enabled: !calc.error && (session.mode === "standard" || entry.modelData.recallable !== false)
            padding: 8
            Accessible.role: Accessible.Button
            Accessible.name: modelData.expression + " " + modelData.result

            background: Rectangle {
                radius: Math.min(4, theme.radius)
                color: entry.down ? Qt.rgba(theme.controlColor.r, theme.controlColor.g, theme.controlColor.b, theme.pressedFillAlpha)
                     : entry.hovered ? Qt.rgba(theme.controlColor.r, theme.controlColor.g, theme.controlColor.b, theme.hoverFillAlpha)
                     : "transparent"
            }

            contentItem: Column {
                spacing: 2
                Label {
                    width: parent.width
                    text: entry.modelData.expression
                    color: theme.muted
                    font.pixelSize: Math.round(theme.fontSize * 1.05)
                    horizontalAlignment: Text.AlignRight
                    elide: Text.ElideLeft
                }
                Label {
                    width: parent.width
                    height: Math.round(theme.fontSize * 2.2)
                    text: entry.modelData.result
                    color: theme.foreground
                    font.pixelSize: Math.round(theme.fontSize * 1.8)
                    font.weight: Font.DemiBold
                    fontSizeMode: Text.HorizontalFit
                    minimumPixelSize: 6
                    horizontalAlignment: Text.AlignRight
                    verticalAlignment: Text.AlignVCenter
                }
            }

            onClicked: {
                // In Standard mode the result goes into the notepad's text.
                if (session.mode === "standard")
                    notepad.insertHistory(index)
                else
                    calc.recallHistory(index)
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
        text: qsTr("There's no history yet")
        color: theme.foreground
        font.pixelSize: Math.round(theme.fontSize * 1.1)
        wrapMode: Text.Wrap
    }

    CalcKey {
        id: clearKey
        command: "historyclear"
        kind: "flat"
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: 4
        width: Math.round(theme.fontSize * 3)
        height: Math.round(theme.fontSize * 3)
        visible: list.count > 0
        Accessible.name: qsTr("Clear all history")
        contentItem: Item {
            Glyph { anchors.centerIn: parent; name: "trash"; width: theme.fontSize * 1.5; height: width }
        }
        onClicked: calc.clearHistory()
    }
}
