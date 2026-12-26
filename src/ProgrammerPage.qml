import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Programmer mode: the value in HEX, DEC, OCT and BIN at once (click a row to
// type in that radix), word size, Bitwise and Bit shift flyouts, and either
// Windows's 5 × 6 keypad or the bit-toggling keypad.
Item {
    id: page

    property bool showMemoryListKey: true
    signal openMemoryList()

    property bool bitPad: false
    // The bit the keyboard has reached on the bit keypad, kept while the
    // keypad is away.
    property int bitCursor: 0

    // F10 opens the "⋯" menu (0.12.1).
    function openSheetMenu() { sheetBar.openMenu() }
    function closePopups() {
        if (sheetBar.closePopups() || sheetTape.closePopups())
            return true
        const wasOpen = bitwiseFlyout.visible || shiftFlyout.visible
        bitwiseFlyout.close()
        shiftFlyout.close()
        return wasOpen
    }

    // 0.12.0: the window's sheet keys (Ctrl+T, Ctrl+W, Ctrl+Shift+T,
    // Ctrl+PgUp/PgDn) and its check for an open question.
    readonly property bool sheetDialogOpen: sheetBar.sheetDialogOpen
    function addSheet() { sheetBar.addSheet() }
    function closeCurrentSheet() { sheetBar.closeCurrentSheet() }
    function reopenSheet() { sheetBar.reopenSheet() }
    function stepSheet(step) { sheetBar.stepSheet(step) }
    // As many rows of calculations as the page has room for besides its keys.
    // Where the number ends on the page: the history sheet of a narrow
    // window starts below it, so the number stays in view (0.12.0: the
    // sheets above it moved it down).
    readonly property real numberBottom: numberDisplay.y + numberDisplay.height + 4
    // One row of the sheet's list per 250 pixels (not 200 as in Simple and
    // Scientific): its six rows of keys stay large enough to hit in the
    // smallest window (about 23 instead of 19 pixels at 320 x 500).
    readonly property int tapeRows: Math.max(1, Math.min(4, Math.floor(page.height / 250)))

    readonly property real rowHeight: Math.round(theme.fontSize * 2.5)
    readonly property bool rotating: programmer.shiftMode === "rotate" || programmer.shiftMode === "rotatecarry"

    // Audit R23: the shift modes, in the flyout's order.
    readonly property var shiftModes: [
        {mode: "arithmetic", t: qsTr("Arithmetic shift")},
        {mode: "logical", t: qsTr("Logical shift")},
        {mode: "rotate", t: qsTr("Rotate circular shift")},
        {mode: "rotatecarry", t: qsTr("Rotate through carry circular shift")}
    ]
    readonly property int shiftModeIndex: {
        for (let i = 0; i < shiftModes.length; ++i)
            if (shiftModes[i].mode === programmer.shiftMode)
                return i
        return 0
    }
    // The entry of the open shift flyout the arrows have reached.
    property int markedShift: 0

    // Audit R23: the keys of the open shift flyout. The arrows move between
    // the modes, Space or Enter picks the marked one, Tab and Shift+Tab
    // close it and go on from its button; true when the key was for it.
    // Only the unmodified keys are its own: Shift+Enter still evaluates and
    // other modified keys go on to the window's key handler.
    function shiftFlyoutKey(event) {
        const key = event.key
        if (key === Qt.Key_Tab || key === Qt.Key_Backtab) {
            shiftFlyout.close()
            shiftButton.nextItemInFocusChain(key === Qt.Key_Tab).forceActiveFocus(Qt.TabFocusReason)
            return true
        }
        if ((event.modifiers & ~Qt.KeypadModifier) !== Qt.NoModifier)
            return false
        if (key === Qt.Key_Down || key === Qt.Key_Right) {
            markedShift = Math.min(shiftModes.length - 1, markedShift + 1)
            return true
        }
        if (key === Qt.Key_Up || key === Qt.Key_Left) {
            markedShift = Math.max(0, markedShift - 1)
            return true
        }
        if (key === Qt.Key_Home || key === Qt.Key_End) {
            markedShift = key === Qt.Key_Home ? 0 : shiftModes.length - 1
            return true
        }
        if (key === Qt.Key_Return || key === Qt.Key_Enter || key === Qt.Key_Space) {
            if (!event.isAutoRepeat) {
                programmer.shiftMode = shiftModes[markedShift].mode
                shiftFlyout.close()
            }
            return true
        }
        return false
    }

    // Where the open shift flyout hands its keys (PopupKeys): first to
    // shiftFlyoutKey, then, as before, to the window's key handler, so
    // digits and Esc still do what they did.
    Item {
        id: shiftFlyoutKeys
        readonly property var window: ApplicationWindow.window
        Keys.forwardTo: window?.typingTarget ? [shiftFlyoutChooser, window.typingTarget] : [shiftFlyoutChooser]
    }
    Item {
        id: shiftFlyoutChooser
        Keys.onPressed: (event) => { event.accepted = page.shiftFlyoutKey(event) }
    }
    // Each time it opens, the flyout starts on the mode chosen.
    Connections {
        target: shiftFlyout
        function onAboutToShow() { page.markedShift = page.shiftModeIndex }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 4
        spacing: 4

        // 0.12.0: the sheets of this mode and the calculations of the one
        // shown, newest at the bottom.
        SheetBar {
            id: sheetBar
            Layout.fillWidth: true
            Layout.preferredHeight: implicitHeight
            list: sheets.programmer
            mode: "programmer"
        }
        SheetTape {
            id: sheetTape
            Layout.fillWidth: true
            Layout.preferredHeight: implicitHeight
            list: sheets.programmer
            bar: sheetBar
            rows: page.tapeRows
            hint: qsTr("Calculations finished with = are listed here")
        }

        NumberDisplay {
            id: numberDisplay
            Layout.fillWidth: true
            Layout.preferredHeight: Math.round(Math.max(theme.fontSize * 4.5, Math.min(theme.fontSize * 9, page.height * 0.16)))
            maximumSize: theme.fontSize * 3.4
            // Binary is shown in groups of four, so it wraps between groups.
            wrap: programmer.radix === 2
            expression: programmer.expression
            value: programmer.display
        }

        Column {
            id: radixRows
            Layout.fillWidth: true
            Layout.preferredHeight: Math.round(theme.fontSize * 1.9) * 4

            Repeater {
                model: [
                    {name: "HEX", radix: 16, n: qsTr("Hexadecimal")},
                    {name: "DEC", radix: 10, n: qsTr("Decimal")},
                    {name: "OCT", radix: 8, n: qsTr("Octal")},
                    {name: "BIN", radix: 2, n: qsTr("Binary")}
                ]

                CalcKey {
                    id: radixRow
                    required property var modelData
                    readonly property bool selected: programmer.radix === modelData.radix
                    readonly property string value: modelData.radix === 16 ? programmer.hex
                                                   : modelData.radix === 10 ? programmer.dec
                                                   : modelData.radix === 8 ? programmer.oct : programmer.bin
                    command: "radix" + modelData.name
                    kind: "flat"
                    width: radixRows.width
                    height: Math.round(theme.fontSize * 1.9)
                    enabled: !programmer.error || selected
                    // 0.15.0: one of four, like the shift modes: a screen
                    // reader hears which radix is being typed in.
                    Accessible.role: Accessible.RadioButton
                    Accessible.name: modelData.n + " " + value
                    toggle: true
                    on: selected
                    onClicked: programmer.press(modelData.name)

                    contentItem: Item {
                        Rectangle {
                            // The accent bar marks the radix being typed in.
                            width: 3
                            height: parent.height * 0.6
                            anchors.verticalCenter: parent.verticalCenter
                            color: theme.accent
                            visible: radixRow.selected
                            radius: Math.min(2, theme.radius)
                        }
                        Label {
                            id: radixName
                            x: 8
                            width: theme.fontSize * 3
                            height: parent.height
                            text: radixRow.modelData.name
                            color: radixRow.selected ? theme.foreground : theme.muted
                            font.pixelSize: Math.round(theme.fontSize * 1.0)
                            font.weight: radixRow.selected ? Font.DemiBold : Font.Normal
                            verticalAlignment: Text.AlignVCenter
                        }
                        Label {
                            objectName: "radixValue"
                            anchors.left: radixName.right
                            anchors.right: parent.right
                            height: parent.height
                            text: radixRow.value
                            color: theme.foreground
                            font.pixelSize: Math.round(theme.fontSize * 1.05)
                            // Long binary values wrap to two lines and shrink
                            // rather than being cut off.
                            wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                            maximumLineCount: 2
                            fontSizeMode: Text.Fit
                            minimumPixelSize: 5
                            verticalAlignment: Text.AlignVCenter
                        }
                    }
                }
            }
        }

        Item {
            id: toolbar
            Layout.fillWidth: true
            Layout.preferredHeight: page.rowHeight
            readonly property int count: page.showMemoryListKey ? 5 : 4
            readonly property real cell: width / count

            CalcKey {
                command: "fullpad"
                kind: "flat"
                active: !page.bitPad
                toggle: true
                // Audit R23: a Tab stop; Space or Enter presses it. Keys it
                // does not use go up to the window's key handler by
                // themselves (not first, where Enter would be "=").
                tabStop: true
                Keys.forwardTo: []
                Accessible.role: Accessible.RadioButton
                width: toolbar.cell
                height: parent.height
                Accessible.name: qsTr("Full keypad")
                contentItem: Item {
                    Glyph {
                        anchors.centerIn: parent
                        name: "keypad"
                        color: page.bitPad ? theme.foreground : theme.accentForeground
                        width: Math.min(parent.height, theme.fontSize * 1.5)
                        height: width
                    }
                }
                onClicked: page.bitPad = false
            }
            CalcKey {
                command: "bitpad"
                kind: "flat"
                active: page.bitPad
                toggle: true
                tabStop: true
                Keys.forwardTo: []
                Accessible.role: Accessible.RadioButton
                x: toolbar.cell
                width: toolbar.cell
                height: parent.height
                Accessible.name: qsTr("Bit toggling keypad")
                contentItem: Item {
                    Glyph {
                        anchors.centerIn: parent
                        name: "bits"
                        color: page.bitPad ? theme.accentForeground : theme.foreground
                        width: Math.min(parent.height, theme.fontSize * 1.5)
                        height: width
                    }
                }
                onClicked: page.bitPad = true
            }
            CalcKey {
                command: "wordsize"
                text: programmer.wordSizeName
                kind: "flat"
                textScale: 1.05
                x: toolbar.cell * 2
                width: toolbar.cell
                height: parent.height
                enabled: !programmer.error
                Accessible.name: qsTr("Word size %1").arg(programmer.wordSizeName)
                onClicked: programmer.cycleWordSize()
            }
            CalcKey {
                command: "MS"
                text: "MS"
                kind: "flat"
                textScale: 1.05
                x: toolbar.cell * 3
                width: toolbar.cell
                height: parent.height
                enabled: programmer.disabledCommands.indexOf("MS") < 0
                Accessible.name: qsTr("Memory store")
                onClicked: programmer.memoryAction("MS", -1)
            }
            CalcKey {
                command: "memlist"
                text: "M▾"
                kind: "flat"
                textScale: 1.05
                visible: page.showMemoryListKey
                x: toolbar.cell * 4
                width: toolbar.cell
                height: parent.height
                enabled: programmer.memory.length > 0 && !programmer.error
                Accessible.name: qsTr("Open memory flyout")
                onClicked: page.openMemoryList()
            }
        }

        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: page.rowHeight

            CalcKey {
                id: bitwiseButton
                command: "bitwise"
                text: qsTr("Bitwise") + " ▾"
                kind: "flat"
                textScale: 1.05
                width: parent.width / 2
                height: parent.height
                enabled: !programmer.error
                Accessible.name: qsTr("Bitwise")
                onClicked: bitwiseFlyout.toggle()
            }
            CalcKey {
                id: shiftButton
                command: "bitshift"
                text: qsTr("Bit shift") + " ▾"
                kind: "flat"
                textScale: 1.05
                x: parent.width / 2
                width: parent.width / 2
                height: parent.height
                enabled: !programmer.error
                // Audit R23: a Tab stop that says the mode chosen; Space or
                // Enter opens the flyout, where the arrows choose.
                tabStop: true
                Keys.forwardTo: []
                Accessible.name: qsTr("Bit shift, %1").arg(page.shiftModes[page.shiftModeIndex].t)
                onClicked: shiftFlyout.toggle()
            }
        }

        KeyPad {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: !page.bitPad
            columns: 5
            engine: programmer
            // Programmer numbers are integers: the point is always greyed out.
            forceDisabled: ["."]
            overrides: ({
                "C": programmer.inputEmpty ? {c: "C", t: "C", n: qsTr("Clear")}
                                           : {c: "CE", t: "CE", n: qsTr("Clear entry")},
                "lsh": page.rotating ? {c: "lsh", t: "RoL", n: qsTr("Rotate left")}
                                     : {c: "lsh", t: "<<", n: qsTr("Left shift")},
                "rsh": page.rotating ? {c: "rsh", t: "RoR", n: qsTr("Rotate right")}
                                     : {c: "rsh", t: ">>", n: qsTr("Right shift")}
            })
            onActivated: (command) => programmer.press(command)
            keys: [
                {c: "hexA", t: "A", n: "A", k: "digit"},
                {c: "lsh", t: "<<", n: qsTr("Left shift")},
                {c: "rsh", t: ">>", n: qsTr("Right shift")},
                {c: "C", t: "C", n: qsTr("Clear")},
                {c: "back", t: "⌫", n: qsTr("Backspace")},

                {c: "hexB", t: "B", n: "B", k: "digit"},
                {c: "(", t: "(", n: qsTr("Left parenthesis")},
                {c: ")", t: ")", n: qsTr("Right parenthesis")},
                {c: "mod", t: "%", n: qsTr("Modulo")},
                {c: "/", t: "÷", n: qsTr("Divide by")},

                {c: "hexC", t: "C", n: "C", k: "digit"},
                {c: "7", t: "7", n: qsTr("Seven"), k: "digit"},
                {c: "8", t: "8", n: qsTr("Eight"), k: "digit"},
                {c: "9", t: "9", n: qsTr("Nine"), k: "digit"},
                {c: "*", t: "×", n: qsTr("Multiply by")},

                {c: "hexD", t: "D", n: "D", k: "digit"},
                {c: "4", t: "4", n: qsTr("Four"), k: "digit"},
                {c: "5", t: "5", n: qsTr("Five"), k: "digit"},
                {c: "6", t: "6", n: qsTr("Six"), k: "digit"},
                {c: "-", t: "−", n: qsTr("Minus")},

                {c: "hexE", t: "E", n: "E", k: "digit"},
                {c: "1", t: "1", n: qsTr("One"), k: "digit"},
                {c: "2", t: "2", n: qsTr("Two"), k: "digit"},
                {c: "3", t: "3", n: qsTr("Three"), k: "digit"},
                {c: "+", t: "+", n: qsTr("Plus")},

                {c: "hexF", t: "F", n: "F", k: "digit"},
                {c: "negate", t: "±", n: qsTr("Positive negative"), k: "digit"},
                {c: "0", t: "0", n: qsTr("Zero"), k: "digit"},
                {c: ".", t: ".", n: qsTr("Decimal separator"), k: "digit"},
                {c: "=", t: "=", n: qsTr("Equals"), k: "accent"}
            ]
        }

        // Only while it is shown: its 64 keys follow every change of the
        // number (0.17.0: hidden, they took four fifths of each key press).
        Loader {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: page.bitPad
            active: page.bitPad
            sourceComponent: BitPad {
                cursor: page.bitCursor
                onCursorChanged: page.bitCursor = cursor
            }
        }
    }

    Flyout {
        id: bitwiseFlyout
        name: qsTr("Bitwise")
        anchorItem: bitwiseButton
        preferredWidth: theme.fontSize * 22

        contentItem: KeyPad {
            implicitHeight: Math.round(theme.fontSize * 6)
            columns: 3
            engine: programmer
            keys: [
                {c: "and", t: "AND", n: qsTr("And")},
                {c: "or", t: "OR", n: qsTr("Or")},
                {c: "not", t: "NOT", n: qsTr("Not")},
                {c: "nand", t: "NAND", n: qsTr("Nand")},
                {c: "nor", t: "NOR", n: qsTr("Nor")},
                {c: "xor", t: "XOR", n: qsTr("Exclusive or")}
            ]
            onActivated: (command) => {
                programmer.press(command)
                bitwiseFlyout.close()
            }
        }
    }

    Flyout {
        id: shiftFlyout
        name: qsTr("Bit shift")
        anchorItem: shiftButton
        preferredWidth: theme.fontSize * 24
        keyTarget: shiftFlyoutKeys
        // A screen reader hears the mode the arrows have reached.
        keysName: page.markedShift === page.shiftModeIndex
                  ? qsTr("%1, %2, chosen").arg(name).arg(page.shiftModes[page.markedShift].t)
                  : qsTr("%1, %2").arg(name).arg(page.shiftModes[page.markedShift].t)

        contentItem: Column {
            spacing: 2
            Repeater {
                model: page.shiftModes
                CalcKey {
                    required property var modelData
                    required property int index
                    // The entry the arrows have reached, while the keyboard is in the flyout.
                    ring: shiftFlyout.keysHere && page.markedShift === index
                    readonly property bool chosen: programmer.shiftMode === modelData.mode
                    command: "shift_" + modelData.mode
                    // A radio mark in front, filled for the chosen mode.
                    text: (chosen ? "◉  " : "○  ") + modelData.t
                    kind: "flat"
                    textScale: 1.0
                    textAlignment: Text.AlignLeft
                    textColor: chosen ? theme.accent : theme.foreground
                    width: shiftFlyout.availableWidth
                    height: Math.round(theme.fontSize * 2.4)
                    Accessible.role: Accessible.RadioButton
                    Accessible.name: modelData.t
                    Accessible.checked: chosen
                    onClicked: {
                        programmer.shiftMode = modelData.mode
                        shiftFlyout.close()
                    }
                }
            }
        }
    }
}
