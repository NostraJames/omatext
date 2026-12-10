import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// One conversation: who it's with, its messages, and the field to answer in.
// The main window shows the selected one; a conversation popped out into its
// own window shows the same pane.
Item {
    id: pane

    // A Conversation from the backend, or null for none.
    property var conversation: null
    // Whether someone is looking: the window is in front. Messages are marked
    // read only then.
    property bool viewing: false
    property string errorText: ""
    // What's typed, in whichever field the look shows.
    readonly property string draft: terminal ? prompt.text : compose.text

    readonly property bool connected: backend.state === "connected"
    // iOS delivers Bluetooth messages to one person only, so a group can't be answered.
    readonly property bool canReply: !(conversation && conversation.group)
    readonly property bool lazygit: backend.look === "lazygit"
    // Lazygit is the terminal look in frames.
    readonly property bool terminal: backend.look === "terminal" || lazygit
    readonly property color secondary: theme.colors.light_foreground || theme.colors.muted || theme.foreground
    readonly property color panel: theme.colors.lighter_background || theme.colors.selection || theme.background

    function focusCompose() { (terminal ? prompt : compose).forceActiveFocus() }
    onTerminalChanged: focusCompose()

    function sendDraft() {
        const field = terminal ? prompt : compose
        if (pane.conversation && pane.conversation.send(field.text))
            field.text = ""
    }

    // The terminal prompt's path: the conversation as a folder, "~/priya".
    readonly property string promptPath: {
        if (!conversation)
            return "~"
        const first = conversation.name.split(/[ ,]/)[0].toLowerCase().replace(/[^\p{L}\p{N}+@._-]/gu, "")
        return "~/" + (conversation.group ? "group/" : "") + (first || "chat")
    }

    function markIfViewing() {
        if (pane.viewing && pane.conversation && pane.conversation.unread > 0)
            pane.conversation.markRead()
    }
    onViewingChanged: markIfViewing()
    onConversationChanged: markIfViewing()
    Connections {
        target: pane.conversation
        function onChanged() { pane.markIfViewing() }
    }

    // Today's messages show the time, older ones the date.
    function when(time) {
        void translator.language
        if (!time)
            return ""
        return time.toDateString() === new Date().toDateString()
            ? time.toLocaleTimeString(Qt.locale(), Locale.ShortFormat)
            : time.toLocaleDateString(Qt.locale(), Locale.ShortFormat)
    }

    Label {
        anchors.centerIn: parent
        width: parent.width - 64
        visible: !pane.conversation
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.Wrap
        text: qsTr("Pick a conversation, or press Ctrl+N to start one.")
        color: pane.secondary
    }

    // Lazygit: this pane is the active panel, so its frame is green, and the
    // conversation's name sits on the frame.
    Rectangle {
        objectName: "paneFrame"
        anchors.fill: parent
        anchors.margins: 4
        visible: pane.lazygit
        z: 1
        color: "transparent"
        radius: 6
        border.width: 1
        border.color: theme.colors.green || theme.accent
        Label {
            x: 14
            y: -height / 2
            leftPadding: 4
            rightPadding: 4
            text: "[2]-" + (pane.conversation ? pane.conversation.name : qsTr("Messages"))
            color: theme.colors.green || theme.accent
            font.bold: true
            background: Rectangle { color: theme.background }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: pane.lazygit ? 8 : 0
        spacing: 0
        visible: !!pane.conversation

        ColumnLayout {
            visible: !pane.lazygit
            Layout.fillWidth: true
            Layout.margins: 16
            spacing: 0
            Label {
                objectName: "conversationName"
                Layout.fillWidth: true
                text: !pane.conversation ? "" : pane.terminal ? "# " + pane.conversation.name : pane.conversation.name
                font.pixelSize: Math.round(18 * backend.textScale)
                font.bold: true
                elide: Text.ElideRight
            }
            Label {
                objectName: "conversationDetail"
                Layout.fillWidth: true
                readonly property int people: pane.conversation ? pane.conversation.address.split(",").length : 0
                visible: text !== ""
                text: !pane.conversation ? ""
                    : pane.conversation.group ? qsTr("Group with %Ln people", "", people + 1)
                    : pane.conversation.address !== pane.conversation.name ? pane.conversation.address : ""
                color: pane.secondary
                font.pixelSize: Math.round(13 * backend.textScale)
                elide: Text.ElideRight
            }
        }

        Rectangle { visible: !pane.lazygit; Layout.fillWidth: true; Layout.preferredHeight: 1; color: theme.colors.selection }

        ListView {
            id: messageList
            objectName: "messages"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: pane.terminal ? 2 : 6
            topMargin: 16
            bottomMargin: 16
            model: pane.conversation ? pane.conversation.messages : []
            ScrollBar.vertical: ScrollBar {}
            onCountChanged: Qt.callLater(positionViewAtEnd)
            onHeightChanged: Qt.callLater(positionViewAtEnd)

            delegate: Item {
                id: entry
                required property var modelData
                width: ListView.view.width
                // A blank line where the speaker changes (them -> you and back).
                readonly property real gap: entry.modelData.newSpeaker ? Math.round(lineMetrics.height) : 0
                height: gap + (pane.terminal ? line.height
                    : senderLine.height + bubble.height + (statusLine.visible ? statusLine.height + 2 : 0))

                FontMetrics {
                    id: lineMetrics
                    font.family: pane.terminal ? backend.monoFont : body.font.family
                    font.pixelSize: pane.terminal ? Math.round(14 * backend.textScale) : body.font.pixelSize
                }

                // Terminal: one line per message, like a chat log in a shell.
                // "21:04  alex ❯ see you there"
                Text {
                    id: line
                    visible: pane.terminal
                    x: 16
                    y: entry.gap
                    width: entry.width - 32
                    wrapMode: Text.Wrap
                    textFormat: Text.StyledText
                    font.family: backend.monoFont
                    font.pixelSize: Math.round(14 * backend.textScale)
                    color: theme.foreground
                    function esc(s) { return String(s).replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;") }
                    readonly property string who: entry.modelData.outgoing ? qsTr("you")
                        : (entry.modelData.sender || (pane.conversation ? pane.conversation.name : ""))
                    text: !pane.terminal ? ""
                        : "<font color='" + pane.secondary + "'>" + esc(entry.modelData.time.toLocaleTimeString(Qt.locale(), "HH:mm")) + "</font>  "
                          + "<font color='" + (entry.modelData.outgoing ? theme.accent : (theme.colors.cyan || theme.foreground)) + "'><b>"
                          + esc(who) + "</b></font> <font color='" + pane.secondary + "'>❯</font> "
                          + esc(entry.modelData.text).replace(/\n/g, "<br>")
                          + (entry.modelData.status === "failed" ? "  <font color='" + (theme.colors.red || theme.foreground) + "'>[" + esc(qsTr("Not sent")) + "]</font>"
                             : entry.modelData.status === "sending" ? "  <font color='" + pane.secondary + "'>[" + esc(qsTr("Sending…")) + "]</font>" : "")
                }

                // In a group, who wrote it, above the first of their messages in a row.
                Label {
                    id: senderLine
                    x: 28
                    y: entry.gap
                    height: entry.modelData.showSender && !pane.terminal ? implicitHeight + 2 : 0
                    visible: entry.modelData.showSender && !pane.terminal
                    text: entry.modelData.sender
                    color: pane.secondary
                    font.pixelSize: Math.round(12 * backend.textScale)
                }

                Rectangle {
                    id: bubble
                    visible: !pane.terminal
                    anchors.top: senderLine.bottom
                    anchors.right: entry.modelData.outgoing ? parent.right : undefined
                    anchors.left: entry.modelData.outgoing ? undefined : parent.left
                    anchors.leftMargin: 16
                    anchors.rightMargin: 16
                    width: Math.min(body.implicitWidth, entry.width * 0.7) + 24
                    height: body.height + 16
                    radius: Math.max(theme.radius, 4) * 2
                    color: entry.modelData.outgoing ? theme.accent : pane.panel

                    Label {
                        id: body
                        x: 12
                        y: 8
                        width: Math.min(implicitWidth, entry.width * 0.7)
                        text: entry.modelData.text
                        wrapMode: Text.Wrap
                        textFormat: Text.PlainText
                        color: entry.modelData.outgoing ? theme.accentForeground : theme.foreground
                    }

                    HoverHandler { id: hover }
                    ToolTip.visible: hover.hovered
                    ToolTip.delay: 600
                    ToolTip.text: pane.when(entry.modelData.time) + " · "
                                  + entry.modelData.time.toLocaleTimeString(Qt.locale(), Locale.ShortFormat)
                }
                Label {
                    id: statusLine
                    anchors.top: bubble.bottom
                    anchors.topMargin: 2
                    anchors.right: parent.right
                    anchors.rightMargin: 20
                    visible: !pane.terminal && (entry.modelData.status === "sending" || entry.modelData.status === "failed")
                    text: entry.modelData.status === "failed" ? qsTr("Not sent") : qsTr("Sending…")
                    color: entry.modelData.status === "failed" ? (theme.colors.red || theme.foreground) : pane.secondary
                    font.pixelSize: Math.round(12 * backend.textScale)
                }
            }
        }

        Label {
            objectName: "error"
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            visible: pane.errorText !== ""
            text: pane.errorText
            wrapMode: Text.Wrap
            color: theme.colors.red || theme.foreground
        }

        // Terminal: a shell prompt waiting for input, with a block cursor.
        //   you@NostraJames ~/priya ❯ █
        RowLayout {
            objectName: "terminalPrompt"
            visible: pane.terminal
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.bottomMargin: 14
            Layout.topMargin: 6
            spacing: 0
            Text {
                textFormat: Text.PlainText
                text: qsTr("you") + "@" + (backend.phone || "iphone")
                color: theme.colors.green || theme.accent
                font.family: backend.monoFont
                font.pixelSize: Math.round(14 * backend.textScale)
                font.bold: true
            }
            Text {
                textFormat: Text.PlainText
                text: " " + pane.promptPath + " "
                color: theme.colors.blue || theme.foreground
                font.family: backend.monoFont
                font.pixelSize: Math.round(14 * backend.textScale)
                font.bold: true
            }
            Text {
                textFormat: Text.PlainText
                text: "❯ "
                color: pane.connected ? theme.accent : (theme.colors.red || theme.foreground)
                font.family: backend.monoFont
                font.pixelSize: Math.round(14 * backend.textScale)
                font.bold: true
            }
            TextInput {
                id: prompt
                objectName: "prompt"
                Layout.fillWidth: true
                color: theme.foreground
                selectionColor: theme.colors.selection
                selectedTextColor: theme.foreground
                font.family: backend.monoFont
                font.pixelSize: Math.round(14 * backend.textScale)
                clip: true
                focus: pane.terminal
                readOnly: !pane.canReply
                onAccepted: pane.sendDraft()

                // A blinking block, as a terminal draws it.
                cursorDelegate: Rectangle {
                    width: prompt.font.pixelSize * 0.6
                    color: theme.foreground
                    opacity: blink.on && prompt.activeFocus ? 0.85 : 0
                    Timer {
                        id: blink
                        property bool on: true
                        interval: 530
                        repeat: true
                        running: prompt.activeFocus
                        onTriggered: on = !on
                        onRunningChanged: on = true
                    }
                }

                Text {
                    x: prompt.font.pixelSize * 0.8
                    visible: prompt.text === "" && (!pane.connected || !pane.canReply)
                    textFormat: Text.PlainText
                    text: !pane.canReply ? qsTr("# group texts can't be sent over Bluetooth") : qsTr("# iPhone not connected")
                    color: pane.secondary
                    font: prompt.font
                }
            }
        }

        RowLayout {
            visible: !pane.terminal
            Layout.fillWidth: true
            Layout.margins: 12
            spacing: 8
            TextField {
                id: compose
                objectName: "compose"
                Layout.fillWidth: true
                enabled: pane.canReply
                placeholderText: !pane.canReply ? qsTr("Group texts can't be sent over Bluetooth")
                               : pane.connected ? qsTr("Text message") : qsTr("Text message (iPhone not connected)")
                Material.roundedScale: pane.terminal ? Material.NotRounded : theme.radius
                focus: true
                onAccepted: pane.sendDraft()
            }
            Button {
                id: sendButton
                objectName: "sendButton"
                text: qsTr("Send")
                highlighted: true
                enabled: pane.canReply && compose.text.trim() !== ""
                focusPolicy: Qt.NoFocus
                Material.roundedScale: theme.radius
                onClicked: pane.sendDraft()
                contentItem: Label {
                    text: sendButton.text
                    font: sendButton.font
                    color: theme.accentForeground
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
            }
        }
    }
}
