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

    // Brings a field reached with Tab into view when the page scrolls.
    function reveal(item) {
        const top = item.mapToItem(flick.contentItem, 0, 0).y
        if (top < flick.contentY)
            flick.contentY = Math.max(0, top - 8)
        else if (top + item.height > flick.contentY + flick.height)
            flick.contentY = Math.min(flick.contentHeight - flick.height, top + item.height + 8 - flick.height)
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
        ScrollIndicator.vertical: ScrollIndicator {}

        ColumnLayout {
            id: column
            x: 8
            y: 8
            width: page.width - 16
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
            GridLayout {
                id: planGrid
                objectName: "financePlan"
                visible: finance.plan.length > 0
                Layout.fillWidth: true
                Layout.maximumWidth: page.columnWidth
                columns: Math.max(1, finance.planHeader.length)
                columnSpacing: 8
                rowSpacing: 2
                Repeater {
                    // Header, then every row, cell by cell.
                    model: {
                        const cells = []
                        const rows = [finance.planHeader].concat(finance.plan)
                        for (let r = 0; r < rows.length; ++r)
                            for (let c = 0; c < rows[r].length; ++c)
                                cells.push({text: rows[r][c], head: r === 0, total: r === rows.length - 1, first: c === 0})
                        return cells
                    }
                    Label {
                        required property var modelData
                        objectName: "financePlanCell"
                        Layout.fillWidth: !modelData.first
                        Layout.preferredWidth: modelData.first ? -1 : 1
                        horizontalAlignment: modelData.first ? Text.AlignLeft : Text.AlignRight
                        text: modelData.text
                        color: modelData.head ? theme.muted : theme.foreground
                        font.pixelSize: Math.round(theme.fontSize * 0.95)
                        font.weight: modelData.total ? Font.DemiBold : Font.Normal
                        wrapMode: Text.WrapAnywhere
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
