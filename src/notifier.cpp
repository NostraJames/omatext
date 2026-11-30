#include "notifier.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QProcess>

namespace {
const QString Service = "org.freedesktop.Notifications";
const QString Path = "/org/freedesktop/Notifications";
} // namespace

Notifier::Notifier(QObject *parent) : QObject(parent) {
    QDBusConnection session = QDBusConnection::sessionBus();
    session.connect(Service, Path, Service, "ActionInvoked", this, SLOT(onActionInvoked(QDBusMessage)));
    session.connect(Service, Path, Service, "NotificationClosed", this, SLOT(onClosed(QDBusMessage)));
}

void Notifier::notify(const QString &key, const QString &title, const QString &body) {
    QDBusMessage message = QDBusMessage::createMethodCall(Service, Path, Service, "Notify");
    const QVariantMap hints{{"desktop-entry", "omatext"}, {"category", "im.received"}};
    message.setArguments({QString("Omatext"), m_ids.value(key, 0u), QString("omatext"), title, body.toHtmlEscaped(),
                          QStringList{"default", tr("Open")}, hints, -1});
    auto *watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(message), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, key] {
        watcher->deleteLater();
        const QDBusPendingReply<uint> reply = *watcher;
        if (reply.isError()) {
            qWarning("omatext: no notification: %s", qPrintable(reply.error().message()));
            return;
        }
        m_keys.insert(reply.value(), key);
        m_ids.insert(key, reply.value());
    });
}

void Notifier::onActionInvoked(const QDBusMessage &signal) {
    const uint id = signal.arguments().value(0).toUInt();
    if (!m_keys.contains(id))
        return;
    // That person's own window: a running Omatext opens it over D-Bus, otherwise this starts one.
    QProcess::startDetached(QCoreApplication::applicationFilePath(), {"open", "--thread", m_keys.value(id), "--window"});
}

void Notifier::onClosed(const QDBusMessage &signal) {
    const uint id = signal.arguments().value(0).toUInt();
    m_ids.remove(m_keys.take(id));
}
