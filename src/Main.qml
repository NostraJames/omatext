import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 980
    height: 680
    minimumWidth: 640
    minimumHeight: 460
    // Opened from a notification, only that conversation's window shows.
    visible: backend.launchWindow === ""
    title: "Omatext"
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground
    // Text size from Settings; 14 px is Material's normal size, and the
    // fixed sizes below scale with it.
    font.pixelSize: Math.round(14 * backend.textScale)
    // The terminal look uses Omarchy's monospace font throughout.
    Binding on font.family {
        when: win.mono
        value: backend.monoFont
    }

    readonly property bool lazygit: backend.look === "lazygit"
    readonly property bool mono: backend.look === "terminal" || lazygit
    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property color secondary: theme.colors.light_foreground || theme.colors.muted || theme.foreground
    readonly property color panel: theme.colors.lighter_background || theme.colors.selection || theme.background
    readonly property bool connected: backend.state === "connected"
    readonly property var current: backend.currentKey !== "" ? backend.conversation(backend.currentKey) : null

    function statusText() {
        switch (backend.state) {
        case "connected": return qsTr("Connected to %1").arg(backend.phone)
        case "connecting": return qsTr("Connecting to %1…").arg(backend.phone)
        case "disconnected": return qsTr("Waiting for %1 to come in range").arg(backend.phone)
        case "forbidden": return qsTr("On the iPhone, open Settings > Bluetooth, tap ⓘ next to this computer, and turn on Show Notifications.")
        case "no-phone": return qsTr("Pair your iPhone with this computer in Bluetooth settings.")
        case "bluetooth-off": return qsTr("Bluetooth is off.")
        case "no-bluetooth": return qsTr("Bluetooth isn't available on this computer.")
        case "error": return qsTr("Couldn't reach the phone: %1").arg(backend.detail)
        case "no-service": return qsTr("The background service isn't running. Start it with: systemctl --user enable --now omatext")
        default: return qsTr("Starting…")
        }
    }

    function moveThread(step) {
        const threads = backend.threads
        if (threads.length === 0)
            return
        let index = threads.findIndex(t => t.key === backend.currentKey)
        index = Math.max(0, Math.min(threads.length - 1, index < 0 ? 0 : index + step))
        backend.select(threads[index].key)
    }

    function quit() {
        if (pane.draft.trim() !== "")
            discardDialog.open()
        else
            Qt.quit()
    }

    // Conversations in windows of their own, one per conversation.
    property var popouts: ({})
    Component { id: popoutComponent; ConversationWindow {} }
    function popOut(key) {
        const existing = popouts[key]
        if (existing) {
            existing.show()
            return
        }
        popouts[key] = popoutComponent.createObject(null, {
            conversation: backend.conversation(key),
            release: () => delete win.popouts[key]
        })
    }

    Component.onCompleted: if (backend.launchWindow !== "") popOut(backend.launchWindow)

    Connections {
        target: backend
        function onWindowRequested(key) { win.popOut(key) }
        function onRaiseRequested() {
            win.visible = true
            win.requestActivate()
            backend.focusWindow(win.title)
            pane.focusCompose()
        }
        function onCurrentChanged() { pane.focusCompose() }
    }

    // Omatext is mostly typed into, so every shortcut takes Ctrl, and none
    // fires while a dialog's field has the keyboard.
    readonly property bool dialogOpen: newDialog.opened || discardDialog.opened || settings.opened
    Shortcut { sequence: "Ctrl+N"; enabled: !win.dialogOpen; onActivated: newDialog.open() }
    Shortcut { sequences: ["Ctrl+Up", "Alt+Up"]; enabled: !win.dialogOpen; onActivated: win.moveThread(-1) }
    Shortcut { sequences: ["Ctrl+Down", "Alt+Down"]; enabled: !win.dialogOpen; onActivated: win.moveThread(1) }
    Shortcut { sequence: "Ctrl+O"; enabled: !win.dialogOpen && win.current !== null; onActivated: win.popOut(backend.currentKey) }
    Shortcut { sequence: "Ctrl+R"; enabled: !win.dialogOpen; onActivated: backend.reconnect() }
    Shortcut { sequence: "Ctrl+P"; enabled: !win.dialogOpen; onActivated: settings.open() }
    Shortcut { sequences: ["Ctrl+=", "Ctrl++"]; onActivated: backend.setTextScale(backend.textScale + 0.1) }
    Shortcut { sequence: "Ctrl+-"; onActivated: backend.setTextScale(backend.textScale - 0.1) }
    Shortcut { sequence: "Ctrl+0"; onActivated: backend.setTextScale(1) }
    Shortcut { sequences: ["F1", "Ctrl+?"]; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Ctrl+W"; enabled: !win.dialogOpen; onActivated: win.close() }
    Shortcut { sequence: "Ctrl+Q"; enabled: !win.dialogOpen; onActivated: win.quit() }

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        ColumnLayout {
          anchors.fill: parent
          spacing: 0

          RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            // Conversations.
            Rectangle {
                Layout.preferredWidth: 320
                Layout.fillHeight: true
                color: win.lazygit ? "transparent" : win.panel

                // Lazygit: a frame with its title on it, like a lazygit panel.
                Rectangle {
                    objectName: "listFrame"
                    anchors.fill: parent
                    anchors.margins: 4
                    visible: win.lazygit
                    z: 1
                    color: "transparent"
                    radius: 6
                    border.width: 1
                    border.color: theme.colors.muted || theme.colors.selection
                    Label {
                        x: 14
                        y: -height / 2
                        leftPadding: 4
                        rightPadding: 4
                        text: "[1]-" + qsTr("Chats")
                        color: theme.colors.muted || win.secondary
                        font.bold: true
                        background: Rectangle { color: theme.background }
                    }
                }

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: win.lazygit ? 8 : 0
                    spacing: 0

                    RowLayout {
                        visible: !win.lazygit
                        Layout.fillWidth: true
                        Layout.margins: 16
                        Layout.bottomMargin: 4
                        spacing: 0
                        Label {
                            Layout.fillWidth: true
                            text: qsTr("Messages")
                            font.pixelSize: Math.round(22 * backend.textScale)
                            font.bold: true
                        }
                        ToolButton {
                            objectName: "settingsButton"
                            text: "⚙"
                            font.pixelSize: Math.round(18 * backend.textScale)
                            focusPolicy: Qt.NoFocus
                            Material.roundedScale: theme.radius
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Settings (Ctrl+P)")
                            onClicked: settings.open()
                        }
                        ToolButton {
                            objectName: "newButton"
                            text: "+"
                            font.pixelSize: Math.round(20 * backend.textScale)
                            focusPolicy: Qt.NoFocus
                            Material.roundedScale: theme.radius
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("New conversation (Ctrl+N)")
                            onClicked: newDialog.open()
                        }
                    }

                    // Where the phone stands; a problem says how to fix it.
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.leftMargin: 16
                        Layout.rightMargin: 16
                        Layout.bottomMargin: 12
                        spacing: 8
                        Rectangle {
                            Layout.alignment: Qt.AlignTop
                            Layout.topMargin: 5
                            Layout.preferredWidth: 8
                            Layout.preferredHeight: 8
                            radius: 4
                            color: win.connected ? (theme.colors.green || theme.accent)
                                 : backend.state === "connecting" ? (theme.colors.yellow || theme.accent)
                                 : (theme.colors.red || theme.foreground)
                        }
                        Label {
                            objectName: "status"
                            Layout.fillWidth: true
                            text: win.statusText()
                            wrapMode: Text.Wrap
                            color: win.secondary
                            font.pixelSize: Math.round(13 * backend.textScale)
                        }
                    }

                    Label {
                        objectName: "contactsHint"
                        Layout.fillWidth: true
                        Layout.leftMargin: 32
                        Layout.rightMargin: 16
                        Layout.bottomMargin: 12
                        visible: win.connected && backend.contactsMissing
                        text: qsTr("To see names instead of numbers, turn on Sync Contacts next to this computer in the iPhone's Bluetooth settings, then press Ctrl+R.")
                        wrapMode: Text.Wrap
                        color: win.secondary
                        font.pixelSize: Math.round(12 * backend.textScale)
                    }

                    Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: theme.colors.selection }

                    ListView {
                        id: threadList
                        objectName: "threads"
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        model: backend.threads
                        ScrollBar.vertical: ScrollBar {}

                        delegate: Rectangle {
                            id: row
                            required property var modelData
                            readonly property bool unread: modelData.unread > 0
                            width: ListView.view.width
                            height: 64
                            color: modelData.key !== backend.currentKey ? "transparent"
                                 : win.lazygit ? Qt.alpha(theme.colors.blue || theme.accent, 0.5) : theme.colors.selection

                            // Unread conversations carry a dot in the margin.
                            Rectangle {
                                x: 6
                                anchors.verticalCenter: parent.verticalCenter
                                width: 6
                                height: 6
                                radius: 3
                                visible: row.unread
                                color: theme.accent
                            }

                            ColumnLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 16
                                anchors.rightMargin: 16
                                anchors.topMargin: 10
                                anchors.bottomMargin: 10
                                spacing: 2
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 6
                                    Label {
                                        visible: win.mono
                                        text: row.modelData.key === backend.currentKey ? "❯" : " "
                                        color: theme.accent
                                    }
                                    Label {
                                        visible: row.modelData.group
                                        text: win.mono ? "[g]" : "👥"
                                        font.pixelSize: Math.round(13 * backend.textScale)
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        text: row.modelData.name
                                        font.bold: true
                                        elide: Text.ElideRight
                                    }
                                    Label {
                                        text: pane.when(row.modelData.time)
                                        color: row.unread ? theme.accent : win.secondary
                                        font.pixelSize: Math.round(12 * backend.textScale)
                                    }
                                }
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 6
                                    Label {
                                        Layout.fillWidth: true
                                        text: row.modelData.outgoing ? qsTr("You: %1").arg(row.modelData.preview) : row.modelData.preview
                                        color: row.unread ? theme.foreground : win.secondary
                                        font.bold: row.unread
                                        elide: Text.ElideRight
                                        maximumLineCount: 1
                                    }
                                    Rectangle {
                                        visible: row.modelData.unread > 1
                                        Layout.preferredWidth: Math.max(18, unreadCount.implicitWidth + 10)
                                        Layout.preferredHeight: 18
                                        radius: 9
                                        color: theme.accent
                                        Label {
                                            id: unreadCount
                                            anchors.centerIn: parent
                                            text: row.modelData.unread.toLocaleString(Qt.locale(), 'f', 0)
                                            color: theme.accentForeground
                                            font.pixelSize: Math.round(11 * backend.textScale)
                                            font.bold: true
                                        }
                                    }
                                }
                            }
                            MouseArea {
                                anchors.fill: parent
                                onClicked: backend.select(row.modelData.key)
                                onDoubleClicked: win.popOut(row.modelData.key)
                            }
                        }
                    }
                }

                Label {
                    anchors.centerIn: parent
                    width: parent.width - 48
                    visible: threadList.count === 0
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    text: qsTr("No messages yet. Texts you get while your iPhone is connected show up here.")
                    color: win.secondary
                }
            }

            ConversationPane {
                id: pane
                Layout.fillWidth: true
                Layout.fillHeight: true
                conversation: win.current
                viewing: win.active
                errorText: backend.error
            }
          }

          // Lazygit: the keys, along the bottom.
          Label {
              objectName: "keyHints"
              visible: win.lazygit
              Layout.fillWidth: true
              Layout.leftMargin: 8
              Layout.bottomMargin: 2
              textFormat: Text.StyledText
              elide: Text.ElideRight
              color: theme.foreground
              text: {
                  const key = k => "<font color='" + (theme.colors.blue || theme.accent) + "'>" + k + "</font>"
                  return [[qsTr("Next/prev chat"), "Ctrl+↑/↓"], [qsTr("New"), "Ctrl+N"], [qsTr("Pop out"), "Ctrl+O"],
                          [qsTr("Settings"), "Ctrl+P"], [qsTr("Reconnect"), "Ctrl+R"], [qsTr("Help"), "F1"],
                          [qsTr("Quit"), "Ctrl+Q"]].map(h => h[0] + ": " + key(h[1])).join("  ")
              }
          }
        }
    }

    Dialog {
        id: newDialog
        objectName: "newDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        title: qsTr("New conversation")
        Material.roundedScale: theme.radius
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        standardButtons: Dialog.Ok | Dialog.Cancel
        onOpened: { numberField.text = ""; numberField.forceActiveFocus() }
        Component.onCompleted: standardButton(Dialog.Ok).enabled = Qt.binding(() => !numberField.text.includes(","))
        onAccepted: if (!numberField.text.includes(",")) backend.startConversation(numberField.text)
        onClosed: pane.focusCompose()

        ColumnLayout {
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true
            spacing: 8
            TextField {
                id: numberField
                objectName: "numberField"
                implicitWidth: 360
                placeholderText: qsTr("Phone number or email")
                inputMethodHints: Qt.ImhNoPredictiveText
                Material.roundedScale: theme.radius
                onAccepted: newDialog.accept()
            }
            Label {
                Layout.preferredWidth: 360
                text: numberField.text.includes(",")
                      ? qsTr("Enter one number or email. Group texts can't be sent over Bluetooth: the iPhone delivers them to only one person.")
                      : qsTr("One number or email. Group texts can't be sent over Bluetooth.")
                wrapMode: Text.Wrap
                color: numberField.text.includes(",") ? theme.colors.red || win.secondary : win.secondary
                font.pixelSize: Math.round(12 * backend.textScale)
            }
        }
    }

    Dialog {
        id: settings
        objectName: "settings"
        anchors.centerIn: Overlay.overlay
        modal: true
        title: qsTr("Settings")
        Material.roundedScale: theme.radius
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        standardButtons: Dialog.Close
        onOpened: backend.readBarPosition()
        onClosed: pane.focusCompose()

        ColumnLayout {
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true
            spacing: 4

            Label {
                text: qsTr("Bar icon")
                font.bold: true
            }
            Label {
                Layout.preferredWidth: 360
                text: qsTr("An icon in the Omarchy bar shows how many messages are unread. Click it to see them.")
                wrapMode: Text.Wrap
                color: win.secondary
                font.pixelSize: Math.round(13 * backend.textScale)
            }
            RowLayout {
                spacing: 0
                Repeater {
                    model: [
                        { value: "off", label: qsTr("Off") },
                        { value: "left", label: qsTr("Left") },
                        { value: "center", label: qsTr("Center") },
                        { value: "right", label: qsTr("Right") }
                    ]
                    delegate: RadioButton {
                        required property var modelData
                        objectName: "bar-" + modelData.value
                        text: modelData.label
                        checked: backend.barPosition === modelData.value
                        enabled: !backend.barBusy
                        onClicked: backend.setBarPosition(modelData.value)
                    }
                }
            }
            Label {
                Layout.preferredWidth: 360
                visible: backend.barError !== ""
                text: backend.barError
                wrapMode: Text.Wrap
                color: theme.colors.red || theme.foreground
            }

            Label {
                Layout.topMargin: 16
                text: qsTr("Look")
                font.bold: true
            }
            RowLayout {
                spacing: 0
                Repeater {
                    model: [
                        { value: "standard", label: qsTr("Standard") },
                        { value: "terminal", label: qsTr("Terminal") },
                        { value: "lazygit", label: qsTr("Lazygit") }
                    ]
                    delegate: RadioButton {
                        required property var modelData
                        objectName: "look-" + modelData.value
                        text: modelData.label
                        checked: backend.look === modelData.value
                        onClicked: backend.setLook(modelData.value)
                    }
                }
            }

            Label {
                Layout.topMargin: 16
                text: qsTr("Sound")
                font.bold: true
            }
            RowLayout {
                spacing: 8
                Switch {
                    objectName: "soundSwitch"
                    text: qsTr("Ping when a text arrives")
                    checked: backend.sound
                    onToggled: backend.setSound(checked)
                }
                ToolButton {
                    objectName: "soundPreview"
                    text: backend.look === "terminal" ? "[▶]" : "▶"
                    enabled: backend.sound
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Play the sound")
                    onClicked: backend.previewSound()
                }
            }

            Label {
                Layout.topMargin: 16
                text: qsTr("Text size")
                font.bold: true
            }
            RowLayout {
                spacing: 8
                SpinBox {
                    id: textSize
                    objectName: "textSize"
                    from: 80
                    to: 160
                    stepSize: 10
                    editable: true
                    value: Math.round(backend.textScale * 100)
                    textFromValue: (value, locale) => value + "%"
                    valueFromText: (text, locale) => parseInt(text) || 100
                    onValueModified: backend.setTextScale(value / 100)
                }
                ToolButton {
                    objectName: "textSizeReset"
                    text: qsTr("Reset")
                    enabled: backend.textScale !== 1
                    onClicked: backend.setTextScale(1)
                }
            }
            Label {
                Layout.preferredWidth: 360
                text: qsTr("Ctrl+= and Ctrl+- change it anywhere; Ctrl+0 resets it.")
                wrapMode: Text.Wrap
                color: win.secondary
                font.pixelSize: Math.round(13 * backend.textScale)
            }
        }
    }

    Dialog {
        id: discardDialog
        objectName: "discardDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        title: qsTr("Quit without sending?")
        Material.roundedScale: theme.radius
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        // Escape keeps the draft.
        standardButtons: Dialog.Discard | Dialog.Cancel
        onDiscarded: Qt.quit()

        Label {
            LayoutMirroring.enabled: win.rightToLeft
            text: qsTr("Your unsent message will be lost.")
        }
    }

    Popup {
        id: help
        objectName: "help"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: 24
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }

        ColumnLayout {
            spacing: 8
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Repeater {
                model: [
                    { keys: "Enter", action: qsTr("Send the message") },
                    { keys: "Ctrl+N", action: qsTr("New conversation") },
                    { keys: "Ctrl+↑ / Ctrl+↓", action: qsTr("Previous or next conversation") },
                    { keys: "Ctrl+O", action: qsTr("Open the conversation in its own window (or double-click it)") },
                    { keys: "Ctrl+R", action: qsTr("Reconnect to the iPhone") },
                    { keys: "Ctrl+P", action: qsTr("Settings") },
                    { keys: "Ctrl+= / Ctrl+-", action: qsTr("Bigger or smaller text (Ctrl+0 resets)") },
                    { keys: "F1", action: qsTr("Show or hide the shortcuts") },
                    { keys: "Ctrl+W", action: qsTr("Close the window") },
                    { keys: "Ctrl+Q", action: qsTr("Quit") }
                ]
                delegate: RowLayout {
                    required property var modelData
                    spacing: 24

                    Label {
                        Layout.preferredWidth: 130
                        text: modelData.keys
                        color: theme.accent
                        font.bold: true
                    }
                    Label { text: modelData.action }
                }
            }
        }
    }
}
