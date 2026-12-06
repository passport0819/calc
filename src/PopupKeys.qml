import QtQuick
import QtQuick.Controls

// Where the keyboard is while a popup is open (0.15.0, for screen readers).
// Before, a popup never took the keyboard, so a screen reader did not notice
// that one had opened, nor which. This item takes the keyboard when its
// popup opens, carries the popup's name, and hands every key on to `target`,
// where the keys went before (the window's key handler, or the control the
// popup belongs to): the keys work as they did. When the popup closes, the
// keyboard goes back to where it was, unless something else took it
// meanwhile (a mode chosen in the navigation pane moves it itself).
Item {
    id: keys

    // The popup this item lies in; it must have focus: true.
    required property var popup
    // Where the keys go on to.
    property Item target: ApplicationWindow.window?.typingTarget ?? null
    // What a screen reader says when the popup opens.
    property string name

    focus: true
    Accessible.role: Accessible.Dialog
    Accessible.name: name
    Accessible.focusable: true
    Keys.forwardTo: target ? [target] : []

    // What had the keyboard before the popup opened.
    property Item before: null
    // The window, kept from the opening: a closed popup is no longer in it.
    property var window: null
    Connections {
        target: keys.popup
        function onAboutToShow() {
            keys.window = keys.ApplicationWindow.window
            keys.before = keys.window ? keys.window.activeFocusItem : null
        }
        // Once Qt has put the keyboard somewhere after the popup closed,
        // which it does after this signal.
        function onClosed() { Qt.callLater(keys.giveBack) }
    }
    function giveBack() {
        const item = before
        const window = keys.window
        before = null
        if (!window || !item || !item.visible || !item.enabled || keys.popup.visible)
            return
        // Back only from where Qt puts the keyboard after a popup (the
        // window's content) or from this popup; never from a field that was
        // given the keyboard on purpose meanwhile.
        const now = window.activeFocusItem
        if (!now || now === window.typingTarget || now === window.contentItem || now === keys)
            item.forceActiveFocus()
    }
}
