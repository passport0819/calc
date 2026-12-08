import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The unit converter: two value fields, each with a unit drop-down. The
// keypad types into the active field (click a field to make it active) and
// the other one shows the conversion. Currency adds the rate line, the date
// of the rates and an "Update rates" link.
Item {
    id: page

    signal displayMenuRequested(int field, Item item, point position)

    // 0.12.0: a question of the list's "Save as …" keeps the window's keys off.
    readonly property bool sheetDialogOpen: sheetBar.sheetDialogOpen

    // F10 opens the "⋯" menu (0.12.1).
    function openSheetMenu() { sheetBar.openMenu() }
    function closePopups() {
        if (sheetBar.closePopups() || sheetTape.closePopups())
            return true
        const wasOpen = fromPicker.popup.visible || toPicker.popup.visible
        fromPicker.popup.close()
        toPicker.popup.close()
        return wasOpen
    }

    // Audit R25: whether the keyboard is on this page or on the window's
    // key handler (not in an open list, the help or the navigation pane,
    // which take the keyboard while open, nor behind a dialog).
    // The window, as calc's own (its properties are Main.qml's).
    readonly property var window: ApplicationWindow.window
    readonly property bool keysHere: {
        const w = page.window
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

    // Audit R25: F6 switches the field typed into, wherever the keyboard
    // is on the page, and says which unit is typed in now.
    Shortcut {
        sequence: "F6"
        context: Qt.WindowShortcut
        enabled: page.keysHere
        onActivated: page.switchField()
    }
    // (Here and not in the Shortcut, whose ApplicationWindow has no window.)
    function switchField() {
        converter.activeField = 1 - converter.activeField
        const picker = converter.activeField === 0 ? fromPicker : toPicker
        if (page.window)
            page.window.announce(qsTr("Typing in %1").arg(picker.displayText))
    }

    component ValueField: CalcKey {
        id: field
        property int index
        readonly property bool activeField: converter.activeField === index
        command: "field" + index
        text: index === 0 ? converter.fromValue : converter.toValue
        kind: "flat"
        textAlignment: Text.AlignLeft
        textScale: activeField ? 3.0 : 2.4
        // Audit R43: named by role, not by place: the field typed into is
        // the input, and it says so as a checked state too.
        Accessible.name: (activeField ? qsTr("Input value %1") : qsTr("Output value %1")).arg(text)
        toggle: true
        on: activeField
        onClicked: converter.activeField = index
        signal menuRequested(point position)
        TapHandler {
            acceptedButtons: Qt.RightButton
            onTapped: (eventPoint) => field.menuRequested(eventPoint.position)
        }
        contentItem: Label {
            objectName: "fieldValue"
            leftPadding: 8
            text: field.text
            color: theme.foreground
            font.pixelSize: Math.max(8, Math.round(Math.min(theme.fontSize * field.textScale, field.height * 0.8)))
            font.weight: field.activeField ? Font.Bold : Font.Normal
            fontSizeMode: Text.Fit
            minimumPixelSize: 6
            verticalAlignment: Text.AlignVCenter
            wrapMode: Text.NoWrap
        }
    }

    // The unit lists change when the category changes or rates arrive; set
    // the shown unit again afterwards, whichever signal came first.
    Connections {
        target: converter
        function onUnitsChanged() {
            Qt.callLater(() => {
                if (!fromPicker || !toPicker)
                    return
                fromPicker.currentIndex = Qt.binding(() => converter.fromUnit)
                toPicker.currentIndex = Qt.binding(() => converter.toUnit)
            })
        }
    }

    readonly property real fieldHeight: Math.round(Math.max(theme.fontSize * 3.2, Math.min(theme.fontSize * 5, page.height * 0.11)))

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 4
        spacing: 2

        ValueField {
            id: fromField
            index: 0
            onMenuRequested: (position) => page.displayMenuRequested(0, fromField, position)
            Layout.fillWidth: true
            Layout.preferredHeight: page.fieldHeight
        }
        UnitPicker {
            id: fromPicker
            objectName: "key_unit0"
            Layout.preferredWidth: Math.min(parent.width, theme.fontSize * 22)
            model: converter.currentUnits
            textRole: "name"
            currentIndex: converter.fromUnit
            // Choosing an item overwrites currentIndex; bind it back to the
            // converter so category changes keep updating it.
            onActivated: (index) => {
                converter.fromUnit = index
                currentIndex = Qt.binding(() => converter.fromUnit)
            }
            Accessible.name: converter.activeField === 0 ? qsTr("Input unit") : qsTr("Output unit")
        }
        ValueField {
            id: toField
            index: 1
            onMenuRequested: (position) => page.displayMenuRequested(1, toField, position)
            Layout.fillWidth: true
            Layout.preferredHeight: page.fieldHeight
        }
        UnitPicker {
            id: toPicker
            objectName: "key_unit1"
            Layout.preferredWidth: Math.min(parent.width, theme.fontSize * 22)
            model: converter.currentUnits
            textRole: "name"
            currentIndex: converter.toUnit
            // Choosing an item overwrites currentIndex; bind it back to the
            // converter so category changes keep updating it.
            onActivated: (index) => {
                converter.toUnit = index
                currentIndex = Qt.binding(() => converter.toUnit)
            }
            Accessible.name: converter.activeField === 1 ? qsTr("Input unit") : qsTr("Output unit")
        }

        // Windows's "About equal to" line, or for currencies the rate line.
        Column {
            Layout.fillWidth: true
            Layout.leftMargin: 8
            Layout.topMargin: 4
            spacing: 2
            visible: converter.isCurrency ? converter.currencyRatio !== "" : converter.suggestions.length > 0

            Label {
                width: parent.width
                text: converter.isCurrency ? converter.currencyRatio : qsTr("About equal to")
                color: converter.isCurrency ? theme.foreground : theme.muted
                font.pixelSize: Math.round(theme.fontSize * 1.0)
                elide: Text.ElideRight
            }
            Label {
                objectName: "suggestions"
                width: parent.width
                visible: !converter.isCurrency
                text: converter.suggestions.join("    ")
                color: theme.foreground
                font.pixelSize: Math.round(theme.fontSize * 1.05)
                wrapMode: Text.Wrap
                maximumLineCount: 2
                elide: Text.ElideRight
            }
        }

        // Currency footer: when the rates are from, or what went wrong, and
        // a link to fetch new ones.
        // In a narrow window the line wraps onto a second one, so the date of
        // the rates, at its end, is never cut off.
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.max(Math.round(theme.fontSize * 2.2), ratesStatus.implicitHeight + 4)
            visible: converter.isCurrency

            Label {
                id: ratesStatus
                objectName: "ratesStatus"
                anchors.left: parent.left
                anchors.leftMargin: 8
                anchors.right: updateRates.left
                anchors.verticalCenter: parent.verticalCenter
                text: converter.ratesStatus !== "" ? converter.ratesStatus : converter.ratesDate
                color: converter.ratesStatus !== "" && !converter.ratesLoading ? theme.error : theme.muted
                font.pixelSize: Math.round(theme.fontSize * 0.95)
                wrapMode: Text.Wrap
                maximumLineCount: 2
                elide: Text.ElideRight
            }
            CalcKey {
                id: updateRates
                command: "updaterates"
                text: qsTr("Update rates")
                kind: "flat"
                textScale: 0.95
                textColor: theme.accent
                anchors.right: parent.right
                height: parent.height
                width: Math.min(parent.width / 2, theme.fontSize * 9)
                // Audit R44: a Tab stop; Space or Enter fetches. While the
                // rates load it keeps the keyboard it has and does nothing.
                tabStop: true
                enabled: !converter.ratesLoading || activeFocus
                onClicked: if (!converter.ratesLoading) converter.refreshRates()
            }
        }

        // 0.12.0: no tabs, but the last conversions kept ("Add to list",
        // Enter, Ctrl+Enter or copying a value), with Copy and Save as.
        SheetBar {
            id: sheetBar
            Layout.fillWidth: true
            Layout.preferredHeight: implicitHeight
            Layout.topMargin: 2
            list: sheets.converter
            mode: "converter"
            keepKey: true
        }
        SheetTape {
            id: sheetTape
            Layout.fillWidth: true
            Layout.preferredHeight: implicitHeight
            rows: Math.max(1, Math.min(3, Math.floor(page.height / 220)))
            list: sheets.converter
            bar: sheetBar
            hint: qsTr("Enter or “Add to list” keeps the conversion shown here")
        }

        KeyPad {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: theme.fontSize * 8
            columns: 3
            engine: converter
            onActivated: (command) => converter.press(command)
            keys: [
                {c: "", t: "", n: "", blank: true},
                {c: "CE", t: "CE", n: qsTr("Clear entry")},
                {c: "back", t: "⌫", n: qsTr("Backspace")},
                {c: "7", t: "7", n: qsTr("Seven"), k: "digit"},
                {c: "8", t: "8", n: qsTr("Eight"), k: "digit"},
                {c: "9", t: "9", n: qsTr("Nine"), k: "digit"},
                {c: "4", t: "4", n: qsTr("Four"), k: "digit"},
                {c: "5", t: "5", n: qsTr("Five"), k: "digit"},
                {c: "6", t: "6", n: qsTr("Six"), k: "digit"},
                {c: "1", t: "1", n: qsTr("One"), k: "digit"},
                {c: "2", t: "2", n: qsTr("Two"), k: "digit"},
                {c: "3", t: "3", n: qsTr("Three"), k: "digit"},
                {c: "negate", t: "±", n: qsTr("Positive negative"), k: "digit"},
                {c: "0", t: "0", n: qsTr("Zero"), k: "digit"},
                {c: ".", t: ".", n: qsTr("Decimal separator"), k: "digit"}
            ]
        }
    }
}
