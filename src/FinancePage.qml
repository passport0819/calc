import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Finance: compound interest, loan payment, savings plan or straight-line
// depreciation, bound to the finance model, which does all the reading and
// calculating. The page only lays out the fields and the result.
Item {
    id: page

    // F10 opens the "⋯" menu (0.12.1).
    function openSheetMenu() { sheetBar.openMenu() }
    function closePopups() {
        if (sheetBar.closePopups() || sheetTape.closePopups())
            return true
        const wasOpen = calculationPicker.popup.visible || compoundingPicker.popup.visible
        calculationPicker.popup.close()
        compoundingPicker.popup.close()
        return wasOpen
    }

    // 0.12.0: the window's sheet keys (Ctrl+T, Ctrl+W, Ctrl+Shift+T,
    // Ctrl+PgUp/PgDn) and its check for an open question.
    readonly property bool sheetDialogOpen: sheetBar.sheetDialogOpen
    function addSheet() { sheetBar.addSheet() }
    function closeCurrentSheet() { sheetBar.closeCurrentSheet() }
    function reopenSheet() { sheetBar.reopenSheet() }
    function stepSheet(step) { sheetBar.stepSheet(step) }

    // 0.12.0: the sheets of finance calculations above the page; "Add to
    // list", Ctrl+Enter or Enter in a field keeps the calculation shown,
    // with its inputs (its plan goes with it on request: "Include plans").
    Column {
        id: sheetArea
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: 4
        spacing: 4
        SheetBar {
            id: sheetBar
            width: parent.width
            height: implicitHeight
            list: sheets.finance
            mode: "finance"
            keepKey: true
            plansItem: true
        }
        SheetTape {
            id: sheetTape
            width: parent.width
            height: implicitHeight
            rows: Math.max(1, Math.min(3, Math.floor(page.height / 220)))
            list: sheets.finance
            bar: sheetBar
            hint: qsTr("“Add to list”, Ctrl+Enter or Enter in a field keeps the calculation shown here")
        }
    }

    // Brings a field reached with Tab into view when the page scrolls;
    // never past the ends of the content.
    function reveal(item) {
        const top = item.mapToItem(flick.contentItem, 0, 0).y
        const last = Math.max(0, flick.contentHeight - flick.height)
        if (top < flick.contentY)
            flick.contentY = Math.max(0, Math.min(last, top - 8))
        else if (top + item.height > flick.contentY + flick.height)
            flick.contentY = Math.min(last, top + item.height + 8 - flick.height)
    }

    component Caption: Label {
        color: theme.muted
        font.pixelSize: Math.round(theme.fontSize * 1.0)
        Layout.topMargin: 6
        Layout.fillWidth: true
        elide: Text.ElideRight
    }

    // One row of the plan year by year: its cells in the table's columns.
    // The titles pinned to the top of the page are such a row too.
    component PlanRow: Row {
        id: planRow
        property Item table
        property var cells: []
        property bool head: false
        property bool total: false
        property string cellName: "financePlanCell"
        spacing: table.gap
        // The row is as high as its text at full size, and an amount made
        // smaller stands on the same line; one that still wraps makes its
        // row taller.
        height: Math.max(table.lineHeight, Math.ceil(childrenRect.y + childrenRect.height))
        Repeater {
            model: planRow.table.columns
            Label {
                required property int index
                objectName: planRow.cellName
                y: Math.round(planRow.table.ascent - baselineOffset)
                width: index === 0 ? planRow.table.firstWidth : planRow.table.cellWidth
                // As high as what is drawn: the implicit height of an
                // amount made smaller is that of its two lines at full size.
                height: Math.ceil(contentHeight)
                horizontalAlignment: index === 0 ? Text.AlignLeft : Text.AlignRight
                text: String(planRow.cells[index] ?? "")
                color: planRow.head ? theme.muted : theme.foreground
                font.pixelSize: planRow.table.cellSize
                font.weight: planRow.total ? Font.DemiBold : Font.Normal
                fontSizeMode: Text.HorizontalFit
                minimumPixelSize: Math.max(6, Math.round(planRow.table.cellSize * 0.5))
                wrapMode: Text.WrapAnywhere
            }
        }
    }

    readonly property real columnWidth: theme.fontSize * 26
    // What the page has beside its margins and the scroll bar's strip.
    readonly property real available: page.width - 16 - (financeBar.visible ? financeBar.width : 0)
    // 0.11.3: a window with room for both has the plan year by year beside
    // the fields and the result, not below them. (From the page's width
    // alone: the scroll bar coming and going must not move the plan.)
    readonly property real planGap: Math.round(theme.fontSize * 2)
    readonly property bool sideBySide: page.width >= columnWidth + planGap + theme.fontSize * 22 + 32
    readonly property bool planShown: finance.plan.length > 0
    // The fields, the result and what the calculation assumes, as high as
    // they are together.
    readonly property real leftHeight: column.implicitHeight + 12 + assumption.height
    // Beside a plan longer than the window they stay where they are and
    // only the plan scrolls, as long as they fit into the window themselves.
    readonly property bool leftStays: sideBySide && planShown && leftHeight + 16 <= flick.height

    // 0.11.3: the keyboard starts in the first field of the calculation
    // shown when the page is entered. False when there is none to take it.
    function focusFirstField() {
        const first = findField(grid)
        if (!first)
            return false
        first.forceActiveFocus(Qt.TabFocusReason)
        return true
    }

    // 0.10.2: empties the fields of the calculation shown (button and
    // Ctrl+Shift+Backspace); the keyboard goes to its first field.
    function clearFields() {
        page.closePopups()
        finance.clearShown()
        focusFirstField()
    }
    function findField(item) {
        for (let i = 0; i < item.children.length; ++i) {
            const child = item.children[i]
            if (child.objectName && child.objectName.startsWith("field_") && child.visible)
                return child
            const inner = findField(child)
            if (inner)
                return inner
        }
        return null
    }
    property string planNote: ""
    function copyPlan() {
        const text = finance.planText()
        if (text === "" || !ApplicationWindow.window)
            return
        ApplicationWindow.window.copyToClipboard(text)
        planNote = qsTr("Plan copied: paste it into a spreadsheet")
    }
    Connections {
        target: finance
        function onResultChanged() { page.planNote = "" }
    }

    // Whether the keyboard is on this page or on the window's key handler
    // (not in an open list, the help or the navigation pane, which take the
    // keyboard while open, nor behind a dialog).
    readonly property bool keysHere: {
        const w = ApplicationWindow.window
        const item = w ? w.activeFocusItem : null
        if (!item || w.dialogOpen)
            return false
        if (item === w.typingTarget)
            return true
        for (let p = item; p; p = p.parent)
            if (p === page)
                return true
        return false
    }

    // Audit R26: PgUp and PgDn scroll the page by a screenful, from a field
    // too (a field has no use for them), never past its ends.
    function scrollPage(direction) {
        const last = Math.max(0, flick.contentHeight - flick.height)
        flick.contentY = Math.max(0, Math.min(last, flick.contentY + direction * Math.max(1, flick.height - theme.fontSize * 2)))
    }
    Shortcut {
        sequence: "PgDown"
        context: Qt.WindowShortcut
        enabled: page.keysHere
        onActivated: page.scrollPage(1)
    }
    Shortcut {
        sequence: "PgUp"
        context: Qt.WindowShortcut
        enabled: page.keysHere
        onActivated: page.scrollPage(-1)
    }
    // Audit R27: "Copy plan" by keyboard (Ctrl+C copies the main result).
    Shortcut {
        sequence: "Ctrl+Shift+C"
        context: Qt.WindowShortcut
        enabled: page.keysHere && page.planShown
        onActivated: page.copyPlan()
    }

    // Long results (up to 58 digits at the limits) wrap; then the page
    // scrolls rather than cutting anything off.
    Flickable {
        id: flick
        objectName: "financeFlick"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.top: sheetArea.bottom
        clip: true
        contentWidth: width
        contentHeight: (page.sideBySide || !page.planShown
                        ? Math.max(8 + page.leftHeight, page.planShown ? planPart.y + planPart.implicitHeight : 0)
                        : planPart.y + planPart.implicitHeight + 12 + assumption.height) + 8
        interactive: contentHeight > height
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { id: financeBar; objectName: "financeScrollBar"; policy: ScrollBar.AsNeeded }
        // Three rows per mouse wheel notch, like the notepad and the lists.
        FastWheel { view: flick; row: Math.round(theme.fontSize * 1.6) }

        ColumnLayout {
            id: column
            x: 8
            y: 8 + (page.leftStays ? flick.contentY : 0)
            // The scroll bar takes its own strip at the right, so it never
            // lies over the plan's right-aligned last column.
            width: page.sideBySide ? page.columnWidth : page.available
            spacing: 4

            UnitPicker {
                id: calculationPicker
                objectName: "key_fincalc"
                Layout.fillWidth: true
                Layout.maximumWidth: page.columnWidth
                model: finance.calculations
                currentIndex: finance.calculation
                onActivated: (index) => {
                    finance.calculation = index
                    currentIndex = Qt.binding(() => finance.calculation)
                }
                // F-010: with Tab, also a picker scrolls into view.
                onActiveFocusChanged: if (activeFocus) page.reveal(this)
                Accessible.name: qsTr("Calculation")
            }

            GridLayout {
                id: grid
                Layout.fillWidth: true
                Layout.maximumWidth: page.columnWidth
                columns: 2
                columnSpacing: 6
                rowSpacing: 2

                Repeater {
                    model: finance.fields
                    ColumnLayout {
                        required property var modelData
                        Layout.fillWidth: true
                        Layout.preferredWidth: 1
                        Layout.alignment: Qt.AlignTop
                        spacing: 4

                        Caption { text: modelData.label }
                        FinanceField {
                            key: modelData.key
                            placeholderText: modelData.placeholder
                            Layout.fillWidth: true
                            Accessible.name: modelData.label
                            onActiveFocusChanged: if (activeFocus) page.reveal(this)
                        }
                    }
                }

                ColumnLayout {
                    visible: finance.calculation === 0
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    Layout.alignment: Qt.AlignTop
                    spacing: 4

                    Caption { text: qsTr("Compounding") }
                    UnitPicker {
                        id: compoundingPicker
                        objectName: "key_compounding"
                        Layout.fillWidth: true
                        model: finance.compoundingNames
                        currentIndex: finance.compounding
                        onActivated: (index) => {
                            finance.compounding = index
                            currentIndex = Qt.binding(() => finance.compounding)
                        }
                        // F-010: with Tab, also a picker scrolls into view.
                        onActiveFocusChanged: if (activeFocus) page.reveal(this)
                        Accessible.name: qsTr("Compounding")
                    }
                }
            }

            // 0.10.2: under the fields, at their right edge.
            CalcKey {
                command: "financeclear"
                kind: "flat"
                text: qsTr("Clear fields")
                textScale: 1.0
                Layout.alignment: Qt.AlignRight
                Layout.rightMargin: Math.max(0, column.width - page.columnWidth)
                implicitWidth: implicitContentWidth + 24
                implicitHeight: Math.round(theme.fontSize * 2.2)
                Accessible.name: qsTr("Clear the fields of this calculation")
                onClicked: page.clearFields()
            }

            Caption { text: finance.mainLabel; Layout.topMargin: 10 }
            Label {
                objectName: "financeResult"
                Layout.fillWidth: true
                Layout.maximumWidth: page.columnWidth
                text: finance.mainValue
                color: finance.ok ? theme.foreground : theme.muted
                font.pixelSize: Math.round(theme.fontSize * 2)
                font.weight: Font.DemiBold
                wrapMode: Text.WrapAnywhere
                Accessible.name: finance.mainLabel + " " + (finance.ok ? finance.mainValue : finance.reason)
            }
            Label {
                objectName: "financeReason"
                Layout.fillWidth: true
                Layout.maximumWidth: page.columnWidth
                visible: !finance.ok
                text: finance.reason
                color: theme.foreground
                font.pixelSize: Math.round(theme.fontSize * 1.1)
                wrapMode: Text.Wrap
            }

            Repeater {
                model: finance.rows
                RowLayout {
                    required property var modelData
                    required property int index
                    objectName: "financeRow_" + index
                    Layout.fillWidth: true
                    Layout.maximumWidth: page.columnWidth
                    spacing: 8

                    Label {
                        objectName: "financeRowLabel"
                        Layout.fillWidth: true
                        Layout.alignment: Qt.AlignTop
                        text: modelData.label
                        color: theme.muted
                        font.pixelSize: Math.round(theme.fontSize * 1.1)
                        wrapMode: Text.Wrap
                    }
                    Label {
                        objectName: "financeRowValue"
                        Layout.maximumWidth: page.columnWidth * 0.6
                        Layout.alignment: Qt.AlignTop
                        horizontalAlignment: Text.AlignRight
                        text: modelData.value
                        color: theme.foreground
                        font.pixelSize: Math.round(theme.fontSize * 1.1)
                        wrapMode: Text.WrapAnywhere
                    }
                }
            }
        }

        // 0.10.2: the plan year by year, with a key that copies it. Below
        // the result, or beside the fields in a wide window (0.11.3).
        ColumnLayout {
            id: planPart
            visible: page.planShown
            x: page.sideBySide ? column.x + page.columnWidth + page.planGap : column.x
            y: page.sideBySide ? 8 : 8 + column.implicitHeight + 14
            width: page.sideBySide ? Math.min(page.columnWidth * 1.25, page.available - page.columnWidth - page.planGap)
                                   : Math.min(page.columnWidth, page.available)
            spacing: 4

            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Caption { text: qsTr("Year by year"); Layout.topMargin: 0 }
                CalcKey {
                    command: "financeplancopy"
                    kind: "flat"
                    text: qsTr("Copy plan")
                    textScale: 1.0
                    implicitWidth: implicitContentWidth + 24
                    implicitHeight: Math.round(theme.fontSize * 2.2)
                    Accessible.name: qsTr("Copy the plan for a spreadsheet")
                    onClicked: page.copyPlan()
                }
            }
            Label {
                objectName: "financePlanNote"
                visible: page.planNote !== ""
                Layout.fillWidth: true
                text: page.planNote
                color: theme.muted
                font.pixelSize: Math.round(theme.fontSize * 0.9)
                wrapMode: Text.Wrap
            }
            // One row of cells per year. The rows are counted, not rebuilt:
            // while the number of years stays the same, a key typed in a
            // field only changes the texts (a 100-year plan has about 400 cells).
            // Every column has a fixed width, so the rows line up; a long
            // amount gets smaller to fit its column instead of breaking
            // between its digits, and wraps only past half the size.
            Column {
                id: planTable
                objectName: "financePlan"
                Layout.fillWidth: true
                spacing: 2

                readonly property var rows: finance.plan.length > 0 ? [finance.planHeader].concat(finance.plan) : []
                readonly property int columns: Math.max(1, finance.planHeader.length)
                readonly property int cellSize: Math.round(theme.fontSize * 0.95)
                readonly property real gap: 8
                readonly property real firstWidth: {
                    let widest = 0
                    for (let r = 0; r < rows.length; ++r)
                        widest = Math.max(widest, planFont.advanceWidth(String(rows[r][0] ?? "")))
                    return Math.min(Math.ceil(widest) + 2, width * 0.3)
                }
                readonly property real cellWidth: columns > 1 ? Math.max(1, (width - firstWidth - gap * (columns - 1)) / (columns - 1)) : width

                // What a row needs of the font, for the rows here and the
                // pinned titles (PlanRow sees no id of this page).
                readonly property real lineHeight: Math.ceil(planFont.height)
                readonly property real ascent: planFont.ascent

                FontMetrics { id: planFont; font.family: theme.fontFamily; font.pixelSize: planTable.cellSize; font.weight: Font.DemiBold }

                Repeater {
                    model: planTable.rows.length
                    PlanRow {
                        required property int index
                        table: planTable
                        cells: planTable.rows[index] ?? []
                        head: index === 0
                        total: index === planTable.rows.length - 1
                    }
                }
            }

        }

        // 0.11.4: scrolled past, the plan's titles stay at the top of the
        // page, over the years passing under them, as long as rows of the
        // plan are below them.
        Rectangle {
            id: planHead
            objectName: "financePlanHead"
            readonly property real tableTop: planPart.y + planTable.y
            visible: page.planShown && flick.contentY > tableTop
                     && flick.contentY + height < tableTop + planTable.height
            x: planPart.x + planTable.x
            y: flick.contentY
            z: 1
            width: planTable.width
            height: pinnedTitles.height + 6
            color: theme.background
            PlanRow {
                id: pinnedTitles
                y: 3
                table: planTable
                cells: finance.planHeader
                head: true
                cellName: "financePlanHeadCell"
            }
            // Read once, in the plan itself.
            Accessible.ignored: true
        }

        // What the calculation assumes: last in the narrow window, under the
        // result in the wide one.
        Label {
            id: assumption
            objectName: "financeAssumption"
            x: column.x
            y: (page.sideBySide || !page.planShown ? column.y + column.implicitHeight
                                                   : planPart.y + planPart.implicitHeight) + 12
            width: Math.min(page.columnWidth, page.available)
            text: finance.assumption
            color: theme.muted
            font.pixelSize: Math.round(theme.fontSize * 0.9)
            wrapMode: Text.Wrap
        }
    }
}
