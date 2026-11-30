import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// A conversation in a window of its own, opened by double-clicking it.
ApplicationWindow {
    id: popout
    required property var conversation
    // Called as it closes, so the main window forgets it.
    property var release: null

    width: 460
    height: 640
    minimumWidth: 320
    minimumHeight: 360
    visible: true
    title: conversation.name + " · Omatext"
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground
    // The terminal look uses Omarchy's monospace font throughout.
    Binding on font.family {
        when: backend.look === "terminal"
        value: backend.monoFont
    }

    function show() {
        popout.requestActivate()
        backend.focusWindow(popout.title)
        pane.focusCompose()
    }

    Shortcut { sequence: "Ctrl+W"; onActivated: popout.close() }
    Shortcut { sequence: "Ctrl+R"; onActivated: backend.reconnect() }

    onClosing: {
        if (release)
            release()
        destroy()
    }

    ConversationPane {
        id: pane
        anchors.fill: parent
        LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
        LayoutMirroring.childrenInherit: true
        conversation: popout.conversation
        viewing: popout.active
        errorText: backend.error
        Component.onCompleted: popout.show()
    }
}
