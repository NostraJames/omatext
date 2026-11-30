#include "phone.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusServiceWatcher>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonObject>
#include <QDBusVariant>
#include <QTimer>
#include <QUuid>

#include <algorithm>

using InterfaceMap = QMap<QString, QVariantMap>;
using ObjectMap = QMap<QDBusObjectPath, InterfaceMap>;
using MessageMap = QMap<QDBusObjectPath, QVariantMap>;
Q_DECLARE_METATYPE(InterfaceMap)
Q_DECLARE_METATYPE(ObjectMap)
Q_DECLARE_METATYPE(MessageMap)

namespace {

const QString Bluez = "org.bluez";
const QString Obex = "org.bluez.obex";
const QString ObjectManager = "org.freedesktop.DBus.ObjectManager";
const QString Properties = "org.freedesktop.DBus.Properties";
const QString Device = "org.bluez.Device1";
const QString Adapter = "org.bluez.Adapter1";
const QString MessageAccess = "org.bluez.obex.MessageAccess1";
const QString MessageInterface = "org.bluez.obex.Message1";
const QString Transfer = "org.bluez.obex.Transfer1";
// MAP's Message Access Server: what a phone that shares messages advertises.
const QString MapServer = "00001132-0000-1000-8000-00805f9b34fb";

QDBusConnection bus(bool system) { return system ? QDBusConnection::systemBus() : QDBusConnection::sessionBus(); }

// A message arriving now, not one the phone lists again after a reconnect.
bool recent(const QDateTime &time) { return !time.isValid() || time.secsTo(QDateTime::currentDateTime()) < 30 * 60; }

} // namespace

Phone::Phone(omatext::Store *store, QObject *parent) : QObject(parent), m_store(store) {
    qDBusRegisterMetaType<InterfaceMap>();
    qDBusRegisterMetaType<ObjectMap>();
    qDBusRegisterMetaType<MessageMap>();
}

void Phone::start() {
    for (const QJsonValue &self : m_store->loadStatus().value("self").toArray())
        m_self << self.toString();
    QDBusConnection system = QDBusConnection::systemBus();
    system.connect(Bluez, "/", ObjectManager, "InterfacesAdded", this, SLOT(onBluezObjectsChanged(QDBusMessage)));
    system.connect(Bluez, "/", ObjectManager, "InterfacesRemoved", this, SLOT(onBluezObjectsChanged(QDBusMessage)));
    system.connect(Bluez, {}, Properties, "PropertiesChanged", this, SLOT(onBluezPropertiesChanged(QDBusMessage)));

    QDBusConnection session = QDBusConnection::sessionBus();
    session.connect(Obex, "/", ObjectManager, "InterfacesAdded", this, SLOT(onObexInterfacesAdded(QDBusMessage)));
    session.connect(Obex, "/", ObjectManager, "InterfacesRemoved", this, SLOT(onObexInterfacesRemoved(QDBusMessage)));
    session.connect(Obex, {}, Properties, "PropertiesChanged", this, SLOT(onObexPropertiesChanged(QDBusMessage)));

    // obexd restarting takes our session with it.
    auto *watcher = new QDBusServiceWatcher(Obex, session, QDBusServiceWatcher::WatchForUnregistration, this);
    connect(watcher, &QDBusServiceWatcher::serviceUnregistered, this, [this] {
        if (!m_session.isEmpty())
            sessionLost();
    });

    findPhone();
}

void Phone::call(bool system, const QString &path, const QString &interface, const QString &method,
                 const QVariantList &arguments, Done done, Failed failed) {
    QDBusMessage message = QDBusMessage::createMethodCall(system ? Bluez : Obex, path, interface, method);
    message.setArguments(arguments);
    // Bluetooth is slow: a session can take several seconds to open.
    auto *watcher = new QDBusPendingCallWatcher(bus(system).asyncCall(message, 60000), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [watcher, done, failed] {
        watcher->deleteLater();
        if (watcher->isError()) {
            qWarning("omatext: %s", qPrintable(watcher->error().message()));
            if (failed)
                failed(watcher->error());
        } else if (done) {
            done(watcher->reply());
        }
    });
}

