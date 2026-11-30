#include "messages.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStringList>

#include <algorithm>

namespace omatext {

namespace {

bool writeJson(const QString &path, const QJsonDocument &document) {
    // Messages are private, so their directory is the owner's alone; the files
    // inside keep the umask's default, as QSaveFile gives them.
    const QFileInfo info(path);
    if (!QDir().mkpath(info.absolutePath()))
        return false;
    QFile::setPermissions(info.absolutePath(), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(document.toJson(QJsonDocument::Indented));
    return file.commit();
}

QJsonDocument readJson(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll());
}

// vCard 2.1 phones may send names as quoted-printable UTF-8.
QString decodeQuotedPrintable(const QByteArray &value) {
    QByteArray out;
    for (qsizetype i = 0; i < value.size(); ++i) {
        if (value[i] == '=' && i + 2 < value.size()) {
            bool ok = false;
            const char byte = char(value.mid(i + 1, 2).toInt(&ok, 16));
            if (ok) {
                out += byte;
                i += 2;
                continue;
            }
        }
        out += value[i];
    }
    return QString::fromUtf8(out);
}

} // namespace

QString conversationKey(const QString &address) {
    const QString trimmed = address.trimmed();
    if (trimmed.contains('@'))
        return trimmed.toLower();
    QString digits;
    for (const QChar c : trimmed)
        if (c.isDigit())
            digits += c;
    if (digits.size() == 11 && digits.startsWith('1'))
        digits.remove(0, 1);
    return digits.isEmpty() ? trimmed.toLower() : digits;
}

QStringList Message::members() const {
    QStringList members = participants;
    if (!address.isEmpty())
        members.prepend(address);
    return members;
}

QString Message::key() const { return group() ? groupKey(members()) : conversationKey(address); }

QString groupKey(const QStringList &members) {
    QStringList keys;
    for (const QString &member : members) {
        const QString key = conversationKey(member);
        if (!key.isEmpty() && !keys.contains(key))
            keys << key;
    }
    keys.sort();
    return "group:" + keys.join(',');
}

QJsonObject Message::toJson() const {
    QJsonObject object{{"id", id},           {"folder", folder}, {"address", address},
                       {"text", text},       {"time", time.toMSecsSinceEpoch()}};
    if (!name.isEmpty())
        object["name"] = name;
    if (!status.isEmpty())
        object["status"] = status;
    if (!read)
        object["unread"] = true;
    if (!participants.isEmpty())
        object["participants"] = QJsonArray::fromStringList(participants);
    if (checked)
        object["checked"] = true;
    return object;
}

Message Message::fromJson(const QJsonObject &object) {
    Message message;
    message.id = object["id"].toString();
    message.folder = object["folder"].toString();
    message.address = object["address"].toString();
    message.name = object["name"].toString();
    message.text = object["text"].toString();
    message.time = QDateTime::fromMSecsSinceEpoch(qint64(object["time"].toDouble()));
    message.status = object["status"].toString();
    message.read = !object["unread"].toBool();
    for (const QJsonValue &participant : object["participants"].toArray())
        message.participants << participant.toString();
    message.checked = object["checked"].toBool();
    return message;
}

QDateTime parseMapTime(const QString &timestamp) {
    // Some phones append a zone offset ("+0100") or a "Z"; the first fifteen
    // characters are always the local date and time.
    QDateTime time = QDateTime::fromString(timestamp.left(15), "yyyyMMdd'T'HHmmss");
    return time.isValid() ? time : QDateTime();
}

QByteArray buildBMessage(const QStringList &numbers, const QString &text) {
    // Lines in a bMessage end in CRLF, and LENGTH counts the bytes of the
    // whole BEGIN:MSG … END:MSG block. Each recipient is a vCard in the envelope.
    QString body = text;
    body.replace("\r\n", "\n").replace('\r', '\n').replace("\n", "\r\n");
    const QByteArray message = "BEGIN:MSG\r\n" + body.toUtf8() + "\r\nEND:MSG\r\n";
    QByteArray recipients;
    for (const QString &number : numbers)
        recipients += "BEGIN:VCARD\r\nVERSION:2.1\r\nTEL:" + number.trimmed().toUtf8() + "\r\nEND:VCARD\r\n";
    return "BEGIN:BMSG\r\nVERSION:1.0\r\nSTATUS:UNREAD\r\nTYPE:SMS_GSM\r\nFOLDER:telecom/msg/outbox\r\n"
           "BEGIN:BENV\r\n"
           + recipients
           + "BEGIN:BBODY\r\nCHARSET:UTF-8\r\nLENGTH:" + QByteArray::number(message.size()) + "\r\n" + message
           + "END:BBODY\r\nEND:BENV\r\nEND:BMSG\r\n";
}

BMessage parseBMessage(const QByteArray &bmessage) {
    BMessage parsed;
    const qsizetype begin = bmessage.indexOf("BEGIN:MSG");
    if (begin >= 0) {
        const qsizetype start = bmessage.indexOf('\n', begin);
        const qsizetype end = bmessage.indexOf("END:MSG", start);
        if (start >= 0 && end >= 0) {
            parsed.text = QString::fromUtf8(bmessage.mid(start + 1, end - start - 1));
            parsed.text.replace("\r\n", "\n");
            if (parsed.text.endsWith('\n'))
                parsed.text.chop(1);
        }
    }

    // The vCard before BEGIN:BENV is who wrote it; those inside the envelope,
    // before its body, are who it went to. iOS always sends exactly one
    // recipient there, with an empty N and TEL, group text or not: it never
    // says who else a message went to.
    const qsizetype body = bmessage.indexOf("BEGIN:BBODY");
    QList<QByteArray> lines;
    for (QByteArray line : bmessage.left(body >= 0 ? body : bmessage.size()).split('\n')) {
        if (line.endsWith('\r'))
            line.chop(1);
        // A line that starts with a space continues the one before.
        if ((line.startsWith(' ') || line.startsWith('\t')) && !lines.isEmpty())
            lines.last() += line.mid(1);
        else
            lines << line.trimmed();
    }
    bool inCard = false, inEnvelope = false;
    QString name, address;
    for (const QByteArray &line : std::as_const(lines)) {
        if (line.toUpper() == "BEGIN:BENV") {
            inEnvelope = true;
        } else if (line.toUpper() == "BEGIN:VCARD") {
            inCard = true;
            name.clear();
            address.clear();
        } else if (line.toUpper() == "END:VCARD") {
            inCard = false;
            if (!inEnvelope) {
                parsed.originatorName = name;
                parsed.originatorAddress = address;
            } else if (!address.isEmpty()) {
                parsed.recipients << address;
            }
        } else if (inCard) {
            const qsizetype colon = line.indexOf(':');
            if (colon < 0)
                continue;
            // vCard 3.0 may group fields: "item1.TEL;type=CELL:…".
            const QByteArray field = line.left(colon).split(';').first().split('.').last().toUpper();
            const QByteArray raw = line.mid(colon + 1);
            const QString value =
                (line.left(colon).toUpper().contains("QUOTED-PRINTABLE") ? decodeQuotedPrintable(raw)
                                                                         : QString::fromUtf8(raw))
                    .trimmed();
            if (field == "FN" && !value.isEmpty())
                name = value;
            else if (field == "N" && name.isEmpty() && !value.isEmpty())
                name = QStringList{value.section(';', 1, 1), value.section(';', 0, 0)}.join(' ').trimmed();
            else if ((field == "TEL" || field == "EMAIL") && !value.isEmpty() && address.isEmpty())
                address = value;
        }
    }
    return parsed;
}

QJsonObject unreadSummary(const QList<Message> &messages, const QHash<QString, QString> &contacts, int limit) {
    auto nameOf = [&](const QString &address, const QString &fallback) {
        const QString name = contacts.value(conversationKey(address), fallback);
        return name.isEmpty() ? address : name;
    };
    QList<Message> unread;
    for (const Message &message : messages)
        if (!message.outgoing() && !message.read)
            unread << message;
    std::sort(unread.begin(), unread.end(), [](const Message &a, const Message &b) { return a.time > b.time; });
    QJsonArray items;
    for (const Message &message : unread.mid(0, limit)) {
        QJsonObject item{{"key", message.key()},
                         {"name", nameOf(message.address, message.name)},
                         {"text", message.text.left(200)},
                         {"time", message.time.toMSecsSinceEpoch()}};
        if (message.group()) {
            QStringList others;
            for (const QString &participant : message.participants)
                others << nameOf(participant, {});
            item["group"] = others.join(", ");
        }
        items << item;
    }
    return {{"count", int(unread.size())}, {"items", items}};
}

QHash<QString, QString> parseVCards(const QByteArray &vcards) {
    // Unfold first: a line that starts with a space continues the one before.
    QList<QByteArray> lines;
    for (QByteArray line : vcards.split('\n')) {
        if (line.endsWith('\r'))
            line.chop(1);
        if ((line.startsWith(' ') || line.startsWith('\t')) && !lines.isEmpty())
            lines.last() += line.mid(1);
        else
            lines << line;
    }

    QHash<QString, QString> contacts;
    QString name;
    QStringList numbers;
    for (const QByteArray &line : lines) {
        const qsizetype colon = line.indexOf(':');
        if (colon < 0)
            continue;
        const QByteArray property = line.left(colon).toUpper();
        const QByteArray value = line.mid(colon + 1);
        const QByteArray field = property.split(';').first();
        auto decoded = [&] {
            return property.contains("QUOTED-PRINTABLE") ? decodeQuotedPrintable(value) : QString::fromUtf8(value);
        };
        if (field == "BEGIN") {
            name.clear();
            numbers.clear();
        } else if (field == "FN") {
            name = decoded().trimmed();
        } else if (field == "N" && name.isEmpty()) {
            // "Last;First;Middle;Prefix;Suffix", for cards without FN.
            const QStringList parts = decoded().split(';');
            name = QStringList{parts.value(1), parts.value(0)}.join(' ').trimmed();
        } else if (field == "TEL" || field == "EMAIL") {
            numbers << QString::fromUtf8(value);
        } else if (field == "END" && !name.isEmpty()) {
            for (const QString &number : numbers)
                if (!conversationKey(number).isEmpty())
                    contacts.insert(conversationKey(number), name);
        }
    }
    return contacts;
}

Store::Store(const QString &directory) : m_directory(directory) {}

QString Store::messagesPath() const { return m_directory + "/messages.json"; }
QString Store::contactsPath() const { return m_directory + "/contacts.json"; }
QString Store::statusPath() const { return m_directory + "/status.json"; }
QString Store::unreadPath() const { return m_directory + "/unread.json"; }

bool Store::load() {
    m_messages.clear();
    const QJsonDocument document = readJson(messagesPath());
    for (const QJsonValue &value : document.array())
        m_messages << Message::fromJson(value.toObject());
    return !document.isNull();
}

bool Store::save() const {
    QList<Message> sorted = m_messages;
    std::stable_sort(sorted.begin(), sorted.end(), [](const Message &a, const Message &b) { return a.time < b.time; });
    QJsonArray array;
    for (const Message &message : sorted)
        array << message.toJson();
    return writeJson(messagesPath(), QJsonDocument(array));
}

bool Store::contains(const QString &id) const {
    return std::any_of(m_messages.begin(), m_messages.end(), [&](const Message &m) { return m.id == id; });
}

bool Store::merge(const Message &message) {
    for (Message &existing : m_messages) {
        if (existing.id == message.id) {
            // What we learned before survives the phone listing it again: a
            // message read here stays read, and its full text and group stay.
            const Message before = existing;
            existing = message;
            if (existing.status.isEmpty())
                existing.status = before.status;
            existing.read = before.read || message.read;
            if (before.checked && !message.checked) {
                existing.checked = true;
                existing.participants = before.participants;
                if (before.text.size() > message.text.size())
                    existing.text = before.text;
                if (existing.name.isEmpty())
                    existing.name = before.name;
            }
            return false;
        }
    }
    // The phone's copy of a message sent from here: the same words to the
    // same person within a few minutes.
    if (message.outgoing() && !message.id.startsWith("local-")) {
        for (Message &existing : m_messages) {
            if (existing.id.startsWith("local-") && existing.key() == message.key()
                && existing.text.trimmed() == message.text.trimmed()
                && qAbs(existing.time.secsTo(message.time)) < 15 * 60) {
                existing.id = message.id;
                existing.status = "sent";
                return false;
            }
        }
    }
    m_messages << message;
    return true;
}

QStringList Store::markRead(const QString &key) {
    QStringList ids;
    for (Message &message : m_messages) {
        if (!message.outgoing() && !message.read && message.key() == key) {
            message.read = true;
            ids << message.id;
        }
    }
    return ids;
}

void Store::setStatus(const QString &id, const QString &status) {
    for (Message &message : m_messages)
        if (message.id == id)
            message.status = status;
}

QHash<QString, QString> Store::loadContacts() const {
    QHash<QString, QString> contacts;
    const QJsonObject object = readJson(contactsPath()).object();
    for (auto it = object.begin(); it != object.end(); ++it)
        contacts.insert(it.key(), it.value().toString());
    return contacts;
}

bool Store::saveContacts(const QHash<QString, QString> &contacts) const {
    QJsonObject object;
    for (auto it = contacts.begin(); it != contacts.end(); ++it)
        object[it.key()] = it.value();
    return writeJson(contactsPath(), QJsonDocument(object));
}

QJsonObject Store::loadStatus() const { return readJson(statusPath()).object(); }

bool Store::saveStatus(const QJsonObject &status) const { return writeJson(statusPath(), QJsonDocument(status)); }

bool Store::saveUnread(const QJsonObject &unread) const { return writeJson(unreadPath(), QJsonDocument(unread)); }

} // namespace omatext
