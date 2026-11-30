#pragma once

// The daemon's link to the iPhone, over BlueZ on D-Bus: bluetoothd (system bus)
// for the device itself, obexd (session bus) for the two profiles iOS offers a
// computer: MAP, to read and send messages, and PBAP, to read contacts. iOS
// only allows MAP once "Show Notifications" is on for this computer under
// Settings > Bluetooth, and PBAP once "Sync Contacts" is.
//
// Everything is driven by BlueZ's signals (the phone connecting, a session
// dropping, a new message arriving), never by polling.

#include <QDBusContext>
#include <QDBusError>
#include <QDBusMessage>
#include <QHash>
#include <QSet>
#include <QObject>
#include <QTemporaryFile>
#include <QVariantMap>
#include <functional>
#include <memory>

#include "messages.h"

class Phone : public QObject, protected QDBusContext {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.omarchy.Omatext.Phone")

public:
    explicit Phone(omatext::Store *store, QObject *parent = nullptr);
    void start();

public slots:
    // Sends `text` to `address` (or to several, comma-separated, for a group)
    // through the phone, and returns the id the
    // message is stored under; its status follows in messages.json.
    Q_SCRIPTABLE QString Send(const QString &address, const QString &text);
    // Tries the phone again now, after it was out of reach or refused.
    Q_SCRIPTABLE void Reconnect();
    // Marks a conversation read, here and on the phone.
    Q_SCRIPTABLE void MarkRead(const QString &key);

signals:
    void received(const QString &key, const QString &name, const QString &text);

private slots:
    void onBluezObjectsChanged(const QDBusMessage &message);
    void onBluezPropertiesChanged(const QDBusMessage &message);
    void onObexInterfacesAdded(const QDBusMessage &message);
    void onObexInterfacesRemoved(const QDBusMessage &message);
    void onObexPropertiesChanged(const QDBusMessage &message);

private:
    using Done = std::function<void(const QDBusMessage &)>;
    using Failed = std::function<void(const QDBusError &)>;
    void call(bool system, const QString &path, const QString &interface, const QString &method,
              const QVariantList &arguments, Done done, Failed failed = {});

    void findPhone();
    void openSession();
    void syncFolder(const QString &folder, std::function<void()> then);
    void refreshFolder(const QString &folder);
    void addNew(const QString &path, const omatext::Message &message);
    void inspectRecent();
    void inspectNext();
    void persist();
    void writeUnread();
    void fetchContacts();
    void sessionLost();
    void scheduleRetry();
    void watchTransfer(const QString &path, std::function<void(bool)> finished);
    omatext::Message toMessage(const QString &path, const QVariantMap &properties) const;
    void setState(const QString &state, const QString &detail = {});

    omatext::Store *m_store;
    QString m_device;    // BlueZ object path of the phone.
    QString m_address;
    QString m_phoneName;
    QString m_session;   // obexd MAP session, while one is open.
    QString m_state;
    QString m_detail;
    QString m_contactsError;
    bool m_synced = false;
    bool m_opening = false;
    bool m_triedConnect = false;
    int m_retries = 0;
    // Messages waiting to be read whole, one transfer at a time.
    struct Inspection {
        QString path, id;
        bool announce = false;
    };
    QList<Inspection> m_inspect;
    bool m_inspecting = false;
    QStringList m_self;  // This phone's own number(s), learned from what it sent.
    QSet<QString> m_refreshing;
    QSet<QString> m_refreshAgain;
    QHash<QString, std::function<void(bool)>> m_transfers;
    QHash<QString, std::shared_ptr<QTemporaryFile>> m_outgoing;
};
