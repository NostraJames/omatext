#pragma once

// Desktop notifications for new messages, through org.freedesktop.Notifications
// (Omarchy's shell). One notification per conversation, replaced as more
// messages arrive; clicking it opens that conversation.

#include <QDBusMessage>
#include <QHash>
#include <QObject>

class Notifier : public QObject {
    Q_OBJECT

public:
    explicit Notifier(QObject *parent = nullptr);

public slots:
    void notify(const QString &key, const QString &title, const QString &body);

private slots:
    void onActionInvoked(const QDBusMessage &signal);
    void onClosed(const QDBusMessage &signal);

private:
    QHash<uint, QString> m_keys;     // notification id → conversation
    QHash<QString, uint> m_ids;      // conversation → its notification, to replace
};
