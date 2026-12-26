// calc — a calculator for Omarchy modelled on the Windows 11 Calculator:
// standard (the notepad), simple, scientific, programmer, date calculation,
// finance and unit conversion.

#include <QGuiApplication>
#include <QIcon>
#include <QProcess>
#include <QQuickWindow>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQuickStyle>
#include <QScopeGuard>
#include <QSocketNotifier>
#include <QUrl>

#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <memory>
#include <sys/socket.h>
#include <unistd.h>

#include "aibench.h"
#include "aihelper.h"
#include "aikey.h"
#include "calcengine.h"
#include "converter.h"
#include "datecalc.h"
#include "finance.h"
#include "keepontop.h"
#include "modesheets.h"
#include "notepad.h"
#include "programmer.h"
#include "qalc.h"
#include "quickeval.h"
#include "ratetable.h"
#include "session.h"
#include "theme.h"
#include "translator.h"

namespace {

// The one place that names calc's version: "calc --version" prints it and
// Qt hands it on (QCoreApplication::applicationVersion()).
constexpr char Version[] = "0.16.0";

// Termination signals end calc the way closing its window does, so the
// session is written and the lock released (logout, pkill, Ctrl+C, a closed
// terminal). A signal handler may do almost nothing safely, so it only
// writes the signal's number into a socket; the event loop reads it there
// and ends. The handler also puts the default back, so a second signal
// ends a calc that hangs at once.
int s_signalSockets[2] = {-1, -1};

extern "C" void onTerminationSignal(int signal) {
    const int saved = errno;
    std::signal(signal, SIG_DFL);
    const unsigned char number = static_cast<unsigned char>(signal);
    [[maybe_unused]] const ssize_t written = ::write(s_signalSockets[0], &number, 1);
    errno = saved;
}

void quitOnTerminationSignals(QCoreApplication *app) {
    if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0, s_signalSockets) != 0) {
        qWarning("calc: cannot watch for termination signals (%s)", std::strerror(errno));
        return;
    }
    auto *notifier = new QSocketNotifier(s_signalSockets[1], QSocketNotifier::Read, app);
    QObject::connect(notifier, &QSocketNotifier::activated, app, [app] {
        unsigned char number = 0;
        if (::read(s_signalSockets[1], &number, 1) != 1)
            return;
        const char *name = number == SIGTERM ? "SIGTERM" : number == SIGINT ? "SIGINT" : "SIGHUP";
        qInfo("calc: received %s, saving and quitting", name);
        // Not quit(), which asks every window first: one whose session
        // cannot be saved asks the user, and at a logout nobody answers.
        // The session tries to save once more as it goes.
        app->exit(0);
    });
    struct sigaction action {};
    action.sa_handler = onTerminationSignal;
    sigemptyset(&action.sa_mask);
    action.sa_flags = SA_RESTART;
    // A signal that was set to "ignore" when calc started stays ignored:
    // "nohup calc &" is meant to outlive its terminal, and a shell ignores
    // Ctrl+C for a program it starts in the background.
    for (const int signal : {SIGTERM, SIGINT, SIGHUP}) {
        struct sigaction inherited {};
        if (sigaction(signal, nullptr, &inherited) == 0 && inherited.sa_handler == SIG_IGN)
            continue;
        sigaction(signal, &action, nullptr);
    }
}

// Brings calc's window to the front. Hyprland does not hand the focus to a
// window that asks for it itself (misc:focus_on_activate is off by default),
// so there calc asks Hyprland to focus its own window, in both of its
// languages (with a hyprland.lua it takes dispatches as Lua only, with a
// hyprland.conf by name only; the other one is answered with an error).
void raise(QQuickWindow *window) {
    window->show();
    window->raise();
    window->requestActivate();
    if (!qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE")) {
        const QString pid = QStringLiteral("pid:%1").arg(QCoreApplication::applicationPid());
        QProcess::startDetached(QStringLiteral("hyprctl"),
                                {QStringLiteral("--batch"),
                                 QStringLiteral("dispatch hl.dsp.focus({ window = \"%1\" }) ; dispatch focuswindow %1")
                                     .arg(pid)});
    }
}

} // namespace

