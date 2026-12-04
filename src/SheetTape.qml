import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// 0.12.0: the calculations of the sheet shown (a SheetList), oldest at the
// top, the newest at the bottom and in view. A right-click on one offers
// "Copy" and "Delete". Under them, what became of the last "Copy with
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
        if (!entryMenu.visible)
            return false
        entryMenu.close()
        return true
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
        onCountChanged: Qt.callLater(entryList.positionViewAtEnd)
        Component.onCompleted: Qt.callLater(entryList.positionViewAtEnd)
        onHeightChanged: Qt.callLater(entryList.positionViewAtEnd)

        delegate: Item {
            id: row
            required property var modelData
            required property int index
            objectName: "sheetEntry_" + index
            width: ListView.view.width
            height: tape.stacked ? Math.ceil(expressionLabel.height + resultLabel.height) + 6 : tape.rowHeight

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
            color: tape.bar && tape.bar.exportFailed ? theme.error : theme.muted
            font.pixelSize: Math.round(theme.fontSize * 0.95)
            elide: Text.ElideRight
            onVisibleChanged: if (visible) Qt.callLater(entryList.positionViewAtEnd)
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
        background: Rectangle {
            implicitWidth: Math.round(theme.fontSize * 10)
            color: theme.surface
            radius: Math.min(8, theme.radius)
            border.width: theme.borderWidth
            border.color: Qt.rgba(theme.borderColor.r, theme.borderColor.g, theme.borderColor.b, theme.normalBorderAlpha)
        }
        MenuItem {
            objectName: "sheetEntryCopy"
            text: qsTr("Copy")
            onTriggered: {
                if (ApplicationWindow.window)
                    ApplicationWindow.window.copyToClipboard(tape.list.entryText(entryMenu.index))
            }
        }
        MenuItem {
            objectName: "sheetEntryDelete"
            text: qsTr("Delete")
            onTriggered: tape.list.removeEntry(entryMenu.index)
        }
    }
}
