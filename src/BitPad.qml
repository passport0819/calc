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
            Accessible.name: qsTr("Bit %1, %2").arg(index).arg(set ? qsTr("set") : qsTr("clear"))
            onClicked: programmer.toggleBit(index)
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