void Phone::setState(const QString &state, const QString &detail) {
    m_state = state;
    m_detail = detail;
    QJsonObject status{{"state", state}, {"phone", m_phoneName}, {"address", m_address}};
    if (!detail.isEmpty())
        status["detail"] = detail;
    if (!m_contactsError.isEmpty())
        status["contactsError"] = m_contactsError;
    if (!m_self.isEmpty())
        status["self"] = QJsonArray::fromStringList(m_self);
    m_store->saveStatus(status);
    writeUnread();
}

void Phone::persist() {
    m_store->save();
    writeUnread();
}

void Phone::writeUnread() {
    QJsonObject unread = omatext::unreadSummary(m_store->messages(), m_store->loadContacts());
    unread["state"] = m_state;
    unread["phone"] = m_phoneName;
    // The bar widget opens conversations through this binary, wherever it is installed.
    unread["app"] = QCoreApplication::applicationFilePath();
    m_store->saveUnread(unread);
}

void Phone::findPhone() {
    const QDBusMessage reply = QDBusConnection::systemBus().call(
        QDBusMessage::createMethodCall(Bluez, "/", ObjectManager, "GetManagedObjects"));
    if (reply.type() != QDBusMessage::ReplyMessage) {
        setState("no-bluetooth", reply.errorMessage());
        return;
    }
    const ObjectMap objects = qdbus_cast<ObjectMap>(reply.arguments().value(0));

    bool powered = false;
    QString device;
    QVariantMap properties;
    for (auto it = objects.begin(); it != objects.end(); ++it) {
        if (it.value().contains(Adapter) && it.value()[Adapter].value("Powered").toBool())
            powered = true;
        const QVariantMap candidate = it.value().value(Device);
        if (candidate.value("Paired").toBool() && candidate.value("UUIDs").toStringList().contains(MapServer)
            && (device.isEmpty() || candidate.value("Connected").toBool())) {
            device = it.key().path();
            properties = candidate;
        }
    }

    if (!powered) {
        setState("bluetooth-off");
        return;
    }
    if (device.isEmpty()) {
        m_device.clear();
        setState("no-phone");
        return;
    }
    m_device = device;
    m_address = properties.value("Address").toString();
    m_phoneName = properties.value("Alias").toString();

    if (properties.value("Connected").toBool()) {
        openSession();
    } else {
        setState("disconnected");
        // Ask once; afterwards, the phone connecting on its own is what wakes us.
        if (!m_triedConnect) {
            m_triedConnect = true;
            call(true, m_device, Device, "Connect", {}, {});
        }
    }
}

void Phone::Reconnect() {
    m_retries = 0;
    m_triedConnect = false;
    if (m_session.isEmpty())
        findPhone();
    else if (m_synced)
        fetchContacts();
}

void Phone::MarkRead(const QString &key) {
    const QStringList ids = m_store->markRead(key);
    if (ids.isEmpty())
        return;
    persist();
    // Read here is read on the phone too, while it is connected.
    if (m_session.isEmpty())
        return;
    for (const QString &id : ids)
        call(false, m_session + "/" + id, Properties, "Set",
             {MessageInterface, QString("Read"), QVariant::fromValue(QDBusVariant(true))}, {}, [](const QDBusError &) {});
}

void Phone::openSession() {
    if (m_opening || !m_session.isEmpty())
        return;
    m_opening = true;
    setState("connecting");
    call(false, "/org/bluez/obex", "org.bluez.obex.Client1", "CreateSession",
         {m_address, QVariantMap{{"Target", "map"}}},
         [this](const QDBusMessage &reply) {
             m_opening = false;
             m_session = reply.arguments().value(0).value<QDBusObjectPath>().path();
             m_synced = false;
             call(false, m_session, MessageAccess, "SetFolder", {QString("/telecom/msg")},
                  [this](const QDBusMessage &) {
                      syncFolder("inbox", [this] {
                          syncFolder("sent", [this] {
                              m_synced = true;
                              m_retries = 0;
                              m_store->save();
                              setState("connected");
                              fetchContacts();
                              inspectRecent();
                          });
                      });
                  },
                  [this](const QDBusError &error) { setState("error", error.message()); });
         },
         [this](const QDBusError &error) {
             m_opening = false;
             // OBEX 0x43 is Forbidden: iOS refuses until Show Notifications is on.
             if (error.message().contains("0x43") || error.message().contains("Forbidden", Qt::CaseInsensitive)) {
                 setState("forbidden");
             } else {
                 setState("error", error.message());
                 scheduleRetry();
             }
         });
}

