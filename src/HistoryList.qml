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

        // The entry recalls on a click; a small delete button shows on the
        // entry under the mouse, and a right-click offers "Delete", as in
        // Windows. The button lies beside the entry's recall area, not in
        // it, so a click on it never recalls, and it works on an entry that
        // cannot be recalled here (greyed out) too.
        delegate: Item {
            id: row
            required property var modelData
            required property int index

            width: ListView.view.width
            height: entry.implicitHeight

            HoverHandler { id: rowHover }
            TapHandler {
                acceptedButtons: Qt.RightButton
                onTapped: (eventPoint) => {
                    entryMenu.index = row.index
                    entryMenu.popup(row, eventPoint.position)
                }
            }

            AbstractButton {
                id: entry
                objectName: "history_" + row.index
                anchors.fill: parent
                focusPolicy: Qt.NoFocus
                hoverEnabled: true
                // A notepad result with a unit ("18.5 L") goes back into the
                // notepad only; Scientific's display holds plain numbers.
                enabled: !calc.error && (session.mode === "standard" || row.modelData.recallable !== false)
                padding: 8
                // Room for the delete button, kept whether it shows or not,
                // so the text does not move under the mouse.
                leftPadding: deleteKey.width + 12
                Accessible.role: Accessible.Button
                Accessible.name: row.modelData.expression + " " + row.modelData.result

                background: Rectangle {
                    radius: Math.min(4, theme.radius)
                    color: entry.down ? Qt.rgba(theme.controlColor.r, theme.controlColor.g, theme.controlColor.b, theme.pressedFillAlpha)
                         : rowHover.hovered ? Qt.rgba(theme.controlColor.r, theme.controlColor.g, theme.controlColor.b, theme.hoverFillAlpha)
                         : "transparent"
                }

                contentItem: Column {
                    spacing: 2
                    Label {
                        width: parent.width
                        text: row.modelData.expression
                        color: theme.muted
                        font.pixelSize: Math.round(theme.fontSize * 1.05)
                        horizontalAlignment: Text.AlignRight
                        elide: Text.ElideLeft
                    }
                    Label {
                        width: parent.width
                        height: Math.round(theme.fontSize * 2.2)
                        text: row.modelData.result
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
                        notepad.insertHistory(row.index)
                    else
                        calc.recallHistory(row.index)
                    root.recalled()
                }
            }

            CalcKey {
                id: deleteKey
                command: "historydelete_" + row.index
                kind: "flat"
                visible: rowHover.hovered
                anchors.left: parent.left
                anchors.leftMargin: 4
                anchors.verticalCenter: parent.verticalCenter
                width: Math.round(theme.fontSize * 2.4)
                height: width
                Accessible.name: qsTr("Delete %1 from the history").arg(row.modelData.expression)
                contentItem: Item {
                    Glyph { anchors.centerIn: parent; name: "trash"; width: theme.fontSize * 1.2; height: width }
                }
                onClicked: calc.deleteHistory(row.index)
            }
        }
    }

    // The right-click menu of an entry.
    Menu {
        id: entryMenu
        property int index: -1
        padding: 4
        Material.roundedScale: theme.radius
        background: Rectangle {
            implicitWidth: Math.round(theme.fontSize * 10)
            color: theme.surface
            radius: Math.min(8, theme.radius)
            border.width: theme.borderWidth
            border.color: Qt.rgba(theme.borderColor.r, theme.borderColor.g, theme.borderColor.b, theme.normalBorderAlpha)
        }
        MenuItem {
            objectName: "historyMenuDelete"
            text: qsTr("Delete")
            onTriggered: calc.deleteHistory(entryMenu.index)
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
