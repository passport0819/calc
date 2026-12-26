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

    // Whether an entry can be put back here: a notepad result with a unit
    // ("18.5 L") goes back into the notepad only.
    function recallable(entry) {
        return entry !== undefined && !calc.error && (session.mode === "standard" || entry.recallable !== false)
    }

    // Puts an entry back: into the notepad's text in Standard mode, else on
    // the display.
    function recall(index) {
        if (session.mode === "standard")
            notepad.insertHistory(index)
        else
            calc.recallHistory(index)
        root.recalled()
    }

    // R22: the keyboard into the list (Ctrl+Shift+H), on the newest entry.
    function takeKeyboard() {
        keyboard.chosen = 0
        keyboard.remember()
        keyboard.forceActiveFocus()
        if (list.count > 0)
            list.positionViewAtIndex(0, ListView.Contain)
    }

    // R22: where the keyboard is while the list has it. It carries the entry
    // chosen as its name, so a screen reader reads it out, and hands every
    // key to the window's key handler first, which gives the list's keys
    // back to handleListKey() and sends the rest on to the number.
    Item {
        id: keyboard
        objectName: "historyKeys"
        anchors.fill: list
        readonly property bool listKeys: true
        property int chosen: 0
        readonly property var entry: chosen >= 0 && chosen < list.count ? calc.history[chosen] : undefined
        Accessible.role: Accessible.List
        Accessible.name: entry !== undefined
                         ? qsTr("History, %1 of %2: %3 %4").arg(chosen + 1).arg(list.count).arg(entry.expression).arg(entry.result)
                         : qsTr("History, empty")
        Accessible.description: qsTr("Up and Down choose, Enter puts the entry back, Delete deletes it, Esc goes back")
        Accessible.focusable: true
        // The window (Main.qml), typed loosely: its functions are its own.
        readonly property var window: ApplicationWindow.window
        Keys.forwardTo: window?.typingTarget ? [window.typingTarget] : []

        function choose(index) {
            chosen = Math.max(0, Math.min(list.count - 1, index))
            if (list.count > 0)
                list.positionViewAtIndex(chosen, ListView.Contain)
        }

        // Review (cubic): the entry chosen, not only its place. A calculation
        // can come in while the list has the keyboard (typed keys still reach
        // the number; an AI answer arrives late in Standard). New entries go
        // in at the top and push the chosen one down, so the choice follows
        // it there; after a delete the next entry takes its place as before.
        property string chosenKey: ""
        property int knownCount: 0
        function remember() {
            const history = calc.history
            chosenKey = chosen >= 0 && chosen < history.length ? JSON.stringify(history[chosen]) : ""
            knownCount = history.length
        }
        onChosenChanged: remember()
        function follow() {
            const history = calc.history
            if (chosenKey !== "" && history.length >= knownCount
                    && !(chosen < history.length && JSON.stringify(history[chosen]) === chosenKey)) {
                for (let i = chosen + 1; i < history.length; ++i) {
                    if (JSON.stringify(history[i]) === chosenKey) {
                        chosen = i
                        break
                    }
                }
            }
            chosen = Math.max(0, Math.min(chosen, history.length - 1))
            remember()
        }
        Connections {
            target: calc
            function onHistoryChanged() { keyboard.follow() }
        }

        function handleListKey(event) {
            if ((event.modifiers & ~Qt.KeypadModifier) !== Qt.NoModifier)
                return false
            switch (event.key) {
            case Qt.Key_Up: choose(chosen - 1); return true
            case Qt.Key_Down: choose(chosen + 1); return true
            case Qt.Key_PageUp: choose(chosen - 5); return true
            case Qt.Key_PageDown: choose(chosen + 5); return true
            case Qt.Key_Home: choose(0); return true
            case Qt.Key_End: choose(list.count - 1); return true
            case Qt.Key_Return:
            case Qt.Key_Enter:
            case Qt.Key_Space:
                if (!event.isAutoRepeat && root.recallable(entry)) {
                    root.recall(chosen)
                    keyboard.window.keyTarget().forceActiveFocus()
                }
                return true
            case Qt.Key_Delete:
                if (!event.isAutoRepeat && entry !== undefined) {
                    root.deleteEntry(chosen)
                    choose(chosen)
                }
                return true
            default:
                return false
            }
        }
    }

    ListView {
        id: list
        objectName: "historyList"
        anchors.fill: parent
        anchors.bottomMargin: clearKey.height + 8
        clip: true
        model: calc.history
        onCountChanged: keyboard.chosen = Math.max(0, Math.min(keyboard.chosen, count - 1))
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
                // R22: the entry the keyboard has chosen.
                border.width: keyboard.activeFocus && row.index === keyboard.chosen ? Math.max(2, theme.borderWidth) : 0
                border.color: theme.accent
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
                enabled: root.recallable(row.modelData)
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
                        // A notepad line as typed, "<b>" and all.
                        textFormat: Text.PlainText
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
                        textFormat: Text.PlainText
                        color: theme.foreground
                        font.pixelSize: Math.round(theme.fontSize * 1.8)
                        font.weight: Font.DemiBold
                        fontSizeMode: Text.HorizontalFit
                        minimumPixelSize: 6
                        horizontalAlignment: Text.AlignRight
                        verticalAlignment: Text.AlignVCenter
                    }
                }

                onClicked: root.recall(row.index)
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
        objectName: "historyEntryMenu"
        // R45: named for a screen reader, as the other menus are.
        title: qsTr("History entry")
        contentItem: MenuList { menu: entryMenu }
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
        PlainMenuItem {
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
