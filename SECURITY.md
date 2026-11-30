# Security Policy

Omatext reads your text messages, so security reports are taken seriously.

## Reporting a vulnerability

Please **do not open a public issue**. Report privately through GitHub:
**Security → Report a vulnerability** on this repository
(<https://github.com/NostraJames/omatext/security/advisories/new>).

Include what you found, how to reproduce it, and the version or commit you tested.
You should get a reply within a week.

## Scope

- How Omatext stores messages and contacts (`~/.local/share/omatext/`)
- Parsing of data from the phone (bMessage, vCard) and from D-Bus
- The background service, the window, and the bar widget

## Design notes

- No network access: everything goes over local Bluetooth (BlueZ / obexd) and D-Bus.
- Message data is stored in a directory only your user can read (mode 0700).
- External commands are started with argument lists, never through a shell.