void Phone::syncFolder(const QString &folder, std::function<void()> then) {
    QVariantMap filter{{"MaxCount", QVariant::fromValue(quint16(500))},
                       {"SubjectLength", QVariant::fromValue(quint8(255))}};
    call(false, m_session, MessageAccess, "ListMessages", {folder, filter},
         [this, then](const QDBusMessage &reply) {
             const MessageMap messages = qdbus_cast<MessageMap>(reply.arguments().value(0));
             for (auto it = messages.begin(); it != messages.end(); ++it) {
                 const omatext::Message message = toMessage(it.key().path(), it.value());
                 if (!message.address.isEmpty())
                     m_store->merge(message);
             }
             then();
         },
         // A folder the phone doesn't keep (iOS may not list sent messages) is not a failure.
         [then](const QDBusError &) { then(); });
}

omatext::Message Phone::toMessage(const QString &path, const QVariantMap &properties) const {
    omatext::Message message;
    message.id = path.section('/', -1);
    const QString folder = properties.value("Folder").toString();
    message.folder = folder.contains("sent") || folder.contains("outbox") ? "sent" : "inbox";
    const bool outgoing = message.folder == "sent";
    message.address = properties.value(outgoing ? "RecipientAddress" : "SenderAddress").toString();
    const QString name = properties.value(outgoing ? "Recipient" : "Sender").toString();
    if (omatext::conversationKey(name) != omatext::conversationKey(message.address))
        message.name = name;
    message.text = properties.value("Subject").toString();
    message.time = omatext::parseMapTime(properties.value("Timestamp").toString());
    if (!message.time.isValid())
        message.time = QDateTime::currentDateTime();
    message.read = outgoing || properties.value("Read", false).toBool();
    if (outgoing)
        message.status = "sent";
    return message;
}

void Phone::addNew(const QString &path, const omatext::Message &message) {
    const bool isNew = m_store->merge(message);
    persist();
    if (!isNew)
        return;
    // A new message is read whole before it is announced: the listing cuts
    // its text short and says nothing of a group.
    const bool announce = !message.outgoing() && recent(message.time);
    m_inspect.prepend({path, message.id, announce});
    inspectNext();
}

void Phone::inspectRecent() {
    // Messages from the last two weeks that were never read whole, so their
    // groups and long texts show; older ones stay as listed.
    const QDateTime since = QDateTime::currentDateTime().addDays(-14);
    int queued = 0;
    for (const omatext::Message &message : m_store->messages()) {
        if (!message.checked && !message.id.startsWith("local-") && message.time > since && queued < 60) {
            m_inspect.append({m_session + "/" + message.id, message.id, false});
            ++queued;
        }
    }
    inspectNext();
}

