import QtCore
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Dialogs

// 0.12.0: the tabs of a mode other than Standard, as the notepad has them
// (G210 to G213): a tab per sheet, "+", and the "⋯" menu with "Copy with
// results", "Save as …", "Save all sheets as …", rename, close and reopen.
// A sheet is a list of finished calculations (a SheetList). The converter's
// list has no tabs: the bar names it instead. Date, Finance and the
// converter have no "=", so the bar has "Add to list" for them.
//
// The keyboard is the window's: when a popup of the bar closes, the window
// gives it back to where typing goes (Main.qml's restoreKeyFocus).
Item {
    id: bar
    objectName: "sheetBar"

    // The SheetList shown, and the mode it belongs to.
    property var list: null
    property string mode: ""
    // "Add to list" (Date, Finance, converter).
    property bool keepKey: false
    // Finance: "Include plans" in the menu.
    property bool plansItem: false

    // What became of the last "Copy with results" or "Save as …"; the
    // list under the bar shows it until something changes.
    property string exportNote: ""
    property bool exportFailed: false

    // Audit R36: "Go to the calculations" in the menu; the list under the
    // bar (SheetTape) takes the keyboard once the menu has closed.
    signal entriesRequested()
    property bool entriesWanted: false

    implicitHeight: Math.round(theme.fontSize * 2.2)

    readonly property bool tabs: list !== null && list.tabs
    readonly property bool sheetDialogOpen: sheetRename.visible || sheetCloseConfirm.visible || replaceConfirm.visible

    function closePopups() {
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
        if (sheetMenu.visible) {
            sheetMenu.close()
            return true
        }
        return false
    }

    function copyToClipboard(text) {
        if (ApplicationWindow.window)
            ApplicationWindow.window.copyToClipboard(text)
    }

    function keep() {
        if (ApplicationWindow.window)
            ApplicationWindow.window.keepCalculation()
    }

    // F10 (0.12.1, F-015): the "⋯" menu without a mouse.
    function openMenu() {
        sheetMenu.popup(sheetMenuKey, 0, sheetMenuKey.height)
        // 0.15.0: opened by keyboard, on its first entry, so the keyboard
        // (and a screen reader) is on an entry with a name.
        sheetMenu.currentIndex = 0
    }

    // "Save all sheets as …" only when a sheet has calculations (F-013).
    function anyCalculations() {
        for (let i = 0; i < list.sheets.length; ++i)
            if (!list.sheetIsEmpty(i))
                return true
        return false
    }

    function copyWithResults() {
        copyToClipboard(list.exportText("text"))
        exportFailed = false
        exportNote = qsTr("Copied with results")
        say(exportNote)
    }

    // 0.15.0's polite announcement of the window (Main.qml). Audit R37:
    // what became of copying or saving is said, not only shown; R38: so is
    // the sheet switched to.
    function say(text) {
        const win = ApplicationWindow.window
        if (win && typeof win.announce === "function")
            win.announce(text)
    }
    function sayCurrentSheet() {
        if (tabs)
            say(qsTr("Sheet %1 of %2: %3").arg(list.currentSheet + 1).arg(list.sheets.length)
                                          .arg(list.sheets[list.currentSheet] || ""))
    }

    // The tab keys of the window (Ctrl+T, Ctrl+W, Ctrl+Shift+T,
    // Ctrl+PgUp/PgDn) come here, as they go to the notepad in Standard.
    function addSheet() {
        if (tabs && list.addSheet() >= 0)
            sayCurrentSheet()
    }
    function switchSheet(index) {
        if (tabs && list.switchSheet(index))
            sayCurrentSheet()
    }
    // step 1: the next sheet, -1: the one before; round at the ends.
    function stepSheet(step) {
        const count = tabs ? list.sheets.length : 0
        if (count > 1 && list.switchSheet((list.currentSheet + step + count) % count))
            sayCurrentSheet()
    }
    function reopenSheet() {
        if (tabs && list.reopenSheet() >= 0)
            sayCurrentSheet()
    }
    function renameSheet(index) {
        if (!tabs || index < 0 || index >= list.sheets.length)
            return
        sheetMenu.close()
        sheetRename.index = index
        sheetRename.open()
    }
    // A sheet with calculations in it is closed only after asking; the last
    // one stays.
    function closeSheet(index) {
        if (!tabs || list.sheets.length <= 1 || index < 0 || index >= list.sheets.length)
            return
        sheetMenu.close()
        if (list.sheetIsEmpty(index)) {
            if (list.closeSheet(index))
                sayCurrentSheet()
            return
        }
        sheetCloseConfirm.index = index
        sheetCloseConfirm.open()
    }
    function closeCurrentSheet() {
        if (tabs)
            closeSheet(list.currentSheet)
    }

    // The ending the chosen kind of file has, for a name typed without one
    // (as in the notepad: only an ending calc writes counts as one).
    readonly property var exportSuffixes: ["txt", "md", "csv"]
    function exportTarget(file, filterIndex) {
        const text = file.toString()
        const name = text.substring(text.lastIndexOf("/") + 1)
        if (saveDialog.allSheets)
            return /\.(md|markdown)$/i.test(name) ? file : Qt.url(text + ".md")
        if (/\.(txt|md|markdown|csv)$/i.test(name))
            return file
        return Qt.url(text + "." + exportSuffixes[Math.max(0, Math.min(2, filterIndex))])
    }
    function saveWithResults(file, filterIndex) {
        const target = exportTarget(file, filterIndex)
        if (list.fileExists(target)) {
            replaceConfirm.target = target
            replaceConfirm.open()
            return
        }
        saveExportTo(target)
    }
    function saveExportTo(target) {
        const error = saveDialog.allSheets ? list.saveAllExport(target) : list.saveExport(target)
        exportFailed = error !== ""
        const text = target.toString()
        exportNote = exportFailed ? error : qsTr("Saved as %1").arg(decodeURIComponent(text.substring(text.lastIndexOf("/") + 1)))
        say(exportNote)
    }
    // The name "Save as …" suggests: the sheet's title (or the list's
    // name), without the characters a file name cannot have.
    function exportFileName() {
        const title = tabs ? String(list.sheets[list.currentSheet] || "") : qsTr("Conversions")
        const name = title.replace(/[\/\\:*?"<>|\u0000-\u001f]/g, "-").replace(/^[.\s]+/, "").trim()
        return name === "" ? qsTr("Calculations") : name
    }
    function openSaveDialog(allSheets) {
        saveDialog.allSheets = allSheets === true
        const name = saveDialog.allSheets ? bar.allSheetsName() : bar.exportFileName()
        saveDialog.selectedFile = saveDialog.currentFolder.toString() + "/" + encodeURIComponent(name)
        saveDialog.open()
    }
    function allSheetsName() {
        switch (bar.mode) {
        case "simple": return qsTr("Simple")
        case "scientific": return qsTr("Scientific")
        case "programmer": return qsTr("Programmer")
        case "date": return qsTr("Date calculation")
        case "finance": return qsTr("Finance")
        default: return qsTr("Calculations")
        }
    }

    Connections {
        target: bar.list
        function onEntriesChanged() { bar.exportNote = "" }
        function onSheetsChanged() {
            bar.exportNote = ""
            Qt.callLater(sheetTabs.showCurrent)
        }
    }

    // The sheets as tabs, from the left, then "+". Tabs that do not fit
    // scroll sideways inside the strip; "+", "Add to list" and "⋯" stay.
    Flickable {
        id: sheetTabs
        objectName: "sheetTabs"
        visible: bar.tabs
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        width: Math.max(0, Math.min(tabRow.width, parent.width - sheetAddKey.width - keepKey.width
                                    - sheetMenuKey.width - 12))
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
            if (!bar.tabs)
                return
            const tab = tabRepeater.itemAt(bar.list.currentSheet)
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
                model: bar.tabs ? bar.list.sheets : []

                CalcKey {
                    id: sheetTab
                    required property string modelData
                    required property int index
                    readonly property bool current: index === bar.list.currentSheet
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
                    onClicked: bar.switchSheet(index)
                    onDoubleClicked: bar.renameSheet(index)
                }
            }
        }
    }

    // The converter's list has no tabs: its name stands there instead.
    Label {
        objectName: "sheetListTitle"
        visible: !bar.tabs
        anchors.left: parent.left
        anchors.leftMargin: 8
        anchors.right: keepKey.left
        anchors.rightMargin: 4
        anchors.verticalCenter: parent.verticalCenter
        text: qsTr("Recent conversions")
        color: theme.muted
        font.pixelSize: Math.round(theme.fontSize * 1.0)
        elide: Text.ElideRight
    }

    CalcKey {
        id: sheetAddKey
        command: "sheetadd"
        kind: "flat"
        visible: bar.tabs
        anchors.left: sheetTabs.right
        anchors.leftMargin: 2
        anchors.verticalCenter: parent.verticalCenter
        width: bar.tabs ? Math.round(theme.fontSize * 2.2) : 0
        height: parent.height
        text: "+"
        textScale: 1.3
        enabled: bar.tabs && bar.list.sheets.length < 20
        Accessible.name: qsTr("New sheet")
        ToolTip.visible: hovered
        ToolTip.text: qsTr("New sheet (Ctrl+T)")
        onClicked: bar.addSheet()
    }

    CalcKey {
        id: keepKey
        command: "keep"
        kind: "flat"
        visible: bar.keepKey
        anchors.right: sheetMenuKey.left
        anchors.rightMargin: 2
        anchors.verticalCenter: parent.verticalCenter
        width: bar.keepKey ? Math.ceil(keepLabel.implicitWidth) + 16 : 0
        height: parent.height
        text: qsTr("Add to list")
        Accessible.name: qsTr("Add the calculation shown to the list")
        ToolTip.visible: hovered
        ToolTip.text: qsTr("Add the calculation shown to the list (Ctrl+Enter)")
        contentItem: Label {
            id: keepLabel
            objectName: "keylabel"
            text: keepKey.text
            textFormat: Text.PlainText
            color: theme.foreground
            font.family: theme.fontFamily
            font.pixelSize: Math.round(theme.fontSize * 1.0)
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
        onClicked: bar.keep()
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
        Accessible.name: bar.tabs ? qsTr("Sheet menu") : qsTr("List menu")
        ToolTip.visible: hovered && !sheetMenu.visible
        ToolTip.text: bar.tabs ? qsTr("Copy or save the sheet with its results, rename or close the sheet, reopen a closed one")
                               : qsTr("Copy or save the conversions, or clear the list")
        onClicked: sheetMenu.popup(sheetMenuKey, 0, sheetMenuKey.height)
    }

    Menu {
        id: sheetMenu
        objectName: "sheetMenu"
        padding: 4
        Material.roundedScale: theme.radius
        title: bar.tabs ? qsTr("Sheet menu") : qsTr("List menu")
        contentItem: MenuList { menu: sheetMenu }
        // The menu closes after the popup a choice opened (rename, close)
        // and gives the keyboard back to where it was: the popup takes it
        // again (found by the UI probe in 0.12.0).
        onClosed: {
            // Leaving the field took its selection: a title typed now
            // replaces the old one, as without the menu.
            if (sheetRename.visible) {
                titleField.forceActiveFocus()
                titleField.selectAll()
            } else if (sheetCloseConfirm.visible)
                sheetCloseConfirm.contentItem.forceActiveFocus()
            else if (bar.entriesWanted) {
                bar.entriesWanted = false
                bar.entriesRequested()
            }
        }
        background: Rectangle {
            // Room for the longest entries ("Go to the calculations").
            implicitWidth: Math.round(theme.fontSize * 18)
            color: theme.surface
            radius: Math.min(8, theme.radius)
            border.width: theme.borderWidth
            border.color: Qt.rgba(theme.borderColor.r, theme.borderColor.g, theme.borderColor.b, theme.normalBorderAlpha)
        }
        // An entry that does not apply here is not shown, and not enabled
        // either: the arrows pass over disabled entries only.
        PlainMenuItem {
            objectName: "sheetMenuCopy"
            text: qsTr("Copy with results")
            enabled: bar.list !== null && bar.list.entries.length > 0
            onTriggered: bar.copyWithResults()
        }
        PlainMenuItem {
            objectName: "sheetMenuSave"
            text: qsTr("Save as …")
            enabled: bar.list !== null && bar.list.entries.length > 0
            onTriggered: bar.openSaveDialog()
        }
        PlainMenuItem {
            objectName: "sheetMenuSaveAll"
            text: qsTr("Save all sheets as …")
            visible: bar.tabs
            height: visible ? implicitHeight : 0
            enabled: bar.tabs && bar.list.sheets.length > 1 && (bar.list.entries.length > 0 || bar.anyCalculations())
            onTriggered: bar.openSaveDialog(true)
        }
        MenuItem {
            objectName: "sheetMenuPlans"
            text: qsTr("Include plans")
            visible: bar.plansItem
            enabled: bar.plansItem
            height: visible ? implicitHeight : 0
            checkable: true
            checked: bar.list !== null && bar.list.withPlans
            onTriggered: bar.list.withPlans = checked
        }
        PlainMenuItem {
            objectName: "sheetMenuRename"
            text: qsTr("Rename sheet …")
            visible: bar.tabs
            enabled: bar.tabs
            height: visible ? implicitHeight : 0
            onTriggered: bar.renameSheet(bar.list.currentSheet)
        }
        PlainMenuItem {
            objectName: "sheetMenuClose"
            text: qsTr("Close sheet")
            visible: bar.tabs
            height: visible ? implicitHeight : 0
            enabled: bar.tabs && bar.list.sheets.length > 1
            onTriggered: bar.closeSheet(bar.list.currentSheet)
        }
        PlainMenuItem {
            objectName: "sheetMenuReopen"
            text: qsTr("Reopen closed sheet")
            visible: bar.tabs
            height: visible ? implicitHeight : 0
            enabled: bar.tabs && bar.list.canReopenSheet
            onTriggered: bar.reopenSheet()
        }
        PlainMenuItem {
            objectName: "sheetMenuClear"
            text: qsTr("Clear the list")
            visible: !bar.tabs
            height: visible ? implicitHeight : 0
            enabled: !bar.tabs && bar.list !== null && bar.list.entries.length > 0
            onTriggered: bar.list.clearEntries()
        }
        // Audit R36: the calculations of the list by keyboard (SheetTape).
        // Last, so the entries above keep their places.
        PlainMenuItem {
            objectName: "sheetMenuEntries"
            text: qsTr("Go to the calculations")
            enabled: bar.list !== null && bar.list.entries.length > 0
            onTriggered: bar.entriesWanted = true
        }
    }

    FileDialog {
        id: saveDialog
        objectName: "saveDialog"
        title: qsTr("Save the calculations with their results")
        fileMode: FileDialog.SaveFile
        nameFilters: allSheets ? [qsTr("Markdown, a table per sheet (*.md)")]
                               : [qsTr("Text (*.txt)"), qsTr("Markdown table (*.md)"), qsTr("CSV for spreadsheets (*.csv)")]
        defaultSuffix: allSheets ? "md" : bar.exportSuffixes[Math.max(0, selectedNameFilter.index)]
        currentFolder: StandardPaths.writableLocation(StandardPaths.DocumentsLocation)
        property bool allSheets: false
        onAccepted: bar.saveWithResults(selectedFile, allSheets ? 1 : selectedNameFilter.index)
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
            titleField.text = bar.list.sheets[index] || ""
            titleField.selectAll()
            titleField.forceActiveFocus()
        }
        function accept() {
            bar.list.renameSheet(index, titleField.text)
            close()
        }

        background: Rectangle {
            objectName: "sheetRenameBox"
            color: theme.surface
            radius: Math.min(8, theme.radius)
            border.width: theme.borderWidth
            border.color: Qt.rgba(theme.borderColor.r, theme.borderColor.g, theme.borderColor.b, theme.normalBorderAlpha)
        }

        contentItem: Column {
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
                width: parent.width
                maximumLength: 40
                selectByMouse: true
                onAccepted: sheetRename.accept()
            }
            Row {
                anchors.right: parent.right
                spacing: 8
                CalcKey {
                    command: "sheetRenameCancel"
                    kind: "flat"
                    text: qsTr("Cancel")
                    textScale: 1.0
                    width: implicitContentWidth + 24
                    height: Math.round(theme.fontSize * 2.2)
                    onClicked: sheetRename.close()
                }
                CalcKey {
                    command: "sheetRenameOk"
                    text: qsTr("Rename")
                    textScale: 1.0
                    // An empty title keeps the old one.
                    enabled: titleField.text.trim().length > 0
                    width: implicitContentWidth + 24
                    height: Math.round(theme.fontSize * 2.2)
                    onClicked: sheetRename.accept()
                }
            }
        }
    }

    // Asks before "Save as …" replaces a file that is there already.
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
            bar.saveExportTo(target)
        }

        contentItem: Column {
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
                width: parent.width
                textFormat: Text.PlainText
                wrapMode: Text.WordWrap
                color: theme.foreground
                text: qsTr("“%1” is there already. Replace it?").arg(replaceConfirm.fileName)
            }
            Row {
                anchors.right: parent.right
                spacing: 8
                CalcKey {
                    command: "replaceKeep"
                    kind: "flat"
                    text: qsTr("Keep it")
                    textScale: 1.0
                    width: implicitContentWidth + 24
                    height: Math.round(theme.fontSize * 2.2)
                    onClicked: replaceConfirm.close()
                }
                CalcKey {
                    command: "replaceYes"
                    text: qsTr("Replace")
                    textScale: 1.0
                    width: implicitContentWidth + 24
                    height: Math.round(theme.fontSize * 2.2)
                    onClicked: replaceConfirm.replace()
                }
            }
        }
    }

    // Asks before a sheet with calculations in it is closed.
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
            if (bar.list.closeSheet(index))
                bar.sayCurrentSheet()
        }

        contentItem: Column {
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
                width: parent.width
                // A title is text, never formatting.
                textFormat: Text.PlainText
                wrapMode: Text.WordWrap
                color: theme.foreground
                text: qsTr("Close “%1”? Ctrl+Shift+T brings it back while calc is open.")
                      .arg(bar.list ? (bar.list.sheets[sheetCloseConfirm.index] || "") : "")
            }
            Row {
                anchors.right: parent.right
                spacing: 8
                CalcKey {
                    command: "sheetCloseKeep"
                    kind: "flat"
                    text: qsTr("Keep it")
                    textScale: 1.0
                    width: implicitContentWidth + 24
                    height: Math.round(theme.fontSize * 2.2)
                    onClicked: sheetCloseConfirm.close()
                }
                CalcKey {
                    command: "sheetCloseYes"
                    text: qsTr("Close sheet")
                    textScale: 1.0
                    width: implicitContentWidth + 24
                    height: Math.round(theme.fontSize * 2.2)
                    onClicked: sheetCloseConfirm.closeIt()
                }
            }
        }
    }
}
