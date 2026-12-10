#include "backend.h"
#include "sound.h"

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusPendingCallWatcher>
#include <QDBusServiceWatcher>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QFontDatabase>
#include <QQmlEngine>
#include <QSettings>
#include <QRegularExpression>
#include <QStandardPaths>

#include <algorithm>

namespace {

const QString WidgetId = "omatext.bar";

QString configDirectory() { return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation); }

} // namespace

// ---------------------------------------------------------------- Conversation

Conversation::Conversation(const QString &key, Backend *backend) : QObject(backend), m_key(key), m_backend(backend) {
    refresh();
}

QString Conversation::name() const {
    const QString name = m_backend->thread(m_key).value("name").toString();
    return name.isEmpty() ? address() : name;
}

QString Conversation::address() const {
    const QString address = m_backend->thread(m_key).value("address").toString();
    return address.isEmpty() ? m_draftAddress : address;
}

void Conversation::setDraftAddress(const QString &address) {
    m_draftAddress = address;
    emit changed();
}
bool Conversation::group() const { return omatext::isGroupKey(m_key); }
int Conversation::unread() const { return m_backend->thread(m_key).value("unread").toInt(); }

bool Conversation::send(const QString &text) {
    // A group's address is only whoever wrote last; a reply there would reach them alone.
    if (group()) {
        m_backend->setError(m_backend->groupError());
        return false;
    }
    return m_backend->sendTo(address(), text);
}
void Conversation::markRead() { m_backend->markRead(m_key); }

void Conversation::refresh() {
    m_messages = m_backend->messagesFor(m_key);
    emit changed();
}

// --------------------------------------------------------------------- Backend

QString Backend::defaultDirectory() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/omatext";
}

Backend::Backend(const QString &directory, const QString &service, QObject *parent)
    : QObject(parent), m_store(directory), m_service(service) {
    // The directory exists before the daemon first writes, so there is always
    // something to watch.
    QDir().mkpath(directory);
    QFile::setPermissions(directory, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, &Backend::reload);
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, &Backend::reload);

    QDBusConnection bus = QDBusConnection::sessionBus();
    auto *watcher = new QDBusServiceWatcher(m_service, bus, QDBusServiceWatcher::WatchForOwnerChange, this);
    connect(watcher, &QDBusServiceWatcher::serviceOwnerChanged, this,
            [this](const QString &, const QString &, const QString &owner) {
                m_serviceRunning = !owner.isEmpty();
                emit statusChanged();
            });
    m_serviceRunning = bus.isConnected() && bus.interface()->isServiceRegistered(m_service);

    setShellPaths(configDirectory() + "/omarchy/shell.json", configDirectory() + "/omarchy/plugins",
                  QStandardPaths::locate(QStandardPaths::GenericDataLocation, "omatext/omarchy-plugin/omatext-bar",
                                         QStandardPaths::LocateDirectory));
    setSettingsPath(omatext::settingsPath());
    reload();
}

// 80% to 160% in steps of 10%; anything unreadable is the normal size.
static qreal clampTextScale(qreal scale) {
    if (!(scale > 0))
        return 1.0;
    return qBound(8, qRound(scale * 10), 16) / 10.0;
}

void Backend::setSettingsPath(const QString &path) {
    m_settingsPath = path;
    const QString look = QSettings(path, QSettings::IniFormat).value("look", "standard").toString();
    m_look = (look == "terminal" || look == "lazygit") ? look : QString("standard");
    m_sound = omatext::soundEnabled(path);
    m_textScale = clampTextScale(QSettings(path, QSettings::IniFormat).value("textScale", 1.0).toDouble());
    emit lookChanged();
    emit soundChanged();
    emit textScaleChanged();
}

void Backend::setTextScale(qreal scale) {
    scale = clampTextScale(scale);
    if (qFuzzyCompare(scale, m_textScale))
        return;
    m_textScale = scale;
    QSettings(m_settingsPath, QSettings::IniFormat).setValue("textScale", scale);
    emit textScaleChanged();
}

void Backend::setSound(bool on) {
    if (on == m_sound)
        return;
    m_sound = on;
    QSettings(m_settingsPath, QSettings::IniFormat).setValue("sound", on);
    emit soundChanged();
    if (on)
        previewSound();
}

