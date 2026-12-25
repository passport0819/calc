import QtQuick.Controls
import QtQuick.Controls.Material

// A menu entry without a tick and without a submenu: the style would make
// a tick box and an arrow for every one of them, never shown, and calc makes
// all its menus with their page (0.17.0).
MenuItem {
    indicator: null
    arrow: null
}
