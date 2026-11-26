#include "keepontop.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#include <QWindow>

KeepOnTop::KeepOnTop(QObject *parent)
    : QObject(parent), m_backend(detect()),
      m_runner([](const QString &program, const QStringList &arguments) {
          return QProcess::startDetached(program, arguments);
      }),
      m_reader([](const QString &program, const QStringList &arguments) {
          QProcess process;
          process.start(program, arguments);
          // The menu waits for this: half a second at most.
          if (!process.waitForFinished(500) || process.exitStatus() != QProcess::NormalExit
              || process.exitCode() != 0) {
              process.kill();
              process.waitForFinished(100);
              return QByteArray();
          }
          return process.readAllStandardOutput();
      }) {}

KeepOnTop::Backend KeepOnTop::detect() {
    // Set but empty is no Hyprland, as for the theme (theme.cpp).
    if (!qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE"))
        return QStandardPaths::findExecutable(QStringLiteral("hyprctl")).isEmpty() ? None : Hyprland;
    return QGuiApplication::platformName() == QLatin1String("xcb") ? X11 : None;
}

namespace {
// One hyprctl call, so the window floats before it is pinned (Hyprland pins
// floating windows only). Every step is sent in both of Hyprland's languages:
// with a hyprland.lua it takes dispatches as Lua only, with a hyprland.conf
// by name only, and it answers the one it does not know with an error and
// does nothing. By name, "pin" toggles; calc keeps track itself, so it is
// sent exactly once per change.
QStringList hyprctlArguments(bool on) {
    const QString window = QStringLiteral("pid:%1").arg(QCoreApplication::applicationPid());
    const QString lua = QStringLiteral("dispatch hl.dsp.window.%1({ action = \"%2\", window = \"%3\" })");
    QStringList steps;
    if (on)
        steps << lua.arg(QStringLiteral("float"), QStringLiteral("on"), window);
    steps << lua.arg(QStringLiteral("pin"), on ? QStringLiteral("on") : QStringLiteral("off"), window);
    if (on)
        steps << QStringLiteral("dispatch setfloating ") + window;
    steps << QStringLiteral("dispatch pin ") + window;
    return {QStringLiteral("--batch"), steps.join(QStringLiteral(" ; "))};
}
} // namespace

void KeepOnTop::setOn(bool on) {
    if (on == m_on || !available())
        return;
    if (m_backend == Hyprland) {
        if (!m_runner(QStringLiteral("hyprctl"), hyprctlArguments(on))) {
            qWarning("calc: keep on top: hyprctl could not be started");
            return;
        }
    } else if (m_window) {
        m_window->setFlag(Qt::WindowStaysOnTopHint, on);
    }
    m_on = on;
    emit onChanged();
}

void KeepOnTop::refresh() {
    if (m_backend != Hyprland)
        return;
    // A request, not a dispatch: the same with a hyprland.lua and a
    // hyprland.conf.
    const QJsonDocument clients =
        QJsonDocument::fromJson(m_reader(QStringLiteral("hyprctl"), {QStringLiteral("clients"), QStringLiteral("-j")}));
    const qint64 pid = QCoreApplication::applicationPid();
    for (const QJsonValue &client : clients.array()) {
        const QJsonObject window = client.toObject();
        if (window.value(QLatin1String("pid")).toInteger(-1) != pid || !window.contains(QLatin1String("pinned")))
            continue;
        const bool pinned = window.value(QLatin1String("pinned")).toBool();
        if (pinned != m_on) {
            m_on = pinned;
            emit onChanged();
        }
        return;
    }
}

QString KeepOnTop::unavailableReason() const {
    return available() ? QString()
                       : tr("Only on Hyprland (with hyprctl) and on X11: other Wayland desktops "
                            "do not let a program keep its window on top");
}

void KeepOnTop::setWindow(QWindow *window) {
    m_window = window;
}

void KeepOnTop::setBackend(Backend backend) {
    if (backend == m_backend)
        return;
    m_backend = backend;
    emit availableChanged();
}

void KeepOnTop::setRunner(Runner runner) {
    m_runner = std::move(runner);
}

void KeepOnTop::setReader(Reader reader) {
    m_reader = std::move(reader);
}
