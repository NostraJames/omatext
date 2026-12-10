# Omatext

**Text from Omarchy through your iPhone. No Mac needed.**

Omatext puts your iPhone's texts on your Linux desktop. New messages pop up as notifications and in a chat window, and you can reply from your keyboard. It comes with an optional Omarchy bar icon that shows how many texts are unread.

It runs over plain Bluetooth. There's no cloud service, no Apple ID login, no companion app on the phone, and no jailbreak. Your messages stay on your phone and your computer.

> **Status:** early (0.2). Daily-usable for one-to-one texts. See [Limitations](#limitations) before installing.

---

## How it works, in one paragraph

Car stereos can read your texts aloud and send dictated replies. They do it with a Bluetooth profile called **MAP** (Message Access Profile), and iPhones support it. Omatext uses the same profile. A small background service (`omatext daemon`) keeps a MAP session open to your phone through BlueZ, the standard Linux Bluetooth stack. When a text arrives, the service saves it and shows a notification. The window reads what the service saved and asks it to send your replies, so you can open and close the window without dropping the connection to the phone.

```
 iPhone ──Bluetooth MAP──▶ bluez-obex (obexd) ──D-Bus──▶ omatext daemon ──▶ notifications
                                                              │
                                                ~/.local/share/omatext/*.json
                                                              │
                                              ┌───────────────┴───────────────┐
                                         Omatext window                 Omarchy bar widget
```

## Features

- **Live texts.** SMS and iMessages that arrive while the phone is connected show up within a second or two.
- **Reply and start new chats.** Type a phone number or an email address. iOS decides whether each message goes out as an SMS or an iMessage, just as it does in a car.
- **Contact names.** Omatext shows names instead of numbers once you turn on Sync Contacts.
- **Desktop notifications.** Click one to open that conversation. A second of retro teleprinter chatter and rising chirps plays with each new text; turn it off in Settings, or put your own WAV at `~/.config/omatext/sound.wav` to play that instead.
- **Omarchy bar widget.** An unread count in the bar. Left-click it to see recent texts, right-click it to open Omatext.
- **Pop-out conversations.** Open any chat in its own window with `Ctrl+O` or a double-click.
- **Follows your Omarchy theme and language** while it runs. Choose the *Standard* look or a monospace *Terminal* look in Settings, and make the text bigger or smaller (80% to 160%).
- **Private by default.** Messages are stored only on this computer, in files only your user can read.

## Requirements

| | |
|---|---|
| **OS** | Omarchy (Arch Linux + Hyprland). Other Arch-based desktops should work too, but without the bar widget. |
| **Phone** | An iPhone paired with this computer over Bluetooth |
| **Packages** | `bluez`, `bluez-obex`, `qt6-base`, `qt6-declarative`, `qt6-svg`; plus `cmake` and a C++17 compiler to build |

## Install

### 1. Build and install

```bash
sudo pacman -S --needed bluez bluez-obex qt6-base qt6-declarative qt6-svg cmake base-devel
git clone https://github.com/NostraJames/omatext.git && cd omatext
bin/test                                                    # build and run the test suite
cmake -B build -DCMAKE_INSTALL_PREFIX=$HOME/.local
cmake --install build
```

This installs the `omatext` command, a launcher entry, the background service, and the bar widget, all under `~/.local`. You don't need root for this step.

### 2. Start the Bluetooth messaging service

```bash
systemctl --user enable --now obex
```

### 3. Pair your iPhone

Pair it the usual way, for example with Omarchy's Bluetooth menu or `bluetoothctl`. Skip this if it's already paired.

### 4. Let the iPhone share messages

On the iPhone, open **Settings → Bluetooth** and tap **ⓘ** next to this computer. Turn on:

- **Show Notifications.** Omatext can't see any texts without this.
- **Sync Contacts.** Optional. It lets Omatext show names instead of numbers.

### 5. Start Omatext

```bash
systemctl --user enable --now omatext
```

The service now starts every time you log in. Open the window from the launcher (`Super + Space` → *Omatext*).

### 6. Add the bar icon (optional)

In Omatext, open **Settings** (`Ctrl+P`) and set **Bar icon** to *Left*, *Center* or *Right*. Omatext adds itself to the bar with `omarchy plugin enable`. To remove the icon, set it back to *Off*.

## Using it

| Keys | Action |
|---|---|
| `Enter` | Send the message |
| `Ctrl+N` | New conversation (one number or email) |
| `Ctrl+↑` / `Ctrl+↓` | Previous or next conversation |
| `Ctrl+O` | Open the conversation in its own window |
| `Ctrl+R` | Reconnect to the iPhone |
| `Ctrl+P` | Settings |
| `Ctrl+=` / `Ctrl+-` | Bigger or smaller text (`Ctrl+0` resets) |
| `F1` | Show or hide the shortcuts |
| `Ctrl+W` / `Ctrl+Q` | Close the window / quit |

From the command line:

```bash
omatext                      # open the window
omatext open --thread KEY    # open a specific conversation
omatext daemon               # the background service (systemd runs this for you)
```

## Limitations

iOS shares only a small set of message data over Bluetooth, which is the set a car stereo needs. The limits below come from that and can't be fixed in Omatext:

| Works | Doesn't work |
|---|---|
| New SMS and iMessages, live | Message history from before the phone connected |
| Replying, and texting a new number or email | Sending group texts |
| | Photos, videos, reactions, tapbacks, read receipts, typing indicators |
| Contact names (with Sync Contacts on) | Messages that arrive while the phone is out of range or Bluetooth is off |
| | Messages you send from the phone itself (iOS doesn't share its sent folder) |
| | Threading incoming group chats (see below) |

### Group chats

When an iPhone hands a message to a computer over MAP, it names only the sender. It never lists the other people in the conversation, and a group text looks exactly like a one-to-one text. Because of that:

- **Incoming group messages show up in the sender's own conversation**, not in a group thread.
- **A reply typed there goes only to that person**, not to the whole group.

**Sending to a group isn't possible either.** If a message is addressed to several people, the iPhone delivers it to only the first one and drops the rest. Because of that, Omatext only lets you text one number or email at a time. To reply to a whole group, use the phone.

## Troubleshooting

The window's status line usually tells you what's wrong. Common fixes:

| You see | Fix |
|---|---|
| *"The background service isn't running"* | `systemctl --user enable --now omatext` |
| *"turn on Show Notifications"* | iPhone: Settings → Bluetooth → ⓘ → **Show Notifications** |
| *"Waiting for iPhone to come in range"* | Unlock the phone, make sure Bluetooth is on, then press `Ctrl+R` |
| Numbers instead of names | Turn on **Sync Contacts** on the iPhone, then press `Ctrl+R` |
| Nothing at all | Check that obexd is running: `systemctl --user status obex` |

For details, watch the logs:

```bash
journalctl --user -u omatext -f
```

## Where your data lives

| Path | What's in it |
|---|---|
| `~/.local/share/omatext/messages.json` | Your messages (readable only by your user) |
| `~/.local/share/omatext/contacts.json` | Names synced from the phone |
| `~/.local/share/omatext/unread.json` | The unread summary the bar widget reads |
| `~/.config/omatext/settings.ini` | Your settings |

To wipe everything, stop the service and delete those folders:

```bash
systemctl --user disable --now omatext
rm -rf ~/.local/share/omatext ~/.config/omatext
```

## Uninstall

```bash
systemctl --user disable --now omatext
omarchy plugin disable omatext.bar 2>/dev/null; rm -f ~/.config/omarchy/plugins/omatext-bar
xargs rm -f < build/install_manifest.txt     # removes the files `cmake --install` added
```

## Development

```bash
bin/build        # build into ./build
bin/test         # build, then run the Qt test suite offscreen (bin/test -V for verbose)
```

- `src/phone.cpp`: the MAP session over D-Bus (connect, listen, fetch, send)
- `src/messages.cpp`: the message store, plus the bMessage and vCard parsers
- `src/backend.cpp`: what the window sees, and the bar-widget toggle
- `src/*.qml`: the UI
- `share/omarchy-plugin/omatext-bar/`: the bar widget, a standalone Omarchy plugin

CI builds and tests on Arch Linux for every push. Translations live in `src/i18n/`. English and Danish are included, and pull requests for other languages are welcome.

## License

MIT. See [LICENSE](LICENSE).
