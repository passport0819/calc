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
    // A further window (Super+Calculator, G214) says so, and Hyprland's
    // "focus calc" rule of the Calculator key does not take it for the first.
    title: session.scratch ? "Calc (scratch)" : "Calc"
    color: theme.background
    font.family: theme.fontFamily
    font.pixelSize: theme.fontSize

    Material.theme: theme.dark ? Material.Dark : Material.Light
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground
    Material.roundedScale: theme.radius

    // "standard", "simple", "scientific", "programmer", "date", "finance" or
    // "converter". The session keeps the mode (and the converter category
    // with it), so calc opens in the mode it was closed in and builds that
    // mode's page only; setMode() changes it there. No page reads the
    // engine's kind while it is built, so that is set right after.
    readonly property string mode: session.mode
    Component.onCompleted: {
        calc.scientific = mode === "scientific"
        Qt.callLater(focusForMode)
    }
    readonly property bool wide: width >= 640
    // Standard's notepad, Simple and Scientific share one engine (calc), its
    // memory and its history; only Scientific has precedence.
    readonly property bool calculatorMode: mode === "standard" || mode === "simple" || mode === "scientific"
    readonly property bool paneShown: wide && (calculatorMode || mode === "programmer")
    readonly property var activeEngine: calculatorMode ? calc
                                      : mode === "programmer" ? programmer
                                      : mode === "converter" ? converter
                                      : mode === "finance" ? finance : datecalc
    readonly property string modeTitle: {
        switch (mode) {
        case "standard": return qsTr("Standard")
        case "simple": return qsTr("Simple")
        case "scientific": return qsTr("Scientific")
        case "programmer": return qsTr("Programmer")
        case "date": return qsTr("Date calculation")
        case "finance": return qsTr("Finance")
        default: return converter.categories[converter.category] || ""
        }
    }

    // Switches the mode; a converter category picks the converter. Pending
    // calculations are dropped by the engine, the displayed value stays.
    function setMode(newMode, category) {
        if (newMode === "converter" && category !== undefined)
            converter.category = category
        // A tab stop that goes must not be where the keyboard is.
        if (activeFocusItem?.tabStop === true && newMode !== "converter" && newMode !== "date" && newMode !== "finance")
            keyHandler.forceActiveFocus()
        // Nor stays it in the side pane's list of the mode that was left.
        if (newMode !== mode && activeFocusItem?.listKeys === true)
            keyHandler.forceActiveFocus()
        // Every switch starts anew with the number shown: a calculation
        // waiting for its second number is dropped and an error cleared.
        // The engine does that itself when `scientific` changes; Simple
        // runs it as the notepad and the other modes do, so here it is
        // asked to. (An error of calc would grey out the notepad's history
        // and memory keys, and the notepad shows none.)
        if (newMode !== mode)
            calc.dropPending()
        calc.scientific = newMode === "scientific"
        session.mode = newMode
        // 0.15.0: the pane has the keyboard while open; when it has gone, the
        // new mode's keyboard is set again (Qt hands it to the window then).
        modeFromNavigation = navigation.visible
        navigation.close()
        sheet.close()
        focusForMode()
    }

    property bool modeFromNavigation: false

    // The keyboard when a mode is entered. Finance has fields to type in,
    // so it goes into the first one (0.11.3); everywhere else to where
    // typing goes anyway.
    function focusForMode() {
        if (mode === "finance" && !help.visible && !aiSettings.visible
                && pageLoader.item && pageLoader.item.focusFirstField && pageLoader.item.focusFirstField())
            return
        restoreKeyFocus()
    }

    // Opens History or Memory: in the side pane when there is room, else in
    // the sheet from the bottom. Asking again for the open sheet closes it.
    // R22: History or Memory with the keyboard in it (Ctrl+Shift+H,
    // Ctrl+Shift+M): the list opens as showList() opens it and takes the
    // keyboard; the arrows choose, Esc goes back. Other keys still reach
    // the number.
    function focusList(tab) {
        let list
        if (paneShown) {
            sidePane.tab = tab
            list = sidePane.shownTab === "history" ? sidePane.historyList : sidePane.memoryList
        } else {
            sheet.tab = tab
            if (!sheet.opened)
                sheet.open()
            list = tab === "history" ? sheetLists.item.historyList : sheetLists.item.memoryList
        }
        list.takeKeyboard()
    }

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
        // R12: the question before closing opens over the AI settings.
        if (unsavedClose.visible) { unsavedClose.close(); return true }
        if (aiSettings.visible) { aiSettings.close(); return true }
        if (displayMenu.visible) { displayMenu.close(); return true }
        if (help.visible) { help.close(); return true }
        if (navigation.visible) { navigation.close(); return true }
        if (pageLoader.item && pageLoader.item.closePopups())
            return true
        if (sheet.visible) { sheet.close(); return true }
        return false
    }

    function insideDialog(item) {
        for (let p = item; p; p = p.parent) {
            // R12: or the question before closing, which can open over them
            // (the keyboard may be on the popup itself, around its content).
            if (p === aiSettings.contentItem || p === unsavedClose.contentItem.parent)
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
    // everywhere else (also behind the navigation pane and the help, whose
    // keys the key handler has; 0.17.0).
    function keyTarget() {
        if (aiSettings.visible)
            return aiSettings.keyTarget
        if (mode === "standard" && !navigation.visible && !help.visible && pageLoader.item && pageLoader.item.textEditor)
            return pageLoader.item.textEditor
        return keyHandler
    }

    // The keys of a tab stop go through here first (CalcKey, UnitPicker).
    readonly property alias typingTarget: keyHandler

    // The converter, date calculation, finance and (audit R23) programmer have stops for Tab.
    readonly property bool tabMode: mode === "converter" || mode === "date" || mode === "finance" || mode === "programmer"

    // The keyboard always belongs to the calculator: whenever focus ends up
    // nowhere, on the window itself, or somewhere outside an open popup or a
    // tab stop, it goes back to the key handler (or the notepad). Keys never
    // stop working after a click. Something no longer shown keeps no
    // keyboard either (0.17.0: Qt leaves it there, and Enter then toggled a
    // bit or put back a history entry that nobody saw), nor does a stop or
    // an answer behind the history or memory sheet.
    function restoreKeyFocus() {
        const target = keyTarget()
        const item = win.activeFocusItem
        if (item === target)
            return
        if (item && item.tabStop === true && item.visible && tabMode && !aiSettings.visible && !sheet.visible)
            return
        if (item && insideOverlay(item) && (!aiSettings.visible || insideDialog(item)))
            return
        // 0.15.0: the answers to the notepad's question, reached with F6.
        if (item && item.questionKey === true && item.visible && mode === "standard" && !aiSettings.visible && !sheet.visible)
            return
        // R22: the side pane's history or memory list, reached with
        // Ctrl+Shift+H or Ctrl+Shift+M (the sheet's lies in the overlay).
        if (item && item.listKeys === true && item.visible && paneShown && !aiSettings.visible)
            return
        target.forceActiveFocus()
    }

    onActiveFocusItemChanged: Qt.callLater(restoreKeyFocus)
    Connections {
        target: win.activeFocusItem
        function onVisibleChanged() { Qt.callLater(win.restoreKeyFocus) }
    }
    onActiveChanged: if (active) Qt.callLater(restoreKeyFocus)

    // Clipboard without a C++ helper: a hidden text edit copies and pastes.
    TextEdit {
        id: clipboard
        visible: false
        activeFocusOnPress: false
    }

    function copyNumber() {
        copyToClipboard(activeEngine.copyText())
        // 0.12.0: a result copied on a page without "=" was a calculation
        // worth keeping in the list.
        if (tabMode)
            keepCalculation()
    }

    // 0.12.0: Date, Finance and the converter put the calculation shown
    // into the list shown ("Add to list", Ctrl+Enter, Enter, copying).
    function keepCalculation() {
        if (tabMode)
            sheets.keep(mode)
    }

    function copyToClipboard(text) {
        clipboard.text = text
        clipboard.selectAll()
        clipboard.copy()
        clipboard.text = ""
    }

    function pasteNumber() {
        // A finance field pastes into itself; outside one there is no number.
        if (mode === "date" || mode === "finance")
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
    readonly property bool dialogOpen: aiSettings.visible || unsavedClose.visible || sheetDialogOpen
    // Renaming a sheet or the question before one is closed (G154), on
    // every page with sheets or a list (0.12.0).
    readonly property bool sheetDialogOpen: pageLoader.item !== null && pageLoader.item.sheetDialogOpen === true
    // Every mode but the converter has sheets (0.12.0; G154 for Standard).
    readonly property bool sheetMode: mode !== "converter"
    // The sheets' keys work while the page is in view, not behind help,
    // the navigation pane, the history sheet or a dialog.
    readonly property bool sheetKeys: sheetMode && !dialogOpen && !help.visible && !navigation.visible
                                      && !sheet.visible && pageLoader.item !== null
    Shortcut { sequence: "Ctrl+T"; context: Qt.ApplicationShortcut; enabled: win.sheetKeys; onActivated: pageLoader.item.addSheet() }
    Shortcut {
        sequence: "Ctrl+W"
        context: Qt.ApplicationShortcut
        enabled: win.sheetKeys
        onActivated: pageLoader.item.closeCurrentSheet()
    }
    // 0.12.0: keeps the calculation shown where there is no "=".
    Shortcut {
        sequences: ["Ctrl+Return", "Ctrl+Enter"]
        context: Qt.ApplicationShortcut
        enabled: win.tabMode && !win.dialogOpen && !help.visible && !navigation.visible
        onActivated: win.keepCalculation()
    }
    Shortcut {
        sequence: "Ctrl+Shift+Backspace"
        context: Qt.ApplicationShortcut
        enabled: mode === "finance" && !dialogOpen && !help.visible && !navigation.visible
        onActivated: pageLoader.item.clearFields()
    }
    Shortcut { sequence: "Ctrl+Shift+T"; context: Qt.ApplicationShortcut; enabled: win.sheetKeys; onActivated: pageLoader.item.reopenSheet() }
    // 0.13.0 (E15): a file as a new sheet of the notepad; Standard only
    // (Scientific keeps Ctrl+O for cosh).
    Shortcut {
        sequence: "Ctrl+O"
        context: Qt.ApplicationShortcut
        enabled: win.sheetKeys && mode === "standard"
        onActivated: pageLoader.item.openFileDialog()
    }
    // 0.12.1 (F-015): the "⋯" menu (copy, save, rename, close) without a
    // mouse, in every mode with sheets or a list.
    Shortcut {
        sequence: "F10"
        context: Qt.ApplicationShortcut
        enabled: !win.dialogOpen && !help.visible && !navigation.visible && !sheet.visible && pageLoader.item !== null
                 && typeof pageLoader.item.openSheetMenu === "function"
        onActivated: pageLoader.item.openSheetMenu()
    }
    Shortcut { sequence: "Ctrl+PgUp"; context: Qt.ApplicationShortcut; enabled: win.sheetKeys; onActivated: pageLoader.item.stepSheet(-1) }
    Shortcut { sequence: "Ctrl+PgDown"; context: Qt.ApplicationShortcut; enabled: win.sheetKeys; onActivated: pageLoader.item.stepSheet(1) }
    Shortcut { sequence: "Alt+1"; context: Qt.ApplicationShortcut; enabled: !win.dialogOpen; onActivated: win.setMode("standard") }
    Shortcut { sequence: "Alt+2"; context: Qt.ApplicationShortcut; enabled: !win.dialogOpen; onActivated: win.setMode("scientific") }
    Shortcut { sequence: "Alt+3"; context: Qt.ApplicationShortcut; enabled: !win.dialogOpen; onActivated: win.setMode("programmer") }
    Shortcut { sequence: "Alt+4"; context: Qt.ApplicationShortcut; enabled: !win.dialogOpen; onActivated: win.setMode("date") }
    Shortcut { sequence: "Alt+5"; context: Qt.ApplicationShortcut; enabled: !win.dialogOpen; onActivated: win.setMode("finance") }
    // Simple came after the others had their keys, so it took the next one.
    Shortcut { sequence: "Alt+6"; context: Qt.ApplicationShortcut; enabled: !win.dialogOpen; onActivated: win.setMode("simple") }
    Shortcut {
        sequence: "Ctrl+H"
        context: Qt.ApplicationShortcut
        // Not behind the help or the navigation pane, which cover the page.
        enabled: win.calculatorMode && !win.dialogOpen && !help.visible && !navigation.visible
        onActivated: win.showList("history")
    }
    // R22: the history or the memory list with the keyboard in it.
    Shortcut {
        sequence: "Ctrl+Shift+H"
        context: Qt.ApplicationShortcut
        enabled: win.calculatorMode && !win.dialogOpen && !help.visible && !navigation.visible
        onActivated: win.focusList("history")
    }
    Shortcut {
        sequence: "Ctrl+Shift+M"
        context: Qt.ApplicationShortcut
        enabled: (win.calculatorMode || win.mode === "programmer") && !win.dialogOpen && !help.visible
                 && !navigation.visible
        onActivated: win.focusList("memory")
    }
    // R31: the navigation pane from every mode, at the current entry; again
    // closes it.
    Shortcut {
        sequence: "Alt+0"
        context: Qt.ApplicationShortcut
        enabled: !win.dialogOpen && !help.visible
        onActivated: {
            if (navigation.visible) {
                navigation.close()
                return
            }
            sheet.close()
            navigation.open()
            navList.marked = navList.currentEntry()
        }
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
        sequence: "Ctrl+Shift+C"
        context: Qt.ApplicationShortcut
        enabled: win.mode === "converter" && !win.dialogOpen
        onActivated: {
            win.copyToClipboard(converter.copyConverted())
            win.keepCalculation()
        }
    }
    Shortcut {
        sequences: [StandardKey.Paste]
        context: Qt.ApplicationShortcut
        // Like a typed key: no number changes behind the help or the
        // navigation pane, where the user cannot see it.
        enabled: win.mode !== "standard" && !win.dialogOpen && !help.visible && !navigation.visible
        onActivated: win.pasteNumber()
    }

    // 0.15.0: tells a screen reader what came out, politely (it waits until
    // the reader has finished what it is saying). Said after Enter in the
    // calculators, and once a result has settled where there is no Enter
    // (Finance, Date); never for each key, which the reader echoes itself.
    function announce(text) {
        if (text !== "")
            keyHandler.Accessible.announce(text)
    }
    Connections {
        target: calc
        function onCalculationDone(expression, result) {
            if (win.mode === "simple" || win.mode === "scientific")
                win.announce(qsTr("Display is %1").arg(result))
        }
        function onErrorChanged() {
            if (calc.error && (win.mode === "simple" || win.mode === "scientific"))
                win.announce(qsTr("Display is %1").arg(calc.display))
        }
    }
    Connections {
        target: programmer
        // R29: the engine also finishes a line after a unary operation or
        // ")" once the next number starts (and on CE); only a line closed
        // by "=" (its expression ends with it) is a result to say.
        function onCalculationDone(expression, result) {
            if (win.mode === "programmer" && /=\s*$/.test(expression))
                win.announce(qsTr("Display is %1").arg(result))
        }
        function onErrorChanged() {
            if (programmer.error && win.mode === "programmer")
                win.announce(qsTr("Display is %1").arg(programmer.display))
        }
    }
    // Finance and Date work out their result with every key: it is said once
    // no key has changed it for a moment, and only when it is new.
    Connections {
        target: finance
        function onResultChanged() { if (win.mode === "finance") settled.restart() }
    }
    Connections {
        target: datecalc
        function onDifferenceChanged() { if (win.mode === "date") settled.restart() }
        function onResultChanged() { if (win.mode === "date") settled.restart() }
        // Review F-003: the other calculation is shown, even with no date changed.
        function onDifferenceModeChanged() { if (win.mode === "date") settled.restart() }
    }
    // R30: the converter works out its result with every key too.
    Connections {
        target: converter
        function onFromValueChanged() { if (win.mode === "converter") settled.restart() }
        function onToValueChanged() { if (win.mode === "converter") settled.restart() }
        function onFromUnitChanged() { if (win.mode === "converter") settled.restart() }
        function onToUnitChanged() { if (win.mode === "converter") settled.restart() }
    }
    // "5 Meters is 16.404 Feet", from the field typed into to the other.
    function conversionText() {
        const units = converter.currentUnits
        const from = units[converter.fromUnit]
        const to = units[converter.toUnit]
        if (!from || !to)
            return ""
        const typed = converter.activeField === 0
        return qsTr("%1 %2 is %3 %4").arg(typed ? converter.fromValue : converter.toValue).arg(typed ? from.name : to.name)
                                     .arg(typed ? converter.toValue : converter.fromValue).arg(typed ? to.name : from.name)
    }
    Timer {
        id: settled
        interval: 700
        property string lastSaid: ""
        onTriggered: {
            const text = win.mode === "finance" ? finance.mainLabel + " " + (finance.ok ? finance.mainValue : finance.reason)
                       : win.mode === "date" ? (datecalc.differenceMode ? datecalc.differenceText : datecalc.resultText)
                       : win.mode === "converter" ? win.conversionText()
                       : ""
            if (text === lastSaid)
                return
            lastSaid = text
            win.announce(text)
        }
    }
    onModeChanged: settled.lastSaid = ""

    // R32: a save that failed is said, with what it means.
    readonly property string saveFailedText: session.cannotSaveThisRun
        ? qsTr("Calc cannot use its saved state this time (the file or its folder cannot be read or written). Nothing is saved until calc starts again; closing loses what changed.")
        : qsTr("Calc cannot save its state (is the disk full or read-only?). It tries again every few seconds; until then, closing loses what changed.")
    Connections {
        target: session
        function onSaveFailedChanged() {
            if (session.saveFailed && !session.scratch)
                win.announce(win.saveFailedText)
        }
    }

    // 0.15.0: what a screen reader says when the keyboard comes to the key
    // handler: the mode and, in the calculators, the number shown. The number
    // is taken when the keyboard arrives or the mode changes, not with every
    // key: a name that changed with each key would be read out each time.
    function spokenValue() {
        if (mode === "simple" || mode === "scientific")
            return calc.display
        if (mode === "programmer")
            return programmer.display
        return ""
    }
    function updateKeyHandlerName() {
        const value = spokenValue()
        keyHandler.spokenName = value !== "" ? qsTr("%1, %2").arg(modeTitle).arg(value) : modeTitle
    }
    onModeTitleChanged: updateKeyHandlerName()

    // The one place keys arrive: everything else in the window is inside it,
    // so even a key that reached a child bubbles up to here.
    Item {
        id: keyHandler
        objectName: "keyHandler"
        anchors.fill: parent
        focus: true
        property string spokenName
        onActiveFocusChanged: if (activeFocus) win.updateKeyHandlerName()
        Accessible.role: Accessible.Pane
        Accessible.name: spokenName
        Accessible.description: qsTr("Type a calculation; F1 lists the keys")
        Accessible.focusable: true
        LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
        LayoutMirroring.childrenInherit: true

        Keys.onPressed: (event) => {
            // R22: a history or memory list with the keyboard takes its keys
            // (it hands them here first); what it leaves goes on as typed.
            const list = win.activeFocusItem
            if (list && list.listKeys === true) {
                if (event.key === Qt.Key_Escape) {
                    if (!win.closeTopPopup())
                        win.keyTarget().forceActiveFocus()
                    event.accepted = true
                    return
                }
                if (list.handleListKey(event)) {
                    event.accepted = true
                    return
                }
                // The notepad's text is not where keys arrive: a character
                // goes back into it (its own pane only, not behind the sheet).
                if (win.mode === "standard" && !sheet.visible && event.text !== "" && event.text.charCodeAt(0) >= 32
                        && !(event.modifiers & (Qt.ControlModifier | Qt.AltModifier))) {
                    const editor = win.keyTarget()
                    editor.insert(editor.cursorPosition, event.text)
                    // Not within the key's delivery: the text's cursor then
                    // starts blinking cleanly.
                    Qt.callLater(() => editor.forceActiveFocus())
                    event.accepted = true
                    return
                }
            }
            if (event.key === Qt.Key_Escape && win.closeTopPopup()) {
                event.accepted = true
                return
            }
            // R34: nothing reaches the number behind the question.
            if (unsavedClose.visible) {
                event.accepted = true
                return
            }
            if (event.text === "?") {
                help.visible ? help.close() : help.open()
                event.accepted = true
                return
            }
            // The navigation pane takes the arrows, Enter and Space. (A
            // choice closes it at once, and the key is still used up.)
            if (navigation.visible && !help.visible && !aiSettings.visible) {
                navList.handleKey(event)
                event.accepted = true
                return
            }
            // While help, the navigation pane or the AI settings cover the
            // calculator, a key must not change a number the user cannot see.
            if (help.visible || navigation.visible || aiSettings.visible) {
                // R28: the help scrolls with the arrows, PgUp/PgDn, Home, End.
                if (help.visible && !aiSettings.visible)
                    help.scrollKey(event)
                event.accepted = true
                return
            }
            // The notepad takes its keys itself; what reaches here is not
            // for a calculator engine.
            if (win.mode === "standard")
                return
            // 0.12.1 (F-015): the sheet keys rest while the history sheet or
            // a popup covers the page; Ctrl+T is never Windows's tanh here.
            if (win.sheetMode && (event.modifiers & Qt.ControlModifier) && !(event.modifiers & Qt.AltModifier)
                    && [Qt.Key_T, Qt.Key_W, Qt.Key_PageUp, Qt.Key_PageDown].indexOf(event.key) >= 0) {
                event.accepted = true
                return
            }
            if (win.activeEngine.handleKey(event.key, event.text, event.modifiers)) {
                event.accepted = true
                return
            }
            // 0.12.0: Enter, where it has no other job, keeps the date
            // calculation or the conversion shown in the list. Not when a
            // tab stop has the keyboard: it hands its keys here first, and
            // Enter opens its list or calendar.
            if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && (event.modifiers & ~Qt.KeypadModifier) === Qt.NoModifier
                    && (win.mode === "date" || win.mode === "converter") && win.activeFocusItem === keyHandler) {
                if (!event.isAutoRepeat)
                    win.keepCalculation()
                event.accepted = true
            }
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
                // The category selector, so it is a stop where Tab has some.
                tabStop: win.tabMode
                Accessible.name: qsTr("Open navigation")
                contentItem: Item {
                    Glyph { anchors.centerIn: parent; name: "menu"; width: theme.fontSize * 1.5; height: width }
                }
                onClicked: {
                    // By keyboard the pane starts at the current entry. (Asked
                    // first: the pane takes the keyboard when it opens.)
                    const byKeyboard = activeFocus
                    navigation.open()
                    if (byKeyboard)
                        navList.marked = navList.currentEntry()
                }
            }

            Label {
                objectName: "modeTitle"
                anchors.left: navButton.right
                anchors.leftMargin: 8
                anchors.right: scratchNote.visible ? scratchNote.left
                             : saveFailedNote.visible ? saveFailedNote.left
                             : historyButton.visible ? historyButton.left : parent.right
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

            // G214: a further window keeps nothing; it says so.
            Label {
                id: scratchNote
                objectName: "scratchNote"
                visible: session.scratch
                anchors.right: historyButton.visible ? historyButton.left : parent.right
                anchors.rightMargin: 8
                height: parent.height
                text: qsTr("not saved")
                color: theme.muted
                font.pixelSize: Math.round(theme.fontSize * 0.95)
                verticalAlignment: Text.AlignVCenter
                ToolTip.visible: scratchHover.hovered
                ToolTip.text: qsTr("A further window: it started empty and keeps nothing when it closes")
                HoverHandler { id: scratchHover }
            }

            // 0.12.1 (F-021): the session file cannot be written (a full or
            // read-only disk; calc tries again every few seconds) or could
            // not be used from the start. Closing asks first (unsavedClose).
            Label {
                id: saveFailedNote
                objectName: "saveFailedNote"
                visible: !session.scratch && session.saveFailed
                anchors.right: historyButton.visible ? historyButton.left : parent.right
                anchors.rightMargin: 8
                height: parent.height
                // R32: not the scratch window's words: something went wrong.
                text: qsTr("saving failed")
                color: theme.error
                font.pixelSize: Math.round(theme.fontSize * 0.95)
                verticalAlignment: Text.AlignVCenter
                Accessible.role: Accessible.StaticText
                Accessible.name: text
                Accessible.description: win.saveFailedText
                ToolTip.visible: saveFailedHover.hovered
                ToolTip.text: win.saveFailedText
                HoverHandler { id: saveFailedHover }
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
                objectName: "pageLoader"
                anchors.fill: parent
                sourceComponent: {
                    switch (win.mode) {
                    case "simple": return simplePage
                    case "scientific": return scientificPage
                    case "programmer": return programmerPage
                    case "date": return datePage
                    case "finance": return financePage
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
            blocked: help.visible || navigation.visible || sheet.visible || aiSettings.visible || unsavedClose.visible || sheetDialogOpen
            onOpenMemoryList: win.showList("memory")
            onCopyRequested: (text) => win.copyToClipboard(text)
        }
    }
    Component {
        id: simplePage
        SimplePage {
            showMemoryListKey: !win.paneShown
            onOpenMemoryList: win.showList("memory")
            onDisplayMenuRequested: (item, position) => displayMenu.show(-1, item, position)
        }
    }
    Component {
        id: scientificPage
        ScientificPage {
            showMemoryListKey: !win.paneShown
            onOpenMemoryList: win.showList("memory")
            onDisplayMenuRequested: (item, position) => displayMenu.show(-1, item, position)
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
    Component { id: financePage; FinancePage {} }
    Component {
        id: converterPage
        ConverterPage {
            onDisplayMenuRequested: (field, item, position) => displayMenu.show(field, item, position)
        }
    }

    // Right-click on the number (Simple, Scientific) or on a value of the
    // converter.
    // The notepad has the menu of a text field, with Copy and Paste in it.
    Menu {
        id: displayMenu
        objectName: "displayMenu"
        // R45: named for a screen reader, as the other menus are.
        title: qsTr("Number")
        contentItem: MenuList { menu: displayMenu }
        // The converter's field it was opened on, else -1.
        property int field: -1
        function show(index, item, position) {
            field = index
            popup(item, position)
        }
        padding: 4
        Material.roundedScale: theme.radius
        onClosed: win.restoreKeyFocus()
        background: Rectangle {
            implicitWidth: Math.round(theme.fontSize * 10)
            color: theme.surface
            radius: Math.min(8, theme.radius)
            border.width: theme.borderWidth
            border.color: Qt.rgba(theme.borderColor.r, theme.borderColor.g, theme.borderColor.b, theme.normalBorderAlpha)
        }
        PlainMenuItem {
            objectName: "displayMenuCopy"
            text: qsTr("Copy")
            // The number as Ctrl+C copies it, or the converted value as
            // Ctrl+Shift+C does.
            onTriggered: {
                if (displayMenu.field >= 0 && converter.activeField !== displayMenu.field) {
                    win.copyToClipboard(converter.copyConverted())
                    win.keepCalculation()
                } else
                    win.copyNumber()
            }
        }
        PlainMenuItem {
            objectName: "displayMenuPaste"
            text: qsTr("Paste")
            // Into the field that was clicked, like typing after a click.
            onTriggered: {
                if (displayMenu.field >= 0)
                    converter.activeField = displayMenu.field
                win.pasteNumber()
            }
        }
    }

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
        // 0.15.0: it takes the keyboard while open, so a screen reader hears
        // it open and the entry the arrows reach (PopupKeys); the keys go on
        // to the key handler, which moves in the list as before.
        focus: true
        Material.roundedScale: theme.radius
        // The entries are made when the pane is first opened (0.17.0).
        property bool built: false
        onAboutToShow: {
            built = true
            navList.marked = -1
            // A Hyprland shortcut may have pinned or unpinned the window.
            keepOnTop.refresh()
        }
        onClosed: {
            win.restoreKeyFocus()
            if (win.modeFromNavigation) {
                win.modeFromNavigation = false
                Qt.callLater(win.focusForMode)
            }
        }

        background: Rectangle {
            color: theme.surface
            Rectangle {
                anchors.right: parent.right
                width: theme.borderWidth
                height: parent.height
                color: Qt.rgba(theme.borderColor.r, theme.borderColor.g, theme.borderColor.b, theme.normalBorderAlpha)
            }
        }

        PopupKeys {
            popup: navigation
            name: navList.marked >= 0 ? qsTr("Navigation, %1").arg(navList.spokenEntry(navList.entries[navList.marked]))
                                      : qsTr("Navigation")
        }

        ListView {
            id: navList
            anchors.fill: parent
            anchors.margins: 4
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
            model: navigation.built ? entries : []
            readonly property var entries: {
                const items = [
                    {header: qsTr("Calculator")},
                    {mode: "standard", t: qsTr("Standard")},
                    {mode: "simple", t: qsTr("Simple")},
                    {mode: "scientific", t: qsTr("Scientific")},
                    {mode: "programmer", t: qsTr("Programmer")},
                    {mode: "date", t: qsTr("Date calculation")},
                    {mode: "finance", t: qsTr("Finance")},
                    {header: qsTr("Converter")}
                ]
                const names = converter.categories
                for (let i = 0; i < names.length; ++i)
                    items.push({mode: "converter", category: i, t: names[i]})
                items.push({header: qsTr("Settings")})
                items.push({mode: "ai", t: qsTr("AI for sentences")})
                items.push({mode: "ontop", t: qsTr("Keep on top")})
                return items
            }

            // The entry the arrow keys have reached; none before one was
            // pressed, so Enter alone changes nothing.
            property int marked: -1
            onMarkedChanged: if (marked >= 0) positionViewAtIndex(marked, ListView.Contain)

            function isCurrent(entry) {
                return win.mode === entry.mode && (entry.mode !== "converter" || converter.category === entry.category)
            }
            function currentEntry() { return entries.findIndex(isCurrent) }
            // R33: what a screen reader hears for an entry: Keep on top with
            // its state, the mode in use as current.
            function spokenEntry(entry) {
                if (entry.mode === "ontop")
                    return qsTr("%1, %2").arg(entry.t).arg(keepOnTop.on ? qsTr("on") : qsTr("off"))
                return isCurrent(entry) ? qsTr("%1, current").arg(entry.t) : entry.t
            }
            function isChoice(entry) {
                return entry.header === undefined && (entry.mode !== "ontop" || keepOnTop.available)
            }
            function activate(entry) {
                if (entry.mode === "ai") {
                    navigation.close()
                    aiSettings.open()
                } else if (entry.mode === "ontop") {
                    keepOnTop.on = !keepOnTop.on
                    win.announce(keepOnTop.on ? qsTr("Keep on top on") : qsTr("Keep on top off"))
                } else {
                    win.setMode(entry.mode, entry.category)
                }
            }
            function handleKey(event) {
                const last = entries.length - 1
                const step = event.key === Qt.Key_Up || event.key === Qt.Key_End ? -1 : 1
                let next = marked >= 0 ? marked : currentEntry()
                switch (event.key) {
                case Qt.Key_Up:
                case Qt.Key_Down:
                    next += step
                    break
                case Qt.Key_Home:
                    next = 0
                    break
                case Qt.Key_End:
                    next = last
                    break
                case Qt.Key_Return:
                case Qt.Key_Enter:
                case Qt.Key_Space:
                    if (marked >= 0 && !event.isAutoRepeat)
                        activate(entries[marked])
                    return
                default:
                    return
                }
                while (next >= 0 && next <= last && !isChoice(entries[next]))
                    next += step
                if (next >= 0 && next <= last)
                    marked = next
            }

            delegate: Item {
                id: navItem
                required property var modelData
                required property int index
                readonly property bool onTop: modelData.mode === "ontop"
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

                // A disabled key is not hovered itself.
                HoverHandler {
                    id: navHover
                    enabled: navItem.onTop
                }
                ToolTip.visible: navHover.hovered && !keepOnTop.available
                ToolTip.text: navItem.onTop ? keepOnTop.unavailableReason : ""

                CalcKey {
                    readonly property bool current: navList.isCurrent(navItem.modelData)
                    enabled: navList.isChoice(navItem.modelData)
                    ring: navList.marked === navItem.index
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
                    Accessible.role: navItem.onTop ? Accessible.CheckBox : Accessible.Button
                    // 0.15.0: through the key's own checked, which Qt keeps.
                    toggle: navItem.onTop
                    on: keepOnTop.on
                    Accessible.description: navItem.onTop ? keepOnTop.unavailableReason : ""
                    onClicked: navList.activate(navItem.modelData)

                    Label {
                        objectName: "ontopState"
                        visible: navItem.onTop && keepOnTop.available
                        anchors.right: parent.right
                        anchors.rightMargin: 16
                        anchors.verticalCenter: parent.verticalCenter
                        text: keepOnTop.on ? qsTr("On") : qsTr("Off")
                        color: keepOnTop.on ? theme.accent : theme.muted
                        font.pixelSize: Math.round(theme.fontSize * 1.1)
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
        // Below the number, which stays in view (0.12.0: the sheets above
        // it may push it lower than 30 % of the window).
        y: Math.round(Math.min(win.height * 0.6, Math.max(win.height * 0.3,
                                content.y + (pageLoader.item?.numberBottom ?? 0))))
        width: win.width
        height: win.height - y
        closePolicy: Popup.CloseOnPressOutside | Popup.CloseOnEscape
        // Its lists are made when it is first opened (0.17.0): a wide window
        // shows them in the side pane and never needs these.
        property bool built: false
        onAboutToShow: {
            built = true
            // What it covers has no keyboard meanwhile.
            Qt.callLater(win.restoreKeyFocus)
        }
        onClosed: win.restoreKeyFocus()

        background: Rectangle {
            color: theme.surface
            radius: Math.min(8, theme.radius)
            border.width: theme.borderWidth
            border.color: Qt.rgba(theme.borderColor.r, theme.borderColor.g, theme.borderColor.b, theme.normalBorderAlpha)
        }

        contentItem: Loader {
            id: sheetLists
            active: sheet.built
            sourceComponent: Item {
                readonly property alias historyList: sheetHistory
                readonly property alias memoryList: sheetMemory
                HistoryList {
                    id: sheetHistory
                    anchors.fill: parent
                    visible: sheet.tab === "history"
                    onRecalled: sheet.close()
                }
                MemoryList {
                    id: sheetMemory
                    anchors.fill: parent
                    visible: sheet.tab === "memory"
                    engine: win.mode === "programmer" ? programmer : calc
                    onRecalled: sheet.close()
                }
            }
        }
    }

    AiSettings {
        id: aiSettings
        onClosed: win.restoreKeyFocus()
    }

    // 0.12.1 (F-021): closing while the session cannot be saved tries once
    // more, then asks. Esc and Enter keep the window open; the work is lost
    // only by "Close anyway".
    property bool closeAnyway: false
    onClosing: (close) => {
        if (win.closeAnyway || session.scratch || session.flush() || !session.saveFailed)
            return
        close.accepted = false
        unsavedClose.open()
    }

    Popup {
        id: unsavedClose
        objectName: "unsavedClose"
        parent: Overlay.overlay
        modal: true
        dim: true
        focus: true
        padding: 12
        width: Math.min(parent ? parent.width - 32 : 300, Math.round(theme.fontSize * 26))
        x: parent ? Math.round((parent.width - width) / 2) : 0
        y: parent ? Math.round((parent.height - height) / 3) : 0
        closePolicy: Popup.CloseOnPressOutside | Popup.CloseOnEscape
        Material.roundedScale: theme.radius
        onClosed: win.restoreKeyFocus()
        // R34: the keyboard starts on "Keep open" (Enter, Space and Esc keep
        // the window); Tab and Shift+Tab reach "Close anyway". Set as it
        // shows, as the AI settings do, not after the opening animation.
        onAboutToShow: closeUnsavedKeep.forceActiveFocus(Qt.TabFocusReason)

        background: Rectangle {
            color: theme.surface
            radius: Math.min(8, theme.radius)
            border.width: theme.borderWidth
            border.color: Qt.rgba(theme.borderColor.r, theme.borderColor.g, theme.borderColor.b, theme.normalBorderAlpha)
        }

        contentItem: Column {
            spacing: 8
            // Read out with the answer that has the keyboard.
            Accessible.role: Accessible.Dialog
            Accessible.name: closeUnsavedQuestion.text
            Label {
                id: closeUnsavedQuestion
                objectName: "closeUnsavedQuestion"
                width: parent.width
                wrapMode: Text.WordWrap
                color: theme.foreground
                text: qsTr("Calc cannot save right now (is the disk full or read-only?). Close anyway and lose what changed since the last save? Copy or save a sheet with “⋯” first to keep it.")
            }
            Row {
                anchors.right: parent.right
                spacing: 8
                // Tab stops whose keys stay in the question: nothing typed
                // reaches the number behind it.
                CalcKey {
                    id: closeUnsavedKeep
                    command: "closeUnsavedKeep"
                    tabStop: true
                    Keys.forwardTo: []
                    Accessible.description: closeUnsavedQuestion.text
                    kind: "flat"
                    text: qsTr("Keep open")
                    textScale: 1.0
                    width: implicitContentWidth + 24
                    height: Math.round(theme.fontSize * 2.2)
                    onClicked: unsavedClose.close()
                }
                CalcKey {
                    command: "closeUnsavedYes"
                    tabStop: true
                    Keys.forwardTo: []
                    text: qsTr("Close anyway")
                    textScale: 1.0
                    width: implicitContentWidth + 24
                    height: Math.round(theme.fontSize * 2.2)
                    onClicked: {
                        win.closeAnyway = true
                        unsavedClose.close()
                        win.close()
                    }
                }
            }
        }
    }

    HelpOverlay {
        id: help
        onClosed: win.restoreKeyFocus()
    }

    // Leaving the wide layout closes nothing the user still needs; a sheet
    // is pointless once the side pane shows the same list.
    onPaneShownChanged: if (paneShown) sheet.close()
}
