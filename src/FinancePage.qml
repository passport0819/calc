import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Finance: compound interest, loan payment, savings plan or straight-line
// depreciation, bound to the finance model, which does all the reading and
// calculating. The page only lays out the fields and the result.
Item {
    id: page

    function closePopups() {
        const wasOpen = calculationPicker.popup.visible || compoundingPicker.popup.visible
        calculationPicker.popup.close()
        compoundingPicker.popup.close()
        return wasOpen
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

    readonly property real columnWidth: theme.fontSize * 26

    // 0.10.2: empties the fields of the calculation shown (button and
    // Ctrl+Shift+Backspace); the keyboard goes to its first field.
    function clearFields() {
        page.closePopups()
        finance.clearShown()
        const first = grid.children.length > 0 ? findField(grid) : null
        if (first)
            first.forceActiveFocus(Qt.TabFocusReason)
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

    // Long results (up to 58 digits at the limits) wrap; then the page
    // scrolls rather than cutting anything off.
    Flickable {
        id: flick
        objectName: "financeFlick"
        anchors.fill: parent
        clip: true
        contentWidth: width
        contentHeight: column.implicitHeight + 16
        interactive: contentHeight > height
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { id: financeBar; objectName: "financeScrollBar"; policy: ScrollBar.AsNeeded }
        // Three rows per mouse wheel notch, like the notepad and the lists.
        FastWheel { view: flick; row: Math.round(theme.fontSize * 1.6) }

        ColumnLayout {
            id: column
            x: 8
            y: 8
            // The scroll bar takes its own strip at the right, so it never
            // lies over the plan's right-aligned last column.
            width: page.width - 16 - (financeBar.visible ? financeBar.width : 0)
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

            // 0.10.2: the plan year by year, with a key that copies it.
            RowLayout {
                visible: finance.plan.length > 0
                Layout.fillWidth: true
                Layout.maximumWidth: page.columnWidth
                Layout.topMargin: 10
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
                Layout.maximumWidth: page.columnWidth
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
                visible: finance.plan.length > 0
                Layout.fillWidth: true
                Layout.maximumWidth: page.columnWidth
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

                FontMetrics { id: planFont; font.family: theme.fontFamily; font.pixelSize: planTable.cellSize; font.weight: Font.DemiBold }

                Repeater {
                    model: planTable.rows.length
                    Row {
                        id: planRow
                        required property int index
                        readonly property var cells: planTable.rows[index] ?? []
                        readonly property bool head: index === 0
                        readonly property bool total: index === planTable.rows.length - 1
                        spacing: planTable.gap
                        // The row is as high as its text at full size, and
                        // an amount made smaller stands on the same line;
                        // one that still wraps makes its row taller.
                        height: Math.max(Math.ceil(planFont.height), Math.ceil(childrenRect.y + childrenRect.height))
                        Repeater {
                            model: planTable.columns
                            Label {
                                required property int index
                                objectName: "financePlanCell"
                                y: Math.round(planFont.ascent - baselineOffset)
                                width: index === 0 ? planTable.firstWidth : planTable.cellWidth
                                // As high as what is drawn: the implicit
                                // height of an amount made smaller is that of
                                // its two lines at full size.
                                height: Math.ceil(contentHeight)
                                horizontalAlignment: index === 0 ? Text.AlignLeft : Text.AlignRight
                                text: String(planRow.cells[index] ?? "")
                                color: planRow.head ? theme.muted : theme.foreground
                                font.pixelSize: planTable.cellSize
                                font.weight: planRow.total ? Font.DemiBold : Font.Normal
                                fontSizeMode: Text.HorizontalFit
                                minimumPixelSize: Math.max(6, Math.round(planTable.cellSize * 0.5))
                                wrapMode: Text.WrapAnywhere
                            }
                        }
                    }
                }
            }

            Label {
                objectName: "financeAssumption"
                Layout.fillWidth: true
                Layout.maximumWidth: page.columnWidth
                Layout.topMargin: 8
                text: finance.assumption
                color: theme.muted
                font.pixelSize: Math.round(theme.fontSize * 0.9)
                wrapMode: Text.Wrap
            }
        }
    }
}
