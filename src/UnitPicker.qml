import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// A drop-down of units (or the converter's and date mode's other choices),
// drawn flat like Windows. A click never gives it the keyboard; Tab does:
// the arrows choose, Space and Enter open the list. The window's key handler
// gets every key first, so typed digits still go to the display.
ComboBox {
    id: picker

    readonly property bool tabStop: true
    focusPolicy: Qt.TabFocus
    Keys.forwardTo: ApplicationWindow.window?.typingTarget ? [ApplicationWindow.window.typingTarget] : []
    // The drop-down itself opens with Space only. It takes the choice when
    // Enter is released, so the list opens no earlier than that.
    property bool enterDown: false
    Keys.onPressed: (event) => {
        if (picker.searchKey(event)) {
            event.accepted = true
            return
        }
        searched = ""
        // As with the calendar: Tab closes the open list and goes on. It
        // closes at once: after fading out Qt would give the keyboard back
        // to the drop-down.
        if (popup.visible && (event.key === Qt.Key_Tab || event.key === Qt.Key_Backtab)) {
            const fade = popup.exit
            popup.exit = null
            popup.close()
            popup.exit = fade
            picker.nextItemInFocusChain(event.key === Qt.Key_Tab).forceActiveFocus(Qt.TabFocusReason)
            event.accepted = true
            return
        }
        if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && !popup.visible) {
            enterDown = true
            event.accepted = true
        }
    }
    Keys.onReleased: (event) => {
        if (!enterDown || event.isAutoRepeat || (event.key !== Qt.Key_Return && event.key !== Qt.Key_Enter))
            return
        enterDown = false
        event.accepted = true
        popup.open()
    }

    // Typing looks for an entry: characters typed within a second of each
    // other together ("12" is 12, "mi" Miles); Qt takes each one alone. The
    // same letter again goes on to the next entry with it, as before. True
    // when the key was a character for this (Space opens the list).
    property string searched: ""
    Timer {
        id: searchEnd
        interval: 1000
        onTriggered: picker.searched = ""
    }
    function searchKey(event) {
        if ((event.modifiers & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier)) || event.text.length !== 1
                || event.text.charCodeAt(0) <= 32 || event.text.charCodeAt(0) === 127)
            return false
        const letter = event.text.toLowerCase()
        searched += letter
        searchEnd.restart()
        const from = popup.visible ? highlightedIndex : currentIndex
        let index = -1
        // An entry that is just what was typed goes first ("1" before "10").
        for (let i = 0; i < count && index < 0; ++i)
            if (textAt(i).toLowerCase() === searched)
                index = i
        if (index < 0)
            index = nextStartingWith(searched, searched.length > 1 ? from : from + 1)
        if (index < 0 && searched === letter.repeat(searched.length))
            index = nextStartingWith(letter, from + 1)
        if (index >= 0)
            goTo(index)
        return true
    }
    // The first entry from `from` on, then from the top, that starts so.
    function nextStartingWith(text, from) {
        for (let i = 0; i < count; ++i) {
            const at = (Math.max(0, from) + i) % count
            if (textAt(at).toLowerCase().startsWith(text))
                return at
        }
        return -1
    }
    // Marks an entry of the open list, or chooses it in the closed one. Qt
    // lets the mark move by single steps only, so the list and what is read
    // out follow once it has arrived (`marked`).
    property int marked: highlightedIndex
    function goTo(index) {
        if (!popup.visible) {
            if (index !== currentIndex) {
                currentIndex = index
                activated(index)
            }
            return
        }
        const steps = index - highlightedIndex
        marked = highlightedIndex
        for (let i = 0; i < Math.abs(steps); ++i)
            steps > 0 ? incrementCurrentIndex() : decrementCurrentIndex()
        marked = Qt.binding(() => picker.highlightedIndex)
    }
    flat: true
    hoverEnabled: true
    font.pixelSize: Math.round(theme.fontSize * 1.1)
    Material.roundedScale: theme.radius
    Material.background: theme.surface
    Material.foreground: theme.foreground
    Material.accent: theme.accent
    implicitHeight: Math.round(theme.fontSize * 2.8)
    topInset: 0
    bottomInset: 0

    background: Rectangle {
        radius: Math.min(4, theme.radius)
        color: picker.pressed ? Qt.rgba(theme.controlColor.r, theme.controlColor.g, theme.controlColor.b, theme.pressedFillAlpha)
             : picker.hovered ? Qt.rgba(theme.controlColor.r, theme.controlColor.g, theme.controlColor.b, theme.hoverFillAlpha)
             : "transparent"
        border.width: picker.activeFocus ? Math.max(2, theme.borderWidth) : picker.hovered ? theme.borderWidth : 0
        border.color: picker.activeFocus ? theme.accent
                    : Qt.rgba(theme.borderColor.r, theme.borderColor.g, theme.borderColor.b, theme.hoverBorderAlpha)
    }

    // The ComboBox already keeps the arrow's room in its own rightPadding, so
    // the label adds none; reserving it twice left the small date pickers
    // (Years, Months, Days) no room at all for their number.
    contentItem: Label {
        leftPadding: 8
        text: picker.displayText
        color: theme.foreground
        font: picker.font
        elide: Text.ElideRight
        verticalAlignment: Text.AlignVCenter
    }

    // The list of choices. Qt's own list moves a touchpad's small Wayland
    // steps one to one in pixels, which crawls through 150 currencies, so
    // the list takes the wheel itself: touchpad steps count four times, a
    // mouse wheel notch moves three rows.
    readonly property real touchpadFactor: 4

    // 0.15.0: the list takes the keyboard while open (PopupKeys), so a
    // screen reader hears it open; the keys still go to the drop-down,
    // which moves through the list as before. Each entry says whether it
    // is the unit chosen; otherwise it is Qt's own (Material) entry.
    popup.focus: true
    delegate: MenuItem {
        required property var model
        required property int index
        width: ListView.view.width
        // Review F-001: a plain list or a count has no text role.
        text: picker.textRole ? model[picker.textRole] : model.modelData
        Material.foreground: picker.currentIndex === index ? theme.accent : theme.foreground
        highlighted: picker.highlightedIndex === index
        hoverEnabled: picker.hoverEnabled
        Accessible.role: Accessible.ListItem
        Accessible.selected: picker.currentIndex === index
    }
    popup.contentItem: ListView {
        id: choices
        objectName: "choices"
        clip: true
        implicitHeight: contentHeight
        model: picker.delegateModel
        currentIndex: picker.marked
        highlightMoveDuration: 0
        boundsBehavior: Flickable.StopAtBounds
        ScrollIndicator.vertical: ScrollIndicator {}

        FastWheel {
            view: choices
            row: choices.count > 0 ? choices.contentHeight / choices.count : 40
            touchpadFactor: picker.touchpadFactor
        }
    }

    popup.background: Rectangle {
        color: theme.surface
        radius: Math.min(8, theme.radius)
        border.width: theme.borderWidth
        border.color: Qt.rgba(theme.borderColor.r, theme.borderColor.g, theme.borderColor.b, theme.normalBorderAlpha)

        PopupKeys {
            popup: picker.popup
            target: picker
            // Audit R42: the entry the arrows have reached is said too.
            name: picker.marked >= 0
                  ? qsTr("%1, %2").arg(picker.Accessible.name).arg(picker.textAt(picker.marked))
                  : picker.Accessible.name
        }
    }
}