void Backend::previewSound() { omatext::playPing(); }

void Backend::setLook(const QString &look) {
    if ((look != "standard" && look != "terminal" && look != "lazygit") || look == m_look)
        return;
    m_look = look;
    QSettings(m_settingsPath, QSettings::IniFormat).setValue("look", look);
    emit lookChanged();
}

QString Backend::monoFont() const {
    // fontconfig's monospace, which `omarchy font set` changes.
    return QFontDatabase::systemFont(QFontDatabase::FixedFont).family();
}

void Backend::watch() {
    // Each save replaces the file, which drops it from the watch; add it back.
    if (!m_watcher.directories().contains(m_store.directory()))
        m_watcher.addPath(m_store.directory());
    for (const QString &path : {m_store.messagesPath(), m_store.contactsPath(), m_store.statusPath()})
        if (QFile::exists(path) && !m_watcher.files().contains(path))
            m_watcher.addPath(path);
}

void Backend::reload() {
    m_store.load();
    m_contacts = m_store.loadContacts();
    const QJsonObject status = m_store.loadStatus();
    if (status != m_status) {
        m_status = status;
        emit statusChanged();
    }
    watch();
    rebuild();
}

QString Backend::displayName(const QString &key, const QString &fallback) const {
    return m_contacts.value(key, fallback);
}

QVariantMap Backend::thread(const QString &key) const {
    for (const QVariant &thread : m_threads)
        if (thread.toMap().value("key") == key)
            return thread.toMap();
    return {};
}

QVariantList Backend::messagesFor(const QString &key) const {
    QList<omatext::Message> messages;
    for (const omatext::Message &message : m_store.messages())
        if (message.key() == key)
            messages << message;
    std::stable_sort(messages.begin(), messages.end(),
                     [](const omatext::Message &a, const omatext::Message &b) { return a.time < b.time; });

    // In a group, a received message says who wrote it, once per run of
    // messages from the same person. When the speaker changes (them -> you,
    // you -> them, or another person in a group) the window leaves a blank line.
    QVariantList list;
    QString previousSender;
    bool first = true;
    for (const omatext::Message &message : messages) {
        const QString senderKey = message.outgoing() ? QString() : omatext::conversationKey(message.address);
        QString sender;
        if (message.group() && !message.outgoing()) {
            sender = displayName(senderKey, message.name);
            if (sender.isEmpty())
                sender = message.address;
        }
        list << QVariantMap{{"id", message.id},
                            {"text", message.text},
                            {"time", message.time},
                            {"outgoing", message.outgoing()},
                            {"status", message.status},
                            {"sender", sender},
                            {"showSender", !sender.isEmpty() && senderKey != previousSender},
                            {"newSpeaker", !first && senderKey != previousSender}};
        previousSender = senderKey;
        first = false;
    }
    return list;
}

void Backend::rebuild() {
    struct Thread {
        QString name, address, preview;
        QStringList members;
        QDateTime time;
        bool outgoing = false;
        int unread = 0;
    };
    QHash<QString, Thread> threads;
    for (const omatext::Message &message : m_store.messages()) {
        const QString key = message.key();
        Thread &thread = threads[key];
        if (!message.name.isEmpty() && !message.group())
            thread.name = message.name;
        if (!message.outgoing() && !message.read)
            ++thread.unread;
        if (!thread.time.isValid() || message.time >= thread.time) {
            thread.time = message.time;
            thread.preview = message.text;
            thread.outgoing = message.outgoing();
            thread.members = message.members();
            if (!message.group())
                thread.address = message.address;
        }
    }

    QList<QVariantMap> sorted;
    for (auto it = threads.begin(); it != threads.end(); ++it) {
        QString name, address;
        if (omatext::isGroupKey(it.key())) {
            QStringList names;
            for (const QString &member : it->members) {
                const QString memberName = displayName(omatext::conversationKey(member), {});
                names << (memberName.isEmpty() ? member : memberName.section(' ', 0, 0));
            }
            name = names.join(", ");
            address = it->members.join(',');
        } else {
            name = displayName(it.key(), it->name);
            address = it->address;
        }
        sorted << QVariantMap{{"key", it.key()},
                              {"name", name.isEmpty() ? address : name},
                              {"address", address},
                              {"group", omatext::isGroupKey(it.key())},
                              {"members", int(it->members.size())},
                              {"preview", it->preview.simplified()},
                              {"time", it->time},
                              {"outgoing", it->outgoing},
                              {"unread", it->unread}};
    }
    std::sort(sorted.begin(), sorted.end(), [](const QVariantMap &a, const QVariantMap &b) {
        return a.value("time").toDateTime() > b.value("time").toDateTime();
    });
    QVariantList list;
    for (const QVariantMap &thread : sorted)
        list << thread;

    if (list != m_threads) {
        m_threads = list;
        emit threadsChanged();
    }
    if (m_currentAddress.isEmpty() && threads.contains(m_currentKey)) {
        m_currentAddress = thread(m_currentKey).value("address").toString();
        emit currentChanged();
    }
    const QVariantList current = messagesFor(m_currentKey);
    if (current != m_messagesList) {
        m_messagesList = current;
        emit messagesChanged();
    }
    for (Conversation *conversation : std::as_const(m_conversations))
        conversation->refresh();
}

