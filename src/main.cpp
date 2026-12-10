// omatext — text from Omarchy through your iPhone, over Bluetooth.
//
//   omatext [open] [--thread KEY]   the window (one per desktop; a second launch shows KEY in it)
//   omatext daemon                  the background service that holds the phone's session

#include <QDBusConnection>
#include <QDBusMessage>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QIcon>
#include <QKeySequence>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>
#include <QUrl>

#include "backend.h"
#include "messages.h"
#include "notifier.h"
#include "phone.h"
#include "sound.h"
#include "theme.h"
#include "translator.h"

namespace {

const char *usage = "Usage: omatext [open] [--thread KEY]\n"
                    "       omatext daemon\n\n"
                    "Text through a paired iPhone over Bluetooth. The daemon holds the phone's\n"
                    "session and stores messages in ~/.local/share/omatext; the window shows them.\n";

int runDaemon(QGuiApplication &app) {
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.registerService("org.omarchy.Omatext")) {
        fprintf(stderr, "omatext: the daemon is already running\n");
        return 1;
    }
    omatext::Store store(Backend::defaultDirectory());
    store.load();
    Phone phone(&store);
    Notifier notifier;
    QObject::connect(&phone, &Phone::received, &notifier, &Notifier::notify);
    // Read on each text, so the switch in Settings applies without a restart.
    // A burst of texts (catching up after a reconnect) pings once, not over itself.
    QElapsedTimer lastPing;
    QObject::connect(&phone, &Phone::received, &app, [&lastPing] {
        if (!omatext::soundEnabled() || (lastPing.isValid() && lastPing.elapsed() < 1500))
            return;
        lastPing.start();
        omatext::playPing();
    });
    bus.registerObject("/", &phone, QDBusConnection::ExportScriptableSlots);
    phone.start();
    return app.exec();
}

} // namespace

int main(int argc, char *argv[]) {
    QStringList args;
    for (int i = 1; i < argc; ++i)
        args << QString::fromLocal8Bit(argv[i]);
    if (args.contains("--help") || args.contains("-h")) {
        fputs(usage, stdout);
        return 0;
    }
    if (args.contains("--version")) {
        puts("omatext 0.1.0");
        return 0;
    }
    const bool daemon = args.value(0) == "daemon";
    // The daemon has no window, and runs before (or without) a display. Only
    // its own QGuiApplication is offscreen: the window it opens from a
    // notification must get the desktop's platform back, or it opens unseen.
    const QByteArray platform = qgetenv("QT_QPA_PLATFORM");
    const bool hadPlatform = qEnvironmentVariableIsSet("QT_QPA_PLATFORM");
    if (daemon)
        qputenv("QT_QPA_PLATFORM", "offscreen");
    const QString thread = args.indexOf("--thread") >= 0 ? args.value(args.indexOf("--thread") + 1) : QString();
    // With --window, the conversation opens in a window of its own.
    const bool ownWindow = args.contains("--window") && !thread.isEmpty();

    QGuiApplication app(argc, argv);
    app.setApplicationName("omatext");
    app.setApplicationVersion("0.1.0");

    // Matches the window to omatext.desktop, so the compositor (Wayland app_id)
    // and the launcher pick up the installed icon. The compiled-in copy covers
    // a run from build/, and needs qt6-svg's icon engine.
    app.setDesktopFileName("omatext");
    app.setWindowIcon(QIcon::fromTheme("omatext", QIcon(":/omatext.svg")));

    QQuickStyle::setStyle("Material");

    // Installed before anything is translated, and every qsTr() binding is
    // re-evaluated when the Omarchy language changes.
    Translator translator;
    app.installTranslator(&translator);

    if (daemon) {
        if (hadPlatform)
            qputenv("QT_QPA_PLATFORM", platform);
        else
            qunsetenv("QT_QPA_PLATFORM");
        return runDaemon(app);
    }

    // One window: a second launch hands its conversation to the first.
    const bool looking = qEnvironmentVariableIsSet("OMARCHY_LOOK_SCREENSHOT");
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!looking && !bus.registerService("org.omarchy.Omatext.Window")) {
        QDBusMessage show = QDBusMessage::createMethodCall("org.omarchy.Omatext.Window", "/window",
                                                           "org.omarchy.Omatext.Window",
                                                           ownWindow ? "ShowConversationWindow" : "ShowThread");
        show.setArguments({thread});
        bus.call(show);
        if (ownWindow)
            return 0;
return 0;
    }

    Theme theme;
    // OMATEXT_DATA_DIR points the window at other messages, for screenshots.
    Backend backend(qEnvironmentVariable("OMATEXT_DATA_DIR", Backend::defaultDirectory()));
    WindowService windowService(&backend);
    if (!looking)
        bus.registerObject("/window", &windowService, QDBusConnection::ExportScriptableSlots);
    if (ownWindow)
        backend.setLaunchWindow(thread);
    else if (!thread.isEmpty())
        backend.select(thread);

    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;

    // `omarchy agent look app` runs the app offscreen with these set, to see
    // the window without a display: size it to OMARCHY_LOOK_SIZE when given,
    // press the keys in OMARCHY_LOOK_KEYS through the window's Shortcuts,
    // save it once it has settled, and quit.
    if (const QString shot = qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT"); !shot.isEmpty()) {
        const QStringList size = qEnvironmentVariable("OMARCHY_LOOK_SIZE").split('x');
        if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()); window && size.size() == 2)
            window->resize(size[0].toInt(), size[1].toInt());
        const QStringList keys = qEnvironmentVariable("OMARCHY_LOOK_KEYS").split(' ', Qt::SkipEmptyParts);
        for (int i = 0; i < keys.size(); ++i) {
            QTimer::singleShot(800 + i * 300, &app, [&engine, key = QKeySequence(keys[i])] {
                for (QObject *shortcut : engine.rootObjects().constFirst()->findChildren<QObject *>()) {
                    if (qstrcmp(shortcut->metaObject()->className(), "QQuickShortcut") == 0
                        && shortcut->property("enabled").toBool()
                        && QKeySequence(shortcut->property("sequence").toString()) == key) {
                        QMetaObject::invokeMethod(shortcut, "activated");
                        break;
                    }
                }
            });
        }
        const int delay = qEnvironmentVariableIsSet("OMARCHY_LOOK_DELAY_MS") ? qEnvironmentVariableIntValue("OMARCHY_LOOK_DELAY_MS") : 1500;
        QTimer::singleShot(800 + keys.size() * 300 + delay, &app, [&engine, shot] {
            if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()))
                window->grabWindow().save(shot);
            QCoreApplication::quit();
        });
    }

    return app.exec();
}
