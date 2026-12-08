import QtQuick
import QtQuick.Controls

// The bit-toggling keypad: 64 bits in four rows of 16, grouped in nibbles,
// with the position of each nibble's lowest bit underneath. Bits above the
// word size are greyed out, as in Windows.
Item {
    id: pad

    readonly property real nibbleGap: Math.max(4, theme.fontSize * 0.6)
    readonly property real bitWidth: (width - 3 * nibbleGap) / 16
    readonly property real rowHeight: height / 4
    readonly property real keyHeight: Math.min(rowHeight * 0.62, bitWidth * 1.6)
    readonly property real labelHeight: rowHeight - keyHeight

    // Audit R23: the pad is one Tab stop. The arrows move between the bits
    // as they are laid out (← one bit up, ↑ sixteen bits up), Space or
    // Enter toggles the bit reached; every other key goes up to the
    // window's key handler, so digits still type. A screen reader hears
    // the bit reached and whether it is set.
    objectName: "bitGrid"
    readonly property bool tabStop: true
    activeFocusOnTab: true
    property int cursor: 0
    // The bit reached, never above the word size.
    readonly property int bit: Math.max(0, Math.min(cursor, programmer.wordSize - 1))
    readonly property bool bitSet: programmer.bits.length > bit && programmer.bits[bit] === true
    Accessible.role: Accessible.Button
    Accessible.name: qsTr("Bit %1, %2").arg(bit).arg(bitSet ? qsTr("set") : qsTr("clear"))
    Accessible.description: qsTr("Arrows choose a bit, Space toggles it")
    Accessible.focusable: true
    Keys.onPressed: (event) => {
        const step = {}
        step[Qt.Key_Left] = 1
        step[Qt.Key_Right] = -1
        step[Qt.Key_Up] = 16
        step[Qt.Key_Down] = -16
        const move = step[event.key]
        if (move !== undefined && (event.modifiers & ~Qt.KeypadModifier) === Qt.NoModifier) {
            const to = pad.bit + move
            if (to >= 0 && to < programmer.wordSize)
                pad.cursor = to
            event.accepted = true
        } else if ((event.key === Qt.Key_Space || event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                   && (event.modifiers & ~Qt.KeypadModifier) === Qt.NoModifier) {
            if (!event.isAutoRepeat && !programmer.error)
                programmer.toggleBit(pad.bit)
            event.accepted = true
        }
    }

    Repeater {
        model: 64

        CalcKey {
            id: bit
            required property int index
            readonly property int column: 15 - index % 16
            readonly property int row: 3 - Math.floor(index / 16)
            readonly property bool set: programmer.bits.length > index && programmer.bits[index] === true

            command: "bit" + index
            text: set ? "1" : "0"
            kind: "flat"
            textScale: 1.2
            textColor: set ? theme.accent : theme.foreground
            x: column * pad.bitWidth + Math.floor(column / 4) * pad.nibbleGap
            y: row * pad.rowHeight
            width: pad.bitWidth
            height: pad.keyHeight
            enabled: index < programmer.wordSize && !programmer.error
            // The bit the arrows have reached, while the pad has the keyboard.
            ring: pad.activeFocus && pad.bit === index
            Accessible.name: qsTr("Bit %1, %2").arg(index).arg(set ? qsTr("set") : qsTr("clear"))
            // A click also moves the ring there, so the next Space toggles
            // the bit clicked, not the one the arrows had reached.
            onClicked: {
                pad.cursor = index
                programmer.toggleBit(index)
            }
        }
    }

    Repeater {
        // One label per nibble: 60, 56, ... 0.
        model: 16

        Label {
            required property int index
            readonly property int lowestBit: index * 4
            readonly property int column: 15 - lowestBit % 16
            readonly property int row: 3 - Math.floor(lowestBit / 16)
            x: column * pad.bitWidth + Math.floor(column / 4) * pad.nibbleGap
            y: row * pad.rowHeight + pad.keyHeight
            width: pad.bitWidth
            height: pad.labelHeight
            text: lowestBit
            color: theme.muted
            opacity: lowestBit < programmer.wordSize ? 1 : 0.35
            font.pixelSize: Math.max(6, Math.round(theme.fontSize * 0.85))
            fontSizeMode: Text.Fit
            minimumPixelSize: 5
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignTop
        }
    }
}
