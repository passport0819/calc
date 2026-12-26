import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Settings of the AI fallback of the notepad: on or off, and the OpenRouter
// key, which goes straight into the keyring and is never shown again.
Popup {
    id: dialog
    objectName: "aiSettings"
    parent: Overlay.overlay
    modal: true
    dim: true
    padding: 16
    width: Math.min(parent ? parent.width - 32 : 420, Math.round(theme.fontSize * 34))
    x: parent ? Math.round((parent.width - width) / 2) : 0
    y: parent ? Math.round((parent.height - height) / 3) : 0
    closePolicy: Popup.CloseOnPressOutside | Popup.CloseOnEscape
    // Asked about only from the first opening on: a locked keyring wants to be
    // unlocked, which starting calc is no reason for.
    property bool asked: false
    readonly property bool hasKey: asked && notepad.aiHasKey
    // aiHasKey first: reading it asks, and a store that answers at once has.
    readonly property bool keyKnown: asked && (notepad.aiHasKey || notepad.aiKeyKnown)
    // Unlike help and the flyouts it takes the keyboard: Esc closes it, and
    // typing or pasting goes into the key field, never into the notepad or
    // the number behind it (a key pasted there would be saved with the
    // notepad). Closing gives the keyboard back (Main.qml).
    focus: true
    readonly property alias keyTarget: keyField
    // Ready for typing as soon as it shows, not only after its opening
    // animation: what is typed meanwhile must not be lost or go elsewhere.
    onAboutToShow: {
        // Another calc window may have switched the AI on or off (0.12.1),
        // or saved or removed the key.
        notepad.syncAiSwitch()
        notepad.lookUpAiKey()
        asked = true
        keyField.text = ""
        // Audit R11: a message from an earlier try is not about now.
        keyState.text = ""
        keyField.forceActiveFocus()
    }
    // Audit R24, R37: what became of Save and Remove is said too, not only
    // shown (the keyboard stays in the key field).
    function say(text) {
        const win = ApplicationWindow.window
        if (text !== "" && win && typeof win.announce === "function")
            win.announce(text)
    }
    onClosed: keyField.text = ""

    background: Rectangle {
        color: theme.surface
        radius: Math.min(8, theme.radius)
        border.width: theme.borderWidth
        border.color: Qt.rgba(theme.borderColor.r, theme.borderColor.g, theme.borderColor.b, theme.normalBorderAlpha)
    }

    contentItem: ColumnLayout {
        spacing: 10
        // Audit R24: the dialog's name, read out with the key field that
        // has the keyboard (Qt takes no Accessible.name on a Popup).
        Accessible.role: Accessible.Dialog
        Accessible.name: qsTr("AI for sentences")

        Label {
            text: qsTr("AI for sentences")
            color: theme.foreground
            font.pixelSize: Math.round(theme.fontSize * 1.3)
            font.weight: Font.DemiBold
        }

        CheckBox {
            id: enabledBox
            objectName: "aiEnabled"
            Layout.fillWidth: true
            text: qsTr("Ask an AI when calc does not understand a line")
            checked: notepad.aiEnabled
            onToggled: notepad.aiEnabled = checked
        }

        Label {
            objectName: "aiNotSaved"
            Layout.fillWidth: true
            visible: !notepad.settingsSaved
            wrapMode: Text.WordWrap
            color: theme.error
            text: qsTr("The settings could not be saved: after a restart your choices may be as they were before.")
        }

        Label {
            objectName: "aiPrivacy"
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: theme.muted
            font.pixelSize: Math.round(theme.fontSize * 0.95)
            // Says no more than Ai::mask and Ai::clean do (since 0.8.0):
            // numbers in digits and clear number words ("zwölf", "twenty")
            // are hidden, other words are not (the article, a clock time:
            // words that are no amount there), and the few unit spellings
            // with a digit that Ai::clean lets through (m2, m², CO2 …) go as
            // typed, wherever they stand ("BMW M3" too); any other digit, or
            // number words calc cannot read as numbers ("zehn zwanzig"),
            // keep the line here.
            text: qsTr("Only when you leave a line calc did not understand, its wording goes to openrouter.ai. "
                       + "Every number, written in digits or as a word, is replaced by N1, N2 … first and stays on "
                       + "this computer; other words go as typed (also “ein” or a clock time like “halb drei”), "
                       + "and so do unit spellings with a digit "
                       + "such as m2, m3 or CO2. A line with other digits calc cannot replace is not sent at all, "
                       + "nor one with number words calc cannot read as numbers. "
                       + "Calc calculates the AI's reading itself. "
                       + "Providers based in China are never used. Model: %1")
                  .arg(notepad.aiModel)
        }

        Label {
            id: keyLabel
            objectName: "aiKeyState"
            Layout.fillWidth: true
            // A locked keyring answers once the user has unlocked it.
            color: dialog.hasKey || !dialog.keyKnown ? theme.foreground : theme.error
            text: dialog.hasKey ? qsTr("OpenRouter key: saved in the keyring")
                  : dialog.keyKnown ? qsTr("OpenRouter key: none yet")
                                       : qsTr("OpenRouter key: asking the keyring…")
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            TextField {
                id: keyField
                objectName: "aiKeyField"
                // Audit R24: the placeholder is only a description, and Qt
                // gives a password field no name at all (QQuickAccessibleAttached::name
                // returns nothing for one, Qt 6.12): the label above it,
                // "OpenRouter key: …", labels it instead.
                Accessible.labelledBy: keyLabel
                Layout.fillWidth: true
                echoMode: TextInput.Password
                inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText
                placeholderText: dialog.hasKey ? qsTr("Paste a new key to replace it") : qsTr("Paste your OpenRouter key")
                // Enter in an empty field does nothing (it must never
                // remove the saved key).
                onAccepted: if (keyField.text.trim().length > 0) saveButton.clicked()
                // An Alt combination types nothing here: with the window's
                // Alt+1 … Alt+6 off behind the dialog, a TextField would
                // take Alt+1 as "1", unseen in the masked field, and save it
                // with the key. AltGr ("@", "€" on a German keyboard) is not
                // Alt: it arrives without the Alt modifier, or with the
                // group switch one, and still types. So does a character
                // typed with Ctrl and Alt together, which is how some
                // layouts deliver AltGr.
                Keys.onPressed: (event) => {
                    const altGr = event.key === Qt.Key_AltGr || (event.modifiers & Qt.GroupSwitchModifier)
                                || ((event.modifiers & Qt.ControlModifier) && !(event.modifiers & Qt.MetaModifier)
                                    && /^[^\u0000-\u001f\u007f-\u009f]+$/.test(event.text))
                    if ((event.modifiers & Qt.AltModifier) && !altGr)
                        event.accepted = true
                }
            }
            Button {
                id: saveButton
                objectName: "aiKeySave"
                text: qsTr("Save")
                enabled: keyField.text.trim().length > 0
                onClicked: {
                    const saved = notepad.setAiKey(keyField.text)
                    keyState.text = saved ? "" : qsTr("The keyring did not accept the key.")
                    keyField.text = ""
                    dialog.say(saved ? qsTr("Key saved in the keyring") : keyState.text)
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Label {
                id: keyState
                objectName: "aiKeyMessage"
                Layout.fillWidth: true
                color: theme.error
                wrapMode: Text.WordWrap
            }
            Button {
                objectName: "aiKeyRemove"
                text: qsTr("Remove key")
                flat: true
                visible: dialog.hasKey
                // Audit R11: a keyring that refuses says so; the key stays.
                onClicked: {
                    const removed = notepad.removeAiKey()
                    keyState.text = removed ? "" : qsTr("The keyring did not remove the key.")
                    dialog.say(removed ? qsTr("Key removed from the keyring") : keyState.text)
                }
            }
            Button {
                text: qsTr("Close")
                flat: true
                onClicked: dialog.close()
            }
        }
    }
}
