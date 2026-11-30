#pragma once

// The phone-independent half of Omatext: what a message is, how messages are
// grouped into conversations, the on-disk store both the daemon and the window
// read, and the two text formats the phone speaks (bMessage and vCard). None
// of it touches Bluetooth, so all of it is tested offscreen.

#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

namespace omatext {

struct Message {
    QString id;       // The phone's MAP handle, or "local-…" for one sent from here not yet seen on the phone.
    QString folder;   // "inbox" or "sent".
    QString address;  // The other person's number or email, as the phone wrote it.
    QString name;     // The name the phone gave, when it gave one.
    QString text;
    QDateTime time;
    QString status;   // For sent messages: "sending", "sent" or "failed". Empty for received ones.
    bool read = true;
    // In a group conversation, everyone in it besides this computer's owner
    // and the sender (for a message sent from here: everyone it went to).
    QStringList participants;
    // Whether the daemon has read the whole bMessage (full text, recipients).
    bool checked = false;

    bool outgoing() const { return folder != "inbox"; }
    bool group() const { return !participants.isEmpty(); }
    // Everyone in the conversation besides this computer's owner.
    QStringList members() const;
    QString key() const;
    QJsonObject toJson() const;
    static Message fromJson(const QJsonObject &object);
};

// The conversation a number or email belongs to: digits only, without a
// leading US country code, so "+1 (214) 555-0100" and "2145550100" match;
// emails (iMessage) lowercased.
QString conversationKey(const QString &address);

// The conversation of a group: its members' keys, sorted, so the same people
// make the same conversation whoever writes. "group:2145550100,9725550199".
QString groupKey(const QStringList &members);
inline bool isGroupKey(const QString &key) { return key.startsWith("group:"); }

// MAP timestamps are local time without a zone: "20261128T205120".
QDateTime parseMapTime(const QString &timestamp);

// A bMessage (MAP 1.0) asking the phone to send `text` to `numbers`: one for a
// conversation, several for a group.
QByteArray buildBMessage(const QStringList &numbers, const QString &text);
inline QByteArray buildBMessage(const QString &number, const QString &text) {
    return buildBMessage(QStringList{number}, text);
}

// What a bMessage the phone sent back says: who wrote it, who else it went
// to, and its text.
struct BMessage {
    QString originatorName;
    QString originatorAddress;
    QStringList recipients;  // Non-empty ones only; iOS leaves a single empty one for a plain text.
    QString text;
};
BMessage parseBMessage(const QByteArray &bmessage);
inline QString bMessageText(const QByteArray &bmessage) { return parseBMessage(bmessage).text; }

// What the bar widget shows: the phone's state and the newest unread
// messages, with names, in one small file it can read without our code.
QJsonObject unreadSummary(const QList<Message> &messages, const QHash<QString, QString> &contacts, int limit = 20);

// Conversation key to display name, from a phonebook in vCard 2.1 or 3.0.
QHash<QString, QString> parseVCards(const QByteArray &vcards);

// Everything Omatext remembers, in one directory: messages.json, contacts.json
// and status.json. The daemon writes; the window reads and watches. Each file is
// replaced atomically, so a reader never sees half of one.
class Store {
public:
    explicit Store(const QString &directory);

    QString directory() const { return m_directory; }
    QString messagesPath() const;
    QString contactsPath() const;
    QString statusPath() const;
    QString unreadPath() const;

    bool load();
    bool save() const;

    const QList<Message> &messages() const { return m_messages; }
    // Adds a message, or updates the one it already is. A message the phone
    // reports from its sent folder replaces the local copy we recorded when we
    // sent it. Returns true if it was new.
    bool merge(const Message &message);
    bool contains(const QString &id) const;
    void setStatus(const QString &id, const QString &status);
    // Marks a conversation's received messages read, and returns their ids.
    QStringList markRead(const QString &key);

    QHash<QString, QString> loadContacts() const;
    bool saveContacts(const QHash<QString, QString> &contacts) const;

    QJsonObject loadStatus() const;
    bool saveStatus(const QJsonObject &status) const;
    bool saveUnread(const QJsonObject &unread) const;

private:
    QString m_directory;
    QList<Message> m_messages;
};

} // namespace omatext
