#pragma once

// The window's side: reads what the daemon stores (messages, contacts, the
// phone's state), follows its changes on disk, and hands sends to the daemon
// over D-Bus. The window never talks to Bluetooth itself, so it can open and
// close while the daemon keeps the phone's session.

#include <QFileSystemWatcher>
#include <QHash>
#include <QObject>
#include <QVariantList>

#include "messages.h"

class Backend;

// One conversation in a window of its own: the same messages the main window
// shows, kept current as the store changes.
class Conversation : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString key READ key CONSTANT)
    Q_PROPERTY(QString name READ name NOTIFY changed)
    Q_PROPERTY(QString address READ address NOTIFY changed)
    Q_PROPERTY(bool group READ group NOTIFY changed)
    Q_PROPERTY(int unread READ unread NOTIFY changed)
    Q_PROPERTY(QVariantList messages READ messages NOTIFY changed)

public:
    Conversation(const QString &key, Backend *backend);
    QString key() const { return m_key; }
    QString name() const;
    QString address() const;
    bool group() const;
    int unread() const;
    QVariantList messages() const { return m_messages; }

    Q_INVOKABLE bool send(const QString &text);
    Q_INVOKABLE void markRead();

    void refresh();
    // For a conversation with no messages yet: who it goes to.
    void setDraftAddress(const QString &address);

signals:
    void changed();

private:
    QString m_key;
    Backend *m_backend;
    QVariantList m_messages;
    QString m_draftAddress;
};

