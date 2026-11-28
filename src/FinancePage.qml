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