void Phone::inspectNext() {
    if (m_inspecting || m_inspect.isEmpty() || m_session.isEmpty())
        return;
    m_inspecting = true;
    const Inspection next = m_inspect.takeFirst();
    auto done = [this, next](const omatext::BMessage *parsed) {
        omatext::Message message;
        bool found = false;
        for (const omatext::Message &candidate : m_store->messages()) {
            if (candidate.id == next.id) {
                message = candidate;
                found = true;
                break;
            }
        }
        if (found && parsed) {
            if (!parsed->text.isEmpty())
                message.text = parsed->text;
            if (message.name.isEmpty() && omatext::conversationKey(parsed->originatorName) != omatext::conversationKey(message.address))
                message.name = parsed->originatorName;
            // Our own number shows as the sender of what we sent; it is
            // never one of a group's other members.
            if (message.outgoing() && !parsed->originatorAddress.isEmpty()) {
                const QString self = omatext::conversationKey(parsed->originatorAddress);
                if (!m_self.contains(self)) {
                    m_self << self;
                    setState(m_state, m_detail);
                }
            }
            QStringList others;
            for (const QString &recipient : parsed->recipients) {
                const QString key = omatext::conversationKey(recipient);
                if (key != omatext::conversationKey(message.address) && !m_self.contains(key))
                    others << recipient;
            }
            if (!message.outgoing())
                message.participants = others;
            message.checked = true;
            // iOS names no recipients at all, group text or not, so what it
            // sends lands in the sender's own conversation.
            if (parsed->recipients.isEmpty())
                qInfo("omatext: message %s: the phone named no recipients, so it goes in the sender's conversation",
                      qPrintable(next.id.left(12)));
            else
                qInfo("omatext: message %s: %lld recipient(s), %lld besides the sender and you",
                      qPrintable(next.id.left(12)), qlonglong(parsed->recipients.size()), qlonglong(others.size()));
            m_store->merge(message);
            persist();
        }
        if (found && next.announce) {
            const QHash<QString, QString> contacts = m_store->loadContacts();
            auto nameOf = [&](const QString &address, const QString &fallback) {
                const QString name = contacts.value(omatext::conversationKey(address), fallback);
                return name.isEmpty() ? address : name;
            };
            QString title = nameOf(message.address, message.name);
            if (message.group()) {
                QStringList others;
                for (const QString &participant : message.participants)
                    others << nameOf(participant, {});
                title += " → " + others.join(", ");
            }
            emit received(message.key(), title, message.text);
        }
        m_inspecting = false;
        inspectNext();
    };
    call(false, next.path, MessageInterface, "Get", {QString(), false},
         [this, done](const QDBusMessage &reply) {
             const QString transfer = reply.arguments().value(0).value<QDBusObjectPath>().path();
             const QString file = qdbus_cast<QVariantMap>(reply.arguments().value(1)).value("Filename").toString();
             watchTransfer(transfer, [done, file](bool ok) {
                 QFile bmessage(file);
                 if (ok && bmessage.open(QIODevice::ReadOnly)) {
                     const omatext::BMessage parsed = omatext::parseBMessage(bmessage.readAll());
                     done(&parsed);
                 } else {
                     done(nullptr);
                 }
                 QFile::remove(file);
             });
         },
         [this, done, next](const QDBusError &error) {
             // A message from an earlier session that the phone no longer
             // lists: there is nothing more to read, so stop asking.
             if (error.type() == QDBusError::UnknownMethod || error.type() == QDBusError::UnknownObject) {
                 const QList<omatext::Message> &messages = m_store->messages();
                 const auto it = std::find_if(messages.begin(), messages.end(),
                                              [&](const omatext::Message &m) { return m.id == next.id; });
                 if (it != messages.end()) {
                     omatext::Message message = *it;
                     message.checked = true;
                     m_store->merge(message);
                     persist();
                 }
             }
             done(nullptr);
         });
}

void Phone::onObexInterfacesAdded(const QDBusMessage &signal) {
    const QString path = signal.arguments().value(0).value<QDBusObjectPath>().path();
    if (m_session.isEmpty() || !m_synced || !path.startsWith(m_session + "/"))
        return;
    const InterfaceMap interfaces = qdbus_cast<InterfaceMap>(signal.arguments().value(1));
    if (!interfaces.contains(MessageInterface))
        return;
    const QVariantMap properties = interfaces[MessageInterface];
    // A message the phone announces (a MAP event) arrives as little more than
    // its folder; listing that folder again fills in the sender, text and time.
    if (!properties.contains("SenderAddress") && !properties.contains("RecipientAddress")) {
        refreshFolder(properties.value("Folder").toString().section('/', -1));
        return;
    }
    const omatext::Message message = toMessage(path, properties);
    if (!message.address.isEmpty())
        addNew(path, message);
}

