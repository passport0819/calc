import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win

    width: 400
    height: 640
    minimumWidth: 320
    minimumHeight: 500
    visible: true
    title: "Calc"
    color: theme.background
    font.family: theme.fontFamily
    font.pixelSize: theme.fontSize

    Material.theme: theme.dark ? Material.Dark : Material.Light
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground
    Material.roundedScale: theme.radius

    // "standard", "scientific", "programmer", "date" or "converter". Calc
    // opens in the mode it was closed in (the session keeps it, and the
    // converter category with it).
    property string mode: "standard"
    Component.onCompleted: {
        calc.scientific = session.mode === "scientific"
        mode = session.mode
        Qt.callLater(restoreKeyFocus)
    }
    readonly property bool wide: width >= 640
    readonly property bool calculatorMode: mode === "standard" || mode === "scientific"
    readonly property bool paneShown: wide && (calculatorMode || mode === "programmer")
    readonly property var activeEngine: calculatorMode ? calc
                                      : mode === "programmer" ? programmer
                                      : mode === "converter" ? converter : datecalc
    readonly property string modeTitle: {
        switch (mode) {
        case "standard": return qsTr("Standard")
        case "scientific": return qsTr("Scientific")
        case "programmer": return qsTr("Programmer")
        case "date": return qsTr("Date calculation")
        default: return converter.categories[converter.category] || ""
        }
    }

    // Switches the mode; a converter category picks the converter. Pending
    // calculations are dropped by the engine, the displayed value stays.
    function setMode(newMode, category) {
        if (newMode === "converter" && category !== undefined)
            converter.category = category
        calc.scientific = newMode === "scientific"
        mode = newMode
        session.mode = newMode
        navigation.close()
        sheet.close()
        restoreKeyFocus()
    }

    // Opens History or Memory: in the side pane when there is room, else in
    // the sheet from the bottom. Asking again for the open sheet closes it.
    function showList(tab) {
        if (paneShown) {
            sidePane.tab = tab
            return
        }
        if (sheet.opened && sheet.tab === tab) {
            sheet.close()
            return
        }
        sheet.tab = tab
        sheet.open()
    }

    function closeTopPopup() {
        if (aiSettings.visible) { aiSettings.close(); return true }
        if (help.visible) { help.close(); return true }
        if (navigation.visible) { navigation.close(); return true }
        if (pageLoader.item && pageLoader.item.closePopups())
            return true
        if (sheet.visible) { sheet.close(); return true }
        return false
    }

    function insideDialog(item) {
        for (let p = item; p; p = p.parent) {
            if (p === aiSettings.contentItem)
                return true
        }
        return false
    }

    function insideOverlay(item) {
        for (let p = item; p; p = p.parent) {
            if (p === Overlay.overlay)
                return true
        }
        return false
    }

    // Where typing goes: the key field of the AI settings while they are
    // open, else the notepad's text in Standard mode and the key handler
    // everywhere else.
    function keyTarget() {
        if (aiSettings.visible)
            return aiSettings.keyTarget
        if (mode === "standard" && pageLoader.item && pageLoader.item.editor)
            return pageLoader.item.editor
        return keyHandler
    }

    // The keyboard always belongs to the calculator: whenever focus ends up
    // nowhere, on the window itself, or somewhere outside an open popup, it
    // goes back to the key handler (or the notepad). Keys never stop working
    // after a click.
    function restoreKeyFocus() {
        const target = keyTarget()
        const item = win.activeFocusItem
        if (item === target)
            return
        if (item && insideOverlay(item) && (!aiSettings.visible || insideDialog(item)))
            return
        target.forceActiveFocus()
    }

    onActiveFocusItemChanged: Qt.callLater(restoreKeyFocus)
    onActiveChanged: if (active) Qt.callLater(restoreKeyFocus)

    // Clipboard without a C++ helper: a hidden text edit copies and pastes.
    TextEdit {
        id: clipboard
        visible: false
        activeFocusOnPress: false
    }

    function copyNumber() {
        clipboard.text = activeEngine.copyText()
        clipboard.selectAll()
        clipboard.copy()
        clipboard.text = ""
    }

    function pasteNumber() {
        if (mode === "date")
            return
        clipboard.text = ""
        clipboard.paste()
        const text = clipboard.text.trim()
        clipboard.text = ""
        if (text !== "")
            activeEngine.paste(text)
    }

    // While the AI settings dialog is open the keyboard is its own: none of
    // the window's shortcuts acts behind it (Ctrl+V pastes into its key
    // field, not into the number).
    readonly property bool dialogOpen: aiSettings.visible
    Shortcut { sequence: "Alt+1"; context: Qt.ApplicationShortcut; enabled: !win.dialogOpen; onActivated: win.setMode("standard") }
    Shortcut { sequence: "Alt+2"; context: Qt.ApplicationShortcut; enabled: !win.dialogOpen; onActivated: win.setMode("scientific") }
    Shortcut { sequence: "Alt+3"; context: Qt.ApplicationShortcut; enabled: !win.dialogOpen; onActivated: win.setMode("programmer") }
    Shortcut { sequence: "Alt+4"; context: Qt.ApplicationShortcut; enabled: !win.dialogOpen; onActivated: win.setMode("date") }
    Shortcut {
        sequence: "Ctrl+H"
        context: Qt.ApplicationShortcut
        enabled: win.calculatorMode && !win.dialogOpen
        onActivated: win.showList("history")
    }
    Shortcut {
        sequences: ["F1"]
        context: Qt.ApplicationShortcut
        enabled: !win.dialogOpen
        onActivated: help.visible ? help.close() : help.open()
    }
    // The notepad copies and pastes its own text.
    Shortcut {
        sequences: [StandardKey.Copy]
        context: Qt.ApplicationShortcut
        enabled: win.mode !== "standard" && !win.dialogOpen
        onActivated: win.copyNumber()
    }
    Shortcut {
        sequences: [StandardKey.Paste]
        context: Qt.ApplicationShortcut
        enabled: win.mode !== "standard" && !win.dialogOpen
        onActivated: win.pasteNumber()
    }

    // The one place keys arrive: everything else in the window is inside it,
    // so even a key that reached a child bubbles up to here.
    Item {
        id: keyHandler
        objectName: "keyHandler"
        anchors.fill: parent
        focus: true
        LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
        LayoutMirroring.childrenInherit: true

        Keys.onPressed: (event) => {
            if (event.key === Qt.Key_Escape && win.closeTopPopup()) {
                event.accepted = true
                return
            }
            if (event.text === "?") {
                help.visible ? help.close() : help.open()
                event.accepted = true
                return
            }
            // While help, the navigation pane or the AI settings cover the
            // calculator, a key must not change a number the user cannot see.
            if (help.visible || navigation.visible || aiSettings.visible) {
                event.accepted = true
                return
            }
            // The notepad takes its keys itself; what reaches here is not
            // for a calculator engine.
            if (win.mode === "standard")
                return
            if (win.activeEngine.handleKey(event.key, event.text, event.modifiers))
                event.accepted = true
        }

        // Top bar: navigation, the mode's name, and History when there is no
        // side pane.
        Item {
            id: topBar
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            height: Math.round(theme.fontSize * 3.4)

            CalcKey {
                id: navButton
                command: "nav"
                kind: "flat"
                x: 4
                y: 4
                width: parent.height - 8
                height: parent.height - 8
                Accessible.name: qsTr("Open navigation")
                contentItem: Item {
                    Glyph { anchors.centerIn: parent; name: "menu"; width: theme.fontSize * 1.5; height: width }
                }
                onClicked: navigation.open()
            }

            Label {
                objectName: "modeTitle"
                anchors.left: navButton.right
                anchors.leftMargin: 8
                anchors.right: historyButton.visible ? historyButton.left : parent.right
                anchors.rightMargin: 8
                height: parent.height
                text: win.modeTitle
                color: theme.foreground
                font.pixelSize: Math.round(theme.fontSize * 1.6)
                font.weight: Font.DemiBold
                verticalAlignment: Text.AlignVCenter
                elide: Text.ElideRight
                Accessible.role: Accessible.Heading
                Accessible.name: text
            }

            CalcKey {
                id: historyButton
                command: "history"
                kind: "flat"
                anchors.right: parent.right
                anchors.rightMargin: 4
                y: 4
                width: parent.height - 8
                height: parent.height - 8
                visible: win.calculatorMode && !win.paneShown
                Accessible.name: qsTr("Open history flyout")
                contentItem: Item {
                    Glyph { anchors.centerIn: parent; name: "history"; width: theme.fontSize * 1.5; height: width }
                }
                onClicked: win.showList("history")
            }
        }

        Item {
            id: content
            anchors.left: parent.left
            anchors.top: topBar.bottom
            anchors.bottom: parent.bottom
            width: win.paneShown ? parent.width - sidePane.width - 8 : parent.width

            Loader {
                id: pageLoader
                anchors.fill: parent
                sourceComponent: {
                    switch (win.mode) {
                    case "scientific": return scientificPage
                    case "programmer": return programmerPage
                    case "date": return datePage
                    case "converter": return converterPage
                    default: return standardPage
                    }
                }
            }
        }

        SidePane {
            id: sidePane
            objectName: "sidePane"
            visible: win.paneShown
            anchors.right: parent.right
            anchors.top: topBar.bottom
            anchors.bottom: parent.bottom
            anchors.rightMargin: 4
            anchors.bottomMargin: 4
            width: Math.round(Math.min(theme.fontSize * 30, Math.max(theme.fontSize * 20, win.width * 0.34)))
            engine: win.mode === "programmer" ? programmer : calc
            showHistory: win.calculatorMode
        }
    }

    Component {
        id: standardPage
        StandardPage {
            showMemoryListKey: !win.paneShown
            // Help, the navigation pane, the sheet and the AI settings cover
            // the notepad: no typing behind them.
            blocked: help.visible || navigation.visible || sheet.visible || aiSettings.visible
            onOpenMemoryList: win.showList("memory")
        }
    }
    Component {
        id: scientificPage
        ScientificPage {
            showMemoryListKey: !win.paneShown
            onOpenMemoryList: win.showList("memory")
        }
    }
    Component {
        id: programmerPage
        ProgrammerPage {
            showMemoryListKey: !win.paneShown
            onOpenMemoryList: win.showList("memory")
        }
    }
    Component { id: datePage; DatePage {} }
    Component { id: converterPage; ConverterPage {} }

    // The navigation pane: the calculators, then the converter categories.
    Drawer {
        id: navigation
        objectName: "navigation"
        edge: Qt.LeftEdge
        width: Math.min(theme.fontSize * 24, win.width * 0.85)
        height: win.height
        // Opens from the menu button only, so it never catches clicks on
        // keys near the window's left edge.
        dragMargin: 0
        focus: false
        Material.roundedScale: theme.radius
        onClosed: win.restoreKeyFocus()

        background: Rectangle {
            color: theme.surface
            Rectangle {
                anchors.right: parent.right
                width: theme.borderWidth
                height: parent.height
                color: Qt.rgba(theme.borderColor.r, theme.borderColor.g, theme.borderColor.b, theme.normalBorderAlpha)
            }
        }

        ListView {
            id: navList
            anchors.fill: parent
            anchors.margins: 4
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
            model: {
                const items = [
                    {header: qsTr("Calculator")},
                    {mode: "standard", t: qsTr("Standard")},
                    {mode: "scientific", t: qsTr("Scientific")},
                    {mode: "programmer", t: qsTr("Programmer")},
                    {mode: "date", t: qsTr("Date calculation")},
                    {header: qsTr("Converter")}
                ]
                const names = converter.categories
                for (let i = 0; i < names.length; ++i)
                    items.push({mode: "converter", category: i, t: names[i]})
                items.push({header: qsTr("Settings")})
                items.push({mode: "ai", t: qsTr("AI for sentences")})
                return items
            }

            delegate: Item {
                id: navItem
                required property var modelData
                width: ListView.view.width
                height: modelData.header !== undefined ? Math.round(theme.fontSize * 2.6)
                                                       : Math.round(theme.fontSize * 3)

                Label {
                    visible: navItem.modelData.header !== undefined
                    anchors.fill: parent
                    anchors.leftMargin: 12
                    text: navItem.modelData.header || ""
                    color: theme.muted
                    font.pixelSize: Math.round(theme.fontSize * 1.0)
                    font.weight: Font.DemiBold
                    verticalAlignment: Text.AlignBottom
                    bottomPadding: 4
                }

                CalcKey {
                    readonly property bool current: win.mode === navItem.modelData.mode
                        && (navItem.modelData.mode !== "converter" || converter.category === navItem.modelData.category)
                    visible: navItem.modelData.header === undefined
                    objectName: navItem.modelData.mode === "converter" ? "nav_converter_" + navItem.modelData.category
                                                                       : "nav_" + navItem.modelData.mode
                    command: "navitem"
                    anchors.fill: parent
                    anchors.topMargin: 1
                    anchors.bottomMargin: 1
                    kind: "flat"
                    text: navItem.modelData.t || ""
                    textScale: 1.1
                    textAlignment: Text.AlignLeft
                    leftPadding: 16
                    Accessible.name: text
                    onClicked: {
                        if (navItem.modelData.mode === "ai") {
                            navigation.close()
                            aiSettings.open()
                        } else {
                            win.setMode(navItem.modelData.mode, navItem.modelData.category)
                        }
                    }

                    Rectangle {
                        // The accent bar marks the current mode.
                        width: 3
                        height: parent.height * 0.5
                        anchors.verticalCenter: parent.verticalCenter
                        x: 4
                        radius: Math.min(2, theme.radius)
                        color: theme.accent
                        visible: parent.current
                    }
                }
            }
        }
    }

    // History or Memory from the bottom, for narrow windows.
    Popup {
        id: sheet
        objectName: "sheet"
        property string tab: "history"
        parent: Overlay.overlay
        modal: true
        dim: true
        focus: false
        padding: 4
        x: 0
        y: Math.round(win.height * 0.3)
        width: win.width
        height: win.height - y
        closePolicy: Popup.CloseOnPressOutside | Popup.CloseOnEscape
        onClosed: win.restoreKeyFocus()

        background: Rectangle {
            color: theme.surface
            radius: Math.min(8, theme.radius)
            border.width: theme.borderWidth
            border.color: Qt.rgba(theme.borderColor.r, theme.borderColor.g, theme.borderColor.b, theme.normalBorderAlpha)
        }

        contentItem: Item {
            HistoryList {
                anchors.fill: parent
                visible: sheet.tab === "history"
                onRecalled: sheet.close()
            }
            MemoryList {
                anchors.fill: parent
                visible: sheet.tab === "memory"
                engine: win.mode === "programmer" ? programmer : calc
                onRecalled: sheet.close()
            }
        }
    }

    AiSettings {
        id: aiSettings
        onClosed: win.restoreKeyFocus()
    }

    HelpOverlay {
        id: help
        onClosed: win.restoreKeyFocus()
    }

    // Leaving the wide layout closes nothing the user still needs; a sheet
    // is pointless once the side pane shows the same list.
    onPaneShownChanged: if (paneShown) sheet.close()
}
