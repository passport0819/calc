import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// 0.12.0: the calculations of the sheet shown (a SheetList), oldest at the
// top, the newest at the bottom and in view. A right-click on one offers
// "Copy" and "Delete" (by keyboard: "Go to the calculations" in the bar's
// menu, then the Menu key). Under them, what became of the last "Copy with
// results" or "Save as …" of the bar above (SheetBar).
Rectangle {
    id: tape
    objectName: "sheetTape"

    property var list: null
    property SheetBar bar: null
    // What the empty list says.
    property string hint: ""
    // The rows it is high, from the page; it never asks for more.
    property int rows: 2
    readonly property real rowHeight: Math.ceil(rowFont.height * 1.25)
    // Date and Finance: their calculations are long ("From Monday, …"), so
    // each stands on its own lines with the result under it, at the right.
    readonly property bool stacked: list !== null && (list.kind === "date" || list.kind === "finance")

    implicitHeight: rows * rowHeight + 6
    color: "transparent"
    radius: Math.min(6, theme.radius)
    border.width: theme.borderWidth
    border.color: Qt.rgba(theme.borderColor.r, theme.borderColor.g, theme.borderColor.b, theme.normalBorderAlpha)

    FontMetrics {
        id: rowFont
        font.family: theme.fontFamily
        font.pixelSize: Math.round(theme.fontSize * 1.0)
    }

    function closePopups() {
        if (entryMenu.visible) {
            entryMenu.close()
            return true
        }
        if (entryKeys.visible) {
            entryKeys.close()
            return true
        }
        return false
    }

    // Audit R36: the calculations by keyboard. "Go to the calculations" in
    // the bar's menu (F10) puts the keyboard on the newest; ↑ ↓ (Home, End)
    // choose, the Menu key or Shift+F10 opens its "Copy" and "Delete",
    // Delete deletes it, Esc or Tab goes back. The keyboard is in a popup
    // meanwhile (as PopupKeys does it), so the window leaves it there; it
    // is named after the entry it is on. Every other key goes on to where
    // typing goes, as before.
    Connections {
        target: tape.bar
        function onEntriesRequested() { tape.openEntryKeys() }
    }
    function openEntryKeys() {
        if (entryList.count === 0)
            return
        entryList.currentIndex = entryList.count - 1
        entryKeys.open()
        entryKeysItem.forceActiveFocus()
        keepEntry()
    }
    // The list is built anew with every change, which sends its mark to the
    // oldest entry: while the keyboard is on an entry the mark goes back to
    // that one. New calculations come in below it; in a full sheet the oldest
    // goes and the entry moves up by one. When it was deleted, the next takes
    // its place.
    property int keptIndex: -1
    property string keptEntry: ""
    function entryKey(index) {
        const entry = tape.list ? tape.list.entries[index] : undefined
        return entry !== undefined ? JSON.stringify(entry) : ""
    }
    function keepEntry() {
        keptIndex = entryList.currentIndex
        keptEntry = entryKey(keptIndex)
    }
    function followEntry() {
        if (!entryKeys.visible || entryList.count === 0 || keptIndex < 0)
            return
        let at = Math.min(keptIndex, entryList.count - 1)
        if (at > 0 && entryKey(at) !== keptEntry && entryKey(at - 1) === keptEntry)
            at -= 1
        entryList.currentIndex = at
        entryList.positionViewAtIndex(at, ListView.Contain)
        keepEntry()
    }
    function entryMenuByKeyboard() {
        const row = entryList.currentItem
        if (!row)
            return
        entryMenu.index = entryList.currentIndex
        entryMenu.popup(row, Math.round(row.width / 3), row.height)
        entryMenu.currentIndex = 0
    }
    readonly property string currentEntryText: entryKeys.visible && tape.list && entryList.currentIndex >= 0
                                                && entryList.currentIndex < entryList.count
                                               ? tape.list.entryText(entryList.currentIndex) : ""
    Popup {
        id: entryKeys
        objectName: "sheetEntryKeys"
        // Nothing to see but the mark on the entry; it only holds the keyboard.
        width: 0
        height: 0
        padding: 0
        modal: false
        dim: false
        focus: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        background: Item {}
        onClosed: if (!entryMenu.visible && ApplicationWindow.window && ApplicationWindow.window.restoreKeyFocus)
                      Qt.callLater(ApplicationWindow.window.restoreKeyFocus)
        // Keys the list does not use go on to where typing goes.
        contentItem: Item {
            Keys.forwardTo: ApplicationWindow.window && ApplicationWindow.window.typingTarget
                            ? [ApplicationWindow.window.typingTarget] : []
            Item {
                id: entryKeysItem
                objectName: "sheetEntryKeysFocus"
                focus: true
                Accessible.role: Accessible.ListItem
                Accessible.name: tape.currentEntryText === "" ? ""
                                 : qsTr("Calculation %1 of %2: %3").arg(entryList.currentIndex + 1)
                                       .arg(entryList.count).arg(tape.currentEntryText)
                Accessible.focusable: true
                Keys.onPressed: (event) => {
                    const plain = event.modifiers === Qt.NoModifier || event.modifiers === Qt.KeypadModifier
                    if (plain && event.key === Qt.Key_Up) {
                        entryList.currentIndex = Math.max(0, entryList.currentIndex - 1)
                    } else if (plain && event.key === Qt.Key_Down) {
                        entryList.currentIndex = Math.min(entryList.count - 1, entryList.currentIndex + 1)
                    } else if (plain && event.key === Qt.Key_Home) {
                        entryList.currentIndex = 0
                    } else if (plain && event.key === Qt.Key_End) {
                        entryList.currentIndex = entryList.count - 1
                    } else if (event.key === Qt.Key_Menu || (event.key === Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier))) {
                        tape.entryMenuByKeyboard()
                    } else if (plain && event.key === Qt.Key_Delete) {
                        // The list is built anew: the place is kept by hand.
                        const at = entryList.currentIndex
                        tape.list.removeEntry(at)
                        if (entryList.count === 0)
                            entryKeys.close()
                        else
                            entryList.currentIndex = Math.min(at, entryList.count - 1)
                    } else if (event.key === Qt.Key_Escape || event.key === Qt.Key_Tab || event.key === Qt.Key_Backtab) {
                        entryKeys.close()
                    } else {
                        return
                    }
                    entryList.positionViewAtIndex(entryList.currentIndex, ListView.Contain)
                    tape.keepEntry()
                    event.accepted = true
                }
            }
        }
        // The list changed under it (another sheet): the keyboard goes back.
        Connections {
            target: tape.list
            function onSheetsChanged() { if (entryKeys.visible) entryKeys.close() }
        }
    }

    readonly property string status: bar ? bar.exportNote : ""

    ListView {
        id: entryList
        objectName: "sheetTapeList"
        anchors.fill: parent
        anchors.margins: 3
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        model: tape.list ? tape.list.entries : []
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
        FastWheel { view: entryList; row: tape.rowHeight }
        // The newest stays in view whenever the list changes.
        // (Not while the keyboard is on an entry: that one stays in view.)
        onCountChanged: if (!entryKeys.visible) Qt.callLater(entryList.showNewest)
        onModelChanged: tape.followEntry()
        Component.onCompleted: Qt.callLater(entryList.showNewest)
        onHeightChanged: Qt.callLater(entryList.showNewest)
        // In Date and Finance the entries wrap, so the width changes their
        // heights (also when the page gets its final width).
        onWidthChanged: if (tape.stacked) Qt.callLater(entryList.showNewest)
        // The newest entry, or the one the keyboard is on.
        function showNewest() {
            if (entryKeys.visible) {
                forceLayout()
                positionViewAtIndex(currentIndex, ListView.Contain)
                forceLayout()
                positionViewAtIndex(currentIndex, ListView.Contain)
                return
            }
            // The entries in view are laid out first, then those that came
            // into view with the new place.
            forceLayout()
            positionViewAtEnd()
            forceLayout()
            positionViewAtEnd()
        }

        delegate: Item {
            id: row
            required property var modelData
            required property int index
            objectName: "sheetEntry_" + index
            width: ListView.view.width
            height: tape.stacked ? Math.ceil(expressionLabel.height + resultLabel.height) + 6 : tape.rowHeight

            // Audit R36: the frame of the entry the keyboard is on.
            Rectangle {
                objectName: "sheetEntryRing"
                visible: entryKeys.visible && row.ListView.isCurrentItem
                anchors.fill: parent
                color: "transparent"
                radius: Math.min(4, theme.radius)
                border.width: Math.max(2, theme.borderWidth)
                border.color: theme.accent
            }

            Label {
                id: expressionLabel
                objectName: "sheetEntryExpression"
                anchors.left: parent.left
                anchors.leftMargin: 6
                anchors.right: tape.stacked ? parent.right : resultLabel.left
                anchors.rightMargin: tape.stacked ? 6 : 8
                y: tape.stacked ? 3 : Math.round((row.height - height) / 2)
                text: row.modelData.expression + " ="
                color: theme.muted
                font: rowFont.font
                // On a keypad the end of a calculation is the newest part.
                elide: tape.stacked ? Text.ElideRight : Text.ElideLeft
                wrapMode: tape.stacked ? Text.Wrap : Text.NoWrap
                maximumLineCount: tape.stacked ? 3 : 1
                textFormat: Text.PlainText
            }
            Label {
                id: resultLabel
                objectName: "sheetEntryResult"
                anchors.right: parent.right
                anchors.rightMargin: 6
                y: tape.stacked ? expressionLabel.y + expressionLabel.height : Math.round((row.height - height) / 2)
                // At most two thirds of the row (stacked: all of it): a long
                // result is cut at its end only where it has to be; the
                // whole entry is in the copy.
                width: Math.min(implicitWidth, tape.stacked ? row.width - 12 : row.width * 0.66)
                text: row.modelData.result
                      + (tape.list && tape.list.kind === "programmer" && row.modelData.note ? " " + row.modelData.note : "")
                color: theme.foreground
                font.family: rowFont.font.family
                font.pixelSize: rowFont.font.pixelSize
                font.weight: Font.DemiBold
                elide: Text.ElideRight
                textFormat: Text.PlainText
            }
            ToolTip.visible: rowHover.hovered && (expressionLabel.truncated || resultLabel.truncated)
            ToolTip.text: tape.list ? tape.list.entryText(index) : ""
            HoverHandler { id: rowHover }
            TapHandler {
                acceptedButtons: Qt.RightButton
                onTapped: (eventPoint) => {
                    entryMenu.index = row.index
                    entryMenu.popup(row, eventPoint.position)
                    // Audit R45: on its first entry, so the keyboard (and a
                    // screen reader) is inside the named list, not on the
                    // nameless popup.
                    entryMenu.currentIndex = 0
                }
            }
            Accessible.role: Accessible.ListItem
            // With the number base Programmer shows after the result.
            Accessible.name: tape.list ? tape.list.entryText(index)
                                         + (tape.list.kind === "programmer" && row.modelData.note ? " " + row.modelData.note : "")
                                       : ""
        }

        footer: Label {
            objectName: "sheetTapeStatus"
            visible: tape.status !== ""
            width: ListView.view.width
            height: visible ? tape.rowHeight : 0
            leftPadding: 6
            verticalAlignment: Text.AlignVCenter
            text: tape.status
            // Audit R02: a file name is shown as it is, never as markup.
            textFormat: Text.PlainText
            color: tape.bar && tape.bar.exportFailed ? theme.error : theme.muted
            font.pixelSize: Math.round(theme.fontSize * 0.95)
            elide: Text.ElideRight
            onVisibleChanged: if (visible) Qt.callLater(entryList.showNewest)
        }
    }

    Label {
        objectName: "sheetTapeHint"
        visible: entryList.count === 0 && tape.status === ""
        anchors.fill: parent
        anchors.leftMargin: 9
        anchors.rightMargin: 9
        verticalAlignment: Text.AlignVCenter
        text: tape.hint
        color: theme.muted
        font.pixelSize: Math.round(theme.fontSize * 0.95)
        wrapMode: Text.Wrap
        elide: Text.ElideRight
        maximumLineCount: Math.max(1, tape.rows)
    }

    Menu {
        id: entryMenu
        objectName: "sheetEntryMenu"
        property int index: -1
        padding: 4
        Material.roundedScale: theme.radius
        // Audit R45: named, as the other menus are (MenuList).
        title: qsTr("Calculation")
        contentItem: MenuList { menu: entryMenu }
        // Opened from the keyboard on an entry: the keyboard goes back there.
        onClosed: if (entryKeys.visible) entryKeysItem.forceActiveFocus()
        background: Rectangle {
            implicitWidth: Math.round(theme.fontSize * 10)
            color: theme.surface
            radius: Math.min(8, theme.radius)
            border.width: theme.borderWidth
            border.color: Qt.rgba(theme.borderColor.r, theme.borderColor.g, theme.borderColor.b, theme.normalBorderAlpha)
        }
        PlainMenuItem {
            objectName: "sheetEntryCopy"
            text: qsTr("Copy")
            onTriggered: {
                if (ApplicationWindow.window)
                    ApplicationWindow.window.copyToClipboard(tape.list.entryText(entryMenu.index))
            }
        }
        PlainMenuItem {
            objectName: "sheetEntryDelete"
            text: qsTr("Delete")
            onTriggered: {
                const at = entryList.currentIndex
                tape.list.removeEntry(entryMenu.index)
                if (entryKeys.visible) {
                    if (entryList.count === 0)
                        entryKeys.close()
                    else
                        entryList.currentIndex = Math.min(at, entryList.count - 1)
                    tape.keepEntry()
                }
            }
        }
    }
}
