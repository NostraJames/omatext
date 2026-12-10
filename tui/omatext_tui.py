"""Omatext in the terminal: reads the daemon's files, sends through its D-Bus service.

    omatext-tui        (the `omatext daemon` service must be running)
"""
import json
import re
import subprocess
import time
from pathlib import Path

from textual import on
from textual.app import App, ComposeResult
from textual.binding import Binding
from textual.containers import Horizontal, Vertical
from textual.widgets import Footer, Input, Label, ListItem, ListView, RichLog, Static

DATA = Path.home() / ".local/share/omatext"
DEST = ["--user", "call", "org.omarchy.Omatext", "/", "org.omarchy.Omatext.Phone"]


def load(name, default):
    try:
        return json.loads((DATA / name).read_text())
    except (OSError, ValueError):
        return default


def key_of(address):
    a = address.strip()
    if "@" in a:
        return a.lower()
    d = "".join(c for c in a if c.isdigit())
    if len(d) == 11 and d.startswith("1"):
        d = d[1:]
    return d or a.lower()


def title_set(w, text):
    w.border_title = "2 Messages: " + text if text else "2 Messages"


def esc(s):
    return s.replace("[", r"\[")


def call(method, sig, *args):
    r = subprocess.run(["busctl", *DEST, method, sig, *args], capture_output=True, text=True, timeout=15)
    return r.returncode == 0, r.stderr.strip()


class Threads(ListView):
    pass


class Log(RichLog):
    """RichLog wraps when a line is written, so redraw the chat when the width changes."""

    def on_resize(self, ev):
        if ev.size.width != getattr(self, "last_w", None):
            self.last_w = ev.size.width
            if self.app.is_running:
                self.app.call_after_refresh(self.app.show_thread)


