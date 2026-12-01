import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Date calculation: "Difference between dates" or "Add or subtract days",
// bound to the datecalc model, which does all the calculating.
Item {
    id: page

    // F10 opens the "⋯" menu (0.12.1).
    function openSheetMenu() { sheetBar.openMenu() }
    function closePopups() {
        if (sheetBar.closePopups() || sheetTape.closePopups())
            return true
        let wasOpen = modePicker.popup.visible
        modePicker.popup.close()
        for (const item of [fromField, toField, startField])
            wasOpen = item.close() || wasOpen
        for (const picker of [yearsPicker, monthsPicker, daysPicker]) {
            wasOpen = picker.popup.visible || wasOpen
            picker.popup.close()
        }
        return wasOpen
    }

    component Caption: Label {
        color: theme.muted
        font.pixelSize: Math.round(theme.fontSize * 1.0)
        Layout.topMargin: 6
    }

    readonly property real fieldHeight: Math.round(theme.fontSize * 2.8)

    // 0.12.0: the window's sheet keys (Ctrl+T, Ctrl+W, Ctrl+Shift+T,
    // Ctrl+PgUp/PgDn) and its check for an open question.
    readonly property bool sheetDialogOpen: sheetBar.sheetDialogOpen
    function addSheet() { sheetBar.addSheet() }
    function closeCurrentSheet() { sheetBar.closeCurrentSheet() }
    function reopenSheet() { sheetBar.reopenSheet() }
    function stepSheet(step) { sheetBar.stepSheet(step) }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 8
        spacing: 4

        // 0.12.0: the sheets of date calculations; "Add to list" (or
        // Ctrl+Enter) keeps the calculation shown in the sheet shown.
        SheetBar {
            id: sheetBar
            Layout.fillWidth: true
            Layout.preferredHeight: implicitHeight
            list: sheets.date
            mode: "date"
            keepKey: true
        }

        UnitPicker {
            id: modePicker
            objectName: "key_datemode"
            Layout.fillWidth: true
            Layout.maximumWidth: theme.fontSize * 26
            model: [qsTr("Difference between dates"), qsTr("Add or subtract days")]
            currentIndex: datecalc.differenceMode ? 0 : 1
            onActivated: (index) => {
                datecalc.differenceMode = index === 0
                currentIndex = Qt.binding(() => datecalc.differenceMode ? 0 : 1)
            }
            Accessible.name: qsTr("Calculation mode")
        }

        // Difference between dates.
        ColumnLayout {
            Layout.fillWidth: true
            visible: datecalc.differenceMode
            spacing: 4

            Caption { text: qsTr("From") }
            DateField {
                id: fromField
                tabStop: true
                command: "from"
                Layout.fillWidth: true
                Layout.maximumWidth: theme.fontSize * 26
                Layout.preferredHeight: page.fieldHeight
                date: datecalc.fromDate
                Accessible.name: qsTr("From %1").arg(datecalc.formatDate(datecalc.fromDate))
                onPicked: (date) => datecalc.fromDate = date
            }
            Caption { text: qsTr("To") }
            DateField {
                id: toField
                tabStop: true
                command: "to"
                Layout.fillWidth: true
                Layout.maximumWidth: theme.fontSize * 26
                Layout.preferredHeight: page.fieldHeight
                date: datecalc.toDate
                Accessible.name: qsTr("To %1").arg(datecalc.formatDate(datecalc.toDate))
                onPicked: (date) => datecalc.toDate = date
            }
            Caption { text: qsTr("Difference") }
            Label {
                objectName: "differenceText"
                Layout.fillWidth: true
                text: datecalc.differenceText
                color: theme.foreground
                font.pixelSize: Math.round(theme.fontSize * 2)
                font.weight: Font.DemiBold
                wrapMode: Text.Wrap
            }
            Label {
                Layout.fillWidth: true
                visible: datecalc.differenceDays !== ""
                text: datecalc.differenceDays
                color: theme.muted
                font.pixelSize: Math.round(theme.fontSize * 1.2)
                wrapMode: Text.Wrap
            }
        }

        // Add or subtract days.
        ColumnLayout {
            Layout.fillWidth: true
            visible: !datecalc.differenceMode
            spacing: 4

            Caption { text: qsTr("From") }
            DateField {
                id: startField
                tabStop: true
                command: "start"
                Layout.fillWidth: true
                Layout.maximumWidth: theme.fontSize * 26
                Layout.preferredHeight: page.fieldHeight
                date: datecalc.startDate
                Accessible.name: qsTr("From %1").arg(datecalc.formatDate(datecalc.startDate))
                onPicked: (date) => datecalc.startDate = date
            }

            Item {
                Layout.fillWidth: true
                Layout.maximumWidth: theme.fontSize * 26
                Layout.preferredHeight: page.fieldHeight
                Layout.topMargin: 6

                Repeater {
                    id: directions
                    model: [
                        {c: "add", t: qsTr("Add"), subtract: false},
                        {c: "subtract", t: qsTr("Subtract"), subtract: true}
                    ]
                    function choose(index) {
                        datecalc.subtract = index === 1
                        itemAt(index).forceActiveFocus(Qt.TabFocusReason)
                    }
                    CalcKey {
                        required property var modelData
                        required property int index
                        readonly property bool chosen: datecalc.subtract === modelData.subtract
                        command: modelData.c
                        tabStop: true
                        // ← and → choose the other one, like radio buttons.
                        Keys.onLeftPressed: directions.choose(0)
                        Keys.onRightPressed: directions.choose(1)
                        text: (chosen ? "◉  " : "○  ") + modelData.t
                        kind: "flat"
                        textScale: 1.05
                        textAlignment: Text.AlignLeft
                        textColor: chosen ? theme.accent : theme.foreground
                        x: index * parent.width / 2
                        width: parent.width / 2
                        height: parent.height
                        Accessible.role: Accessible.RadioButton
                        Accessible.name: modelData.t
                        Accessible.checked: chosen
                        onClicked: datecalc.subtract = modelData.subtract
                    }
                }
            }

            GridLayout {
                Layout.fillWidth: true
                Layout.maximumWidth: theme.fontSize * 26
                columns: 3
                columnSpacing: 6
                rowSpacing: 2

                Caption { text: qsTr("Years"); Layout.topMargin: 0 }
                Caption { text: qsTr("Months"); Layout.topMargin: 0 }
                Caption { text: qsTr("Days"); Layout.topMargin: 0 }

                UnitPicker {
                    id: yearsPicker
                    objectName: "key_years"
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    model: datecalc.maxOffset + 1
                    currentIndex: datecalc.years
                    onActivated: (index) => {
                        datecalc.years = index
                        currentIndex = Qt.binding(() => datecalc.years)
                    }
                    Accessible.name: qsTr("Years")
                }
                UnitPicker {
                    id: monthsPicker
                    objectName: "key_months"
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    model: datecalc.maxOffset + 1
                    currentIndex: datecalc.months
                    onActivated: (index) => {
                        datecalc.months = index
                        currentIndex = Qt.binding(() => datecalc.months)
                    }
                    Accessible.name: qsTr("Months")
                }
                UnitPicker {
                    id: daysPicker
                    objectName: "key_days"
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    model: datecalc.maxOffset + 1
                    currentIndex: datecalc.days
                    onActivated: (index) => {
                        datecalc.days = index
                        currentIndex = Qt.binding(() => datecalc.days)
                    }
                    Accessible.name: qsTr("Days")
                }
            }

            Caption { text: qsTr("Date") }
            Label {
                objectName: "resultText"
                Layout.fillWidth: true
                text: datecalc.resultText
                color: theme.foreground
                font.pixelSize: Math.round(theme.fontSize * 2)
                font.weight: Font.DemiBold
                wrapMode: Text.Wrap
            }
        }

        // The calculations kept, in the room left under the result.
        SheetTape {
            id: sheetTape
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.topMargin: 8
            Layout.minimumHeight: rowHeight + 6
            rows: Math.max(1, Math.floor((height - 6) / rowHeight))
            list: sheets.date
            bar: sheetBar
            hint: qsTr("“Add to list” or Ctrl+Enter keeps the calculation shown here")
        }
    }
}
