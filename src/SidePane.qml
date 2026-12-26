import QtQuick
import QtQuick.Controls

// History and Memory, as tabs (Standard, Scientific) or Memory alone
// (Programmer). Shown beside the calculator when the window is wide and in a
// sheet from the bottom when it is narrow.
Item {
    id: pane

    property var engine: calc
    property bool showHistory: true
    // "history" or "memory".
    property string tab: "history"
    readonly property string shownTab: showHistory ? tab : "memory"

    signal recalled()

    // R22: the lists, for the keyboard (Ctrl+Shift+H, Ctrl+Shift+M).
    // Asked for only while the pane is shown.
    readonly property alias historyList: historyLoader.item
    readonly property alias memoryList: memoryLoader.item

    // Each list is made when it is first shown (0.17.0), so not at all in a
    // narrow window; from then on it stays.
    readonly property bool historyShown: visible && shownTab === "history"
    readonly property bool memoryShown: visible && shownTab === "memory"
    property bool historyBuilt: false
    property bool memoryBuilt: false
    function build() {
        if (historyShown)
            historyBuilt = true
        if (memoryShown)
            memoryBuilt = true
    }
    onHistoryShownChanged: build()
    onMemoryShownChanged: build()
    Component.onCompleted: build()

    Row {
        id: tabs
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        height: Math.round(theme.fontSize * 2.8)

        Repeater {
            model: pane.showHistory
                   ? [{id: "history", t: qsTr("History")}, {id: "memory", t: qsTr("Memory")}]
                   : [{id: "memory", t: qsTr("Memory")}]

            CalcKey {
                id: tabKey
                required property var modelData
                readonly property bool current: pane.shownTab === modelData.id
                command: "tab" + modelData.id
                text: modelData.t
                kind: "flat"
                textScale: 1.1
                width: Math.min(theme.fontSize * 8, tabs.width / 2)
                height: tabs.height
                Accessible.role: Accessible.PageTab
                Accessible.name: modelData.t
                // R46: a screen reader hears which tab is open.
                Accessible.selected: current
                onClicked: pane.tab = modelData.id
                contentItem: Item {
                    Label {
                        anchors.centerIn: parent
                        width: parent.width
                        text: tabKey.text
                        color: tabKey.current ? theme.foreground : theme.muted
                        font.pixelSize: Math.round(theme.fontSize * 1.1)
                        font.weight: tabKey.current ? Font.DemiBold : Font.Normal
                        horizontalAlignment: Text.AlignHCenter
                        fontSizeMode: Text.HorizontalFit
                        minimumPixelSize: 6
                    }
                    Rectangle {
                        // The accent underline marks the open tab.
                        anchors.bottom: parent.bottom
                        anchors.horizontalCenter: parent.horizontalCenter
                        width: parent.width * 0.5
                        height: 2
                        color: theme.accent
                        visible: tabKey.current
                    }
                }
            }
        }
    }

    Loader {
        id: historyLoader
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: tabs.bottom
        anchors.bottom: parent.bottom
        anchors.topMargin: 4
        visible: pane.shownTab === "history"
        active: pane.historyBuilt
        sourceComponent: HistoryList { onRecalled: pane.recalled() }
    }

    Loader {
        id: memoryLoader
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: tabs.bottom
        anchors.bottom: parent.bottom
        anchors.topMargin: 4
        visible: pane.shownTab === "memory"
        active: pane.memoryBuilt
        sourceComponent: MemoryList {
            engine: pane.engine
            onRecalled: pane.recalled()
        }
    }
}
