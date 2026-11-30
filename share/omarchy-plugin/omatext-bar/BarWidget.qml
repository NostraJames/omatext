import QtQuick
import Quickshell
import Quickshell.Io
import qs.Commons
import qs.Commons as Commons
import qs.Ui

// Omatext's unread messages in the bar. The Omatext daemon keeps
// ~/.local/share/omatext/unread.json current; this only reads it, so the
// widget costs nothing while no messages arrive.
BarWidget {
  id: root
  moduleName: "omatext.bar"
  implicitWidth: button.implicitWidth
  implicitHeight: button.implicitHeight

  readonly property string dataHome: Quickshell.env("XDG_DATA_HOME") || (Quickshell.env("HOME") + "/.local/share")
  property var summary: ({ count: 0, items: [], state: "" })
  property bool popupOpen: false
  readonly property int unreadCount: summary.count || 0
  readonly property bool reachable: summary.state === "connected"
  readonly property string app: summary.app || "omatext"

  function close() { popupOpen = false }

  // Conversations open through the Omatext binary, given as arguments, never
  // through a shell: message keys come from the phone.
  function openConversation(key) {
    close()
    Quickshell.execDetached(key ? [root.app, "open", "--thread", String(key)] : [root.app])
  }

  function when(ms) {
    const time = new Date(ms)
    const locale = Qt.locale(Commons.I18n.formatLocale)
    return time.toDateString() === new Date().toDateString()
      ? time.toLocaleTimeString(locale, Locale.ShortFormat)
      : time.toLocaleDateString(locale, Locale.ShortFormat)
  }

  Commons.Translations { id: strings; directory: Qt.resolvedUrl("i18n") }

  FileView {
    path: root.dataHome + "/omatext/unread.json"
    watchChanges: true
    printErrors: false
    onFileChanged: reload()
    onLoaded: {
      try {
        const parsed = JSON.parse(text())
        root.summary = {
          count: Math.max(0, Number(parsed.count) || 0),
          items: Array.isArray(parsed.items) ? parsed.items.slice(0, 20) : [],
          state: String(parsed.state || ""),
          app: String(parsed.app || "")
        }
      } catch (e) {
        root.summary = { count: 0, items: [], state: "" }
      }
    }
    onLoadFailed: root.summary = { count: 0, items: [], state: "" }
  }

  WidgetButton {
    id: button
    anchors.fill: parent
    bar: root.bar
    // 󱥁 message with a badge, 󰍥 message outline, 󱙍 message off.
    text: root.unreadCount > 0 ? "󱥁 " + Commons.I18n.formatNumber(root.unreadCount)
        : root.reachable ? "󰍥" : "󱙍"
    active: root.unreadCount > 0
    dimmed: !root.reachable && root.unreadCount === 0
    tooltipText: root.unreadCount > 0 ? strings.tn("unread", root.unreadCount).arg(Commons.I18n.formatNumber(root.unreadCount))
        : root.summary.state === "" ? strings.t("notRunning")
        : root.reachable ? strings.t("none") : strings.t("notConnected")
    onPressed: function(mouseButton) {
      if (mouseButton === Qt.RightButton)
        root.openConversation("")
      else
        root.popupOpen = !root.popupOpen
    }
  }

  PopupCard {
    id: popup
    anchorItem: root
    bar: root.bar
    owner: root
    open: root.popupOpen
    contentWidth: popup.fittedContentWidth(Style.space(320))
    contentHeight: popup.fittedContentHeight(column.implicitHeight)

    Column {
      id: column
      width: parent.width
      spacing: Style.space(4)

      Text {
        textFormat: Text.PlainText
        text: root.unreadCount > 0 ? strings.tn("unread", root.unreadCount).arg(Commons.I18n.formatNumber(root.unreadCount))
            : strings.t("none")
        color: Commons.Color.popups.text
        font.family: Style.font.family
        font.pixelSize: Style.font.subtitle
        font.bold: true
        bottomPadding: Style.space(4)
      }

      Repeater {
        model: root.summary.items
        delegate: Rectangle {
          id: entry
          required property var modelData
          width: column.width
          height: entryColumn.implicitHeight + Style.space(12)
          radius: Style.space(6)
          color: entryMouse.containsMouse ? Qt.alpha(Commons.Color.popups.text, 0.08) : "transparent"

          Column {
            id: entryColumn
            x: Style.space(8)
            y: Style.space(6)
            width: parent.width - Style.space(16)
            spacing: Style.space(2)

            Item {
              width: parent.width
              height: nameText.implicitHeight
              Text {
                id: nameText
                width: parent.width - timeText.implicitWidth - Style.space(8)
                textFormat: Text.PlainText
                text: String(entry.modelData.name || "") + (entry.modelData.group ? " · " + strings.t("group").arg(String(entry.modelData.group)) : "")
                elide: Text.ElideRight
                color: Commons.Color.popups.text
                font.family: Style.font.family
                font.pixelSize: Style.font.body
                font.bold: true
              }
              Text {
                id: timeText
                anchors.right: parent.right
                textFormat: Text.PlainText
                text: root.when(Number(entry.modelData.time) || 0)
                color: Commons.Color.popups.text
                opacity: 0.6
                font.family: Style.font.family
                font.pixelSize: Style.font.bodySmall
              }
            }
            Text {
              width: parent.width
              textFormat: Text.PlainText
              text: String(entry.modelData.text || "")
              wrapMode: Text.Wrap
              maximumLineCount: 2
              elide: Text.ElideRight
              color: Commons.Color.popups.text
              opacity: 0.8
              font.family: Style.font.family
              font.pixelSize: Style.font.body
            }
          }

          MouseArea {
            id: entryMouse
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: root.openConversation(String(entry.modelData.key || ""))
          }
        }
      }

      Rectangle {
        width: column.width
        height: openText.implicitHeight + Style.space(12)
        radius: Style.space(6)
        color: openMouse.containsMouse ? Qt.alpha(Commons.Color.popups.text, 0.08) : "transparent"
        Text {
          id: openText
          x: Style.space(8)
          anchors.verticalCenter: parent.verticalCenter
          textFormat: Text.PlainText
          text: strings.t("open")
          color: Commons.Color.popups.text
          font.family: Style.font.family
          font.pixelSize: Style.font.body
        }
        MouseArea {
          id: openMouse
          anchors.fill: parent
          hoverEnabled: true
          cursorShape: Qt.PointingHandCursor
          onClicked: root.openConversation("")
        }
      }
    }
  }
}
