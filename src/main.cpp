// calc — a calculator for Omarchy modelled on the Windows 11 Calculator:
// standard, scientific, programmer, date calculation and unit conversion.

#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QUrl>

#include "calcengine.h"
#include "converter.h"
#include "datecalc.h"
#include "programmer.h"
#include "session.h"
#include "theme.h"
#include "translator.h"

int main(int argc, char *argv[]) {
    QGuiApplication app(argc, argv);
    app.setApplicationName("calc");
    app.setApplicationVersion("0.3.0");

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
    Converter converter;
    DateCalc datecalc;
    // After the engines, so it is destroyed (and writes) while they still exist.
    Session session(&calc, &programmer, &converter);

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
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;

    return app.exec();
}
