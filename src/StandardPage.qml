import QtCore
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Dialogs
import QtQuick.Layouts

// Standard mode: a notepad of calculations above the memory row and
// Windows's 6 × 4 keypad. Every line shows its result on the right as it is
// typed; a line "Rent = 850" names its result for the lines below. The keys
// write into the line with the cursor. Under the notepad, the line with the
// cursor shows how calc read it, why it was not understood, or a question.
Item {
    id: page
    objectName: "standardPage"

    property bool showMemoryListKey: true
    property bool blocked: false
    signal openMemoryList()
    // Text for the clipboard (the window owns it).
    signal copyRequested(string text)

    // The keyboard goes here in Standard mode (Main.qml's restoreKeyFocus).
    readonly property alias textEditor: editor

    // F10 (0.12.1, F-015): the "⋯" menu without a mouse.
    function openSheetMenu() {
        suggestions.close()
        sheetMenu.popup(sheetMenuKey, 0, sheetMenuKey.height)
        // 0.15.0: opened by keyboard, on its first entry, so the keyboard
        // (and a screen reader) is on an entry with a name.
        sheetMenu.currentIndex = 0
    }

    function anySheetWritten() {
        for (let i = 0; i < notepad.sheets.length; ++i)
            if (!notepad.sheetIsEmpty(i))
                return true
        return false
    }

    function closePopups() {
        if (suggestions.visible) {
            suggestions.close()
            return true
        }
        if (page.closeSheetPopups())
            return true
        if (!sheetMenu.visible && !resultMenu.visible)
            return false
        sheetMenu.close()
        resultMenu.close()
        return true
    }

    // A right-click on a result: the result for the clipboard, and every
    // other way calc can show it (Notepad::showAs). Choosing one writes the
    // conversion into the line, as if it had been typed there.
    property string resultMenuText: ""
    property var resultMenuEntries: []
    property int resultMenuLine: -1
    function openResultMenu(line, item, x, y) {
        const map = notepad.linesFrom(line, 1)[0]
        if (page.blocked || !map || map.state !== "ok" || !map.result)
            return false
        sheetMenu.close()
        resultMenuText = map.result
        resultMenuLine = line
        resultMenuEntries = notepad.showAs(line)
        // Where it was asked for, moved left and up as far as it takes to
        // lie inside the page (the menu is wider than the result column).
        const at = item.mapToItem(page, x, y)
        const left = Math.max(4, Math.min(at.x, page.width - resultMenu.implicitWidth - 4))
        const top = Math.max(4, Math.min(at.y, page.height - resultMenu.implicitHeight - 4))
        resultMenu.popup(page, left, top)
        return true
    }

    // 0.15.0 (screen readers): the Menu key and Shift+F10 open the menu of
    // the line with the cursor, beside its result, on its first entry.
    function openResultMenuByKeyboard() {
        const line = notepad.cursorLine
        const y = editor.positionToRectangle(Math.min(notepad.lineStart(line), editor.length)).y
                  + Math.round(editor.font.pixelSize * 1.4)
        if (!openResultMenu(line, results, 0, y))
            return false
        resultMenu.currentIndex = 0
        return true
    }

    // 0.15.0 (screen readers): what a line says when it is read out. A
    // result says its value; an error its message, a question what it asks,
    // where before only "⚠" or "?" were read.
    function lineSpeech(line, map) {
        if (!map)
            return ""
        // Audit R47: a half-typed line is said as what it is so far.
        if (map.state === "ok" || map.state === "partial")
            return (map.state === "partial" ? qsTr("Line %1 so far %2") : qsTr("Line %1 is %2")).arg(line + 1).arg(map.result)
                   + (map.rates ? ", " + map.rates : "")
                   + (map.ratesState ? ", " + map.ratesState : "")
        if (map.state === "error")
            return qsTr("Line %1: %2").arg(line + 1).arg(map.message)
        if (map.state === "question" && map.questions && map.questions.length > 0)
            return qsTr("Line %1: What does %2 mean? Press F6 to answer").arg(line + 1).arg(map.questions[0].subject)
        if (map.state === "asking")
            return qsTr("Line %1: asking the AI").arg(line + 1)
        return ""
    }

    // 0.15.0: a screen reader hears the line being typed once its result
    // has settled (no key for a moment): its result, its error or its
    // question. Only that line, and only after typing, not when the cursor
    // merely moves; a line already said is not said again. Right after Enter
    // the cursor stands on a new empty line: the line just finished is said.
    property bool speechPending: false
    property string lastSpoken: ""
    function speakTypedLine() {
        let line = notepad.cursorLine
        let map = notepad.linesFrom(line, 1)[0]
        if ((!map || map.state === "empty") && line > 0) {
            line -= 1
            map = notepad.linesFrom(line, 1)[0]
        }
        // The AI is still at it: said when its answer is there.
        if (map && map.state === "asking")
            return
        speechPending = false
        const text = lineSpeech(line, map)
        // Audit R48: the same sentence for another calculation (another
        // sheet, the line typed anew) is said again.
        const key = notepad.currentSheet + ":" + line + ":" + (String(notepad.text).split("\n")[line] || "") + "|" + text
        // Review (cubic): a line that settled with nothing to say (emptied)
        // ends the calculation; the same line typed again is said again.
        if (text === "") {
            lastSpoken = ""
            return
        }
        if (key === lastSpoken)
            return
        lastSpoken = key
        editor.Accessible.announce(text)
    }
    Timer {
        id: speechTimer
        interval: 700
        onTriggered: page.speakTypedLine()
    }
    Connections {
        target: notepad
        function onLinesChanged() { if (page.speechPending) speechTimer.restart() }
        function onCurrentChanged() { if (page.speechPending) speechTimer.restart() }
    }

    // 0.15.0: F6 takes the keyboard from the notepad to the answers of the
    // question under it (Tab must stay a tab in the text). The arrows and Tab
    // move between the answers and "always", Space or Enter answers, Esc or
    // F6 goes back to the text.
    // Audit R41: without a question, F6 goes to the buttons of the info
    // bar instead ("AI ✓", "ask again", a remembered answer's "✕"), in the
    // order they stand, from the left.
    function questionKeys() {
        const keys = []
        if (infoBar.question) {
            for (let i = 0; i < answerRepeater.count; ++i)
                if (answerRepeater.itemAt(i))
                    keys.push(answerRepeater.itemAt(i))
            keys.push(always)
            return keys
        }
        if (!actions.visible)
            return keys
        for (const key of [useAiLine, askAgain])
            if (key.visible)
                keys.push(key)
        for (let i = 0; i < rememberedRepeater.count; ++i)
            if (rememberedRepeater.itemAt(i))
                keys.push(rememberedRepeater.itemAt(i))
        keys.sort((a, b) => a.y !== b.y ? a.y - b.y : a.x - b.x)
        return keys
    }
    function focusQuestion() {
        if (infoBar.question && answerRepeater.count === 0)
            return false
        const keys = questionKeys()
        if (keys.length === 0)
            return false
        keys[0].forceActiveFocus(Qt.TabFocusReason)
        return true
    }
    // True when it took the key.
    function questionKey(item, event) {
        const keys = questionKeys()
        const at = keys.indexOf(item)
        let step = 0
        if (event.key === Qt.Key_Right || event.key === Qt.Key_Down || event.key === Qt.Key_Tab)
            step = 1
        else if (event.key === Qt.Key_Left || event.key === Qt.Key_Up || event.key === Qt.Key_Backtab)
            step = -1
        else if (event.key === Qt.Key_Escape || event.key === Qt.Key_F6) {
            editor.forceActiveFocus()
            return true
        } else
            return false
        if (keys.length === 0) {
            editor.forceActiveFocus()
            return true
        }
        keys[(at + step + keys.length) % keys.length].forceActiveFocus(Qt.TabFocusReason)
        return true
    }

    // What became of the last "Copy with results" or "Save as …", shown
    // above the reading until the notepad is typed in again.
    property string exportNote: ""
    property bool exportFailed: false

    function copyWithResults() {
        page.copyRequested(notepad.exportText("text"))
        exportFailed = false
        exportNote = qsTr("Copied with results")
        sayExportNote()
    }
    // Audit R37: what became of copying, saving or opening is said too,
    // not only shown (the keyboard stays in the notepad meanwhile).
    function sayExportNote() {
        if (exportNote !== "")
            editor.Accessible.announce(exportNote)
    }

    // The ending the chosen kind of file has, for a name typed without one.
    // Only an ending calc writes counts as one: "Budget 1.5" or "Bill
    // 27.11.2026" have none and get the chosen one.
    readonly property var exportSuffixes: ["txt", "md", "csv"]
    function exportTarget(file, filterIndex) {
        const text = file.toString()
        const name = text.substring(text.lastIndexOf("/") + 1)
        // All sheets are always Markdown: "Plan.csv" becomes "Plan.csv.md".
        if (saveDialog.allSheets)
            return /\.(md|markdown)$/i.test(name) ? file : Qt.url(text + ".md")
        if (/\.(txt|md|markdown|csv)$/i.test(name))
            return file
        return Qt.url(text + "." + exportSuffixes[Math.max(0, Math.min(2, filterIndex))])
    }

    function saveWithResults(file, filterIndex) {
        const target = exportTarget(file, filterIndex)
        // Asked about every time the file is there: whether the system's
        // dialog asked about the name with its ending is not known, and the
        // name with an ending calc added it never saw. Replacing a file the
        // dialog asked about may be asked twice.
        if (notepad.fileExists(target)) {
            replaceConfirm.target = target
            replaceConfirm.open()
            return
        }
        saveExportTo(target)
    }
    function saveExportTo(target) {
        const error = saveDialog.allSheets ? notepad.saveAllExport(target)
                                           : notepad.saveExport(target)
        exportFailed = error !== ""
        const text = target.toString()
        exportNote = exportFailed ? error : qsTr("Saved as %1").arg(decodeURIComponent(text.substring(text.lastIndexOf("/") + 1)))
        sayExportNote()
    }

    // Applies a calculator key to the text. A key that rewrites part of a
    // line (x², √, 1/x, ±, typing over a selection) is one Ctrl+Z step.
    function applyKey(command) {
        const hasSelection = editor.selectionEnd > editor.selectionStart
        const r = notepad.applyKey(command, editor.cursorPosition,
                                   hasSelection ? editor.selectionStart : -1,
                                   hasSelection ? editor.selectionEnd : -1)
        if (r.start === undefined)
            return
        // A key that only adds (a digit, an operator) is as if typed.
        if (r.end > r.start)
            replaceText(r.start, r.end, r.text, r.cursor)
        else
            typeText(r.start, r.text, r.cursor)
    }

    // Writes into the text what a menu, the suggestion list or a rewriting
    // key decided: one Ctrl+Z step of its own (Notepad::writeAsOneStep).
    function replaceText(start, end, text, cursor) {
        notepad.writeAsOneStep(editor.textDocument, start, end, text, editor.cursorPosition)
        editor.cursorPosition = cursor
        editor.forceActiveFocus()
    }

    // A clicked key or a pasted value at the cursor: as if typed, so it goes
    // back together with the typing around it. Over a selection it is one
    // step with the removal.
    function insertAtCursor(text) {
        const hasSelection = editor.selectionEnd > editor.selectionStart
        const start = hasSelection ? editor.selectionStart : editor.cursorPosition
        if (hasSelection) {
            replaceText(start, editor.selectionEnd, text, start + text.length)
            return
        }
        typeText(start, text, start + text.length)
    }
    function typeText(start, text, cursor) {
        if (text.length > 0)
            editor.insert(start, text)
        editor.cursorPosition = cursor
        editor.forceActiveFocus()
    }

    Connections {
        target: notepad
        function onInsertRequested(text) { page.insertAtCursor(text) }
    }

    // A menu has faded out, and Qt gives the keyboard back to where it was
    // before: to what opened meanwhile (the question before a sheet closes,
    // the rename field), else to the text, unless something covers it (the
    // navigation pane, which then keeps its keys).
    function menuClosed() {
        if (sheetCloseConfirm.visible)
            sheetCloseConfirm.contentItem.forceActiveFocus()
        else if (sheetRename.visible) {
            titleField.forceActiveFocus()
            titleField.selectAll()
        } else if (!page.sheetDialogOpen && !page.blocked)
            editor.forceActiveFocus()
    }

    // The notepad's own menu: what goes out of calc with the results.
    Menu {
        id: sheetMenu
        objectName: "sheetMenu"
        padding: 4
        Material.roundedScale: theme.radius
        title: qsTr("Sheet menu")
        contentItem: MenuList { menu: sheetMenu }
        onClosed: page.menuClosed()
        background: Rectangle {
            // Room for the longest entries ("Save all sheets as …").
            implicitWidth: Math.round(theme.fontSize * 18)
            color: theme.surface
            radius: Math.min(8, theme.radius)
            border.width: theme.borderWidth
            border.color: Qt.rgba(theme.borderColor.r, theme.borderColor.g, theme.borderColor.b, theme.normalBorderAlpha)
        }
        PlainMenuItem {
            objectName: "sheetMenuCopy"
            text: qsTr("Copy with results")
            onTriggered: page.copyWithResults()
        }
        PlainMenuItem {
            objectName: "sheetMenuSave"
            text: qsTr("Save as …")
            onTriggered: page.openSaveDialog()
        }
        PlainMenuItem {
            objectName: "sheetMenuSaveAll"
            text: qsTr("Save all sheets as …")
            // Only when a sheet has text: else an empty file (F-013).
            enabled: notepad.sheets.length > 1 && (notepad.text.trim() !== "" || page.anySheetWritten())
            onTriggered: page.openSaveDialog(true)
        }
        PlainMenuItem {
            objectName: "sheetMenuOpen"
            text: qsTr("Open …")
            enabled: notepad.sheets.length < 20
            onTriggered: page.openFileDialog()
        }
        PlainMenuItem {
            objectName: "sheetMenuTemplate"
            text: qsTr("Insert template …")
            onTriggered: page.openTemplates()
        }
        PlainMenuItem {
            objectName: "sheetMenuRename"
            text: qsTr("Rename sheet …")
            onTriggered: page.renameSheet(notepad.currentSheet)
        }
        PlainMenuItem {
            objectName: "sheetMenuClose"
            text: qsTr("Close sheet")
            enabled: notepad.sheets.length > 1
            onTriggered: page.closeSheet(notepad.currentSheet)
        }
        PlainMenuItem {
            objectName: "sheetMenuReopen"
            text: qsTr("Reopen closed sheet")
            enabled: notepad.canReopenSheet
            onTriggered: page.reopenSheet()
        }
    }

    Menu {
        id: resultMenu
        objectName: "resultMenu"
        padding: 4
        Material.roundedScale: theme.radius
        title: qsTr("Show %1 as").arg(page.resultMenuText)
        contentItem: MenuList { menu: resultMenu }
        onClosed: page.menuClosed()
        // 0.11.4: as wide as its longest entry needs, and at most as wide
        // as the page, so a result with 16 digits shows whole.
        // No loop here: qmllint 6.12 cannot compile a loop in a binding and
        // then leaves dozens of other bindings of this file unchecked.
        readonly property real entryWidth: {
            const widest = page.resultMenuEntries.reduce((w, e) =>
                Math.max(w, resultMenuFont.advanceWidth(e.label) + 12 + resultMenuFont.advanceWidth(e.result)), 0)
            return Math.ceil(widest) + resultMenuCopy.leftPadding + resultMenuCopy.rightPadding
                   + leftPadding + rightPadding + 2
        }
        FontMetrics {
            id: resultMenuFont
            font.family: theme.fontFamily
            font.pixelSize: Math.round(theme.fontSize * 1.1)
        }
        background: Rectangle {
            implicitWidth: Math.max(Math.round(theme.fontSize * 19),
                                    Math.min(resultMenu.entryWidth, page.width - 8))
            color: theme.surface
            radius: Math.min(8, theme.radius)
            border.width: theme.borderWidth
            border.color: Qt.rgba(theme.borderColor.r, theme.borderColor.g, theme.borderColor.b, theme.normalBorderAlpha)
        }
        PlainMenuItem {
            id: resultMenuCopy
            objectName: "resultMenuCopy"
            text: qsTr("Copy result")
            onTriggered: page.copyRequested(page.resultMenuText)
        }
        Instantiator {
            model: page.resultMenuEntries
            delegate: PlainMenuItem {
                id: resultEntry
                required property var modelData
                required property int index
                objectName: "resultMenuEntry_" + index
                // The way to show it at the left, what it gives at the right.
                contentItem: RowLayout {
                    spacing: 12
                    Label {
                        text: resultEntry.modelData.label
                        color: theme.foreground
                        font.pixelSize: Math.round(theme.fontSize * 1.1)
                    }
                    Label {
                        objectName: "resultMenuValue"
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignRight
                        text: resultEntry.modelData.result
                        color: theme.muted
                        font.pixelSize: Math.round(theme.fontSize * 1.1)
                        // Whole, never "…" (a number cut short hides
                        // digits): where even the widest menu is too
                        // narrow it gets smaller, and past 0.7 of the size
                        // it goes onto a second line (64 binary digits).
                        fontSizeMode: Text.HorizontalFit
                        minimumPixelSize: Math.max(6, Math.round(font.pixelSize * 0.7))
                        wrapMode: Text.WrapAnywhere
                        elide: Text.ElideNone
                        // As high as what is drawn: the implicit height of
                        // a text made smaller is that of its lines at full size.
                        Layout.preferredHeight: Math.ceil(contentHeight)
                    }
                }
                Accessible.name: qsTr("Show as %1: %2").arg(modelData.label).arg(modelData.result)
                onTriggered: {
                    // The line's "this time" answers go with its new text.
                    const e = notepad.useShowAs(page.resultMenuLine, modelData)
                    if (e.start !== undefined)
                        page.replaceText(e.start, e.end, e.text, e.cursor)
                }
            }
            onObjectAdded: (index, object) => resultMenu.insertItem(index + 1, object)
            onObjectRemoved: (index, object) => resultMenu.removeItem(object)
        }
    }

    FileDialog {
        id: saveDialog
        objectName: "saveDialog"
        title: qsTr("Save the notepad with its results")
        fileMode: FileDialog.SaveFile
        nameFilters: allSheets ? [qsTr("Markdown, a table per sheet (*.md)")]
                               : [qsTr("Text (*.txt)"), qsTr("Markdown table (*.md)"), qsTr("CSV for spreadsheets (*.csv)")]
        defaultSuffix: allSheets ? "md" : page.exportSuffixes[Math.max(0, selectedNameFilter.index)]
        currentFolder: StandardPaths.writableLocation(StandardPaths.DocumentsLocation)
        // All sheets (0.10.2): one Markdown file, a heading per sheet.
        property bool allSheets: false
        onAccepted: page.saveWithResults(selectedFile, allSheets ? 1 : selectedNameFilter.index)
        // Not when a popup opened right after it (replaceConfirm) has the keyboard.
        onVisibleChanged: if (!visible && !page.sheetDialogOpen) editor.forceActiveFocus()
    }

    // 0.13.0 (E15): a text or Markdown file as a new sheet (Ctrl+O).
    FileDialog {
        id: openDialog
        objectName: "openDialog"
        title: qsTr("Open a text or Markdown file as a new sheet")
        fileMode: FileDialog.OpenFile
        nameFilters: [qsTr("Text and Markdown (*.txt *.md *.markdown)"), qsTr("All files (*)")]
        currentFolder: StandardPaths.writableLocation(StandardPaths.DocumentsLocation)
        onAccepted: page.openChosenFile(selectedFile)
        onVisibleChanged: if (!visible && !page.sheetDialogOpen) editor.forceActiveFocus()
    }

    function openFileDialog() {
        sheetMenu.close()
        resultMenu.close()
        suggestions.close()
        openDialog.open()
    }
    // What the dialog hands over: opened as a new sheet, or why not.
    function openChosenFile(file) {
        const error = notepad.openFile(file, editor.cursorPosition)
        exportFailed = error !== ""
        const text = file.toString()
        exportNote = exportFailed ? error : qsTr("Opened %1").arg(decodeURIComponent(text.substring(text.lastIndexOf("/") + 1)))
        sayExportNote()
        editor.forceActiveFocus()
    }

    // 0.13.0 (E14): the formula templates, filtered by what is typed.
    readonly property var allTemplates: notepad.templates()
    function openTemplates() {
        suggestions.close()
        resultMenu.close()
        templatePicker.open()
    }
    function insertTemplate(index) {
        const r = notepad.templateInsertion(index, editor.cursorPosition)
        if (r.start === undefined)
            return
        templatePicker.close()
        page.replaceText(r.start, r.end, r.text, r.cursor)
    }

    // Sheets (G154): several notepads as tabs above the notepad. Switching
    // sets the editor's text without it counting as typing (as when the
    // page comes back from another mode), so no line is finished by it.
    readonly property bool sheetDialogOpen: sheetRename.visible || sheetCloseConfirm.visible || replaceConfirm.visible
                                            || templatePicker.visible

    function closeSheetPopups() {
        if (templatePicker.visible) {
            templatePicker.close()
            return true
        }
        if (sheetRename.visible) {
            sheetRename.close()
            return true
        }
        if (sheetCloseConfirm.visible) {
            sheetCloseConfirm.close()
            return true
        }
        if (replaceConfirm.visible) {
            replaceConfirm.close()
            return true
        }
        return false
    }

    function switchSheet(index) {
        notepad.switchSheet(index, editor.cursorPosition)
        // A double-click on a tab opens the rename popup, which keeps the keyboard.
        if (!page.sheetDialogOpen)
            editor.forceActiveFocus()
    }
    // step 1: the next sheet, -1: the one before; round at the ends.
    function stepSheet(step) {
        const count = notepad.sheets.length
        if (count > 1)
            switchSheet((notepad.currentSheet + step + count) % count)
    }
    // Brings back the sheet closed last (0.10.2); nothing when none waits.
    function reopenSheet() {
        if (notepad.reopenSheet(editor.cursorPosition) >= 0)
            editor.forceActiveFocus()
    }
    function addSheet() {
        notepad.addSheet(editor.cursorPosition)
        editor.forceActiveFocus()
    }
    function renameSheet(index) {
        if (index < 0 || index >= notepad.sheets.length)
            return
        sheetRename.index = index
        sheetRename.open()
    }
    // Ctrl+W (0.12.0: the window asks every page the same way).
    function closeCurrentSheet() { closeSheet(notepad.currentSheet) }
    // A sheet with text in it is closed only after asking; the last one stays.
    function closeSheet(index) {
        if (notepad.sheets.length <= 1 || index < 0 || index >= notepad.sheets.length)
            return
        // F-004: the question stands alone, no menu or list beside it.
        sheetMenu.close()
        resultMenu.close()
        suggestions.close()
        if (notepad.sheetIsEmpty(index)) {
            notepad.closeSheet(index, editor.cursorPosition)
            editor.forceActiveFocus()
            return
        }
        sheetCloseConfirm.index = index
        sheetCloseConfirm.open()
    }

    // The name "Save as …" suggests: the sheet's title, without the
    // characters a file name cannot have.
    function exportFileName() {
        const title = String(notepad.sheets[notepad.currentSheet] || "")
        const name = title.replace(/[\/\\:*?"<>|\u0000-\u001f]/g, "-").replace(/^[.\s]+/, "").trim()
        return name === "" ? qsTr("Notepad") : name
    }
    function openSaveDialog(allSheets) {
        saveDialog.allSheets = allSheets === true
        const name = saveDialog.allSheets ? qsTr("Notepad") : page.exportFileName()
        saveDialog.selectedFile = saveDialog.currentFolder.toString() + "/" + encodeURIComponent(name)
        saveDialog.open()
    }

    function followSheet(cursor) {
        // What was offered for the sheet that goes is not for this one.
        suggestions.close()
        // Review F-002: nor is the line typed there, still to be said.
        speechTimer.stop()
        page.speechPending = false
        page.lastSpoken = ""
        resultMenu.close()
        sheetMenu.close()
        editor.restoring = true
        editor.text = notepad.text
        editor.cursorPosition = Math.max(0, Math.min(cursor, editor.length))
        editor.restoring = false
        page.exportNote = ""
        sheetTabs.showCurrent()
        // Audit R38: the text under the keyboard is another one now; a
        // screen reader says which sheet it is.
        editor.Accessible.announce(page.sheetSpeech())
    }
    function sheetSpeech() {
        return qsTr("Sheet %1 of %2: %3").arg(notepad.currentSheet + 1).arg(notepad.sheets.length)
                                         .arg(notepad.sheets[notepad.currentSheet] || "")
    }

    Connections {
        target: notepad
        function onSheetSwitched(cursorPosition) { page.followSheet(cursorPosition) }
    }

    // Renames a sheet. A popup: it keeps the keyboard while it is open.
    Popup {
        id: sheetRename
        objectName: "sheetRename"
        property int index: 0
        parent: Overlay.overlay
        modal: true
        dim: true
        focus: true
        padding: 12
        width: Math.min(parent ? parent.width - 32 : 300, Math.round(theme.fontSize * 24))
        x: parent ? Math.round((parent.width - width) / 2) : 0
        y: parent ? Math.round((parent.height - height) / 3) : 0
        closePolicy: Popup.CloseOnPressOutside | Popup.CloseOnEscape
        Material.roundedScale: theme.radius
        onAboutToShow: {
            titleField.text = notepad.sheets[index] || ""
            titleField.selectAll()
            titleField.forceActiveFocus()
        }
        onClosed: editor.forceActiveFocus()
        function accept() {
            notepad.renameSheet(index, titleField.text)
            close()
        }

        background: Rectangle {
            objectName: "sheetRenameBox"
            color: theme.surface
            radius: Math.min(8, theme.radius)
            border.width: theme.borderWidth
            border.color: Qt.rgba(theme.borderColor.r, theme.borderColor.g, theme.borderColor.b, theme.normalBorderAlpha)
        }

        contentItem: ColumnLayout {
            spacing: 8
            Label {
                text: qsTr("Rename sheet")
                color: theme.foreground
                font.weight: Font.DemiBold
            }
            TextField {
                id: titleField
                objectName: "sheetRenameField"
                // Audit R40: what the field is for.
                Accessible.name: qsTr("Rename sheet")
                Layout.fillWidth: true
                maximumLength: 40
                selectByMouse: true
                onAccepted: sheetRename.accept()
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Item { Layout.fillWidth: true }
                CalcKey {
                    command: "sheetRenameCancel"
                    kind: "flat"
                    text: qsTr("Cancel")
                    textScale: 1.0
                    implicitWidth: implicitContentWidth + 24
                    implicitHeight: Math.round(theme.fontSize * 2.2)
                    onClicked: sheetRename.close()
                }
                CalcKey {
                    command: "sheetRenameOk"
                    text: qsTr("Rename")
                    textScale: 1.0
                    // An empty title keeps the old one.
                    enabled: titleField.text.trim().length > 0
                    implicitWidth: implicitContentWidth + 24
                    implicitHeight: Math.round(theme.fontSize * 2.2)
                    onClicked: sheetRename.accept()
                }
            }
        }
    }

    // "Insert template …" (E14): a filter field over the list. Typing
    // filters, ↑ ↓ choose, Enter inserts, Esc closes without a change.
    Popup {
        id: templatePicker
        objectName: "templatePicker"
        parent: Overlay.overlay
        modal: true
        dim: true
        focus: true
        padding: 12
        width: Math.min(parent ? parent.width - 32 : 300, Math.round(theme.fontSize * 26))
        x: parent ? Math.round((parent.width - width) / 2) : 0
        y: parent ? Math.round((parent.height - height) / 4) : 0
        closePolicy: Popup.CloseOnPressOutside | Popup.CloseOnEscape
        Material.roundedScale: theme.radius
        // The templates whose title or keywords hold every word typed.
        property var shown: []
        function filter() {
            const words = templateFilter.text.toLowerCase().split(/\s+/).filter(w => w !== "")
            const found = []
            for (let i = 0; i < page.allTemplates.length; ++i) {
                const t = page.allTemplates[i]
                const hay = (t.title + " " + t.keywords).toLowerCase()
                if (words.every(w => hay.indexOf(w) >= 0))
                    found.push({index: i, title: t.title, text: t.text})
            }
            shown = found
            templateList.currentIndex = found.length > 0 ? 0 : -1
            if (visible)
                templateSettled.restart()
        }
        // Audit R39: what the arrows reach, or that nothing matches, is said
        // (the keyboard stays in the search field): at once after an arrow,
        // after typing once no key came for a moment.
        readonly property string marked: templateList.currentIndex >= 0 && templateList.currentIndex < shown.length
                                         ? shown[templateList.currentIndex].title : ""
        function markedSpeech() {
            return shown.length === 0 ? qsTr("No template matches")
                 : qsTr("%1, %2 of %3").arg(marked).arg(templateList.currentIndex + 1).arg(shown.length)
        }
        function sayMarked() {
            templateSettled.stop()
            templateFilter.Accessible.announce(markedSpeech())
        }
        Timer {
            id: templateSettled
            objectName: "templateSettled"
            interval: 700
            onTriggered: templatePicker.sayMarked()
        }
        function accept() {
            if (templateList.currentIndex >= 0 && templateList.currentIndex < shown.length)
                page.insertTemplate(shown[templateList.currentIndex].index)
        }
        onAboutToShow: {
            templateFilter.text = ""
            filter()
            templateFilter.forceActiveFocus()
        }
        // Review (cubic): a search that has not settled yet is not said
        // once the picker has closed or a template was taken.
        onClosed: {
            templateSettled.stop()
            editor.forceActiveFocus()
        }

        background: Rectangle {
            objectName: "templateBox"
            color: theme.surface
            radius: Math.min(8, theme.radius)
            border.width: theme.borderWidth
            border.color: Qt.rgba(theme.borderColor.r, theme.borderColor.g, theme.borderColor.b, theme.normalBorderAlpha)
        }

        contentItem: ColumnLayout {
            spacing: 8
            // Audit R39: the popup's name, read out with the search field.
            Accessible.role: Accessible.Dialog
            Accessible.name: qsTr("Insert template")
            Label {
                text: qsTr("Insert template")
                color: theme.foreground
                font.weight: Font.DemiBold
            }
            TextField {
                id: templateFilter
                objectName: "templateFilter"
                Layout.fillWidth: true
                placeholderText: qsTr("Search, e.g. VAT or fuel")
                selectByMouse: true
                Accessible.name: qsTr("Search the templates")
                Accessible.description: templatePicker.markedSpeech()
                onTextChanged: templatePicker.filter()
                onAccepted: templatePicker.accept()
                Keys.onPressed: event => {
                    if (event.key === Qt.Key_Down) {
                        if (templateList.currentIndex < templateList.count - 1)
                            ++templateList.currentIndex
                        templatePicker.sayMarked()
                        event.accepted = true
                    } else if (event.key === Qt.Key_Up) {
                        if (templateList.currentIndex > 0)
                            --templateList.currentIndex
                        templatePicker.sayMarked()
                        event.accepted = true
                    }
                }
            }
            ListView {
                id: templateList
                objectName: "templateList"
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(contentHeight, Math.round(theme.fontSize * 22))
                clip: true
                model: templatePicker.shown
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                delegate: ItemDelegate {
                    id: templateRow
                    required property var modelData
                    required property int index
                    objectName: "templateRow_" + index
                    width: ListView.view.width
                    highlighted: ListView.isCurrentItem
                    Accessible.name: modelData.title
                    contentItem: ColumnLayout {
                        spacing: 2
                        Label {
                            Layout.fillWidth: true
                            text: templateRow.modelData.title
                            color: theme.foreground
                            font.weight: Font.DemiBold
                            elide: Text.ElideRight
                        }
                        Label {
                            Layout.fillWidth: true
                            text: templateRow.modelData.text.replace(/\n/g, "  ·  ")
                            color: theme.muted
                            font.pixelSize: Math.round(theme.fontSize * 0.95)
                            elide: Text.ElideRight
                        }
                    }
                    onClicked: {
                        templateList.currentIndex = index
                        templatePicker.accept()
                    }
                }
            }
            Label {
                objectName: "templateNone"
                visible: templateList.count === 0
                text: qsTr("No template matches")
                color: theme.muted
            }
        }
    }

    // Asks before "Save as …" replaces a file under the name with the
    // ending calc added ("Budget 1.5" saved as "Budget 1.5.csv").
    Popup {
        id: replaceConfirm
        objectName: "replaceConfirm"
        property url target
        readonly property string fileName: {
            const text = target.toString()
            return decodeURIComponent(text.substring(text.lastIndexOf("/") + 1))
        }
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
        onClosed: editor.forceActiveFocus()

        background: Rectangle {
            objectName: "replaceBox"
            color: theme.surface
            radius: Math.min(8, theme.radius)
            border.width: theme.borderWidth
            border.color: Qt.rgba(theme.borderColor.r, theme.borderColor.g, theme.borderColor.b, theme.normalBorderAlpha)
        }

        function replace() {
            const target = replaceConfirm.target
            replaceConfirm.close()
            page.saveExportTo(target)
        }

        contentItem: ColumnLayout {
            spacing: 8
            // Audit R40: what has the keyboard is the question, named
            // with it, so a screen reader reads it out.
            Accessible.role: Accessible.Dialog
            Accessible.name: replaceQuestion.text
            Accessible.focusable: true
            // Enter is the question's "Replace"; not an Enter still held
            // down from the file dialog.
            focus: true
            Keys.onPressed: event => {
                if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && !event.isAutoRepeat) {
                    replaceConfirm.replace()
                    event.accepted = true
                }
            }
            Label {
                id: replaceQuestion
                objectName: "replaceQuestion"
                Layout.fillWidth: true
                textFormat: Text.PlainText
                wrapMode: Text.WordWrap
                color: theme.foreground
                text: qsTr("“%1” is there already. Replace it?").arg(replaceConfirm.fileName)
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Item { Layout.fillWidth: true }
                CalcKey {
                    command: "replaceKeep"
                    kind: "flat"
                    text: qsTr("Keep it")
                    textScale: 1.0
                    implicitWidth: implicitContentWidth + 24
                    implicitHeight: Math.round(theme.fontSize * 2.2)
                    onClicked: replaceConfirm.close()
                }
                CalcKey {
                    command: "replaceYes"
                    text: qsTr("Replace")
                    textScale: 1.0
                    implicitWidth: implicitContentWidth + 24
                    implicitHeight: Math.round(theme.fontSize * 2.2)
                    onClicked: replaceConfirm.replace()
                }
            }
        }
    }

    // Asks before a sheet with text in it is closed: its text is gone then.
    Popup {
        id: sheetCloseConfirm
        objectName: "sheetCloseConfirm"
        property int index: 0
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
        onClosed: editor.forceActiveFocus()

        background: Rectangle {
            objectName: "sheetCloseBox"
            color: theme.surface
            radius: Math.min(8, theme.radius)
            border.width: theme.borderWidth
            border.color: Qt.rgba(theme.borderColor.r, theme.borderColor.g, theme.borderColor.b, theme.normalBorderAlpha)
        }

        function closeIt() {
            const index = sheetCloseConfirm.index
            sheetCloseConfirm.close()
            notepad.closeSheet(index, editor.cursorPosition)
        }

        contentItem: ColumnLayout {
            spacing: 8
            // Audit R40: named with the question, as above.
            Accessible.role: Accessible.Dialog
            Accessible.name: sheetCloseQuestion.text
            Accessible.focusable: true
            // Enter is the question's "Close sheet"; not a key held down.
            focus: true
            Keys.onPressed: event => {
                if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && !event.isAutoRepeat) {
                    sheetCloseConfirm.closeIt()
                    event.accepted = true
                }
            }
            Label {
                id: sheetCloseQuestion
                objectName: "sheetCloseQuestion"
                Layout.fillWidth: true
                // A title is text, never formatting (F-003).
                textFormat: Text.PlainText
                wrapMode: Text.WordWrap
                color: theme.foreground
                text: qsTr("Close “%1”? Ctrl+Shift+T brings it back while calc is open.").arg(notepad.sheets[sheetCloseConfirm.index] || "")
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Item { Layout.fillWidth: true }
                CalcKey {
                    command: "sheetCloseKeep"
                    kind: "flat"
                    text: qsTr("Keep it")
                    textScale: 1.0
                    implicitWidth: implicitContentWidth + 24
                    implicitHeight: Math.round(theme.fontSize * 2.2)
                    onClicked: sheetCloseConfirm.close()
                }
                CalcKey {
                    command: "sheetCloseYes"
                    text: qsTr("Close sheet")
                    textScale: 1.0
                    implicitWidth: implicitContentWidth + 24
                    implicitHeight: Math.round(theme.fontSize * 2.2)
                    onClicked: sheetCloseConfirm.closeIt()
                }
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 4
        spacing: 4

        // Above the notepad: its menu at the right.
        Item {
            id: sheetBar
            objectName: "sheetBar"
            Layout.fillWidth: true
            Layout.preferredHeight: Math.round(theme.fontSize * 2.2)

            // The sheets as tabs, from the left, then "+". Tabs that do not
            // fit scroll sideways inside the strip; "+" and "⋯" stay in view.
            Flickable {
                id: sheetTabs
                objectName: "sheetTabs"
                anchors.left: parent.left
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                width: Math.max(0, Math.min(tabRow.width, parent.width - sheetAddKey.width - sheetMenuKey.width - 8))
                contentWidth: tabRow.width
                contentHeight: height
                flickableDirection: Flickable.HorizontalFlick
                boundsBehavior: Flickable.StopAtBounds
                clip: true
                // The wheel moves the tabs sideways.
                WheelHandler {
                    acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                    onWheel: event => {
                        const pixels = event.pixelDelta.x !== 0 ? event.pixelDelta.x : event.pixelDelta.y
                        const notches = (event.angleDelta.x !== 0 ? event.angleDelta.x : event.angleDelta.y) / 120
                        const d = pixels !== 0 ? pixels * 4 : notches * theme.fontSize * 4
                        sheetTabs.contentX = Math.max(0, Math.min(sheetTabs.contentWidth - sheetTabs.width, sheetTabs.contentX - d))
                        event.accepted = true
                    }
                }

                // Brings the tab shown into view.
                function showCurrent() {
                    const tab = tabRepeater.itemAt(notepad.currentSheet)
                    if (!tab)
                        return
                    if (tab.x < contentX)
                        contentX = tab.x
                    else if (tab.x + tab.width > contentX + width)
                        contentX = Math.min(Math.max(0, contentWidth - width), tab.x + tab.width - width)
                }
                onWidthChanged: Qt.callLater(showCurrent)

                Row {
                    id: tabRow
                    height: sheetTabs.height
                    spacing: 2
                    onWidthChanged: Qt.callLater(sheetTabs.showCurrent)

                    Repeater {
                        id: tabRepeater
                        model: notepad.sheets

                        CalcKey {
                            id: sheetTab
                            required property string modelData
                            required property int index
                            readonly property bool current: index === notepad.currentSheet
                            objectName: "sheetTab_" + index
                            command: "sheettab"
                            kind: "flat"
                            height: tabRow.height
                            width: Math.min(Math.ceil(tabLabel.implicitWidth) + 20, Math.round(theme.fontSize * 11))
                            text: modelData
                            Accessible.role: Accessible.PageTab
                            Accessible.name: modelData
                            Accessible.selected: current
                            // Audit R13: the whole title on hover, as typed: the
                            // style's tooltip would take "<b>" in it for markup.
                            ToolTip {
                                id: tabTip
                                visible: sheetTab.hovered && tabLabel.truncated
                                text: sheetTab.modelData
                                contentItem: Label {
                                    objectName: "sheetTabTip"
                                    text: tabTip.text
                                    textFormat: Text.PlainText
                                    font: tabTip.font
                                    wrapMode: Text.Wrap
                                    color: tabTip.Material.foreground
                                }
                            }
                            contentItem: Label {
                                id: tabLabel
                                text: sheetTab.modelData
                                // A title is shown as typed, "<b>" and all.
                                textFormat: Text.PlainText
                                color: sheetTab.current ? theme.foreground : theme.muted
                                font.family: theme.fontFamily
                                font.pixelSize: Math.round(theme.fontSize * 1.0)
                                font.weight: sheetTab.current ? Font.DemiBold : Font.Normal
                                horizontalAlignment: Text.AlignHCenter
                                verticalAlignment: Text.AlignVCenter
                                elide: Text.ElideRight
                            }
                            // The accent line marks the sheet shown.
                            Rectangle {
                                visible: sheetTab.current
                                anchors.bottom: parent.bottom
                                anchors.horizontalCenter: parent.horizontalCenter
                                width: parent.width - 8
                                height: 2
                                radius: 1
                                color: theme.accent
                            }
                            onClicked: page.switchSheet(index)
                            onDoubleClicked: page.renameSheet(index)
                        }
                    }
                }
            }

            CalcKey {
                id: sheetAddKey
                command: "sheetadd"
                kind: "flat"
                anchors.left: sheetTabs.right
                anchors.leftMargin: 2
                anchors.verticalCenter: parent.verticalCenter
                width: Math.round(theme.fontSize * 2.2)
                height: parent.height
                text: "+"
                textScale: 1.3
                enabled: notepad.sheets.length < 20
                Accessible.name: qsTr("New sheet")
                ToolTip.visible: hovered
                ToolTip.text: qsTr("New sheet (Ctrl+T)")
                onClicked: page.addSheet()
            }

            CalcKey {
                id: sheetMenuKey
                command: "sheetmenu"
                kind: "flat"
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                width: Math.round(theme.fontSize * 2.6)
                height: parent.height
                text: "⋯"
                textScale: 1.4
                Accessible.name: qsTr("Notepad menu")
                ToolTip.visible: hovered && !sheetMenu.visible
                ToolTip.text: qsTr("Copy or save the notepad with its results, rename or close the sheet, reopen a closed one")
                onClicked: sheetMenu.popup(sheetMenuKey, 0, sheetMenuKey.height)
            }
        }

        Rectangle {
            id: sheet
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: theme.fontSize * 6
            Layout.preferredHeight: page.height * 0.42
            color: "transparent"
            radius: Math.min(6, theme.radius)
            border.width: theme.borderWidth
            border.color: Qt.rgba(theme.borderColor.r, theme.borderColor.g, theme.borderColor.b,
                                  editor.activeFocus ? theme.hoverBorderAlpha : theme.normalBorderAlpha)

            Flickable {
                id: flick
                objectName: "notepadFlick"
                anchors.fill: parent
                anchors.margins: theme.borderWidth
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                contentWidth: width
                contentHeight: editor.implicitHeight
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                // The notepad gets lower when a question or a note opens
                // under it and when the window does: the line with the
                // cursor stays in view if it was; a view scrolled away from
                // it stays where it is.
                property real heightBefore: 0
                onHeightChanged: {
                    const r = editor.caretRect
                    if (height < heightBefore && r.y + r.height > contentY && r.y < contentY + heightBefore)
                        editor.showCaret()
                    heightBefore = height
                }
                // Three lines of text per mouse wheel notch.
                FastWheel { view: flick; row: editor.cursorRectangle.height > 0 ? editor.cursorRectangle.height : 22 }

                // The results take the right third; the text wraps before it.
                // The column never follows what is in it: when it did, the
                // line being typed rewrapped whenever its result came, went
                // or widened, and the cursor jumped between the text and the
                // results (0.6.3, by click: a fixed column). A result too wide
                // for it is written smaller, an AI note is shortened in the
                // middle (in full on hover).
                readonly property real resultWidth: Math.round(Math.max(theme.fontSize * 5, width / 3))

                TextArea.flickable: TextArea {
                    id: editor
                    objectName: "notepad"
                    wrapMode: TextEdit.Wrap
                    textFormat: TextEdit.PlainText
                    selectByMouse: true
                    persistentSelection: false
                    font.family: theme.fontFamily
                    font.pixelSize: Math.round(theme.fontSize * 1.35)
                    color: theme.foreground
                    selectionColor: theme.selection
                    selectedTextColor: theme.foreground
                    placeholderText: qsTr("Type a calculation, e.g. 5 kg in lb or Rent = 850")
                    placeholderTextColor: theme.muted
                    leftPadding: 10
                    topPadding: 8
                    bottomPadding: 8
                    rightPadding: flick.resultWidth + 12
                    background: null
                    // Where the cursor is drawn. The text field does not report
                    // a new cursor rectangle when the text rewraps (window or
                    // column width changed): the style's cursor stayed behind,
                    // and with the next key jumped to where the cursor really
                    // was (seen in 0.6.2 and 0.6.3). This asks again whenever
                    // anything that rewraps the text changes.
                    readonly property rect caretRect: {
                        cursorRectangle; cursorPosition; text; width; leftPadding; rightPadding
                        font.pixelSize; contentWidth; contentHeight
                        return positionToRectangle(cursorPosition)
                    }
                    cursorDelegate: Item {
                        id: caretBox
                        Rectangle {
                            id: caret
                            objectName: "caret"
                            x: editor.caretRect.x - caretBox.x
                            y: editor.caretRect.y - caretBox.y
                            width: 2
                            height: editor.caretRect.height
                            color: theme.accent
                            visible: editor.activeFocus && !editor.readOnly && editor.selectionStart === editor.selectionEnd
                            Connections {
                                target: editor
                                function onCursorPositionChanged() {
                                    caret.opacity = 1
                                    blink.restart()
                                }
                            }
                            Timer {
                                id: blink
                                running: caret.visible && interval > 0
                                repeat: true
                                interval: Application.styleHints.cursorFlashTime / 2
                                onTriggered: caret.opacity = caret.opacity > 0 ? 0 : 1
                                onRunningChanged: caret.opacity = 1
                            }
                        }
                    }
                    Accessible.name: qsTr("Notepad")
                    // Audit R38: which sheet the notepad shows.
                    Accessible.description: page.sheetSpeech()
                    // Behind help, the navigation pane or a sheet nothing is typed.
                    // (Switching readOnly instead would move the cursor to the end.)
                    // Escape and F1 still reach the window.
                    Keys.onPressed: (event) => {
                        if (page.blocked && event.key !== Qt.Key_Escape && event.key !== Qt.Key_F1)
                            event.accepted = true
                        else if (suggestions.visible && suggestions.handleKey(event))
                            event.accepted = true
                        // 0.15.0: to the question's answers, and the result's menu.
                        else if (event.key === Qt.Key_F6 && event.modifiers === Qt.NoModifier && page.focusQuestion())
                            event.accepted = true
                        else if ((event.key === Qt.Key_Menu || (event.key === Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier)))
                                 && page.openResultMenuByKeyboard())
                            event.accepted = true
                    }

                    // Coming back from another mode the text is set again and
                    // the cursor stands at its start for a moment. That is
                    // not leaving the line being typed: it would go to the
                    // AI and into the history (fixed in 0.6.2).
                    property bool restoring: false
                    Component.onCompleted: {
                        restoring = true
                        text = notepad.text
                        cursorPosition = text.length
                        restoring = false
                        notepad.edit(text, cursorPosition)
                    }
                    // Text and cursor together: the line being typed is
                    // known while the lines are calculated.
                    onTextChanged: {
                        if (restoring)
                            return
                        page.exportNote = ""
                        notepad.edit(text, cursorPosition)
                        page.speechPending = true
                        speechTimer.restart()
                    }
                    onCursorPositionChanged: if (!restoring) notepad.cursorLine = notepad.lineAt(cursorPosition)
                    // Keeps the line with the cursor in view.
                    onCaretRectChanged: showCaret()
                    function showCaret() {
                        const r = caretRect
                        if (r.y < flick.contentY)
                            flick.contentY = Math.max(0, r.y - topPadding)
                        else if (r.y + r.height > flick.contentY + flick.height)
                            flick.contentY = r.y + r.height + bottomPadding - flick.height
                    }
                }

                // The result of every line, beside the line's first row.
                Item {
                    id: results
                    x: flick.width - flick.resultWidth - 8
                    width: flick.resultWidth
                    height: editor.height
                    // Above the text field, whose right padding it lies in:
                    // a right-click on a result is the result's.
                    z: 1

                    // Only the lines in view and some around them get a label
                    // (review F-009 of 03.12.2026: in a sheet of 5,000 lines a
                    // label for every line cost about 30 s per key). linesShown
                    // counts the notepad's changes, so the labels follow them
                    // without the whole sheet being handed over.
                    property int linesShown: 0
                    Connections {
                        target: notepad
                        function onLinesChanged() { results.linesShown++ }
                    }
                    readonly property int spare: 30
                    // The first line shown and the lines from it, worked out
                    // together: as two bindings a jump from the end to the top
                    // asked once for the new first line up to the old last one,
                    // the whole sheet (review calc-2026-12-05-wip F-001).
                    // One value for both ("first:last"), so scrolling within the
                    // same lines changes nothing.
                    // Not worked out again when the text changes, but when
                    // the notepad has the new lines (linesShown): in between
                    // the two do not fit together, and each key asked for
                    // other lines for a moment (0.17.0).
                    readonly property string range: {
                        editor.width; editor.font.pixelSize; results.linesShown
                        const first = Math.max(0, notepad.lineAt(editor.positionAt(0, flick.contentY)) - results.spare)
                        const last = notepad.lineAt(editor.positionAt(flick.width, flick.contentY + flick.height)) + results.spare
                        return first + ":" + Math.max(first, last)
                    }
                    readonly property var shown: {
                        results.linesShown
                        const ends = results.range.split(":")
                        const first = Number(ends[0])
                        return {first: first, lines: notepad.linesFrom(first, Number(ends[1]) - first + 1)}
                    }

                    // What a label shows whose line has just gone.
                    readonly property var noLine: ({state: "empty", result: ""})
                    Repeater {
                        id: resultRepeater
                        // Only how many: the labels stay while the notepad is
                        // typed in, and each takes its line's new result
                        // (0.17.0; with the lines themselves as the model,
                        // every key made all the labels in view anew).
                        model: results.shown.lines.length

                        Label {
                            id: resultLabel
                            required property int index
                            readonly property var modelData: results.shown.lines[index] || results.noLine
                            // The line of the sheet this label is for.
                            readonly property int line: results.shown.first + index
                            objectName: "result_" + line
                            readonly property string lineState: modelData.state
                            readonly property bool current: line === notepad.cursorLine
                            width: results.width
                            y: {
                                // Depends on everything that moves or rewraps the lines; the
                                // notepad may lag the text by one change.
                                editor.text; editor.width; editor.rightPadding; editor.font.pixelSize
                                editor.contentHeight; results.linesShown
                                return editor.positionToRectangle(Math.min(notepad.lineStart(line), editor.length)).y
                            }
                            height: Math.round(editor.font.pixelSize * 1.4)
                            // A currency result carries the date of its rates, pale.
                            // Rates that are not as new as they could be say so
                            // in place of the date ("offline", "outdated"); the
                            // date is then in the reading under the notepad.
                            readonly property string ratesShort: modelData.ratesShort || ""
                            readonly property string ratesState: modelData.ratesState || ""
                            textFormat: Text.StyledText
                            text: {
                                if (lineState === "ok" || lineState === "partial") {
                                    const value = String(modelData.result).replace(/&/g, "&amp;").replace(/</g, "&lt;")
                                    if (ratesState !== "")
                                        return value + "<font color=\"" + theme.error + "\"> · " + ratesState + "</font>"
                                    return ratesShort === "" ? value
                                         : value + "<font color=\"" + theme.muted + "\"> · " + ratesShort + "</font>"
                                }
                                return lineState === "question" ? "?"
                                     : lineState === "asking" ? "…"
                                     : lineState === "error" ? (current ? "" : "⚠")
                                     : ""
                            }
                            color: lineState === "error" ? theme.error
                                   : lineState === "question" || lineState === "asking" ? theme.accent
                                   // Audit R49: pale in the theme's readable grey
                                   // (4.5 : 1, Theme::readable), not the text at 45 %.
                                   : lineState === "partial" ? theme.muted
                                   : theme.foreground
                            font.family: theme.fontFamily
                            font.pixelSize: editor.font.pixelSize
                            font.weight: lineState === "ok" ? Font.DemiBold : Font.Normal
                            horizontalAlignment: Text.AlignRight
                            verticalAlignment: Text.AlignTop
                            fontSizeMode: Text.HorizontalFit
                            minimumPixelSize: 6
                            elide: Text.ElideNone
                            Accessible.name: page.lineSpeech(line, modelData)

                            // The other ways to show this result: a right-click,
                            // or however else the desktop asks for a context menu.
                            ContextMenu.onRequested: (position) => page.openResultMenu(resultLabel.line, resultLabel,
                                                                                         position.x, position.y)

                            // What the AI made of the line, left of the result and
                            // smaller: the line calc understood ("AI 240 * 19% =") or,
                            // without a number, why ("AI: no calculation"). Seen without
                            // putting the cursor in the line.
                            readonly property string aiText: modelData.ai === true && modelData.aiLine
                                                             ? String(modelData.aiLine) + " ="
                                                             : (modelData.aiNote || "")
                            // Only a line with such a note has the label and its
                            // tooltip.
                            Loader {
                                id: aiLoader
                                active: resultLabel.aiText !== ""
                                anchors.right: parent.right
                                anchors.rightMargin: resultLabel.text === "" ? 0 : resultLabel.paintedWidth + 8
                                // On the result's baseline.
                                y: item ? resultLabel.baselineOffset - item.baselineOffset : 0
                                sourceComponent: Label {
                                    id: aiLabel
                                    objectName: "aiNote_" + resultLabel.line
                                    width: Math.min(implicitWidth, Math.max(0, resultLabel.width - aiLoader.anchors.rightMargin))
                                    textFormat: Text.StyledText
                                    text: {
                                        const t = resultLabel.aiText.replace(/&/g, "&amp;").replace(/</g, "&lt;")
                                        return resultLabel.modelData.ai === true
                                               ? "<font color=\"" + theme.accent + "\"><b>AI</b></font> " + t : t
                                    }
                                    color: resultLabel.lineState === "asking" ? theme.accent : theme.muted
                                    font.family: theme.fontFamily
                                    font.pixelSize: Math.round(editor.font.pixelSize * 0.72)
                                    horizontalAlignment: Text.AlignRight
                                    elide: Text.ElideMiddle
                                    // Shortened: the whole note on hover.
                                    HoverHandler { id: aiHover }
                                    // Audit R01: the note may hold a server's words:
                                    // shown as text, not through the style's tooltip,
                                    // which would take markup in it.
                                    ToolTip {
                                        id: aiTip
                                        visible: aiHover.hovered && aiLabel.truncated
                                        text: resultLabel.modelData.ai === true ? "AI " + resultLabel.aiText : resultLabel.aiText
                                        contentItem: Label {
                                            text: aiTip.text
                                            textFormat: Text.PlainText
                                            font: aiTip.font
                                            wrapMode: Text.Wrap
                                            color: aiTip.Material.foreground
                                        }
                                    }
                                    Accessible.name: resultLabel.modelData.ai === true
                                                     ? qsTr("AI read line %1 as %2").arg(resultLabel.line + 1).arg(resultLabel.modelData.aiLine)
                                                     : resultLabel.aiText
                                }
                            }
                        }
                    }
                }

                // Clicks on the empty part below the text put the cursor at the end.
                MouseArea {
                    y: editor.implicitHeight
                    width: flick.width
                    height: Math.max(0, flick.height - editor.implicitHeight)
                    onClicked: {
                        editor.cursorPosition = editor.length
                        editor.forceActiveFocus()
                    }
                }
            }
        }

        // An answer kept with "Always" or "Forget" could not be written
        // (review F-011): said here, where it was clicked.
        Label {
            objectName: "notepadNotSaved"
            Layout.fillWidth: true
            Layout.leftMargin: 6
            Layout.rightMargin: 6
            visible: !notepad.settingsSaved
            wrapMode: Text.WordWrap
            color: theme.error
            text: qsTr("The settings could not be saved: after a restart your choices may be as they were before.")
        }

        // "Copied with results", "Saved as …", or why saving failed.
        Label {
            objectName: "exportNote"
            Layout.fillWidth: true
            Layout.leftMargin: 6
            Layout.rightMargin: 6
            visible: page.exportNote !== ""
            wrapMode: Text.WordWrap
            color: page.exportFailed ? theme.error : theme.muted
            font.pixelSize: Math.round(theme.fontSize * 1.0)
            text: page.exportNote
            // Audit R02: a file name is shown as it is, never as markup.
            textFormat: Text.PlainText
            Accessible.name: text
        }

        // How the line with the cursor was read, or what calc asks about it.
        // Nothing in it lies over anything else, down to 320 px: buttons
        // that do not fit beside each other wrap onto another row, and the
        // bar grows for them (the notepad above gives up the room).
        Item {
            id: infoBar
            objectName: "infoBar"
            Layout.fillWidth: true
            Layout.preferredHeight: question ? Math.ceil(questionColumn.implicitHeight) + 4
                                  : stacked ? lineHeight + Math.ceil(actions.implicitHeight) + 4
                                  : lineHeight
            readonly property real lineHeight: Math.round(theme.fontSize * 2.2)
            readonly property var line: notepad.current
            readonly property bool question: line.state === "question"
            readonly property var ask: question ? line.questions[0] : null
            readonly property var remembered: question ? [] : (line.remembered || [])
            // A remembered answer's button names the answer, which is too
            // long to share the line with the reading: the buttons go under it.
            // "AI ✓" alone is short and stays beside the reading.
            readonly property bool stacked: remembered.length > 0

            Label {
                id: readAs
                objectName: "readAs"
                visible: !infoBar.question
                anchors.left: parent.left
                anchors.right: actions.visible && !infoBar.stacked ? actions.left : parent.right
                anchors.leftMargin: 8
                anchors.rightMargin: 8
                height: infoBar.lineHeight
                verticalAlignment: Text.AlignVCenter
                // Audit R01: messages may hold the AI's answer or a server's
                // words; they are text, never markup (no image is fetched).
                textFormat: Text.PlainText
                text: {
                    const l = infoBar.line
                    if (l.state === "error")
                        return l.aiHint ? qsTr("%1 · leave the line to ask the AI").arg(l.message) : l.message
                    if (l.state === "asking")
                        return qsTr("asking the AI…")
                    if ((l.state === "ok" || l.state === "partial") && l.readAs)
                        return (l.ai ? qsTr("AI read as: %1") : qsTr("read as: %1")).arg(l.readAs)
                               + (l.rates ? " · " + l.rates : "")
                               + (l.ratesState ? " · " + l.ratesState : "")
                    return ""
                }
                color: infoBar.line.state === "error" ? theme.error
                       : infoBar.line.ai || infoBar.line.state === "asking" ? theme.accent : theme.muted
                font.weight: infoBar.line.ai ? Font.DemiBold : Font.Normal
                font.pixelSize: Math.round(theme.fontSize * 1.0)
                // In the middle, so the date of the rates at the end stays whole.
                elide: Text.ElideMiddle
                Accessible.name: text
            }

            // "AI ✓" and the remembered answers, side by side from the right,
            // so each takes its own clicks (0.6.4 drew a forget button over
            // "AI ✓", and a click meant for it forgot the answer instead).
            Flow {
                id: actions
                objectName: "infoActions"
                visible: !infoBar.question && (infoBar.stacked || infoBar.line.ai === true || infoBar.line.aiAgain === true)
                anchors.right: parent.right
                anchors.rightMargin: 4
                y: infoBar.stacked ? infoBar.lineHeight : Math.round((infoBar.lineHeight - useAiLine.height) / 2)
                width: infoBar.stacked ? parent.width - 12 : infoBar.line.aiAgain === true ? askAgain.width : useAiLine.width
                spacing: 4
                layoutDirection: Qt.RightToLeft

                // A line the AI read: one click puts calc's own line in its place.
                CalcKey {
                    id: useAiLine
                    objectName: "useAiLine"
                    visible: infoBar.line.ai === true
                    command: "useAiLine"
                    kind: "flat"
                    text: "AI ✓"
                    textScale: 0.85
                    width: implicitContentWidth + 16
                    height: Math.round(theme.fontSize * 1.8)
                    Accessible.name: qsTr("Replace the line with the AI's reading")
                    // The AI's words, as text (as in the tooltip of its note).
                    ToolTip {
                        id: useAiTip
                        visible: useAiLine.hovered
                        text: qsTr("Replace the line with %1").arg(infoBar.line.aiLine || "")
                        contentItem: Label {
                            objectName: "useAiLineTip"
                            text: useAiTip.text
                            textFormat: Text.PlainText
                            font: useAiTip.font
                            wrapMode: Text.Wrap
                            color: useAiTip.Material.foreground
                        }
                    }
                    // Audit R41: reached with F6 like the answers.
                    tabStop: true
                    readonly property bool questionKey: true
                    function handleKey(event) { return page.questionKey(useAiLine, event) }
                    onClicked: {
                        const r = notepad.aiReplacement(notepad.cursorLine)
                        editor.forceActiveFocus()
                        if (r.start !== undefined)
                            page.replaceText(r.start, r.end, r.text, r.cursor)
                    }
                }

                // A line whose answer was rejected (or that got none): one
                // click sends the sentence once more. Never without it.
                CalcKey {
                    id: askAgain
                    objectName: "askAgain"
                    visible: infoBar.line.aiAgain === true
                    command: "askAgain"
                    kind: "flat"
                    text: qsTr("ask again")
                    textScale: 0.85
                    width: implicitContentWidth + 16
                    height: Math.round(theme.fontSize * 1.8)
                    Accessible.name: qsTr("Ask the AI again about the line")
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Send the sentence to the AI once more, its numbers masked")
                    tabStop: true
                    readonly property bool questionKey: true
                    function handleKey(event) { return page.questionKey(askAgain, event) }
                    onClicked: {
                        editor.forceActiveFocus()
                        notepad.askAgain(notepad.cursorLine)
                    }
                }

                // An answer that decided this line, and a way to take it
                // back: an "always" one for every line, one given for this
                // line (0.11.4) for this line. The question comes back.
                Repeater {
                    id: rememberedRepeater
                    model: infoBar.remembered
                    CalcKey {
                        id: rememberedKey
                        required property var modelData
                        tabStop: true
                        readonly property bool questionKey: true
                        function handleKey(event) { return page.questionKey(rememberedKey, event) }
                        command: (modelData.once ? "unanswer_" : "forget_") + modelData.key
                        kind: "flat"
                        text: modelData.label + "  ✕"
                        textScale: 0.85
                        width: Math.min(implicitContentWidth + 16, actions.width)
                        height: Math.round(theme.fontSize * 1.8)
                        Accessible.name: (modelData.once ? qsTr("Ask again: %1") : qsTr("Forget: %1")).arg(modelData.label)
                        onClicked: {
                            // The click removes this button: the keyboard goes back first.
                            editor.forceActiveFocus()
                            if (modelData.once)
                                notepad.unanswer(notepad.cursorLine, modelData.key)
                            else
                                notepad.forget(modelData.key)
                        }
                    }
                }
            }

            Column {
                id: questionColumn
                visible: infoBar.question
                x: 8
                y: 2
                width: parent.width - 12
                spacing: 2

                Row {
                    spacing: 8
                    height: Math.round(theme.fontSize * 2)
                    Label {
                        anchors.verticalCenter: parent.verticalCenter
                        text: infoBar.ask ? qsTr("What does %1 mean?").arg(infoBar.ask.subject) : ""
                        // The subject is part of the line as typed (R01).
                        textFormat: Text.PlainText
                        color: theme.foreground
                        font.pixelSize: Math.round(theme.fontSize * 1.0)
                    }
                    CheckBox {
                        id: always
                        // A tick belongs to the question it was given for.
                        Connections {
                            target: infoBar
                            function onAskChanged() { always.checked = false }
                        }
                        objectName: "answerAlways"
                        // 0.15.0: reached with F6 and the arrows (page.questionKey).
                        readonly property bool questionKey: true
                        Keys.onPressed: (event) => {
                            if (page.questionKey(always, event)) {
                                event.accepted = true
                            } else if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && !event.isAutoRepeat) {
                                always.toggle()
                                event.accepted = true
                            }
                        }
                        anchors.verticalCenter: parent.verticalCenter
                        // Within its row, so it never reaches over the answers.
                        height: parent.height
                        text: qsTr("always")
                        focusPolicy: Qt.NoFocus
                        padding: 0
                        font.pixelSize: Math.round(theme.fontSize * 1.0)
                        Accessible.name: qsTr("Remember the answer for all lines")
                    }
                }
                // The answers, wrapping onto a second row when they do not
                // fit beside each other (the three readings of "Pfund" at the
                // default width).
                Flow {
                    id: answers
                    width: parent.width
                    spacing: 6
                    Repeater {
                        id: answerRepeater
                        model: infoBar.ask ? infoBar.ask.options : []
                        CalcKey {
                            id: answerKey
                            required property var modelData
                            required property int index
                            // 0.15.0: reached with F6 and the arrows; Enter or
                            // Space answers.
                            tabStop: true
                            readonly property bool questionKey: true
                            function handleKey(event) { return page.questionKey(answerKey, event) }
                            Accessible.description: infoBar.ask ? qsTr("What does %1 mean?").arg(infoBar.ask.subject) : ""
                            command: "answer_" + modelData
                            kind: "op"
                            text: infoBar.ask.labels[index]
                            textScale: 0.95
                            width: Math.min(answers.width, implicitContentWidth + 20)
                            height: Math.round(theme.fontSize * 2.1)
                            onClicked: {
                                // The answer removes this button; nothing may follow it.
                                const remember = always.checked
                                const key = infoBar.ask.key
                                const option = modelData
                                always.checked = false
                                editor.forceActiveFocus()
                                // The line's result is said once it is there.
                                page.speechPending = true
                                notepad.answer(notepad.cursorLine, key, option, remember)
                            }
                        }
                    }
                }
            }
        }

        MemoryRow {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.round(theme.fontSize * 2.6)
            engine: calc
            showListKey: page.showMemoryListKey
            notepadMode: true
            onOpenList: page.openMemoryList()
        }

        KeyPad {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: page.height * 0.45
            columns: 4
            onActivated: (command) => page.applyKey(command)
            keys: [
                {c: "%", t: "%", n: qsTr("Percent")},
                {c: "CE", t: "CE", n: qsTr("Clear line")},
                {c: "C", t: "C", n: qsTr("Clear notepad")},
                {c: "back", t: "⌫", n: qsTr("Backspace")},
                {c: "inverse", t: "1/x", n: qsTr("Reciprocal")},
                {c: "square", t: "x²", n: qsTr("Square")},
                {c: "sqrt", t: "√x", n: qsTr("Square root")},
                {c: "/", t: "÷", n: qsTr("Divide by")},
                {c: "7", t: "7", n: qsTr("Seven"), k: "digit"},
                {c: "8", t: "8", n: qsTr("Eight"), k: "digit"},
                {c: "9", t: "9", n: qsTr("Nine"), k: "digit"},
                {c: "*", t: "×", n: qsTr("Multiply by")},
                {c: "4", t: "4", n: qsTr("Four"), k: "digit"},
                {c: "5", t: "5", n: qsTr("Five"), k: "digit"},
                {c: "6", t: "6", n: qsTr("Six"), k: "digit"},
                {c: "-", t: "−", n: qsTr("Minus")},
                {c: "1", t: "1", n: qsTr("One"), k: "digit"},
                {c: "2", t: "2", n: qsTr("Two"), k: "digit"},
                {c: "3", t: "3", n: qsTr("Three"), k: "digit"},
                {c: "+", t: "+", n: qsTr("Plus")},
                {c: "negate", t: "±", n: qsTr("Positive negative"), k: "digit"},
                {c: "0", t: "0", n: qsTr("Zero"), k: "digit"},
                {c: ".", t: ".", n: qsTr("Decimal separator"), k: "digit"},
                {c: "=", t: "=", n: qsTr("Equals, new line"), k: "accent"}
            ]
        }
    }

    // Suggestions for the word being typed, under the cursor (G157): the
    // sheet's names, units and currencies, functions and calc's own words
    // (Notepad::completions). Not a Popup: it never takes the keyboard and
    // is none of the window's overlays. While it is shown the notepad's keys
    // steer it: Tab and Enter take the marked entry (the first before an
    // arrow), the arrows choose, Esc closes only the list. It never changes the text
    // by itself and closes when the cursor leaves the word, the notepad
    // loses the keyboard (a menu opens) or the page is covered.
    Rectangle {
        id: suggestions
        objectName: "suggestions"
        visible: false
        z: 10
        property var items: []
        property int start: -1
        // Chosen with the arrows; -1: none yet, Tab takes the first.
        property int marked: -1
        // The text changed since the list was last looked up.
        property bool typed: false

        function close() {
            visible = false
            items = []
            start = -1
            marked = -1
        }

        // Called after a change, once the notepad has the new text.
        function refresh() {
            const wasTyped = typed
            typed = false
            if (page.blocked || !editor.activeFocus || editor.selectionStart !== editor.selectionEnd
                    || notepad.text !== editor.text) {
                close()
                return
            }
            if (!wasTyped && !visible)
                return
            const found = notepad.completions(editor.cursorPosition)
            // Moving the cursor never opens the list, and leaving the word closes it.
            if (!found.items || found.items.length === 0 || (!wasTyped && found.start !== start)) {
                close()
                return
            }
            marked = -1
            start = found.start
            items = found.items
            visible = true
        }

        function take(index) {
            const item = items[index]
            const from = start
            const to = editor.cursorPosition
            close()
            page.replaceText(from, to, item.text, from + item.text.length)
            // Taken: the word is complete, the list stays closed.
            typed = false
        }

        // The notepad's keys while the list is shown; true when the key was
        // the list's. Any other key types as always.
        function handleKey(event) {
            if (event.modifiers & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier | Qt.ShiftModifier))
                return false
            switch (event.key) {
            case Qt.Key_Tab:
                take(marked >= 0 ? marked : 0)
                return true
            case Qt.Key_Down:
                // The first entry is shown as marked before any arrow, so
                // the first arrow down goes on to the second.
                marked = marked < 0 ? Math.min(1, items.length - 1) : (marked + 1) % items.length
                return true
            case Qt.Key_Up:
                marked = marked <= 0 ? items.length - 1 : marked - 1
                return true
            case Qt.Key_Return:
            case Qt.Key_Enter:
                // As Tab: the marked entry, the first before an arrow.
                take(marked >= 0 ? marked : 0)
                return true
            case Qt.Key_Escape:
                close()
                return true
            }
            return false
        }

        Connections {
            target: editor
            function onTextChanged() {
                if (editor.restoring)
                    return
                suggestions.typed = true
                Qt.callLater(suggestions.refresh)
            }
            function onCursorPositionChanged() {
                if (suggestions.visible)
                    Qt.callLater(suggestions.refresh)
            }
            function onSelectionStartChanged() {
                if (suggestions.visible)
                    Qt.callLater(suggestions.refresh)
            }
            function onActiveFocusChanged() {
                if (!editor.activeFocus)
                    suggestions.close()
            }
        }
        Connections {
            target: page
            function onBlockedChanged() {
                if (page.blocked)
                    suggestions.close()
            }
        }

        // The cursor in the page's coordinates.
        readonly property rect caret: {
            editor.caretRect; flick.contentY; flick.contentX; flick.height; sheet.y; page.width; page.height
            const r = editor.caretRect
            const p = editor.mapToItem(page, r.x, r.y)
            return Qt.rect(p.x, p.y, r.width, r.height)
        }
        readonly property real rowHeight: Math.round(theme.fontSize * 2)
        width: Math.min(page.width - 8, Math.round(theme.fontSize * 18))
        height: items.length * rowHeight + 2 * border.width + 4
        // Under the cursor; above it when there is no room below; always
        // inside the page.
        x: Math.max(4, Math.min(caret.x - 8, page.width - width - 4))
        y: caret.y + caret.height + 2 + height <= page.height - 4 ? caret.y + caret.height + 2
                                                                   : Math.max(4, caret.y - height - 2)
        color: theme.surface
        radius: Math.min(6, theme.radius)
        border.width: Math.max(1, theme.borderWidth)
        border.color: Qt.rgba(theme.borderColor.r, theme.borderColor.g, theme.borderColor.b, theme.hoverBorderAlpha)
        Accessible.role: Accessible.List
        Accessible.name: qsTr("Suggestions: Tab takes one")

        Column {
            x: suggestions.border.width
            y: suggestions.border.width + 2
            width: suggestions.width - 2 * suggestions.border.width

            Repeater {
                model: suggestions.items

                Rectangle {
                    id: entry
                    required property var modelData
                    required property int index
                    objectName: "suggestion_" + index
                    readonly property string text: modelData.text
                    readonly property string kind: modelData.kind
                    readonly property bool marked: index === Math.max(0, suggestions.marked)
                    readonly property string kindName: kind === "name" ? qsTr("name")
                                                     : kind === "unit" ? qsTr("unit")
                                                     : kind === "function" ? qsTr("function")
                                                     : kind === "form" ? qsTr("show as")
                                                     : qsTr("calc")
                    width: parent.width
                    height: suggestions.rowHeight
                    color: marked ? theme.selection : "transparent"

                    Label {
                        anchors.left: parent.left
                        anchors.right: kindLabel.left
                        anchors.leftMargin: 8
                        anchors.rightMargin: 6
                        anchors.verticalCenter: parent.verticalCenter
                        text: entry.text
                        color: theme.foreground
                        font.family: theme.fontFamily
                        font.pixelSize: Math.round(theme.fontSize * 1.15)
                        font.weight: entry.marked ? Font.DemiBold : Font.Normal
                        elide: Text.ElideRight
                    }
                    Label {
                        id: kindLabel
                        anchors.right: parent.right
                        anchors.rightMargin: 8
                        anchors.verticalCenter: parent.verticalCenter
                        text: entry.kindName
                        // Audit R50: the grey reaches 4.5 : 1 only on the window's
                        // and the list's ground, not on the selection's.
                        color: entry.marked ? theme.foreground : theme.muted
                        font.pixelSize: Math.round(theme.fontSize * 0.85)
                    }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: suggestions.take(entry.index)
                    }
                    Accessible.role: Accessible.ListItem
                    Accessible.name: qsTr("%1, %2").arg(entry.text).arg(entry.kindName)
                    Accessible.selected: entry.marked
                }
            }
        }
    }
}
