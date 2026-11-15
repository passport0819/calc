// calc — a calculator for Omarchy modelled on the Windows 11 Calculator:
// standard, scientific, programmer, date calculation and unit conversion.

#include <QGuiApplication>
#include <QIcon>
#include <QProcess>
#include <QQuickWindow>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QUrl>

#include "aibench.h"
#include "aihelper.h"
#include "aikey.h"
#include "calcengine.h"
#include "converter.h"
#include "datecalc.h"
#include "notepad.h"
#include "programmer.h"
#include "ratetable.h"
#include "session.h"
#include "theme.h"
#include "translator.h"

namespace {

// Brings calc's window to the front. Hyprland does not hand the focus to a
// window that asks for it itself (misc:focus_on_activate is off by default),
// so there calc asks Hyprland to focus its own window.
void raise(QQuickWindow *window) {
    window->show();
    window->raise();
    window->requestActivate();
    if (qEnvironmentVariableIsSet("HYPRLAND_INSTANCE_SIGNATURE")) {
        QProcess::startDetached(QStringLiteral("hyprctl"),
                                {QStringLiteral("dispatch"), QStringLiteral("focuswindow"),
                                 QStringLiteral("pid:%1").arg(QCoreApplication::applicationPid())});
    }
}

} // namespace

int main(int argc, char *argv[]) {
    // Command line tools for the AI fallback; no window.
    if (const int code = runAiCommand(argc, argv); code >= 0)
        return code;

    QGuiApplication app(argc, argv);
    app.setApplicationName("calc");
    app.setApplicationVersion("0.6.0");

    // Matches the window to calc.desktop, so the compositor (Wayland app_id)
    // and the launcher pick up the installed icon.
    app.setDesktopFileName("calc");
    app.setWindowIcon(QIcon::fromTheme("calc"));

    QQuickStyle::setStyle("Material");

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
    // Before the session, which saves it when it is destroyed.
    Notepad notepad;
    notepad.setCalculator(&calc);
    QObject::connect(&rates, &RateTable::ratesChanged, &notepad, &Notepad::ratesChanged);
    // After the engines, so it is destroyed (and writes) while they still exist.
    Session session(&calc, &programmer, &converter);

    // Only one calc: a second start brings the running one to the front
    // and quits.
    if (const qint64 other = session.otherInstance()) {
        Session::requestRaise();
        qInfo("calc: already running (process %lld), bringing it to the front", other);
        return 0;
    }

    session.attachNotepad(&notepad);
    // Lines calc does not understand go (masked) to a model at OpenRouter.
    AiClient ai;
    notepad.setKeyStore(&AiKey::load, &AiKey::store);
    notepad.setAi(&ai);
    rates.start();

    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    QQmlContext *context = engine.rootContext();
    context->setContextProperty("translator", &translator);
    context->setContextProperty("theme", &theme);
    context->setContextProperty("calc", &calc);
    context->setContextProperty("programmer", &programmer);
    context->setContextProperty("converter", &converter);
    context->setContextProperty("datecalc", &datecalc);
    context->setContextProperty("session", &session);
    context->setContextProperty("notepad", &notepad);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;

    if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst())) {
        QObject::connect(&session, &Session::raiseRequested, window, [window] {
            qInfo("calc: started again, coming to the front");
            raise(window);
        });
    }

    return app.exec();
}
