import QtQuick

// Small line icons drawn in the theme's text color, so they follow the theme
// without image files: menu, history, trash, keypad, bits.
Canvas {
    id: glyph

    property string name
    property color color: theme.foreground

    implicitWidth: theme.fontSize * 1.4
    implicitHeight: theme.fontSize * 1.4
    onColorChanged: requestPaint()
    onNameChanged: requestPaint()
    onWidthChanged: requestPaint()
    onHeightChanged: requestPaint()

    onPaint: {
        const ctx = getContext("2d")
        ctx.reset()
        const s = Math.min(width, height)
        if (s <= 0)
            return
        ctx.save()
        ctx.translate((width - s) / 2, (height - s) / 2)
        ctx.strokeStyle = glyph.color
        ctx.fillStyle = glyph.color
        ctx.lineWidth = Math.max(1, s / 12)
        ctx.lineCap = "round"
        ctx.lineJoin = "round"
        ctx.beginPath()
        if (name === "menu") {
            for (let i = 0; i < 3; ++i) {
                const y = s * (0.25 + i * 0.25)
                ctx.moveTo(s * 0.15, y)
                ctx.lineTo(s * 0.85, y)
            }
            ctx.stroke()
        } else if (name === "history") {
            ctx.arc(s / 2, s / 2, s * 0.38, 0, Math.PI * 2)
            ctx.moveTo(s / 2, s * 0.25)
            ctx.lineTo(s / 2, s / 2)
            ctx.lineTo(s * 0.68, s * 0.62)
            ctx.stroke()
        } else if (name === "trash") {
            ctx.moveTo(s * 0.18, s * 0.27)
            ctx.lineTo(s * 0.82, s * 0.27)
            ctx.moveTo(s * 0.4, s * 0.27)
            ctx.lineTo(s * 0.42, s * 0.15)
            ctx.lineTo(s * 0.58, s * 0.15)
            ctx.lineTo(s * 0.6, s * 0.27)
            ctx.moveTo(s * 0.26, s * 0.27)
            ctx.lineTo(s * 0.31, s * 0.85)
            ctx.lineTo(s * 0.69, s * 0.85)
            ctx.lineTo(s * 0.74, s * 0.27)
            ctx.moveTo(s * 0.43, s * 0.4)
            ctx.lineTo(s * 0.44, s * 0.72)
            ctx.moveTo(s * 0.57, s * 0.4)
            ctx.lineTo(s * 0.56, s * 0.72)
            ctx.stroke()
        } else if (name === "keypad") {
            const d = s * 0.11
            for (let r = 0; r < 3; ++r)
                for (let c = 0; c < 3; ++c)
                    ctx.rect(s * (0.2 + c * 0.25) - d / 2 + d / 2, s * (0.2 + r * 0.25), d, d)
            ctx.fill()
        } else if (name === "bits") {
            for (let c = 0; c < 4; ++c) {
                const x = s * (0.16 + c * 0.2)
                if (c % 2 === 0) {
                    ctx.moveTo(x + s * 0.06, s * 0.3)
                    ctx.lineTo(x + s * 0.06, s * 0.7)
                } else {
                    ctx.ellipse(x, s * 0.3, s * 0.12, s * 0.4)
                }
            }
            ctx.stroke()
        }
        ctx.restore()
    }
}
