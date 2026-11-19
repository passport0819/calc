import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// The calculation history of Standard and Scientific, newest first. Clicking
// an entry puts its expression and result back on screen. Notepad lines
// come in when they are finished (the cursor leaves them with a result).
Item {
    id: root

    signal recalled()

    // Deletes one entry where it is: the model is replaced on every change,
    // which would send the list back to the newest entries; it stays where
    // the user was (or at its new end, when the last rows were shown).
    function deleteEntry(index) {
        // The entry at the top of the view and how far it is scrolled in.
        // When the deleted one lay above it, it moves up by one; when it
        // was the deleted one, the next takes its place.
        let top = list.indexAt(0, list.contentY)
        const shown = top >= 0 ? list.itemAtIndex(top) : null
        const offset = shown ? list.contentY - shown.y : 0
        calc.deleteHistory(index)
        if (!shown || list.count === 0)
            return
        if (index < top)
            top -= 1
        top = Math.min(top, list.count - 1)
        // After the reset only the rows in view are built, so the list
        // places that entry first (which keeps it within its ends), then
        // moves on by the part of it that was scrolled out, never past
        // the last entry. This needs each row's height as soon as it is
        // built (see the entry's content below).
        list.positionViewAtIndex(top, ListView.Beginning)
        list.forceLayout()
        const end = Math.max(list.originY, list.originY + list.contentHeight - list.height)
        list.contentY = Math.min(list.contentY + offset, end)
    }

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
        // it: the recall area starts right of the button's column, so a
        // press there never recalls, also while the button is not shown
        // (right after a delete, before the mouse moves, the row that slid
        // up has no button yet). It works on an entry that cannot be
        // recalled here (greyed out) too.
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
                    entryMenu.entry = JSON.stringify(row.modelData)
                    entryMenu.popup(row, eventPoint.position)
                }
            }

            // The whole row lights up, the delete button's column too.
            Rectangle {
                anchors.fill: parent
                radius: Math.min(4, theme.radius)
                color: entry.down ? Qt.rgba(theme.controlColor.r, theme.controlColor.g, theme.controlColor.b, theme.pressedFillAlpha)
                     : rowHover.hovered ? Qt.rgba(theme.controlColor.r, theme.controlColor.g, theme.controlColor.b, theme.hoverFillAlpha)
                     : "transparent"
            }

            AbstractButton {
                id: entry
                objectName: "history_" + row.index
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                anchors.right: parent.right
                anchors.left: deleteKey.right
                // The text starts where it did when the button filled the
                // row (8 px right of the delete button's column).
                anchors.leftMargin: 4
                focusPolicy: Qt.NoFocus
                hoverEnabled: true
                // A notepad result with a unit ("18.5 L") goes back into the
                // notepad only; Scientific's display holds plain numbers.
                enabled: !calc.error && (session.mode === "standard" || row.modelData.recallable !== false)
                padding: 8
                leftPadding: 4
                Accessible.role: Accessible.Button
                Accessible.name: row.modelData.expression + " " + row.modelData.result

                background: Item {}

                // Two lines, laid out by anchors rather than a Column: a
                // Column learns its height only when it is next laid out,
                // so a row just built after a delete would count as a few
                // pixels high and the list could not keep its place.
                contentItem: Item {
                    implicitHeight: expressionLabel.implicitHeight + 2 + resultLabel.height
                    Label {
                        id: expressionLabel
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        text: row.modelData.expression
                        color: theme.muted
                        font.pixelSize: Math.round(theme.fontSize * 1.05)
                        horizontalAlignment: Text.AlignRight
                        elide: Text.ElideLeft
                    }
                    Label {
                        id: resultLabel
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: expressionLabel.bottom
                        anchors.topMargin: 2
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
                // Hidden, it keeps its place: the recall area starts right of
                // it whether it shows or not, so the text does not move under
                // the mouse.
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
                onClicked: root.deleteEntry(row.index)
            }
        }
    }

    // The right-click menu of an entry. It remembers the entry, not only
    // its place: an entry can come in while the menu is open (an AI answer
    // in Standard) and move the others down. Any change of the history
    // closes the menu, and "Delete" checks the entry before it deletes.
    Menu {
        id: entryMenu
        property int index: -1
        property string entry: ""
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
            onTriggered: {
                const current = calc.history[entryMenu.index]
                if (current !== undefined && JSON.stringify(current) === entryMenu.entry)
                    root.deleteEntry(entryMenu.index)
            }
        }
    }

    Connections {
        target: calc
        function onHistoryChanged() { entryMenu.close() }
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
