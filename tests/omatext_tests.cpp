#include <QFont>
#include <QSettings>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>
#include <QJsonArray>

#include "backend.h"
#include "messages.h"
#include "sound.h"
#include "theme.h"
#include "translator.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

// The window's item with this objectName. What a Repeater, ListView or Loader
// makes isn't a QObject child of the window, so findChild never finds it; walk
// the items instead. Popups aren't items: find those with findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

// A hyprctl that answers with response.json beside it and counts its calls.
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// The placeholders in a text, sorted: %1 to %99, and the count (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(), and whether a call passes it
// a count. It walks the code a token at a time, so a string never hides a
// comment or the other way round, C++'s adjacent literals join, and QML's
// single quotes count. A text that isn't a literal can't be in a catalog.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                // The arguments after the text, to the call's closing parenthesis.
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

// QTest types into a QWidget, not a QWindow; one key at a time instead.
void typeText(QWindow *window, const char *text) {
    for (const char *c = text; *c; ++c)
        QTest::keyClick(window, *c);
}

omatext::Message message(const QString &id, const QString &folder, const QString &address, const QString &text,
                         const QDateTime &time) {
    omatext::Message m;
    m.id = id;
    m.folder = folder;
    m.address = address;
    m.text = text;
    m.time = time;
    return m;
}

// A store as the daemon leaves it: two conversations, one with a contact's name.
void writeSample(const QString &directory) {
    omatext::Store store(directory);
    const QDateTime now = QDateTime::currentDateTime();
    auto add = [&](const QString &id, const QString &folder, const QString &address, const QString &text, int minutesAgo) {
        omatext::Message m;
        m.id = id;
        m.folder = folder;
        m.address = address;
        m.text = text;
        m.time = now.addSecs(-60 * minutesAgo);
        m.status = folder == "sent" ? "sent" : "";
        store.merge(m);
    };
    add("m1", "inbox", "+12145550100", "Dinner at 7?", 30);
    add("m2", "sent", "2145550100", "Sounds good", 25);
    add("m3", "inbox", "+19725550199", "Your package has shipped", 90);
    QVERIFY(store.save());
    QVERIFY(store.saveContacts({{"2145550100", "Alex Rivera"}}));
}

} // namespace

class OmatextTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    void conversationKeysMatchOneNumber() {
        QCOMPARE(omatext::conversationKey("+1 (214) 555-0100"), QString("2145550100"));
        QCOMPARE(omatext::conversationKey("2145550100"), QString("2145550100"));
        QCOMPARE(omatext::conversationKey("+44 20 7946 0958"), QString("442079460958"));
        QCOMPARE(omatext::conversationKey(" Someone@iCloud.com "), QString("someone@icloud.com"));
    }

    void mapTimesAreLocal() {
        QCOMPARE(omatext::parseMapTime("20261128T205120"), QDateTime(QDate(2026, 11, 28), QTime(20, 51, 20)));
        QCOMPARE(omatext::parseMapTime("20261128T205120+0100"), QDateTime(QDate(2026, 11, 28), QTime(20, 51, 20)));
        QVERIFY(!omatext::parseMapTime("").isValid());
    }

    void bMessageCountsItsBytes() {
        const QByteArray bmessage = omatext::buildBMessage("+12145550100", "Hej på dig\nline two");
        QVERIFY(bmessage.contains("TEL:+12145550100\r\n"));
        const QByteArray body = "BEGIN:MSG\r\nHej på dig\r\nline two\r\nEND:MSG\r\n";
        QVERIFY(bmessage.contains("LENGTH:" + QByteArray::number(body.size()) + "\r\n" + body));
        QVERIFY(!bmessage.contains("\n\n"));
        QCOMPARE(omatext::bMessageText(bmessage), QString("Hej på dig\nline two"));
    }

    void vCardsGiveNames() {
        const QByteArray vcards = "BEGIN:VCARD\r\nVERSION:3.0\r\nFN:Alex Rivera\r\nTEL;TYPE=CELL:+1 214-555-0100\r\n"
                                  "TEL;TYPE=HOME:(972) 555\r\n 0199\r\nEND:VCARD\r\n"
                                  "BEGIN:VCARD\r\nVERSION:2.1\r\nN;CHARSET=UTF-8;ENCODING=QUOTED-PRINTABLE:S=C3=B8rensen;Mette\r\n"
                                  "EMAIL:mette@example.com\r\nEND:VCARD\r\n"
                                  "BEGIN:VCARD\r\nVERSION:3.0\r\nTEL:5550000\r\nEND:VCARD\r\n";
        const auto contacts = omatext::parseVCards(vcards);
        QCOMPARE(contacts.value("2145550100"), QString("Alex Rivera"));
        QCOMPARE(contacts.value("9725550199"), QString("Alex Rivera"));
        QCOMPARE(contacts.value("mette@example.com"), QString("Mette Sørensen"));
        QVERIFY(!contacts.contains("5550000"));
    }

    void storeTakesThePhonesCopyOfASentMessage() {
        QTemporaryDir dir;
        omatext::Store store(dir.path());
        omatext::Message local = message("local-1", "sent", "2145550100", "On my way", QDateTime::currentDateTime());
        local.status = "sending";
        QVERIFY(store.merge(local));
        omatext::Message phone = message("message42", "sent", "+12145550100", "On my way ",
                                         QDateTime::currentDateTime().addSecs(20));
        phone.status = "sent";
        QVERIFY(!store.merge(phone));
        QCOMPARE(store.messages().size(), 1);
        QCOMPARE(store.messages().first().id, QString("message42"));
        QCOMPARE(store.messages().first().status, QString("sent"));

        // The same message listed again after a reconnect is not a new one.
        QVERIFY(!store.merge(phone));
        QVERIFY(store.save());
        omatext::Store again(dir.path());
        QVERIFY(again.load());
        QCOMPARE(again.messages().size(), 1);
        QCOMPARE(again.messages().first().text, QString("On my way "));
    }

    void backendGroupsConversations() {
        QTemporaryDir dir;
        writeSample(dir.path());
        Backend backend(dir.path(), "org.omarchy.Omatext.Test");
        QCOMPARE(backend.threads().size(), 2);
        const QVariantMap first = backend.threads().first().toMap();
        QCOMPARE(first.value("name").toString(), QString("Alex Rivera"));
        QCOMPARE(first.value("preview").toString(), QString("Sounds good"));
        QVERIFY(first.value("outgoing").toBool());
        QCOMPARE(backend.threads().last().toMap().value("name").toString(), QString("+19725550199"));

        backend.select("2145550100");
        QCOMPARE(backend.currentName(), QString("Alex Rivera"));
        QCOMPARE(backend.messages().size(), 2);
        QCOMPARE(backend.messages().first().toMap().value("text").toString(), QString("Dinner at 7?"));
        QVERIFY(!backend.messages().first().toMap().value("outgoing").toBool());
    }

    void groupTextsAreNotSent() {
        // iOS delivers a Bluetooth message to only the first of several
        // recipients, so the window never starts or answers a group.
        QTemporaryDir dir;
        writeSample(dir.path());
        Backend backend(dir.path(), "org.omarchy.Omatext.Test");
        backend.select("2145550100");
        backend.startConversation("2145550100, 9725550199");
        QCOMPARE(backend.currentKey(), QString("2145550100"));
        QVERIFY(backend.error().contains("Group"));
        QVERIFY(!backend.sendTo("2145550100,9725550199", "hi all"));
        QVERIFY(backend.error().contains("Group"));
    }

    void backendFollowsTheDaemon() {
        QTemporaryDir dir;
        Backend backend(dir.path(), "org.omarchy.Omatext.Test");
        QCOMPARE(backend.threads().size(), 0);
        // Without the daemon there is nothing to send through, and it says so.
        QCOMPARE(backend.state(), QString("no-service"));
        backend.startConversation("+1 214 555 0100");
        QCOMPARE(backend.currentKey(), QString("2145550100"));
        QVERIFY(!backend.send("hello"));
        QVERIFY(!backend.error().isEmpty());

        writeSample(dir.path());
        QTRY_COMPARE(backend.threads().size(), 2);
        QTRY_COMPARE(backend.messages().size(), 2);
        // Replaced again, as every save does.
        omatext::Store store(dir.path());
        store.load();
        store.merge(message("m4", "inbox", "2145550100", "See you", QDateTime::currentDateTime()));
        QVERIFY(store.save());
        QTRY_COMPARE(backend.messages().size(), 3);
    }

    void bMessageFromIOSNamesNoOneElse() {
        // A real one from an iPhone (iOS 26), numbers and words changed: the
        // sender's number stands in for its name, and the envelope holds one
        // empty recipient. iOS sends the same for a group text, so a group
        // can't be told from a plain one.
        const QByteArray ios = "BEGIN:BMSG\r\nVERSION:1.0\r\nSTATUS:READ\r\nTYPE:SMS_GSM\r\n"
                               "FOLDER:telecom/msg/inbox\r\nNOTIFICATION:1\r\n"
                               "BEGIN:VCARD\r\nVERSION:2.1\r\nFN;CHARSET=UTF-8:+12145550100\r\n"
                               "N;CHARSET=UTF-8:+12145550100\r\nTEL:+12145550100\r\nEND:VCARD\r\n"
                               "BEGIN:BENV\r\nBEGIN:VCARD\r\nVERSION:2.1\r\nN;CHARSET=UTF-8:\r\n"
                               "TEL;CHARSET=UTF-8:\r\nEND:VCARD\r\n"
                               "BEGIN:BBODY\r\nCHARSET:UTF-8\r\nLANGUAGE:UNKNOWN\r\nLENGTH:44\r\n"
                               "BEGIN:MSG\r\nSee you all at six \xe2\x80\xa6 bring snacks\r\nEND:MSG\r\n"
                               "END:BBODY\r\nEND:BENV\r\nEND:BMSG\r\n";
        const omatext::BMessage parsed = omatext::parseBMessage(ios);
        QCOMPARE(parsed.originatorAddress, QString("+12145550100"));
        QCOMPARE(parsed.originatorName, QString("+12145550100"));
        QVERIFY(parsed.recipients.isEmpty());
        QCOMPARE(parsed.text, QString::fromUtf8("See you all at six \xe2\x80\xa6 bring snacks"));

        // The same with bare LFs, as some phones write.
        QByteArray lf = ios;
        lf.replace("\r\n", "\n");
        QCOMPARE(omatext::parseBMessage(lf).originatorAddress, QString("+12145550100"));
        QVERIFY(omatext::parseBMessage(lf).recipients.isEmpty());
    }

    void bMessageReadsVCardVariants() {
        // Other phones' recipients: vCard 3.0 grouped fields, iMessage emails,
        // quoted-printable names and folded lines.
        const QByteArray other = "BEGIN:BMSG\r\nVERSION:1.0\r\n"
                                 "BEGIN:VCARD\r\nVERSION:2.1\r\nN;ENCODING=QUOTED-PRINTABLE;CHARSET=UTF-8:S=C3=B8rensen;M=C3=A5ns\r\n"
                                 "TEL:+4512345678\r\nEND:VCARD\r\n"
                                 "BEGIN:BENV\r\n"
                                 "BEGIN:VCARD\r\nVERSION:3.0\r\nitem1.TEL;type=CELL:+1214555\r\n 0199\r\nEND:VCARD\r\n"
                                 "BEGIN:VCARD\r\nVERSION:3.0\r\nEMAIL;type=INTERNET:sam@example.com\r\nEND:VCARD\r\n"
                                 "BEGIN:BBODY\r\nBEGIN:MSG\r\nhi\r\nEND:MSG\r\nEND:BBODY\r\nEND:BENV\r\nEND:BMSG\r\n";
        const omatext::BMessage parsed = omatext::parseBMessage(other);
        QCOMPARE(parsed.originatorName, QString::fromUtf8("M\xc3\xa5ns S\xc3\xb8rensen"));
        QCOMPARE(parsed.recipients, (QStringList{"+12145550199", "sam@example.com"}));
    }

    void bMessageNamesTheGroup() {
        // As a phone that names a group's members would send one (iOS doesn't):
        // who wrote it before the envelope, recipients in it.
        const QByteArray group = "BEGIN:BMSG\r\nVERSION:1.0\r\nSTATUS:UNREAD\r\nTYPE:SMS_GSM\r\nFOLDER:telecom/msg/inbox\r\n"
                                 "BEGIN:VCARD\r\nVERSION:2.1\r\nFN;CHARSET=UTF-8:Alex Rivera\r\nN;CHARSET=UTF-8:Rivera;Alex\r\n"
                                 "TEL:+12145550100\r\nEND:VCARD\r\nBEGIN:BENV\r\n"
                                 "BEGIN:VCARD\r\nVERSION:2.1\r\nTEL:+19725550199\r\nEND:VCARD\r\n"
                                 "BEGIN:VCARD\r\nVERSION:2.1\r\nTEL:+14695550123\r\nEND:VCARD\r\n"
                                 "BEGIN:BBODY\r\nCHARSET:UTF-8\r\nLENGTH:24\r\nBEGIN:MSG\r\nWho's in?\r\nEND:MSG\r\n"
                                 "END:BBODY\r\nEND:BENV\r\nEND:BMSG\r\n";
        const omatext::BMessage parsed = omatext::parseBMessage(group);
        QCOMPARE(parsed.originatorName, QString("Alex Rivera"));
        QCOMPARE(parsed.originatorAddress, QString("+12145550100"));
        QCOMPARE(parsed.recipients, (QStringList{"+19725550199", "+14695550123"}));
        QCOMPARE(parsed.text, QString("Who's in?"));

        // A plain text has one empty recipient, which is no one.
        const QByteArray plain = "BEGIN:BMSG\r\nBEGIN:VCARD\r\nVERSION:2.1\r\nTEL:+12145550100\r\nEND:VCARD\r\n"
                                 "BEGIN:BENV\r\nBEGIN:VCARD\r\nVERSION:2.1\r\nN;CHARSET=UTF-8:\r\nTEL;CHARSET=UTF-8:\r\n"
                                 "END:VCARD\r\nBEGIN:BBODY\r\nBEGIN:MSG\r\nhi\r\nEND:MSG\r\nEND:BBODY\r\nEND:BENV\r\nEND:BMSG\r\n";
        QVERIFY(omatext::parseBMessage(plain).recipients.isEmpty());

        // Sending to a group puts each member in the envelope.
        const QByteArray out = omatext::buildBMessage(QStringList{"+12145550100", "+19725550199"}, "hey");
        QCOMPARE(out.count("BEGIN:VCARD"), 2);
        QCOMPARE(omatext::parseBMessage(out).recipients, (QStringList{"+12145550100", "+19725550199"}));
    }

    void groupsHaveOneKeyWhoeverWrites() {
        omatext::Message fromAlex = message("g1", "inbox", "+12145550100", "Who's in?", QDateTime::currentDateTime());
        fromAlex.participants = {"+19725550199"};
        omatext::Message fromSam = message("g2", "inbox", "9725550199", "Me", QDateTime::currentDateTime());
        fromSam.participants = {"(214) 555-0100"};
        QCOMPARE(fromAlex.key(), QString("group:2145550100,9725550199"));
        QCOMPARE(fromSam.key(), fromAlex.key());
        omatext::Message ours = message("local-2", "sent", "", "Count me in", QDateTime::currentDateTime());
        ours.participants = {"9725550199", "2145550100"};
        QCOMPARE(ours.key(), fromAlex.key());
        QVERIFY(omatext::isGroupKey(ours.key()));
    }

    void readStaysReadAndCounts() {
        QTemporaryDir dir;
        omatext::Store store(dir.path());
        omatext::Message first = message("m1", "inbox", "2145550100", "one", QDateTime::currentDateTime().addSecs(-60));
        first.read = false;
        omatext::Message second = message("m2", "inbox", "2145550100", "two", QDateTime::currentDateTime());
        second.read = false;
        store.merge(first);
        store.merge(second);

        QJsonObject summary = omatext::unreadSummary(store.messages(), {{"2145550100", "Alex Rivera"}});
        QCOMPARE(summary["count"].toInt(), 2);
        QCOMPARE(summary["items"].toArray().first().toObject()["text"].toString(), QString("two"));
        QCOMPARE(summary["items"].toArray().first().toObject()["name"].toString(), QString("Alex Rivera"));

        QCOMPARE(store.markRead("2145550100"), (QStringList{"m1", "m2"}));
        // The phone listing it as unread again doesn't undo reading it here.
        store.merge(first);
        QCOMPARE(omatext::unreadSummary(store.messages(), {})["count"].toInt(), 0);
    }

    void backendShowsGroupsAndUnread() {
        QTemporaryDir dir;
        omatext::Store store(dir.path());
        omatext::Message a = message("g1", "inbox", "+12145550100", "Who's in?", QDateTime::currentDateTime().addSecs(-60));
        a.participants = {"+19725550199"};
        a.read = false;
        omatext::Message b = message("g2", "inbox", "+19725550199", "Me!", QDateTime::currentDateTime());
        b.participants = {"+12145550100"};
        b.read = false;
        store.merge(a);
        store.merge(b);
        QVERIFY(store.save());
        QVERIFY(store.saveContacts({{"2145550100", "Alex Rivera"}, {"9725550199", "Sam Okafor"}}));

        Backend backend(dir.path(), "org.omarchy.Omatext.Test");
        QCOMPARE(backend.threads().size(), 1);
        const QVariantMap thread = backend.threads().first().toMap();
        QVERIFY(thread["group"].toBool());
        QCOMPARE(thread["unread"].toInt(), 2);
        QCOMPARE(thread["name"].toString(), QString("Sam, Alex"));
        QCOMPARE(thread["address"].toString(), QString("+19725550199,+12145550100"));

        Conversation *conversation = backend.conversation(thread["key"].toString());
        QCOMPARE(conversation, backend.conversation(thread["key"].toString()));
        QCOMPARE(conversation->messages().size(), 2);
        QCOMPARE(conversation->messages().first().toMap()["sender"].toString(), QString("Alex Rivera"));
        QVERIFY(conversation->messages().first().toMap()["showSender"].toBool());
        QCOMPARE(conversation->messages().last().toMap()["sender"].toString(), QString("Sam Okafor"));
        QVERIFY(!conversation->messages().first().toMap()["newSpeaker"].toBool());
        QVERIFY(conversation->messages().last().toMap()["newSpeaker"].toBool());
    }

    void lookIsRemembered() {
        QTemporaryDir dir;
        Backend backend(dir.path() + "/data", "org.omarchy.Omatext.Test");
        backend.setSettingsPath(dir.path() + "/settings.ini");
        backend.setSettingsPath(dir.path() + "/settings.ini");
        QCOMPARE(backend.look(), QString("standard"));
        backend.setLook("terminal");
        backend.setLook("nonsense");
        QCOMPARE(backend.look(), QString("terminal"));
        Backend again(dir.path() + "/data", "org.omarchy.Omatext.Test");
        again.setSettingsPath(dir.path() + "/settings.ini");
        QCOMPARE(again.look(), QString("terminal"));
        again.setLook("lazygit");
        Backend lazy(dir.path() + "/data", "org.omarchy.Omatext.Test");
        lazy.setSettingsPath(dir.path() + "/settings.ini");
        QCOMPARE(lazy.look(), QString("lazygit"));
        QVERIFY(!backend.monoFont().isEmpty());
    }

    void customSoundSitsBesideSettings() {
        QCOMPARE(omatext::customSoundPath("/home/x/.config/omatext/settings.ini"),
                 QString("/home/x/.config/omatext/sound.wav"));
    }

    void soundIsRemembered() {
        QTemporaryDir dir;
        const QString ini = dir.path() + "/settings.ini";
        QVERIFY(omatext::soundEnabled(ini));
        Backend backend(dir.path() + "/data", "org.omarchy.Omatext.Test");
        backend.setSettingsPath(ini);
        QVERIFY(backend.sound());
        // Only off: turning it on plays the ping, which a test shouldn't.
        backend.setSound(false);
        QVERIFY(!backend.sound());
        QVERIFY(!omatext::soundEnabled(ini));
        Backend again(dir.path() + "/data", "org.omarchy.Omatext.Test");
        again.setSettingsPath(ini);
        QVERIFY(!again.sound());
    }

    void textScaleIsRememberedAndKeptInRange() {
        QTemporaryDir dir;
        const QString ini = dir.path() + "/settings.ini";
        Backend backend(dir.path() + "/data", "org.omarchy.Omatext.Test");
        backend.setSettingsPath(ini);
        QCOMPARE(backend.textScale(), 1.0);
        backend.setTextScale(1.24);
        QCOMPARE(backend.textScale(), 1.2);
        backend.setTextScale(9);
        QCOMPARE(backend.textScale(), 1.6);
        backend.setTextScale(0.1);
        QCOMPARE(backend.textScale(), 0.8);
        backend.setTextScale(1.3);
        Backend again(dir.path() + "/data", "org.omarchy.Omatext.Test");
        again.setSettingsPath(ini);
        QCOMPARE(again.textScale(), 1.3);
        // A hand-edited file with nonsense in it falls back to the normal size.
        QSettings(ini, QSettings::IniFormat).setValue("textScale", "huge");
        again.setSettingsPath(ini);
        QCOMPARE(again.textScale(), 1.0);
    }

    void pingIsAWav() {
        const QByteArray wav = omatext::pingWav();
        QVERIFY(wav.startsWith("RIFF"));
        QCOMPARE(wav.mid(8, 8), QByteArray("WAVEfmt "));
        QCOMPARE(qFromLittleEndian<quint32>(wav.constData() + 4), quint32(wav.size() - 8));
        QCOMPARE(qFromLittleEndian<quint32>(wav.constData() + 40), quint32(wav.size() - 44));
        // Short enough to stay a ping, long enough to be heard.
        const double seconds = (wav.size() - 44) / 2.0 / 44100;
        QVERIFY(seconds > 0.3 && seconds < 1.5);
        // Loud, but never clipped.
        int peak = 0;
        for (int i = 44; i + 1 < wav.size(); i += 2)
            peak = std::max(peak, std::abs(int(qFromLittleEndian<qint16>(wav.constData() + i))));
        QVERIFY(peak > 8000 && peak < 32767);
    }

    void backendReadsTheBarPosition() {
        QTemporaryDir dir;
        Backend backend(dir.path() + "/data", "org.omarchy.Omatext.Test");
        backend.setSettingsPath(dir.path() + "/settings.ini");
        const QString shell = dir.path() + "/shell.json";
        backend.setShellPaths(shell, dir.path() + "/plugins", {});
        QCOMPARE(backend.barPosition(), QString("off"));
        QVERIFY(write(shell, R"({"bar":{"layout":{"left":[{"id":"omarchy.menu"}],"centerEnd":[{"id":"omatext.bar"}]}}})"));
        backend.readBarPosition();
        QCOMPARE(backend.barPosition(), QString("center"));
        QVERIFY(write(shell, R"({"bar":{"layout":{"right":[{"id":"omatext.bar"}]}}})"));
        backend.readBarPosition();
        QCOMPARE(backend.barPosition(), QString("right"));

        // Without the widget installed, choosing a place says so rather than failing quietly.
        QVERIFY(write(shell, "{}"));
        backend.readBarPosition();
        backend.setBarPosition("left");
        QVERIFY(!backend.barError().isEmpty());
        QCOMPARE(backend.barPosition(), QString("off"));
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        // The fake Hyprland lives outside the theme directory, whose changes
        // the Theme also follows.
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        // Once on start, and once more when the event socket connects.
        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        // Events arrive in pieces; only a whole configreloaded line counts.
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        // Before the first pick there is no ~/.config/omarchy to watch.
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        // An untranslated counted string falls back to English, with English rules.
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        // en.json is what translators work from: every text the sources
        // translate is in it, as itself or, when counted, as its English
        // plural forms, and nothing else is.
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        // A catalog may lack a string (it shows in English meanwhile), but what
        // it has translates something in en.json, with the same placeholders,
        // and a counted string has every form its language uses.
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            // Some languages reach a form only at a million ("many" in French).
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    // A form other than "other" may say its number in words.
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void windowLoadsAndAnswersTheKeyboard() {
        // A temp language and theme, so the test never depends on the desktop's.
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        writeSample(dir.path() + "/data");
        Backend backend(dir.path() + "/data", "org.omarchy.Omatext.Test");
        backend.setSettingsPath(dir.path() + "/settings.ini");

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        // Ctrl+Down walks into the newest conversation.
        auto *name = item(window->contentItem(), "conversationName");
        QVERIFY(name);
        QTest::keyClick(window, Qt::Key_Down, Qt::ControlModifier);
        QCOMPARE(backend.currentKey(), QString("2145550100"));
        QCOMPARE(name->property("text").toString(), QString("Alex Rivera"));

        // The status says the daemon isn't running, and how to start it.
        auto *status = item(window->contentItem(), "status");
        QVERIFY(status->property("text").toString().contains("systemctl --user enable --now omatext"));

        // Ctrl+N asks for a number, and Enter starts that conversation.
        auto *dialog = window->findChild<QObject *>("newDialog");
        QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier);
        QTRY_VERIFY(dialog->property("opened").toBool());
        typeText(window, "+44 20 7946 0958");
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QCOMPARE(backend.currentKey(), QString("442079460958"));
        QCOMPARE(name->property("text").toString(), QString("+44 20 7946 0958"));

        // Typing goes to the message field; Enter without a phone shows why it didn't send.
        auto *compose = item(window->contentItem(), "compose");
        QTRY_VERIFY(compose->hasActiveFocus());
        typeText(window, "hi");
        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(compose->property("text").toString(), QString("hi"));
        QVERIFY(item(window->contentItem(), "error")->isVisible());

        // Quitting with a draft asks first; Escape keeps it.
        auto *discard = window->findChild<QObject *>("discardDialog");
        QTest::keyClick(window, Qt::Key_Q, Qt::ControlModifier);
        QTRY_VERIFY(discard->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!discard->property("visible").toBool());
        QCOMPARE(compose->property("text").toString(), QString("hi"));

        // Ctrl+, opens Settings, with the bar icon off until it's placed.
        auto *settings = window->findChild<QObject *>("settings");
        QTest::keyClick(window, Qt::Key_Comma, Qt::ControlModifier);
        QTRY_VERIFY(settings->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!settings->property("visible").toBool());

        // Ctrl+= makes the text bigger, Ctrl+0 puts it back.
        const int normal = window->property("font").value<QFont>().pixelSize();
        QTest::keyClick(window, Qt::Key_Equal, Qt::ControlModifier);
        QTRY_VERIFY(window->property("font").value<QFont>().pixelSize() > normal);
        QTest::keyClick(window, Qt::Key_0, Qt::ControlModifier);
        QTRY_COMPARE(window->property("font").value<QFont>().pixelSize(), normal);

        auto *help = window->findChild<QObject *>("help");
        QTest::keyClick(window, Qt::Key_F1);
        QTRY_VERIFY(help->property("opened").toBool());
        // A Material popup animates out: `opened` drops at once, `visible` after.
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(OmatextTests)
#include "omatext_tests.moc"