class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList threads READ threads NOTIFY threadsChanged)
    Q_PROPERTY(QString currentKey READ currentKey NOTIFY currentChanged)
    Q_PROPERTY(QString currentName READ currentName NOTIFY currentChanged)
    Q_PROPERTY(QString currentAddress READ currentAddress NOTIFY currentChanged)
    Q_PROPERTY(bool currentGroup READ currentGroup NOTIFY currentChanged)
    Q_PROPERTY(int currentUnread READ currentUnread NOTIFY threadsChanged)
    Q_PROPERTY(QVariantList messages READ messages NOTIFY messagesChanged)
    Q_PROPERTY(QString state READ state NOTIFY statusChanged)
    Q_PROPERTY(QString phone READ phone NOTIFY statusChanged)
    Q_PROPERTY(QString detail READ detail NOTIFY statusChanged)
    Q_PROPERTY(bool contactsMissing READ contactsMissing NOTIFY statusChanged)
    Q_PROPERTY(bool serviceRunning READ serviceRunning NOTIFY statusChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    // How the window looks: "standard" (bubbles), "terminal" (like Omarchy's terminal) or "lazygit"
    // (the terminal look in bordered, numbered panels with a key hint bar).
    Q_PROPERTY(QString look READ look NOTIFY lookChanged)
    // Whether a new text makes a ping (the daemon plays it).
    Q_PROPERTY(bool sound READ sound NOTIFY soundChanged)
    // How big the text is, as a share of the normal size: 0.8 to 1.6.
    Q_PROPERTY(qreal textScale READ textScale NOTIFY textScaleChanged)
    // The desktop's monospace font, which Omarchy's terminal uses.
    Q_PROPERTY(QString monoFont READ monoFont CONSTANT)
    // A conversation to open in its own window at launch, instead of the main window.
    Q_PROPERTY(QString launchWindow READ launchWindow CONSTANT)
    // Where the bar widget sits: "off", "left", "center" or "right".
    Q_PROPERTY(QString barPosition READ barPosition NOTIFY barChanged)
    Q_PROPERTY(bool barBusy READ barBusy NOTIFY barChanged)
    Q_PROPERTY(QString barError READ barError NOTIFY barChanged)

public:
    void setError(const QString &error);
    QString groupError() const;
    // `directory` is where the daemon keeps its files, and `service` its
    // D-Bus name; tests point both elsewhere so they never reach a real phone.
    explicit Backend(const QString &directory = defaultDirectory(), const QString &service = "org.omarchy.Omatext",
                     QObject *parent = nullptr);
    static QString defaultDirectory();

    QVariantList threads() const { return m_threads; }
    QString currentKey() const { return m_currentKey; }
    QString currentName() const;
    QString currentAddress() const { return m_currentAddress; }
    bool currentGroup() const { return omatext::isGroupKey(m_currentKey); }
    int currentUnread() const { return thread(m_currentKey).value("unread").toInt(); }
    QVariantList messages() const { return m_messagesList; }
    QString state() const;
    QString phone() const { return m_status.value("phone").toString(); }
    QString detail() const { return m_status.value("detail").toString(); }
    bool contactsMissing() const { return m_status.contains("contactsError"); }
    bool serviceRunning() const { return m_serviceRunning; }
    QString error() const { return m_error; }
    QString barPosition() const { return m_barPosition; }
    bool barBusy() const { return m_barBusy; }
    QString barError() const { return m_barError; }

    // The conversation's entry in `threads`, or an empty map.
    QVariantMap thread(const QString &key) const;
    QVariantList messagesFor(const QString &key) const;
    bool sendTo(const QString &address, const QString &text);

    Q_INVOKABLE void select(const QString &key);
    Q_INVOKABLE void startConversation(const QString &address);
    // True when the message was handed to the daemon; a failure after that
    // shows as the message's status, or in `error`.
    Q_INVOKABLE bool send(const QString &text);
    Q_INVOKABLE void reconnect();
    Q_INVOKABLE void clearError();
    Q_INVOKABLE void markRead(const QString &key);
    // The conversation for a window of its own; the backend keeps it.
    Q_INVOKABLE Conversation *conversation(const QString &key);
    Q_INVOKABLE void setBarPosition(const QString &position);
    Q_INVOKABLE void readBarPosition();

    // Where Omarchy keeps the shell's settings and plugins, and where the bar
    // widget ships; tests point these at temp folders.
    void setShellPaths(const QString &shellConfig, const QString &pluginsDirectory, const QString &widgetSource);

    void requestRaise(const QString &key);
    void requestWindow(const QString &key) { emit windowRequested(key); }
    QString launchWindow() const { return m_launchWindow; }
    QString look() const { return m_look; }
    QString monoFont() const;
    Q_INVOKABLE void setLook(const QString &look);
    bool sound() const { return m_sound; }
    // Turning it on plays the ping, so you hear what you picked.
    Q_INVOKABLE void setSound(bool on);
    Q_INVOKABLE void previewSound();
    qreal textScale() const { return m_textScale; }
    // Kept within 80% to 160%, in steps of 10%.
    Q_INVOKABLE void setTextScale(qreal scale);
    // Where Omatext keeps its own settings; tests use a temp file.
    void setSettingsPath(const QString &path);
    void setLaunchWindow(const QString &key) { m_launchWindow = key; }
    // Wayland doesn't let a window raise itself; Hyprland brings it forward.
    Q_INVOKABLE void focusWindow(const QString &title);

signals:
    void threadsChanged();
    void currentChanged();
    void messagesChanged();
    void statusChanged();
    void errorChanged();
    void raiseRequested();
    void barChanged();
    void windowRequested(const QString &key);
    void lookChanged();
    void soundChanged();
    void textScaleChanged();

private:
    void reload();
    void rebuild();
    void watch();
    QString displayName(const QString &key, const QString &fallback) const;

    omatext::Store m_store;
    QString m_service;
    QFileSystemWatcher m_watcher;
    QHash<QString, QString> m_contacts;
    QJsonObject m_status;
    bool m_serviceRunning = false;
    QVariantList m_threads;
    QVariantList m_messagesList;
    QString m_currentKey;
    QString m_currentAddress;
    QString m_error;
    QHash<QString, Conversation *> m_conversations;
    QString m_shellConfig;
    QString m_pluginsDirectory;
    QString m_widgetSource;
    QString m_barPosition = "off";
    bool m_barBusy = false;
    QString m_barError;
    QString m_launchWindow;
    QString m_settingsPath;
    QString m_look = "standard";
    bool m_sound = true;
    qreal m_textScale = 1.0;
};

// The running window's D-Bus face, so a second launch (or a click on a
// notification) shows a conversation in it rather than opening another window.
class WindowService : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.omarchy.Omatext.Window")

public:
    explicit WindowService(Backend *backend) : QObject(backend), m_backend(backend) {}

public slots:
    Q_SCRIPTABLE void ShowThread(const QString &key) { m_backend->requestRaise(key); }
    Q_SCRIPTABLE void ShowConversationWindow(const QString &key) { m_backend->requestWindow(key); }

private:
    Backend *m_backend;
};
