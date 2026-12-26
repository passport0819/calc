import QtQuick
import QtQuick.Controls

// The expression line above the big number, both right-aligned like Windows.
// The expression elides on the left (the newest part stays visible); the
// number shrinks its font to fit and is never cut off. A number in groups
// (Programmer's BIN) may also wrap: 64 bits on one line would shrink to a
// few pixels, smaller than the radix rows under it.
Item {
    id: root

    property string expression
    property string value
    property real maximumSize: theme.fontSize * 4
    // Lets the number wrap at its group spaces onto up to four lines.
    property bool wrap: false

    // Right-click: the page that has a menu for it opens it there.
    signal menuRequested(point position)
    TapHandler {
        acceptedButtons: Qt.RightButton
        onTapped: (eventPoint) => root.menuRequested(eventPoint.position)
    }

    Label {
        id: expressionLine
        objectName: "expression"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.leftMargin: 8
        anchors.rightMargin: 8
        anchors.topMargin: 4
        text: root.expression
        // A notepad line put back from the history is text, never markup.
        textFormat: Text.PlainText
        color: theme.muted
        font.pixelSize: Math.round(theme.fontSize * 1.15)
        horizontalAlignment: Text.AlignRight
        elide: Text.ElideLeft
        wrapMode: Text.NoWrap
        Accessible.name: qsTr("Expression is %1").arg(root.expression)
    }

    Label {
        id: number
        objectName: "display"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: expressionLine.bottom
        anchors.bottom: parent.bottom
        anchors.leftMargin: 8
        anchors.rightMargin: 8
        text: root.value
        textFormat: Text.PlainText
        color: theme.foreground
        font.pixelSize: Math.max(8, Math.round(Math.min(root.maximumSize, height * 0.9)))
        font.weight: Font.DemiBold
        fontSizeMode: Text.Fit
        minimumPixelSize: 5
        horizontalAlignment: Text.AlignRight
        verticalAlignment: Text.AlignVCenter
        wrapMode: root.wrap ? Text.WordWrap : Text.NoWrap
        maximumLineCount: root.wrap ? 4 : 1
        elide: Text.ElideNone
        Accessible.role: Accessible.StaticText
        Accessible.name: qsTr("Display is %1").arg(root.value)
    }
}