int main(int argc, char *argv[]) {
    // Before anything else: no window, and the session is not touched.
    // "--new-window" (0.12.0, G214; Super+Calculator): a further window
    // beside the first, empty, that keeps nothing.
    bool newWindow = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--version") == 0 || std::strcmp(argv[i], "-v") == 0) {
            std::printf("calc %s\n", Version);
            return 0;
        }
        if (std::strcmp(argv[i], "--new-window") == 0)
            newWindow = true;
    }

    // Command line tools for the AI fallback; no window.
    if (const int code = runAiCommand(argc, argv); code >= 0)
        return code;
    // 0.13.0 (E17): "--eval" and "--quick" for the desktop search; no
    // window, no session, no network, no AI.
    if (const int code = runQuickCommand(argc, argv); code >= 0)
        return code;

    QGuiApplication app(argc, argv);
    app.setApplicationName("calc");
    app.setApplicationVersion(QString::fromLatin1(Version));
    quitOnTerminationSignals(&app);

    // Matches the window to calc.desktop, so the compositor (Wayland app_id)
    // and the launcher pick up the installed icon. A further window has an
    // app_id of its own, so Hyprland's "focus the calc window" rule of the
    // Calculator key keeps finding the first one.
    app.setDesktopFileName(newWindow ? "calc-scratch" : "calc");
    app.setWindowIcon(QIcon::fromTheme("calc"));

    QQuickStyle::setStyle("Material");

    // Only one calc: a second start brings the running one to the front
    // and quits, before it loads anything. (Asked again below, by the
    // session, which takes the lock.)
    const auto raiseOther = [](qint64 other) {
        Session::requestRaise();
        qInfo("calc: already running (process %lld), bringing it to the front", other);
    };
    if (!newWindow) {
        if (const qint64 other = Session::runningInstance()) {
            raiseOther(other);
            return 0;
        }
    }

    // The two long parts of the start run beside it (0.17.0): libqalculate's
    // definitions, which RateTable below waits for, and reading the QML files.
    Qalc::loadAhead();
    const QUrl mainQml(QStringLiteral("qrc:/Main.qml"));
    auto engine = std::make_unique<QQmlApplicationEngine>();
    auto mainRead = std::make_unique<QQmlComponent>(engine.get(), mainQml, QQmlComponent::Asynchronous);

    // Installed before anything is translated, and every qsTr() binding is
    // re-evaluated when the Omarchy language changes.
    Translator translator;
    app.installTranslator(&translator);

    Theme theme;
    CalcEngine calc;
    ProgrammerEngine programmer;
    // One table of exchange rates for the converter and the notepad; it
    // goes online only once this is the one calc that runs.
    RateTable rates({}, {}, {}, QStringLiteral("/usr/share/qalculate"), RateTable::StartLater);
    Converter converter(&rates);
    DateCalc datecalc;
    Finance finance;
    // Before the session, which saves it when it is destroyed.
    Notepad notepad;
    notepad.setCalculator(&calc);
    // A further window keeps nothing, also no AI answer (F-020).
    notepad.setAiCacheKept(!newWindow);
    QObject::connect(&rates, &RateTable::ratesChanged, &notepad, &Notepad::ratesChanged);
    // Past midnight "today" and the age of the rates move on without a key.
    QObject::connect(&rates, &RateTable::dayChanged, &notepad, &Notepad::ratesChanged);
    // After the engines, so it is destroyed (and writes) while they still exist.
    Session session(&calc, &programmer, &converter, {},
                    newWindow ? Session::Kind::Scratch : Session::Kind::Normal);
    if (newWindow)
        qInfo("calc: a further window (--new-window): it starts empty and is not saved");
    // The tabs of the other modes and the converter's list (0.12.0).
    ModeSheets sheets(&calc, &programmer, &datecalc, &finance, &converter);

    if (const qint64 other = session.otherInstance()) {
        raiseOther(other);
        return 0;
    }
    // No other calc runs, but this one may have found the lock taken as it
    // started (the one before still closing): it takes it now, so it saves.
    session.retakeLock();

    session.attachNotepad(&notepad);
    session.attachSheets(&sheets);
    // Lines calc does not understand go (masked) to a model at OpenRouter.
    AiClient ai;
    // The keyring may wait until the user unlocks it.
    notepad.setKeyStore(&AiKey::load, &AiKey::store, Notepad::KeyStore::MayBlock);
    notepad.setAi(&ai);
    rates.start();
    KeepOnTop keepOnTop;

    // The window goes before what it shows, whichever way main() ends.
    const auto closeWindow = qScopeGuard([&] {
        mainRead.reset();
        engine.reset();
    });
    QObject::connect(&translator, &Translator::changed, engine.get(), &QQmlEngine::retranslate);
    QQmlContext *context = engine->rootContext();
    context->setContextProperty("translator", &translator);
    context->setContextProperty("theme", &theme);
    context->setContextProperty("calc", &calc);
    context->setContextProperty("programmer", &programmer);
    context->setContextProperty("converter", &converter);
    context->setContextProperty("datecalc", &datecalc);
    context->setContextProperty("finance", &finance);
    context->setContextProperty("session", &session);
    context->setContextProperty("notepad", &notepad);
    context->setContextProperty("sheets", &sheets);
    context->setContextProperty("keepOnTop", &keepOnTop);
    engine->load(mainQml);
    mainRead.reset();
    if (engine->rootObjects().isEmpty())
        return 1;

    if (auto *window = qobject_cast<QQuickWindow *>(engine->rootObjects().constFirst())) {
        keepOnTop.setWindow(window);
        QObject::connect(&session, &Session::raiseRequested, window, [window] {
            qInfo("calc: started again, coming to the front");
            raise(window);
        });
    }

    return app.exec();
}
