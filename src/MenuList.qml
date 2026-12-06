import QtQuick
import QtQuick.Controls

// The list of a menu's entries, as the Material style draws it, with the
// menu's title as its name (0.15.0): Qt takes no Accessible.name on a Menu
// itself, so a screen reader would hear "menu" without saying which.
ListView {
    // The menu this is the content of.
    required property var menu

    implicitHeight: contentHeight
    model: menu.contentModel
    interactive: Window.window ? contentHeight + menu.topPadding + menu.bottomPadding > menu.height : false
    clip: true
    currentIndex: menu.currentIndex
    ScrollIndicator.vertical: ScrollIndicator {}

    Accessible.role: Accessible.PopupMenu
    Accessible.name: menu.title
}
