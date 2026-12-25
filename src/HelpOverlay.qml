import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// Every keyboard shortcut, opened with F1 or ?.
Popup {
    id: help
    objectName: "help"

    parent: Overlay.overlay
    modal: true
    dim: true
    // 0.15.0: it takes the keyboard while open, so a screen reader hears it
    // open (PopupKeys); the keys go on to the window, as before.
    focus: true
    padding: 12
    closePolicy: Popup.CloseOnPressOutside | Popup.CloseOnEscape
    width: Math.min(parent ? parent.width - 16 : 400, theme.fontSize * 40)
    height: Math.min(parent ? parent.height - 16 : 600, theme.fontSize * 52)
    x: parent ? (parent.width - width) / 2 : 0
    y: parent ? (parent.height - height) / 2 : 0
    Material.roundedScale: theme.radius
    // The list (some 250 texts) is made when the help is first opened, not
    // at every start of calc (0.17.0); from then on it stays.
    property bool built: false
    onAboutToShow: built = true

    background: Rectangle {
        color: theme.surface
        radius: Math.min(8, theme.radius)
        border.width: theme.borderWidth
        border.color: Qt.rgba(theme.borderColor.r, theme.borderColor.g, theme.borderColor.b, theme.normalBorderAlpha)

        PopupKeys {
            popup: help
            name: qsTr("Keyboard shortcuts")
        }
    }

    // Each list names only keys that work in its mode (checked against the
    // engines' handleKey and the window's shortcuts); "Everywhere" holds
    // only what works in every mode.
    readonly property var sections: [
        {title: qsTr("Everywhere"), rows: [
            ["Alt+1 … Alt+6", qsTr("Standard, Scientific, Programmer, Date calculation, Finance, Simple")],
            // The keys of this list are pinned by UiTests::helpSaysOnlyWhatIsTrue:
            // Alt+0 and the scroll keys are told in the rows' texts.
            ["F1", qsTr("This list (? too, except in the notepad, where it is typed); ↑ ↓, PgUp/PgDn, Home and End scroll it")],
            ["F10", qsTr("The ⋯ menu of the sheet or list: copy or save with results, rename, close; arrows and Enter choose")],
            ["Esc", qsTr("Close a menu or this list. Alt+0 opens or closes the navigation pane (converter, AI for sentences, Keep on top); arrows and Enter choose there")]
        ]},
        {title: qsTr("Standard (notepad)"), rows: [
            [qsTr("Type"), qsTr("A calculation per line, German or English: 5 kg in lb, 19 % von 340")],
            ["Rent = 850", qsTr("Names a result for the lines below: Rent × 12")],
            ["+ 20 %", qsTr("At the start of a line: carries on from the result above (prev × 2 too)")],
            ["Summe", qsTr("Adds up the results above, back to the last empty line; Mittel averages them")],
            ["100 € in $", qsTr("Currencies with the converter's rates; the date of the rates shows beside the result, or “offline” or “outdated”")],
            ["0,75 as fraction", qsTr("Shows a result another way: as fraction, in hex, in binary, as duration (1,5 h is 1 h 30 min)")],
            ["today + 6 weeks", qsTr("Dates: a date plus or minus days, weeks, months or years, or the days between two dates (24.12.2026 - heute); 2026-12-24 and 24/12/2026 are asked about first; today, tomorrow, yesterday, heute, morgen, gestern, übermorgen; next friday, letzter Montag, Freitag + 1 Woche; in 3 Tagen, vor 2 Wochen, 3 days ago")],
            [qsTr("Right-click"), qsTr("On a result: copy it, or pick another way or unit to show it in; it is written into the line")],
            ["Menu / Shift+F10", qsTr("The same menu for the result of the line with the cursor")],
            ["F6", qsTr("When calc asks what something means: to the answers under the notepad; ← → or Tab choose, Enter or Space answers (and ticks “always”), Esc or F6 goes back to the text")],
            ["F6", qsTr("With no question open: to the buttons of the info bar above the notepad (Use AI line, ask again, remembered answers); Esc or F6 goes back")],
            ["⋯", qsTr("Above the notepad: copy it with its results, save it as text, Markdown or CSV, save all sheets in one Markdown file, open a file, insert a formula template (price per unit, VAT, tip, …), or reopen a closed sheet")],
            ["Ctrl+O", qsTr("Opens a text or Markdown file (up to 1 MiB) as a new sheet; results calc saved in it are left out. Its lines go to the AI only once you change them")],
            ["Ctrl+T / Ctrl+W", qsTr("New sheet / close the sheet (asks first when it has text); double-click a tab to rename it")],
            ["Ctrl+Shift+T", qsTr("Brings back the sheet closed last, while calc is open")],
            ["Ctrl+PgUp / Ctrl+PgDn", qsTr("The sheet before / the next sheet; each sheet has its own lines and names")],
            [qsTr("Sentence"), qsTr("Not understood? Leave the line and an AI rewrites it; its reading shows beside the result (Settings → AI for sentences)")],
            ["Enter", qsTr("New line")],
            ["Tab / ↑ ↓ / Esc", qsTr("While typing a word: Tab or Enter takes the suggestion, the arrows choose another, Esc closes the list")],
            ["Ctrl+C / Ctrl+V / Ctrl+Z", qsTr("Copy, paste, undo text")],
            ["# …", qsTr("A comment; a line without numbers is a note")],
            ["Ctrl+H", qsTr("History")],
            ["Ctrl+Shift+H", qsTr("History with the keyboard: ↑ ↓ choose, Enter puts the entry back, Delete deletes it, Esc goes back; in the side pane a typed character goes back into the notepad, the narrow window's history sheet takes no typing")],
            ["Ctrl+Shift+M", qsTr("Memory with the keyboard: ↑ ↓ choose, Enter recalls, Delete clears, Ctrl+P / Ctrl+Q add to / subtract from the value chosen, Esc goes back")],
            ["calc --eval", qsTr("In a terminal: calc --eval \"100 € in USD\" prints the result without a window; calc --quick asks in the Omarchy menu, shows the result and copies it when you choose it")]
        ]},
        {title: qsTr("Simple"), rows: [
            ["0–9 . ,", qsTr("Digits and decimal point")],
            ["+ − * /", qsTr("Add, subtract, multiply, divide; each one is carried out at once: 2 + 3 × 4 = 20")],
            ["Enter, =", qsTr("Equals")],
            ["Esc / Delete / Backspace", qsTr("C / CE / delete last digit")],
            ["F9", qsTr("Change sign")],
            ["%", qsTr("Percent")],
            ["R  @  Q", qsTr("1/x, square root, square")],
            ["Ctrl+M P Q R L", qsTr("Memory: MS, M+, M−, MR, MC (shared with Scientific)")],
            // The rows of this list are pinned by SimpleUiTests::helpNamesSimple;
            // the keyboard's way into the lists is told here.
            ["Ctrl+H / Ctrl+Shift+D", qsTr("History (shared with Scientific) / clear history; Ctrl+Shift+H and Ctrl+Shift+M: history and memory with the keyboard, as in Scientific")],
            ["Ctrl+C / Ctrl+V", qsTr("Copy / paste the number")]
        ]},
        {title: qsTr("Scientific"), rows: [
            ["0–9 . ,", qsTr("Digits and decimal point")],
            ["+ − * /", qsTr("Add, subtract, multiply, divide")],
            ["Enter, =", qsTr("Equals")],
            ["Esc / Delete / Backspace", qsTr("C / CE / delete last digit")],
            ["F9", qsTr("Change sign")],
            ["( )", qsTr("Parentheses")],
            ["%", qsTr("Mod")],
            ["R / Shift+R", qsTr("1/x / random number")],
            ["@  Q", qsTr("Square root, square")],
            ["^ Y / Ctrl+Y", qsTr("xʸ / ʸ√x")],
            ["S O T", qsTr("sin cos tan (Shift: inverse, Ctrl: hyperbolic, except tanh: Alt+T, and atanh: Alt+Shift+T)")],
            ["U I J", qsTr("sec csc cot (Shift: inverse, Ctrl: hyperbolic)")],
            ["L / Shift+L", qsTr("log / logᵧx")],
            ["N / Ctrl+N", qsTr("ln / eˣ")],
            ["G / Ctrl+G", qsTr("2ˣ / 10ˣ")],
            ["#  B  !  |", qsTr("x³, ∛x, n!, |x|")],
            ["[ ]", qsTr("Floor, ceiling")],
            ["P / Shift+E", qsTr("π / e")],
            ["X  V  M", qsTr("exp, F-E, →dms")],
            ["Shift+M", qsTr("→deg: degrees, minutes and seconds back to degrees")],
            ["F / Shift+F", qsTr("a/b: the number as a fraction and back / its prime factors (both in the Function menu too)")],
            ["F3 F4 F5", qsTr("Degrees, radians, gradians")],
            ["Ctrl+M P Q R L", qsTr("Memory: MS, M+, M−, MR, MC")],
            ["Ctrl+H / Ctrl+Shift+D", qsTr("History / clear history")],
            ["Ctrl+Shift+H", qsTr("History with the keyboard: ↑ ↓ choose, Enter puts the entry back, Delete deletes it, Esc goes back; other keys still type")],
            ["Ctrl+Shift+M", qsTr("Memory with the keyboard: ↑ ↓ choose, Enter recalls, Delete clears, Ctrl+P / Ctrl+Q add to / subtract from the value chosen, Esc goes back")],
            ["Ctrl+C / Ctrl+V", qsTr("Copy / paste the number")]
        ]},
        {title: qsTr("Programmer"), rows: [
            ["0–9  A–F", qsTr("Digits; A–F in HEX only")],
            ["+ − * / %", qsTr("Add, subtract, multiply, divide, modulo")],
            ["Enter, =", qsTr("Equals")],
            ["Esc / Delete / Backspace", qsTr("C / CE / delete last digit")],
            ["F9", qsTr("Change sign")],
            ["( )", qsTr("Parentheses")],
            ["F5 F6 F7 F8", qsTr("HEX, DEC, OCT, BIN")],
            ["F12 F2 F3 F4", qsTr("QWORD, DWORD, WORD, BYTE")],
            ["& | ^ ~", qsTr("AND, OR, XOR, NOT")],
            [". \\", qsTr("NAND, NOR")],
            ["< >", qsTr("Shift left, shift right, the way “Bit shift” is set")],
            ["Tab / Shift+Tab", qsTr("To the keypad buttons and “Bit shift”: arrows choose the shift mode, Enter or Space takes it; on the bit keypad the arrows move between bits, Space or Enter flips one")],
            ["Ctrl+M P Q R L", qsTr("Memory: MS, M+, M−, MR, MC")],
            ["Ctrl+Shift+M", qsTr("Memory with the keyboard: ↑ ↓ choose, Enter recalls, Delete clears, Ctrl+P / Ctrl+Q add to / subtract from the value chosen, Esc goes back")],
            ["Ctrl+C / Ctrl+V", qsTr("Copy / paste the number")]
        ]},
        {title: qsTr("Converter"), rows: [
            ["0–9 . ,", qsTr("Digits and decimal point")],
            ["Backspace", qsTr("Delete last digit")],
            ["Delete, Esc", qsTr("Clear entry")],
            ["F9", qsTr("Change sign (Temperature only)")],
            [qsTr("Click a value"), qsTr("Type into that field")],
            ["Ctrl+C / Ctrl+V", qsTr("Copy the field you type into / paste a number")],
            ["Ctrl+Shift+C", qsTr("Copy the converted value")],
            ["Enter, Ctrl+Enter", qsTr("Add the conversion shown to the list of recent conversions (Enter: when no unit list has the keyboard; copying adds it too)")],
            ["Tab / Shift+Tab", qsTr("To the menu button, the unit lists and, in Currency, “Update rates”: arrows choose, Space or Enter opens or acts")],
            ["F6", qsTr("Type into the other field; calc says which unit you type in now")]
        ]},
        {title: qsTr("Date calculation"), rows: [
            ["Tab / Shift+Tab", qsTr("To the dates, lists and choices; the mouse picks them too")],
            ["↑ ↓", qsTr("A day later or earlier; in a list, the next choice")],
            ["Space, Enter", qsTr("Open the calendar or a list, choose")],
            ["← → ↑ ↓", qsTr("In the calendar: another day")],
            ["PgUp / PgDn", qsTr("In the calendar: another month, with Shift another year (Home/End: its first or last day)")],
            ["Ctrl+C", qsTr("Copy the result")],
            ["Enter, Ctrl+Enter", qsTr("Add the calculation shown to the sheet (Enter: when no date field or list has the keyboard; copying adds it too)")]
        ]},
        {title: qsTr("Finance"), rows: [
            ["Tab / Shift+Tab", qsTr("To the calculation list and the fields; type or paste the numbers there (decimal comma or point)")],
            ["Ctrl+C", qsTr("Copy the main result (in a field: the selected text)")],
            ["Ctrl+Shift+Backspace", qsTr("Clear the fields of this calculation (the others keep theirs)")],
            [qsTr("Ctrl+Shift+C"), qsTr("Copy plan: the plan year by year, tab-separated for a spreadsheet")],
            ["PgUp / PgDn", qsTr("Scroll the page by a screenful")],
            ["Enter, Ctrl+Enter", qsTr("Add the calculation shown, with its inputs, to the sheet (Enter: in a field; copying adds it too)")]
        ]},
        // 0.12.0: the sheets of the other modes, as the notepad's.
        {title: qsTr("Sheets and the converter's list"), rows: [
            ["⋯", qsTr("Above the list: copy the sheet with its results, save it as text, Markdown or CSV, save all sheets in one Markdown file, rename, close or reopen a sheet; in Finance also “Include plans”")],
            ["Ctrl+T / Ctrl+W", qsTr("New sheet / close the sheet (asks first when it has calculations; not in the converter); double-click a tab to rename it")],
            ["Ctrl+Shift+T", qsTr("Brings back the sheet closed last, while calc is open (not in the converter)")],
            ["Ctrl+PgUp / Ctrl+PgDn", qsTr("The sheet before / the next sheet; every mode but the converter has its own sheets")],
            [qsTr("Right-click"), qsTr("On a calculation in the list: copy it or delete it")],
            [qsTr("F10, Go to the calculations"), qsTr("The keyboard on the list under the keypad: ↑ ↓ Home End choose, Menu or Shift+F10 opens Copy/Delete, Delete deletes, Esc or Tab closes")]
        ]}
    ]

    // R28: the window's key handler hands the keys here while the help is
    // open: the arrows, PgUp/PgDn, Home and End scroll the list.
    function scrollKey(event) {
        const view = helpView
        const top = view.originY
        const end = Math.max(top, view.originY + view.contentHeight - view.height)
        const step = theme.fontSize * 3
        const page = view.height * 0.9
        let y = view.contentY
        switch (event.key) {
        case Qt.Key_Up: y -= step; break
        case Qt.Key_Down: y += step; break
        case Qt.Key_PageUp: y -= page; break
        case Qt.Key_PageDown: y += page; break
        case Qt.Key_Home: y = top; break
        case Qt.Key_End: y = end; break
        default: return false
        }
        view.contentY = Math.max(top, Math.min(end, y))
        return true
    }

    contentItem: Flickable {
        id: helpView
        objectName: "helpContent"
        clip: true
        contentWidth: width
        contentHeight: column.implicitHeight
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

        Column {
            id: column
            width: parent.width
            spacing: 4

            Label {
                text: qsTr("Keyboard shortcuts")
                color: theme.foreground
                font.pixelSize: Math.round(theme.fontSize * 1.4)
                font.weight: Font.DemiBold
                bottomPadding: 4
            }

            Repeater {
                model: help.built ? help.sections : []
                Column {
                    required property var modelData
                    width: column.width
                    spacing: 2
                    Label {
                        text: modelData.title
                        color: theme.accent
                        font.pixelSize: Math.round(theme.fontSize * 1.1)
                        font.weight: Font.DemiBold
                        topPadding: 8
                    }
                    Repeater {
                        model: modelData.rows
                        Row {
                            required property var modelData
                            width: column.width
                            spacing: 8
                            Label {
                                width: parent.width * 0.4
                                text: modelData[0]
                                color: theme.foreground
                                font.pixelSize: theme.fontSize
                                wrapMode: Text.Wrap
                            }
                            Label {
                                width: parent.width * 0.6 - 8
                                text: modelData[1]
                                color: theme.muted
                                font.pixelSize: theme.fontSize
                                wrapMode: Text.Wrap
                            }
                        }
                    }
                }
            }

            // Which calc this is, quietly at the end (the version the
            // program was built as; nothing when it has none).
            Label {
                objectName: "helpVersion"
                visible: text !== ""
                text: Qt.application.version !== "" ? "Calc " + Qt.application.version : ""
                color: theme.muted
                font.pixelSize: Math.round(theme.fontSize * 0.9)
                topPadding: 12
            }
        }
    }
}