void Phone::refreshFolder(const QString &folder) {
    if (folder.isEmpty() || m_session.isEmpty())
        return;
    // Messages arriving together share one listing.
    if (m_refreshing.contains(folder)) {
        m_refreshAgain.insert(folder);
        return;
    }
    m_refreshing.insert(folder);
    const QString session = m_session;
    QVariantMap filter{{"MaxCount", QVariant::fromValue(quint16(20))},
                       {"SubjectLength", QVariant::fromValue(quint8(255))}};
    auto finished = [this, folder] {
        m_refreshing.remove(folder);
        if (m_refreshAgain.remove(folder))
            refreshFolder(folder);
    };
    call(false, session, MessageAccess, "ListMessages", {folder, filter},
         [this, session, finished](const QDBusMessage &reply) {
             if (session == m_session) {
                 const MessageMap messages = qdbus_cast<MessageMap>(reply.arguments().value(0));
                 for (auto it = messages.begin(); it != messages.end(); ++it) {
                     omatext::Message message = toMessage(it.key().path(), it.value());
                     // Announced just now, so unread whatever the listing says.
                     if (!m_store->contains(message.id) && !message.outgoing())
                         message.read = false;
                     if (!message.address.isEmpty())
                         addNew(it.key().path(), message);
                 }
             }
             finished();
         },
         [finished](const QDBusError &) { finished(); });
}

void Phone::fetchContacts() {
    // A phonebook changes slowly; read it at most twice a day.
    const QFileInfo contacts(m_store->contactsPath());
    if (contacts.exists() && contacts.lastModified().secsTo(QDateTime::currentDateTime()) < 12 * 3600)
        return;
    call(false, "/org/bluez/obex", "org.bluez.obex.Client1", "CreateSession",
         {m_address, QVariantMap{{"Target", "pbap"}}},
         [this](const QDBusMessage &reply) {
             const QString session = reply.arguments().value(0).value<QDBusObjectPath>().path();
             auto close = [this, session] {
                 call(false, "/org/bluez/obex", "org.bluez.obex.Client1", "RemoveSession",
                      {QVariant::fromValue(QDBusObjectPath(session))}, {});
             };
             auto fail = [this, close](const QDBusError &error) {
                 m_contactsError = error.message();
                 setState(m_state, m_detail);
                 close();
             };
             call(false, session, "org.bluez.obex.PhonebookAccess1", "Select", {QString("int"), QString("pb")},
                  [this, session, close, fail](const QDBusMessage &) {
                      QVariantMap filters{{"Format", "vcard30"},
                                          {"Fields", QStringList{"FN", "N", "TEL", "EMAIL"}}};
                      call(false, session, "org.bluez.obex.PhonebookAccess1", "PullAll", {QString(), filters},
                           [this, close](const QDBusMessage &reply) {
                               const QString transfer = reply.arguments().value(0).value<QDBusObjectPath>().path();
                               const QString file =
                                   qdbus_cast<QVariantMap>(reply.arguments().value(1)).value("Filename").toString();
                               watchTransfer(transfer, [this, close, file](bool ok) {
                                   QFile vcards(file);
                                   // iOS answers with an empty phonebook while Sync Contacts
                                   // is off; that isn't saved, so the next connection asks again.
                                   const auto contacts = ok && vcards.open(QIODevice::ReadOnly)
                                                             ? omatext::parseVCards(vcards.readAll())
                                                             : QHash<QString, QString>();
                                   if (!contacts.isEmpty()) {
                                       m_store->saveContacts(contacts);
                                       m_contactsError.clear();
                                       writeUnread();
                                   } else {
                                       m_contactsError = "The phone shared no contacts.";
                                   }
                                   setState(m_state, m_detail);
                                   QFile::remove(file);
                                   close();
                               });
                           },
                           fail);
                  },
                  fail);
         },
         [this](const QDBusError &error) {
             // Without "Sync Contacts" on, iOS refuses, and conversations show numbers.
             m_contactsError = error.message();
             setState(m_state, m_detail);
         });
}