QString Backend::currentName() const {
    const QString name = thread(m_currentKey).value("name").toString();
    return name.isEmpty() ? displayName(m_currentKey, m_currentAddress) : name;
}

QString Backend::state() const {
    // Without the daemon, what it last wrote is stale.
    return m_serviceRunning ? m_status.value("state").toString("starting") : QString("no-service");
}

void Backend::select(const QString &key) {
    if (key == m_currentKey)
        return;
    m_currentKey = key;
    m_currentAddress = thread(key).value("address").toString();
    clearError();
    emit currentChanged();
    rebuild();
}

void Backend::startConversation(const QString &address) {
    // One person per conversation: iOS sends a Bluetooth message to only the
    // first of several recipients, so a group can't be texted from here.
    const QString member = address.trimmed();
    if (member.isEmpty())
        return;
    if (member.contains(',')) {
        setError(groupError());
        return;
    }
    m_currentKey = omatext::conversationKey(member);
    m_currentAddress = thread(m_currentKey).value("address").toString();
    if (m_currentAddress.isEmpty())
        m_currentAddress = member;
    conversation(m_currentKey)->setDraftAddress(member);
    clearError();
    emit currentChanged();
    rebuild();
}

bool Backend::send(const QString &text) {
    if (currentGroup()) {
        setError(groupError());
        return false;
    }
    return sendTo(m_currentAddress, text);
}

bool Backend::sendTo(const QString &address, const QString &text) {
    if (text.trimmed().isEmpty() || address.isEmpty())
        return false;
    if (address.contains(',')) {
        setError(groupError());
        return false;
    }
    if (!m_serviceRunning) {
        setError(tr("Omatext's background service isn't running."));
        return false;
    }
    if (state() != "connected") {
        setError(tr("Your iPhone isn't connected."));
        return false;
    }
    QDBusMessage call = QDBusMessage::createMethodCall(m_service, "/", "org.omarchy.Omatext.Phone", "Send");
    call.setArguments({address, text});
    auto *watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(call), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher] {
        watcher->deleteLater();
        if (!watcher->isError())
            return;
        if (watcher->error().name() == "org.omarchy.Omatext.Error.NotConnected")
            setError(tr("Your iPhone isn't connected."));
        else
            setError(tr("Couldn't send: %1").arg(watcher->error().message()));
    });
    clearError();
    return true;
}

QString Backend::groupError() const {
    return tr("Group texts can't be sent over Bluetooth: the iPhone delivers them to only one person. Text each person on their own.");
}

void Backend::reconnect() {
    QDBusMessage call = QDBusMessage::createMethodCall(m_service, "/", "org.omarchy.Omatext.Phone", "Reconnect");
    QDBusConnection::sessionBus().asyncCall(call);
}

void Backend::markRead(const QString &key) {
    if (key.isEmpty() || thread(key).value("unread").toInt() == 0 || !m_serviceRunning)
        return;
    QDBusMessage call = QDBusMessage::createMethodCall(m_service, "/", "org.omarchy.Omatext.Phone", "MarkRead");
    call.setArguments({key});
    QDBusConnection::sessionBus().asyncCall(call);
}