class OmatextTui(App):
    TITLE = "OMATEXT"
    ENABLE_COMMAND_PALETTE = False
    CSS = """
    Screen { background: ansi_default; color: ansi_default; }
    #side { width: 38; }
    #status { height: 3; border: round ansi_bright_black; padding: 0 1; }
    #threads { height: 1fr; border: round ansi_bright_black; background: ansi_default; }
    #threads:focus { border: round ansi_green; }
    ListItem { background: ansi_default; padding: 0 1; }
    ListView:focus > ListItem.-highlight { background: ansi_blue; color: ansi_white; }
    ListView > ListItem.-highlight { background: ansi_bright_black; }
    #log { height: 1fr; border: round ansi_bright_black; background: ansi_default; padding: 0 1; }
    #log:focus { border: round ansi_green; }
    #input { height: 3; border: round ansi_bright_black; background: ansi_default; }
    #input:focus { border: round ansi_green; }
    #error { height: 1; color: ansi_red; padding: 0 1; }
    Footer { background: ansi_default; color: ansi_blue; }
    Footer FooterKey { background: ansi_default; }
    FooterKey .footer-key--key { color: ansi_blue; background: ansi_default; text-style: bold; }
    FooterKey .footer-key--description { color: ansi_default; background: ansi_default; }
    """
    BINDINGS = [
        Binding("1", "focus('threads')", "Chats"),
        Binding("2", "focus('log')", "Messages"),
        Binding("3", "focus('input')", "Write"),
        Binding("tab", "swap", "Next panel"),
        Binding("n", "new", "New chat"),
        Binding("R", "reconnect", "Reconnect"),
        Binding("j", "move(1)", "Down", show=False),
        Binding("k", "move(-1)", "Up", show=False),
        Binding("escape", "focus('threads')", "Back", show=False),
        Binding("q", "quit", "Quit"),
    ]

    def __init__(self, **kw):
        super().__init__(**kw)
        self.threads, self.names, self.current, self.sig = [], {}, None, None
        self.new_mode = False

    def compose(self) -> ComposeResult:
        with Horizontal():
            with Vertical(id="side"):
                yield Static("", id="status")
                yield Threads(id="threads")
            with Vertical():
                yield Log(id="log", markup=True, wrap=True, min_width=1)
                yield Static("", id="error")
                yield Input(placeholder="Type a message, Enter to send", id="input")
        yield Footer()

    def on_mount(self):
        self.query_one("#status").border_title = "Phone"
        self.query_one("#threads").border_title = "1 Chats"
        self.query_one("#log").border_title = "2 Messages"
        self.query_one("#log").styles.overflow_x = "hidden"
        self.query_one("#input").border_title = "3 Write"
        self.refresh_data(force=True)
        self.set_interval(1.0, self.refresh_data)
        lv = self.query_one("#threads", ListView)
        if self.threads:
            lv.index = 0
        lv.focus()

    # ---- data
    def refresh_data(self, force=False):
        stat = [(DATA / n).stat().st_mtime_ns if (DATA / n).exists() else 0
                for n in ("messages.json", "contacts.json", "status.json")]
        if not force and stat == self.sig:
            return
        self.sig = stat
        status = load("status.json", {})
        self.query_one("#status", Static).update(
            "%s: %s" % (esc(status.get("phone", "no phone")), status.get("state", "daemon off")))
        self.names = load("contacts.json", {})
        by = {}
        for m in load("messages.json", []):
            parts = m.get("participants") or []
            group = len(parts) > 1
            key = ("group:" + ",".join(sorted({key_of(p) for p in parts}))) if group else key_of(m["address"])
            t = by.setdefault(key, {"key": key, "group": group, "address": m["address"], "msgs": [],
                                    "members": parts, "unread": 0})
            t["msgs"].append(m)
            if m.get("folder") == "inbox" and not m.get("checked"):
                t["unread"] += 1
        self.threads = sorted(by.values(), key=lambda t: -max(m["time"] for m in t["msgs"]))
        for t in self.threads:
            t["msgs"].sort(key=lambda m: m["time"])
            t["name"] = self.name_of(t)
        lv = self.query_one("#threads", ListView)
        idx = lv.index
        lv.clear()
        for t in self.threads:
            unread = "[b ansi_yellow]%d[/] " % t["unread"] if t["unread"] else ""
            last = esc(" ".join(t["msgs"][-1]["text"].split()))[:60]
            lv.append(ListItem(Label("%s%s\n[dim]%s[/]" % (unread, esc(t["name"]), last))))
        if self.current:
            cur = next((i for i, t in enumerate(self.threads) if t["key"] == self.current), None)
            if cur is not None:
                lv.index = cur
        elif idx is not None and idx < len(self.threads):
            lv.index = idx
        self.show_thread()

    def name_of(self, t):
        if t["group"]:
            return ", ".join(self.names.get(key_of(p), p).split(" ")[0] for p in t["members"])
        return self.names.get(t["key"]) or t["address"]

    def show_thread(self):
        log = self.query_one("#log", RichLog)
        log.clear()
        t = next((t for t in self.threads if t["key"] == self.current), None)
        title = self.query_one("#log")
        if not t:
            title_set(title, "Pick a chat (Enter), or Ctrl+N for a new one")
            return
        title_set(title, esc(t["name"]) + ("  [dim](group: can't reply over Bluetooth)[/]" if t["group"] else ""))
        day, prev_out = None, None
        for m in t["msgs"]:
            d = time.strftime("%a %b %d", time.localtime(m["time"] / 1000))
            if d != day:
                log.write("[dim]--- %s ---[/]" % d)
                day = d
            out = m.get("folder") == "sent"
            if prev_out is not None and out != prev_out:
                log.write("")
            prev_out = out
            hm = time.strftime("%H:%M", time.localtime(m["time"] / 1000))
            st = m.get("status")
            tail = " [red](%s)[/]" % st if out and st in ("failed", "sending") else ""
            who = "[ansi_yellow]me[/]" if out else "[ansi_green]%s[/]" % esc(
                self.names.get(key_of(m["address"]), t["name"]).split(" ")[0])
            log.write("[dim]%s[/] %s: %s%s" % (hm, who, esc(m["text"]), tail))
        if t["unread"]:
            call("MarkRead", "s", t["key"])

    # ---- actions
    @on(ListView.Selected, "#threads")
    def open_thread(self, ev):
        self.new_mode = False
        self.current = self.threads[ev.list_view.index]["key"]
        self.query_one("#input", Input).placeholder = "Type a message, Enter to send"
        self.show_thread()
        self.query_one("#input").focus()

    def action_swap(self):
        order = [self.query_one(x) for x in ("#threads", "#log", "#input")]
        cur = next((i for i, w in enumerate(order) if w.has_focus), 0)
        order[(cur + 1) % 3].focus()

    def action_focus(self, name):
        self.query_one("#" + name).focus()

    def action_move(self, d):
        w = self.focused
        if isinstance(w, ListView):
            w.action_cursor_down() if d > 0 else w.action_cursor_up()
        elif isinstance(w, RichLog):
            w.scroll_down() if d > 0 else w.scroll_up()

    def action_new(self):
        self.new_mode = True
        self.current = None
        i = self.query_one("#input", Input)
        i.placeholder = "New chat: phone number or email, Enter"
        title_set(self.query_one("#log"), "New chat")
        self.query_one("#log", RichLog).clear()
        i.focus()

    def action_reconnect(self):
        call("Reconnect", "")
        self.note("Reconnecting...")

    def note(self, text):
        self.query_one("#error", Static).update(esc(text))

    @on(Input.Submitted, "#input")
    def submit(self, ev):
        text = ev.value.strip()
        if not text:
            return
        ev.input.value = ""
        if self.new_mode:
            self.new_mode = False
            self.current = key_of(text)
            self.pending_address = text
            ev.input.placeholder = "Message to %s" % text
            self.show_thread()
            title_set(self.query_one("#log"), "New chat: " + esc(text))
            return
        t = next((t for t in self.threads if t["key"] == self.current), None)
        address = t["address"] if t else getattr(self, "pending_address", None)
        if not address or (t and t["group"]):
            self.note("Group texts can't be sent over Bluetooth. Text each person on their own.")
            return
        ok, err = call("Send", "ss", address, text)
        self.note("" if ok else "Couldn't send: " + (err or "is the daemon running?"))
        self.set_timer(1.0, lambda: self.refresh_data(force=True))


def main():
    OmatextTui(ansi_color=True).run()


if __name__ == "__main__":
    main()