QString Phone::Send(const QString &address, const QString &text) {
    // iOS delivers a pushed message to the first recipient only, so a group
    // can't be sent over MAP: one number or email per message.
    const QString number = address.trimmed();
    if (number.isEmpty() || text.trimmed().isEmpty()) {
        sendErrorReply(QDBusError::InvalidArgs, "A message needs a recipient and some text.");
        return {};
    }
    if (number.contains(',')) {
        sendErrorReply(QDBusError::InvalidArgs, "Group texts can't be sent over Bluetooth.");
        return {};
    }
    if (m_session.isEmpty() || !m_synced) {
        sendErrorReply("org.omarchy.Omatext.Error.NotConnected", "The iPhone isn't connected.");
        return {};
    }

    omatext::Message message;
    message.id = "local-" + QUuid::createUuid().toString(QUuid::WithoutBraces);
    message.folder = "sent";
    message.address = number;
    message.text = text;
    message.time = QDateTime::currentDateTime();
    message.status = "sending";
    message.checked = true;
    m_store->merge(message);
    persist();

    // obexd reads the bMessage from a file, which must outlive the transfer.
    auto file = std::make_shared<QTemporaryFile>();
    if (!file->open() || file->write(omatext::buildBMessage(number, text)) < 0 || !file->flush()) {
        m_store->setStatus(message.id, "failed");
        persist();
        return message.id;
    }
    m_outgoing.insert(message.id, file);

    const QString id = message.id;
    auto finish = [this, id](bool ok) {
        m_outgoing.remove(id);
        m_store->setStatus(id, ok ? "sent" : "failed");
        persist();
    };
    call(false, m_session, MessageAccess, "PushMessage", {file->fileName(), QString("outbox"), QVariantMap()},
         [this, finish](const QDBusMessage &reply) {
             watchTransfer(reply.arguments().value(0).value<QDBusObjectPath>().path(), finish);
         },
         [finish](const QDBusError &) { finish(false); });
    return id;
}

void Phone::watchTransfer(const QString &path, std::function<void(bool)> finished) {
    m_transfers.insert(path, std::move(finished));
}

void Phone::onObexPropertiesChanged(const QDBusMessage &signal) {
    if (signal.arguments().value(0).toString() != Transfer || !m_transfers.contains(signal.path()))
        return;
    const QString status = qdbus_cast<QVariantMap>(signal.arguments().value(1)).value("Status").toString();
    if (status == "complete" || status == "error")
        m_transfers.take(signal.path())(status == "complete");
}

void Phone::onObexInterfacesRemoved(const QDBusMessage &signal) {
    const QString path = signal.arguments().value(0).value<QDBusObjectPath>().path();
    // A transfer can finish and vanish before its last status reaches us; it
    // only reports "error" before going, so a silent end is a finished one.
    if (m_transfers.contains(path))
        m_transfers.take(path)(true);
    if (!m_session.isEmpty() && path == m_session)
        sessionLost();
}

void Phone::sessionLost() {
    m_session.clear();
    m_synced = false;
    m_inspect.clear();
    m_inspecting = false;
    for (const auto &finished : std::as_const(m_transfers))
        finished(false);
    m_transfers.clear();
    setState("disconnected");
    scheduleRetry();
}

void Phone::scheduleRetry() {
    // A few tries with growing gaps while the phone is still connected, for a
    // session iOS dropped; after that, only the phone reconnecting wakes us.
    if (m_retries >= 3)
        return;
    ++m_retries;
    QTimer::singleShot(m_retries * 10000, this, [this] {
        if (m_session.isEmpty())
            findPhone();
    });
}

void Phone::onBluezObjectsChanged(const QDBusMessage &) {
    // A phone paired or forgotten: look again, unless one is already in use.
    if (m_session.isEmpty() && !m_opening)
        findPhone();
}

void Phone::onBluezPropertiesChanged(const QDBusMessage &signal) {
    const QString interface = signal.arguments().value(0).toString();
    const QVariantMap changed = qdbus_cast<QVariantMap>(signal.arguments().value(1));
    if (interface == Adapter && changed.contains("Powered")) {
        if (changed.value("Powered").toBool()) {
            m_triedConnect = false;
            findPhone();
        } else {
            setState("bluetooth-off");
        }
    } else if (interface == Device && changed.contains("Connected")
               && (signal.path() == m_device || m_device.isEmpty())) {
        if (changed.value("Connected").toBool()) {
            m_retries = 0;
            // Give the phone a moment to bring up its profiles before asking for MAP.
            QTimer::singleShot(2000, this, [this] {
                if (m_session.isEmpty())
                    findPhone();
            });
        } else if (m_session.isEmpty()) {
            setState("disconnected");
        }
    }
}
