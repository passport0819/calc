import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Scientific mode: precedence and parentheses, the angle and F-E toggles, the
// Trigonometry and Function flyouts and Windows's 5 × 7 keypad with 2nd.
Item {
    id: page

    property bool showMemoryListKey: true
    signal openMemoryList()
    signal displayMenuRequested(Item item, point position)

    // The 2nd key of the keypad, and the 2nd/hyp toggles of the flyout.
    property bool second: false
    property bool trigSecond: false
    property bool trigHyperbolic: false

    // F10 opens the "⋯" menu (0.12.1).
    function openSheetMenu() { sheetBar.openMenu() }
    function closePopups() {
        if (sheetBar.closePopups() || sheetTape.closePopups())
            return true
        const wasOpen = trigFlyout.visible || functionFlyout.visible
        trigFlyout.close()
        functionFlyout.close()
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
    readonly property int tapeRows: Math.max(1, Math.min(4, Math.floor(page.height / 200)))

    function subscript(n) {
        const digits = "₀₁₂₃₄₅₆₇₈₉"
        return String(n).split("").map(d => digits[Number(d)]).join("")
    }

    // Audit R35: tanh and atanh have Ctrl+T and Ctrl+Shift+T in Windows,
    // which are the sheet keys here, and →deg has no key: Alt+T,
    // Alt+Shift+T and Shift+M (M is →dms). Only while the keyboard is on
    // the window's key handler, where the other keys of the mode work.
    readonly property bool keysHere: {
        const w = ApplicationWindow.window
        return !!w && !w.dialogOpen && w.activeFocusItem === w.typingTarget
    }
    function runKey(command) {
        if (calc.disabledCommands.indexOf(command) < 0)
            calc.press(command)
    }
    Shortcut { sequence: "Alt+T"; context: Qt.WindowShortcut; enabled: page.keysHere; onActivated: page.runKey("tanh") }
    Shortcut { sequence: "Alt+Shift+T"; context: Qt.WindowShortcut; enabled: page.keysHere; onActivated: page.runKey("atanh") }
    Shortcut { sequence: "Shift+M"; context: Qt.WindowShortcut; enabled: page.keysHere; onActivated: page.runKey("degrees") }

    function trigCommand(base) {
        return (trigSecond ? "a" : "") + base + (trigHyperbolic ? "h" : "")
    }

    function trigLabel(base) {
        return base + (trigHyperbolic ? "h" : "") + (trigSecond ? "⁻¹" : "")
    }

    function trigName(base) {
        const names = {sin: qsTr("sine"), cos: qsTr("cosine"), tan: qsTr("tangent"),
                       sec: qsTr("secant"), csc: qsTr("cosecant"), cot: qsTr("cotangent")}
        if (trigHyperbolic)
            return (trigSecond ? qsTr("Inverse hyperbolic %1") : qsTr("Hyperbolic %1")).arg(names[base])
        return (trigSecond ? qsTr("Arc %1") : "%1").arg(names[base])
    }

    readonly property real rowHeight: Math.round(theme.fontSize * 2.5)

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
            list: sheets.scientific
            mode: "scientific"
        }
        SheetTape {
            id: sheetTape
            Layout.fillWidth: true
            Layout.preferredHeight: implicitHeight
            list: sheets.scientific
            bar: sheetBar
            rows: page.tapeRows
            hint: qsTr("Calculations finished with = are listed here")
        }

        NumberDisplay {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.round(Math.max(theme.fontSize * 5, Math.min(theme.fontSize * 11, page.height * 0.2)))
            id: numberDisplay
            // A note about the last key ("No simple fraction") stands in the
            // expression line until the next key (FEAT-007).
            expression: calc.note !== "" ? calc.note : calc.expression
            value: calc.display
            onMenuRequested: (position) => page.displayMenuRequested(numberDisplay, position)
        }

        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: page.rowHeight

            CalcKey {
                command: "angle"
                text: calc.angleUnit
                kind: "flat"
                textScale: 1.05
                width: Math.min(parent.width / 2, theme.fontSize * 6)
                height: parent.height
                enabled: calc.disabledCommands.indexOf("angle") < 0
                Accessible.name: calc.angleUnit === "DEG" ? qsTr("Degrees toggle")
                               : calc.angleUnit === "RAD" ? qsTr("Radians toggle") : qsTr("Gradians toggle")
                onClicked: calc.press("angle")
            }
            CalcKey {
                command: "F-E"
                text: "F-E"
                kind: "flat"
                textScale: 1.05
                active: calc.feNotation
                toggle: true
                x: Math.min(parent.width / 2, theme.fontSize * 6)
                width: Math.min(parent.width / 2, theme.fontSize * 6)
                height: parent.height
                enabled: calc.disabledCommands.indexOf("F-E") < 0
                Accessible.name: qsTr("Scientific notation")
                onClicked: calc.press("F-E")
            }
        }

        MemoryRow {
            Layout.fillWidth: true
            Layout.preferredHeight: page.rowHeight
            engine: calc
            showListKey: page.showMemoryListKey
            onOpenList: page.openMemoryList()
        }

        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: page.rowHeight

            CalcKey {
                id: trigButton
                command: "trig"
                text: qsTr("Trigonometry") + " ▾"
                kind: "flat"
                textScale: 1.05
                width: parent.width / 2
                height: parent.height
                enabled: !calc.error
                Accessible.name: qsTr("Trigonometry")
                onClicked: trigFlyout.toggle()
            }
            CalcKey {
                id: functionButton
                command: "func"
                text: qsTr("Function") + " ▾"
                kind: "flat"
                textScale: 1.05
                x: parent.width / 2
                width: parent.width / 2
                height: parent.height
                enabled: !calc.error
                Accessible.name: qsTr("Function")
                onClicked: functionFlyout.toggle()
            }
        }

        KeyPad {
            Layout.fillWidth: true
            Layout.fillHeight: true
            columns: 5
            engine: calc
            second: page.second
            badges: ({"(": calc.openParens > 0 ? page.subscript(calc.openParens) : ""})
            // As on Windows and the Programmer page: the clear key is CE while
            // there is an entry to clear, so 5 + 37 CE 4 = keeps the 5 +.
            overrides: ({
                "C": calc.inputEmpty ? {c: "C", t: "C", n: qsTr("Clear")}
                                     : {c: "CE", t: "CE", n: qsTr("Clear entry")}
            })
            onActivated: (command) => {
                if (command === "second")
                    page.second = !page.second
                else
                    calc.press(command)
            }
            keys: [
                {c: "second", t: "2nd", n: qsTr("Second function"), toggle: true},
                {c: "pi", t: "π", n: qsTr("Pi")},
                {c: "e", t: "e", n: qsTr("Euler's number")},
                {c: "C", t: "C", n: qsTr("Clear")},
                {c: "back", t: "⌫", n: qsTr("Backspace")},

                {c: "square", t: "x²", n: qsTr("Square"), c2: "cube", t2: "x³", n2: qsTr("Cube")},
                {c: "inverse", t: "1/x", n: qsTr("Reciprocal")},
                {c: "abs", t: "|x|", n: qsTr("Absolute value")},
                {c: "EE", t: "exp", n: qsTr("Exponential")},
                {c: "mod", t: "mod", n: qsTr("Modulo")},

                {c: "sqrt", t: "√x", n: qsTr("Square root"), c2: "cuberoot", t2: "∛x", n2: qsTr("Cube root")},
                {c: "(", t: "(", n: qsTr("Left parenthesis")},
                {c: ")", t: ")", n: qsTr("Right parenthesis")},
                {c: "fact", t: "n!", n: qsTr("Factorial")},
                {c: "/", t: "÷", n: qsTr("Divide by")},

                {c: "pow", t: "xʸ", n: qsTr("X to the exponent"), c2: "root", t2: "ʸ√x", n2: qsTr("Y root of x")},
                {c: "7", t: "7", n: qsTr("Seven"), k: "digit"},
                {c: "8", t: "8", n: qsTr("Eight"), k: "digit"},
                {c: "9", t: "9", n: qsTr("Nine"), k: "digit"},
                {c: "*", t: "×", n: qsTr("Multiply by")},

                {c: "pow10", t: "10ˣ", n: qsTr("Ten to the exponent"), c2: "pow2", t2: "2ˣ", n2: qsTr("Two to the exponent")},
                {c: "4", t: "4", n: qsTr("Four"), k: "digit"},
                {c: "5", t: "5", n: qsTr("Five"), k: "digit"},
                {c: "6", t: "6", n: qsTr("Six"), k: "digit"},
                {c: "-", t: "−", n: qsTr("Minus")},

                {c: "log", t: "log", n: qsTr("Log"), c2: "logy", t2: "logᵧx", n2: qsTr("Log base y")},
                {c: "1", t: "1", n: qsTr("One"), k: "digit"},
                {c: "2", t: "2", n: qsTr("Two"), k: "digit"},
                {c: "3", t: "3", n: qsTr("Three"), k: "digit"},
                {c: "+", t: "+", n: qsTr("Plus")},

                {c: "ln", t: "ln", n: qsTr("Natural log"), c2: "exp", t2: "eˣ", n2: qsTr("E to the exponent")},
                {c: "negate", t: "±", n: qsTr("Positive negative"), k: "digit"},
                {c: "0", t: "0", n: qsTr("Zero"), k: "digit"},
                {c: ".", t: ".", n: qsTr("Decimal separator"), k: "digit"},
                {c: "=", t: "=", n: qsTr("Equals"), k: "accent"}
            ]
        }
    }

    Flyout {
        id: trigFlyout
        name: qsTr("Trigonometry")
        anchorItem: trigButton
        preferredWidth: theme.fontSize * 26

        contentItem: KeyPad {
            implicitHeight: Math.round(theme.fontSize * 6)
            columns: 4
            engine: calc
            activeCommands: (page.trigSecond ? ["trig2nd"] : []).concat(page.trigHyperbolic ? ["hyp"] : [])
            // The list itself never changes, so 2nd and hyp only relabel the
            // keys through overrides; a changing list would rebuild them all.
            keys: [
                {c: "trig2nd", t: "2nd", n: qsTr("Inverse function"), toggle: true},
                {c: "sin", t: "sin", n: qsTr("Sine")},
                {c: "cos", t: "cos", n: qsTr("Cosine")},
                {c: "tan", t: "tan", n: qsTr("Tangent")},
                {c: "hyp", t: "hyp", n: qsTr("Hyperbolic function"), toggle: true},
                {c: "sec", t: "sec", n: qsTr("Secant")},
                {c: "csc", t: "csc", n: qsTr("Cosecant")},
                {c: "cot", t: "cot", n: qsTr("Cotangent")}
            ]
            overrides: {
                const map = {}
                for (const base of ["sin", "cos", "tan", "sec", "csc", "cot"])
                    map[base] = {c: page.trigCommand(base), t: page.trigLabel(base), n: page.trigName(base)}
                map["trig2nd"] = {c: "trig2nd", t: "2nd", n: qsTr("Inverse function")}
                map["hyp"] = {c: "hyp", t: "hyp", n: qsTr("Hyperbolic function")}
                return map
            }
            onActivated: (command) => {
                if (command === "trig2nd") {
                    page.trigSecond = !page.trigSecond
                } else if (command === "hyp") {
                    page.trigHyperbolic = !page.trigHyperbolic
                } else {
                    calc.press(command)
                    trigFlyout.close()
                }
            }
        }
    }

    Flyout {
        id: functionFlyout
        name: qsTr("Function")
        anchorItem: functionButton
        preferredWidth: theme.fontSize * 22

        contentItem: KeyPad {
            implicitHeight: Math.round(theme.fontSize * 9)
            columns: 3
            engine: calc
            keys: [
                {c: "abs", t: "|x|", n: qsTr("Absolute value")},
                {c: "floor", t: "⌊x⌋", n: qsTr("Floor")},
                {c: "ceil", t: "⌈x⌉", n: qsTr("Ceiling")},
                {c: "rand", t: "rand", n: qsTr("Random")},
                {c: "dms", t: "→dms", n: qsTr("Degrees minutes seconds")},
                {c: "degrees", t: "→deg", n: qsTr("Degrees")},
                // FEAT-007: the number as a fraction and back (F), and its
                // prime factors in the expression line (Shift+F).
                {c: "frac", t: "a/b", n: qsTr("Fraction")},
                {c: "primes", t: "primes", n: qsTr("Prime factors")}
            ]
            onActivated: (command) => {
                calc.press(command)
                functionFlyout.close()
            }
        }
    }
}
