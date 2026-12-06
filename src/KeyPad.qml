import QtQuick

// A grid of CalcKeys laid out by hand: every cell has the same size and the
// keys are placed by index, so they can never overlap or leave the pad.
//
// keys: [{c: command, t: label, n: accessible name, k: kind, c2/t2/n2: the
// key's second function, toggle: true for a key switched on and off (2nd,
// hyp: on while `second` or in activeCommands), blank: true for an empty
// cell}]
Item {
    id: pad

    property var keys: []
    property int columns: 4
    property int rows: Math.ceil(keys.length / columns)
    property real spacing: Math.max(2, Math.round(theme.fontSize / 4))
    // The engine whose disabledCommands grey keys out.
    property var engine: null
    // Shows the second functions (the Scientific 2nd key).
    property bool second: false
    // Commands that are always greyed out here (e.g. "." in Programmer).
    property var forceDisabled: []
    // Replaces a key by command: {"C": {c: "CE", t: "CE", n: "Clear entry"}}.
    property var overrides: ({})
    // Text appended to a key's label, e.g. the open-parenthesis count.
    property var badges: ({})
    // Commands drawn as switched-on toggles.
    property var activeCommands: []

    signal activated(string command)

    readonly property real cellWidth: (width - (columns - 1) * spacing) / columns
    readonly property real cellHeight: (height - (rows - 1) * spacing) / rows

    Repeater {
        model: pad.keys

        CalcKey {
            id: cell
            required property var modelData
            required property int index

            readonly property var replacement: pad.overrides[modelData.c]
            readonly property bool alternate: pad.second && modelData.c2 !== undefined

            command: replacement ? replacement.c : alternate ? modelData.c2 : modelData.c
            text: (replacement ? replacement.t : alternate ? modelData.t2 : modelData.t)
                  + (pad.badges[command] || "")
            Accessible.name: replacement ? replacement.n : alternate ? modelData.n2 : modelData.n
            kind: modelData.k || "op"
            toggle: modelData.toggle === true
            active: (modelData.toggle === true && pad.second) || pad.activeCommands.indexOf(command) >= 0
            visible: modelData.blank !== true

            x: (index % pad.columns) * (pad.cellWidth + pad.spacing)
            y: Math.floor(index / pad.columns) * (pad.cellHeight + pad.spacing)
            width: pad.cellWidth
            height: pad.cellHeight

            enabled: modelData.blank !== true
                     && !(pad.engine && pad.engine.disabledCommands.indexOf(command) >= 0)
                     && pad.forceDisabled.indexOf(command) < 0
            onClicked: pad.activated(command)
        }
    }
}
