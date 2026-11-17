import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Standard mode: a notepad of calculations above the memory row and
// Windows's 6 × 4 keypad. Every line shows its result on the right as it is
// typed; a line "Rent = 850" names its result for the lines below. The keys
// write into the line with the cursor. Under the notepad, the line with the
// cursor shows how calc read it, why it was not understood, or a question.
Item {
    id: page

    property bool showMemoryListKey: true
    property bool blocked: false
    signal openMemoryList()

    // The keyboard goes here in Standard mode (Main.qml's restoreKeyFocus).
    readonly property alias editor: editor

    function closePopups() { return false }

    // Applies a calculator key to the text. A key that rewrites part of a
    // line (x², √, 1/x, ±, typing over a selection) takes two Ctrl+Z steps:
    // QML's text edit has no way to group a removal and an insertion.
    function applyKey(command) {
        const hasSelection = editor.selectionEnd > editor.selectionStart
        const r = notepad.applyKey(command, editor.cursorPosition,
                                   hasSelection ? editor.selectionStart : -1,
                                   hasSelection ? editor.selectionEnd : -1)
        if (r.start === undefined)
            return
        replaceText(r.start, r.end, r.text, r.cursor)
    }

    function replaceText(start, end, text, cursor) {
        if (end > start)
            editor.remove(start, end)
        if (text.length > 0)
            editor.insert(start, text)
        editor.cursorPosition = cursor
        editor.forceActiveFocus()
    }

    function insertAtCursor(text) {
        const hasSelection = editor.selectionEnd > editor.selectionStart
        const start = hasSelection ? editor.selectionStart : editor.cursorPosition
        const end = hasSelection ? editor.selectionEnd : start
        replaceText(start, end, text, start + text.length)
    }

    Connections {
        target: notepad
        function onInsertRequested(text) { page.insertAtCursor(text) }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 4
        spacing: 4

        Rectangle {
            id: sheet
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: theme.fontSize * 6
            Layout.preferredHeight: page.height * 0.42
            color: "transparent"
            radius: Math.min(6, theme.radius)
            border.width: theme.borderWidth
            border.color: Qt.rgba(theme.borderColor.r, theme.borderColor.g, theme.borderColor.b,
                                  editor.activeFocus ? theme.hoverBorderAlpha : theme.normalBorderAlpha)

            Flickable {
                id: flick
                objectName: "notepadFlick"
                anchors.fill: parent
                anchors.margins: theme.borderWidth
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                contentWidth: width
                contentHeight: editor.implicitHeight
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                // Three lines of text per mouse wheel notch.
                FastWheel { view: flick; row: editor.cursorRectangle.height > 0 ? editor.cursorRectangle.height : 22 }

                // The results take the right part; the text wraps before it.
                // A number may take up to 45 %, so it never loses digits or
                // shrinks more than it has to; what the AI made of a line
                // widens the column to a third at most and is shortened in
                // the middle beyond that (the full one shows on hover).
                readonly property real resultWidth: Math.round(Math.min(width * 0.45,
                    Math.max(theme.fontSize * 5, results.widestResult + 16, Math.min(width / 3, results.widest + 16))))

                TextArea.flickable: TextArea {
                    id: editor
                    objectName: "notepad"
                    wrapMode: TextEdit.Wrap
                    textFormat: TextEdit.PlainText
                    selectByMouse: true
                    persistentSelection: false
                    font.family: theme.fontFamily
                    font.pixelSize: Math.round(theme.fontSize * 1.35)
                    color: theme.foreground
                    selectionColor: theme.selection
                    selectedTextColor: theme.foreground
                    placeholderText: qsTr("Type a calculation, e.g. 5 kg in lb or Rent = 850")
                    placeholderTextColor: theme.muted
                    leftPadding: 10
                    topPadding: 8
                    bottomPadding: 8
                    rightPadding: flick.resultWidth + 12
                    background: null
                    Accessible.name: qsTr("Notepad")
                    // Behind help, the navigation pane or a sheet nothing is typed.
                    // (Switching readOnly instead would move the cursor to the end.)
                    // Escape and F1 still reach the window.
                    Keys.onPressed: (event) => {
                        if (page.blocked && event.key !== Qt.Key_Escape && event.key !== Qt.Key_F1)
                            event.accepted = true
                    }

                    // Coming back from another mode the text is set again and
                    // the cursor stands at its start for a moment. That is
                    // not leaving the line being typed: it would go to the
                    // AI and into the history (fixed in 0.6.2).
                    property bool restoring: false
                    Component.onCompleted: {
                        restoring = true
                        text = notepad.text
                        cursorPosition = text.length
                        restoring = false
                        notepad.edit(text, cursorPosition)
                    }
                    // Text and cursor together: the line being typed is
                    // known while the lines are calculated.
                    onTextChanged: if (!restoring) notepad.edit(text, cursorPosition)
                    onCursorPositionChanged: if (!restoring) notepad.cursorLine = notepad.lineAt(cursorPosition)
                    // Keeps the line with the cursor in view.
                    onCursorRectangleChanged: {
                        const r = cursorRectangle
                        if (r.y < flick.contentY)
                            flick.contentY = Math.max(0, r.y - topPadding)
                        else if (r.y + r.height > flick.contentY + flick.height)
                            flick.contentY = r.y + r.height + bottomPadding - flick.height
                    }
                }

                // The result of every line, beside the line's first row.
                Item {
                    id: results
                    // The widest result now shown; the column narrows again when
                    // a long result goes away.
                    property real widest: 0
                    // The same without the AI's notes.
                    property real widestResult: 0
                    // The line being typed only widens the column. Its result
                    // comes and goes with every key ("12 *" has none, "12 * 3"
                    // has one); a column following it would rewrap the whole
                    // text each time and the cursor would jump between the
                    // text and the results (0.6.2, seen in a 390 px window).
                    // It narrows again once the cursor leaves the line.
                    property int heldLine: -1
                    property int heldCount: -1
                    property real heldWidest: 0
                    property real heldResult: 0
                    function measure() {
                        let w = 0
                        let r = 0
                        const line = notepad.cursorLine
                        if (line !== heldLine || resultRepeater.count !== heldCount || editor.length === 0) {
                            heldLine = line
                            heldCount = resultRepeater.count
                            heldWidest = 0
                            heldResult = 0
                        }
                        for (let i = 0; i < resultRepeater.count; ++i) {
                            const item = resultRepeater.itemAt(i)
                            const iw = item && (item.text !== "" || item.aiText !== "") ? item.implicitWidth + item.aiWidth : 0
                            const ir = item && item.text !== "" ? item.implicitWidth : 0
                            if (i === line && editor.activeFocus) {
                                heldWidest = Math.max(heldWidest, iw)
                                heldResult = Math.max(heldResult, ir)
                            } else {
                                w = Math.max(w, iw)
                                r = Math.max(r, ir)
                            }
                        }
                        widest = Math.max(w, heldWidest)
                        widestResult = Math.max(r, heldResult)
                    }
                    Connections {
                        target: notepad
                        function onCursorLineChanged() { Qt.callLater(results.measure) }
                    }
                    x: flick.width - flick.resultWidth - 8
                    width: flick.resultWidth
                    height: editor.height

                    Repeater {
                        id: resultRepeater
                        model: notepad.lines
                        onCountChanged: Qt.callLater(results.measure)

                        Label {
                            id: resultLabel
                            required property var modelData
                            required property int index
                            objectName: "result_" + index
                            readonly property string lineState: modelData.state
                            readonly property bool current: index === notepad.cursorLine
                            width: results.width
                            y: {
                                // Depends on everything that moves or rewraps the lines; the
                                // notepad may lag the text by one change.
                                editor.text; editor.width; editor.rightPadding; editor.font.pixelSize
                                editor.contentHeight; notepad.lines
                                return editor.positionToRectangle(Math.min(notepad.lineStart(index), editor.length)).y
                            }
                            height: Math.round(editor.font.pixelSize * 1.4)
                            // A currency result carries the date of its rates, pale.
                            readonly property string ratesShort: modelData.ratesShort || ""
                            textFormat: Text.StyledText
                            text: {
                                if (lineState === "ok" || lineState === "partial") {
                                    const value = String(modelData.result).replace(/&/g, "&amp;").replace(/</g, "&lt;")
                                    return ratesShort === "" ? value
                                         : value + "<font color=\"" + theme.muted + "\"> · " + ratesShort + "</font>"
                                }
                                return lineState === "question" ? "?"
                                     : lineState === "asking" ? "…"
                                     : lineState === "error" ? (current ? "" : "⚠")
                                     : ""
                            }
                            color: lineState === "error" ? theme.error
                                   : lineState === "question" || lineState === "asking" ? theme.accent
                                   : theme.foreground
                            opacity: lineState === "partial" ? 0.45 : 1
                            font.family: theme.fontFamily
                            font.pixelSize: editor.font.pixelSize
                            font.weight: lineState === "ok" ? Font.DemiBold : Font.Normal
                            horizontalAlignment: Text.AlignRight
                            verticalAlignment: Text.AlignTop
                            fontSizeMode: Text.HorizontalFit
                            minimumPixelSize: 6
                            elide: Text.ElideNone
                            Accessible.name: lineState === "ok" || lineState === "partial"
                                             ? qsTr("Line %1 is %2").arg(index + 1).arg(modelData.result)
                                               + (modelData.rates ? ", " + modelData.rates : "")
                                             : text
                            onImplicitWidthChanged: Qt.callLater(results.measure)

                            // What the AI made of the line, left of the result and
                            // smaller: the line calc understood ("AI 240 * 19% =") or,
                            // without a number, why ("AI: no calculation"). Seen without
                            // putting the cursor in the line.
                            readonly property string aiText: modelData.ai === true && modelData.aiLine
                                                             ? String(modelData.aiLine) + " ="
                                                             : (modelData.aiNote || "")
                            readonly property real aiWidth: aiText === "" ? 0 : aiLabel.implicitWidth + 8
                            Label {
                                id: aiLabel
                                objectName: "aiNote_" + resultLabel.index
                                visible: resultLabel.aiText !== ""
                                anchors.right: parent.right
                                anchors.rightMargin: resultLabel.text === "" ? 0 : resultLabel.paintedWidth + 8
                                anchors.baseline: parent.baseline
                                width: Math.min(implicitWidth, Math.max(0, resultLabel.width - anchors.rightMargin))
                                textFormat: Text.StyledText
                                text: {
                                    const t = resultLabel.aiText.replace(/&/g, "&amp;").replace(/</g, "&lt;")
                                    return resultLabel.modelData.ai === true
                                           ? "<font color=\"" + theme.accent + "\"><b>AI</b></font> " + t : t
                                }
                                color: resultLabel.lineState === "asking" ? theme.accent : theme.muted
                                font.family: theme.fontFamily
                                font.pixelSize: Math.round(editor.font.pixelSize * 0.72)
                                horizontalAlignment: Text.AlignRight
                                elide: Text.ElideMiddle
                                // Shortened: the whole note on hover.
                                HoverHandler { id: aiHover }
                                ToolTip.visible: aiHover.hovered && aiLabel.truncated
                                ToolTip.text: resultLabel.modelData.ai === true ? "AI " + resultLabel.aiText : resultLabel.aiText
                                Accessible.name: resultLabel.modelData.ai === true
                                                 ? qsTr("AI read line %1 as %2").arg(resultLabel.index + 1).arg(resultLabel.modelData.aiLine)
                                                 : resultLabel.aiText
                                onImplicitWidthChanged: Qt.callLater(results.measure)
                            }
                        }
                    }
                }

                // Clicks on the empty part below the text put the cursor at the end.
                MouseArea {
                    y: editor.implicitHeight
                    width: flick.width
                    height: Math.max(0, flick.height - editor.implicitHeight)
                    onClicked: {
                        editor.cursorPosition = editor.length
                        editor.forceActiveFocus()
                    }
                }
            }
        }

        // How the line with the cursor was read, or what calc asks about it.
        Item {
            id: infoBar
            objectName: "infoBar"
            Layout.fillWidth: true
            Layout.preferredHeight: Math.round(theme.fontSize * (question ? 4.6 : 2.2))
            readonly property var line: notepad.current
            readonly property bool question: line.state === "question"
            readonly property var ask: question ? line.questions[0] : null

            Label {
                id: readAs
                objectName: "readAs"
                visible: !infoBar.question
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.leftMargin: 8
                anchors.rightMargin: infoBar.line.ai === true ? Math.round(theme.fontSize * 5) : 8
                text: {
                    const l = infoBar.line
                    if (l.state === "error")
                        return l.aiHint ? qsTr("%1 · leave the line to ask the AI").arg(l.message) : l.message
                    if (l.state === "asking")
                        return qsTr("asking the AI…")
                    if ((l.state === "ok" || l.state === "partial") && l.readAs)
                        return (l.ai ? qsTr("AI read as: %1") : qsTr("read as: %1")).arg(l.readAs)
                               + (l.rates ? " · " + l.rates : "")
                    return ""
                }
                color: infoBar.line.state === "error" ? theme.error
                       : infoBar.line.ai || infoBar.line.state === "asking" ? theme.accent : theme.muted
                font.weight: infoBar.line.ai ? Font.DemiBold : Font.Normal
                font.pixelSize: Math.round(theme.fontSize * 1.0)
                // In the middle, so the date of the rates at the end stays whole.
                elide: Text.ElideMiddle
                Accessible.name: text
            }

            // A line the AI read: one click puts calc's own line in its place.
            CalcKey {
                objectName: "useAiLine"
                visible: !infoBar.question && infoBar.line.ai === true
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.rightMargin: 4
                command: "useAiLine"
                kind: "flat"
                text: "AI ✓"
                textScale: 0.85
                width: implicitContentWidth + 16
                height: Math.round(theme.fontSize * 1.8)
                Accessible.name: qsTr("Replace the line with the AI's reading")
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Replace the line with %1").arg(infoBar.line.aiLine || "")
                onClicked: {
                    const r = notepad.aiReplacement(notepad.cursorLine)
                    if (r.start !== undefined)
                        page.replaceText(r.start, r.end, r.text, r.cursor)
                }
            }

            // A remembered answer that decided this line, and a way to take it back.
            Row {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.rightMargin: 4
                spacing: 4
                visible: !infoBar.question
                Repeater {
                    model: infoBar.question ? [] : (infoBar.line.remembered || [])
                    CalcKey {
                        required property var modelData
                        command: "forget_" + modelData.key
                        kind: "flat"
                        text: modelData.label + "  ✕"
                        textScale: 0.85
                        width: Math.min(implicitContentWidth + 16, infoBar.width * 0.5)
                        height: Math.round(theme.fontSize * 1.8)
                        Accessible.name: qsTr("Forget: %1").arg(modelData.label)
                        onClicked: notepad.forget(modelData.key)
                    }
                }
            }

            Column {
                visible: infoBar.question
                anchors.fill: parent
                anchors.leftMargin: 8
                anchors.rightMargin: 4
                spacing: 2

                Row {
                    spacing: 8
                    height: Math.round(theme.fontSize * 2)
                    Label {
                        anchors.verticalCenter: parent.verticalCenter
                        text: infoBar.ask ? qsTr("What does %1 mean?").arg(infoBar.ask.subject) : ""
                        color: theme.foreground
                        font.pixelSize: Math.round(theme.fontSize * 1.0)
                    }
                    CheckBox {
                        id: always
                        // A tick belongs to the question it was given for.
                        Connections {
                            target: infoBar
                            function onAskChanged() { always.checked = false }
                        }
                        objectName: "answerAlways"
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("always")
                        focusPolicy: Qt.NoFocus
                        padding: 0
                        font.pixelSize: Math.round(theme.fontSize * 1.0)
                        Accessible.name: qsTr("Remember the answer for all lines")
                    }
                }
                Row {
                    spacing: 6
                    height: Math.round(theme.fontSize * 2.2)
                    Repeater {
                        model: infoBar.ask ? infoBar.ask.options : []
                        CalcKey {
                            required property var modelData
                            required property int index
                            command: "answer_" + modelData
                            kind: "op"
                            text: infoBar.ask.labels[index]
                            textScale: 0.95
                            width: Math.min((infoBar.width - 20) / 2, implicitContentWidth + 20)
                            height: Math.round(theme.fontSize * 2.1)
                            onClicked: {
                                // The answer removes this button; nothing may follow it.
                                const remember = always.checked
                                const key = infoBar.ask.key
                                const option = modelData
                                always.checked = false
                                editor.forceActiveFocus()
                                notepad.answer(notepad.cursorLine, key, option, remember)
                            }
                        }
                    }
                }
            }
        }

        MemoryRow {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.round(theme.fontSize * 2.6)
            engine: calc
            showListKey: page.showMemoryListKey
            notepadMode: true
            onOpenList: page.openMemoryList()
        }

        KeyPad {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: page.height * 0.45
            columns: 4
            onActivated: (command) => page.applyKey(command)
            keys: [
                {c: "%", t: "%", n: qsTr("Percent")},
                {c: "CE", t: "CE", n: qsTr("Clear line")},
                {c: "C", t: "C", n: qsTr("Clear notepad")},
                {c: "back", t: "⌫", n: qsTr("Backspace")},
                {c: "inverse", t: "1/x", n: qsTr("Reciprocal")},
                {c: "square", t: "x²", n: qsTr("Square")},
                {c: "sqrt", t: "√x", n: qsTr("Square root")},
                {c: "/", t: "÷", n: qsTr("Divide by")},
                {c: "7", t: "7", n: qsTr("Seven"), k: "digit"},
                {c: "8", t: "8", n: qsTr("Eight"), k: "digit"},
                {c: "9", t: "9", n: qsTr("Nine"), k: "digit"},
                {c: "*", t: "×", n: qsTr("Multiply by")},
                {c: "4", t: "4", n: qsTr("Four"), k: "digit"},
                {c: "5", t: "5", n: qsTr("Five"), k: "digit"},
                {c: "6", t: "6", n: qsTr("Six"), k: "digit"},
                {c: "-", t: "−", n: qsTr("Minus")},
                {c: "1", t: "1", n: qsTr("One"), k: "digit"},
                {c: "2", t: "2", n: qsTr("Two"), k: "digit"},
                {c: "3", t: "3", n: qsTr("Three"), k: "digit"},
                {c: "+", t: "+", n: qsTr("Plus")},
                {c: "negate", t: "±", n: qsTr("Positive negative"), k: "digit"},
                {c: "0", t: "0", n: qsTr("Zero"), k: "digit"},
                {c: ".", t: ".", n: qsTr("Decimal separator"), k: "digit"},
                {c: "=", t: "=", n: qsTr("Equals, new line"), k: "accent"}
            ]
        }
    }
}