Conversation *Backend::conversation(const QString &key) {
    Conversation *&conversation = m_conversations[key];
    if (!conversation) {
        conversation = new Conversation(key, this);
        QQmlEngine::setObjectOwnership(conversation, QQmlEngine::CppOwnership);
    }
    return conversation;
}

void Backend::setError(const QString &error) {
    if (error == m_error)
        return;
    m_error = error;
    emit errorChanged();
}

void Backend::clearError() { setError({}); }

void Backend::requestRaise(const QString &key) {
    if (!key.isEmpty())
        select(key);
    emit raiseRequested();
}

// ------------------------------------------------------------------ bar widget

void Backend::setShellPaths(const QString &shellConfig, const QString &pluginsDirectory, const QString &widgetSource) {
    m_shellConfig = shellConfig;
    m_pluginsDirectory = pluginsDirectory;
    m_widgetSource = widgetSource;
    readBarPosition();
}

void Backend::readBarPosition() {
    // The widget's place is wherever shell.json's bar layout lists it.
    QFile file(m_shellConfig);
    QString position = "off";
    if (file.open(QIODevice::ReadOnly)) {
        const QJsonObject layout =
            QJsonDocument::fromJson(file.readAll()).object().value("bar").toObject().value("layout").toObject();
        for (auto it = layout.begin(); it != layout.end(); ++it) {
            for (const QJsonValue &widget : it.value().toArray()) {
                if (widget.toObject().value("id").toString() != WidgetId)
                    continue;
                position = it.key() == "left" ? "left" : it.key().startsWith("center") ? "center" : "right";
            }
        }
    }
    if (position != m_barPosition) {
        m_barPosition = position;
        emit barChanged();
    }
}

void Backend::setBarPosition(const QString &position) {
    static const QHash<QString, QString> sections{{"left", "left"}, {"center", "centerEnd"}, {"right", "right"}};
    if (m_barBusy || position == m_barPosition || (position != "off" && !sections.contains(position)))
        return;

    QStringList arguments;
    if (position == "off") {
        arguments = {"plugin", "disable", WidgetId};
    } else {
        // Omarchy finds the widget among the user's plugins; link the one
        // that ships with Omatext there, as other apps do.
        const QString link = m_pluginsDirectory + "/omatext-bar";
        if (!QFileInfo::exists(link)) {
            if (m_widgetSource.isEmpty() || !QFileInfo::exists(m_widgetSource)) {
                m_barError = tr("The bar widget isn't installed with Omatext.");
                emit barChanged();
                return;
            }
            QDir().mkpath(m_pluginsDirectory);
            QFile::link(m_widgetSource, link);
        }
        // Beside the clock, not in the clock's own box, so the clock stays centered.
        arguments = m_barPosition == "off"
                        ? QStringList{"plugin", "enable", WidgetId, "--section", sections[position]}
                        : QStringList{"bar", "move", WidgetId, "--section", sections[position]};
    }

    m_barBusy = true;
    m_barError.clear();
    emit barChanged();
    auto *process = new QProcess(this);
    connect(process, &QProcess::finished, this, [this, process](int code, QProcess::ExitStatus status) {
        process->deleteLater();
        m_barBusy = false;
        if (status != QProcess::NormalExit || code != 0) {
            const QStringList lines = QString::fromUtf8(process->readAllStandardError()).trimmed().split('\n');
            m_barError = tr("Omarchy couldn't change the bar: %1").arg(lines.last());
        }
        readBarPosition();
        emit barChanged();
    });
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
            return;
        process->deleteLater();
        m_barBusy = false;
        m_barError = tr("The omarchy command isn't available.");
        emit barChanged();
    });
    process->start("omarchy", arguments);
}

void Backend::focusWindow(const QString &title) {
    if (qEnvironmentVariableIsSet("HYPRLAND_INSTANCE_SIGNATURE"))
        QProcess::startDetached("hyprctl", {"dispatch", "focuswindow", "title:^" + QRegularExpression::escape(title) + "$"});
}
