// Theme watching follows Omacut (MIT, David Heinemeier Hansson).
#include "theme.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStandardPaths>
#include <algorithm>
#include <cmath>
#include <sys/stat.h>
#include <unistd.h>

namespace {

// Which folder stands at a path (a link followed); {0, 0} for none.
std::pair<quint64, quint64> folderAt(const QString &path) {
    struct stat s {};
    return ::stat(QFile::encodeName(path).constData(), &s) == 0 ? std::pair<quint64, quint64>(s.st_dev, s.st_ino)
                                                                : std::pair<quint64, quint64>(0, 0);
}

} // namespace

Theme::Theme(const QString &directory, QObject *parent, const QString &hyprctl, const QString &hyprlandEvents)
    : QObject(parent),
      // Always under $HOME, never $XDG_STATE_HOME: omarchy-theme-set writes
      // the current theme to $HOME/.local/state/omarchy/current, and Omarchy's
      // shell reads it from there too, so this is where the theme really is.
      m_directory(directory.isEmpty() ? QDir::homePath() + "/.local/state/omarchy/current" : directory) {
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(80);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this](const QString &path) {
        // Beside current/ Omarchy's shell writes a file at every copy to the
        // clipboard; only another folder in its place is news there.
        if (path != m_beside || folderAt(m_directory) != m_folder)
            m_debounce.start();
    });
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, [this] { m_debounce.start(); });
    connect(&m_debounce, &QTimer::timeout, this, &Theme::reload);

    // Corners follow Hyprland's effective rounding, which themes and personal
    // overrides can both set, so ask hyprctl rather than reading its config.
    // Without Hyprland the corners stay sharp, like Omarchy's default.
    m_hyprctl = !hyprctl.isEmpty() ? hyprctl
              : directory.isEmpty() && !qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE")
                  ? QStandardPaths::findExecutable("hyprctl") : QString();
    m_roundingTimeout.setSingleShot(true);
    m_roundingTimeout.setInterval(500);
    connect(&m_roundingTimeout, &QTimer::timeout, &m_roundingProcess, &QProcess::kill);
    connect(&m_roundingProcess, &QProcess::errorOccurred, this, [this] { m_roundingTimeout.stop(); });
    connect(&m_roundingProcess, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        m_roundingTimeout.stop();
        if (m_refreshAgain)
            QMetaObject::invokeMethod(this, &Theme::refreshRounding, Qt::QueuedConnection);
        const auto value = QJsonDocument::fromJson(m_roundingProcess.readAllStandardOutput()).object().value("int");
        if (code != 0 || status != QProcess::NormalExit || !value.isDouble() || value.toInt(-1) < 0)
            return;
        if (value.toInt() != m_radius) {
            m_radius = value.toInt();
            emit changed();
        }
    });
    // Omarchy's own shell refreshes its Hyprland values on the same event.
    if (!hyprlandEvents.isEmpty()) {
        m_eventsPath = hyprlandEvents;
    } else if (directory.isEmpty() && !m_hyprctl.isEmpty()) {
        m_eventsPath = hyprlandEventSocket();
    }
    m_eventsRetry.setSingleShot(true);
    m_eventsRetry.setInterval(5000);
    connect(&m_eventsRetry, &QTimer::timeout, this, &Theme::connectEvents);
    connect(&m_events, &QLocalSocket::readyRead, this, [this] {
        m_eventBuffer += m_events.readAll();
        bool reloaded = false;
        qsizetype end;
        while ((end = m_eventBuffer.indexOf('\n')) >= 0) {
            if (m_eventBuffer.left(end).startsWith("configreloaded>>"))
                reloaded = true;
            m_eventBuffer.remove(0, end + 1);
        }
        if (reloaded)
            refreshRounding();
    });
    // Hyprland restarting closes the socket; try again now and then, and ask
    // once more after reconnecting, since a reload may have been missed.
    connect(&m_events, &QLocalSocket::disconnected, this, [this] { m_eventsRetry.start(); });
    connect(&m_events, &QLocalSocket::errorOccurred, this, [this] {
        if (m_events.state() == QLocalSocket::UnconnectedState)
            m_eventsRetry.start();
    });
    connect(&m_events, &QLocalSocket::connected, this, &Theme::refreshRounding);
    connectEvents();
    reload();
}

// Where Hyprland publishes its events: $XDG_RUNTIME_DIR/hypr/<instance>/.socket2.sock.
QString Theme::hyprlandEventSocket() {
    const QString instance = qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE");
    if (instance.isEmpty())
        return {};
    QString runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (runtime.isEmpty())
        runtime = QStringLiteral("/run/user/") + QString::number(getuid());
    return runtime + "/hypr/" + instance + "/.socket2.sock";
}

void Theme::connectEvents() {
    if (m_eventsPath.isEmpty() || m_events.state() != QLocalSocket::UnconnectedState)
        return;
    m_eventBuffer.clear();
    m_events.connectToServer(m_eventsPath, QIODevice::ReadOnly);
}

Theme::~Theme() {
    // Closing the socket emits disconnected(), whose handler would start
    // m_eventsRetry, a member already destroyed by the time m_events is.
    disconnect(&m_events, nullptr, this, nullptr);
    m_events.abort();
    if (m_roundingProcess.state() != QProcess::NotRunning) {
        m_roundingProcess.kill();
        m_roundingProcess.waitForFinished(1000);
    }
}

void Theme::refreshRounding() {
    if (m_hyprctl.isEmpty())
        return;
    // A reload announced while hyprctl is still answering may have changed
    // the value after hyprctl read it, so ask once more when it is done.
    if (m_roundingProcess.state() != QProcess::NotRunning) {
        m_refreshAgain = true;
        return;
    }
    m_refreshAgain = false;
    m_roundingProcess.start(m_hyprctl, {"-j", "getoption", "decoration:rounding"});
    m_roundingTimeout.start();
}

QString Theme::readValue(const QString &toml, const QString &section, const QString &key) {
    QString current;
    static const QRegularExpression header(R"(^\s*\[([^\]]+)\]\s*$)");
    // A quoted value may contain '#' (every color does), so only text after
    // the closing quote, or after an unquoted value, counts as a comment.
    const QRegularExpression entry("^\\s*" + QRegularExpression::escape(key)
                                   + R"re(\s*=\s*(?:"([^"]*)"|'([^']*)'|([^#]*?))\s*(?:#.*)?$)re");
    for (const QString &line : toml.split('\n')) {
        const auto h = header.match(line);
        if (h.hasMatch()) {
            current = h.captured(1).trimmed();
            continue;
        }
        if (current != section)
            continue;
        const auto m = entry.match(line);
        if (!m.hasMatch())
            continue;
        for (int group = 1; group <= 3; ++group)
            if (m.capturedStart(group) >= 0)
                return m.captured(group).trimmed();
        return {};
    }
    return {};
}

// Black or white, whichever reads on the accent (WCAG relative luminance).
QColor Theme::accentForeground() const {
    auto linear = [](double v) { return v <= .04045 ? v / 12.92 : std::pow((v + .055) / 1.055, 2.4); };
    const QColor &c = m_accent;
    const double luminance = .2126 * linear(c.redF()) + .7152 * linear(c.greenF()) + .0722 * linear(c.blueF());
    return luminance > .179 ? QColor("black") : QColor("white");
}

void Theme::reload() {
    refreshRounding();
    const auto paths = m_watcher.files() + m_watcher.directories();
    if (!paths.isEmpty())
        m_watcher.removePaths(paths);

    // A theme switch replaces symlinks and files, so watch the parents too and
    // re-arm after every change. Watching the nearest existing ancestor means
    // installing Omarchy later works without restarting the app.
    QString ancestor = m_directory;
    while (!QFileInfo::exists(ancestor) && ancestor != "/")
        ancestor = QFileInfo(ancestor).absolutePath();
    QStringList candidates{ancestor, QFileInfo(ancestor).absolutePath(), m_directory, m_directory + "/theme",
                           m_directory + "/theme/colors.toml", m_directory + "/theme/shell.toml"};
    m_beside = ancestor == m_directory ? candidates.at(1) : QString();
    m_folder = folderAt(m_directory);
    candidates.removeDuplicates();
    for (const auto &path : candidates)
        if (QFileInfo::exists(path))
            m_watcher.addPath(path);

    auto readFile = [](const QString &path) {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
    };
    const QString colors = readFile(m_directory + "/theme/colors.toml");
    const QString shell = readFile(m_directory + "/theme/shell.toml");

    bool any = false;
    // A key the theme does not set (or sets to nothing readable) is the
    // default, not what the theme before set (audit R20).
    auto color = [&](QColor &target, const QString &toml, const QString &section, const QStringList &keys,
                     QRgb fallback) {
        QColor value(fallback);
        for (const QString &key : keys) {
            const QColor c(readValue(toml, section, key));
            if (c.isValid()) {
                value = c;
                break;
            }
        }
        if (value != target) { target = value; any = true; }
    };
    // Only finite numbers within [low, high] (audit R21: "inf" or "1e12"
    // gave INT_MIN as font size and border width); any other is the default.
    auto number = [&](const QString &section, const QString &key, qreal fallback, qreal low, qreal high) {
        bool ok = false;
        const qreal v = readValue(shell, section, key).toDouble(&ok);
        return ok && std::isfinite(v) && v >= low && v <= high ? v : fallback;
    };
    auto assign = [&](qreal &target, qreal value) {
        if (value != target) { target = value; any = true; }
    };

    // Themes of before Omarchy's names for them ("lighter_background",
    // "muted", "mode") have short names ("bg") or only the terminal's
    // colours; what stands for what then, and what says light or dark, is
    // Omarchy's own rule (omarchy-theme-color).
    color(m_background, colors, {}, {"background", "bg", "color0"}, DefaultBackground);
    QString mode = readValue(colors, {}, "mode");
    if (mode.isEmpty())
        mode = readValue(colors, {}, "theme_type");
    if (mode.isEmpty()) {
        const int sum = m_background.red() + m_background.green() + m_background.blue();
        mode = QFileInfo::exists(m_directory + "/theme/light.mode") || sum > 382 ? "light" : "dark";
    }
    const bool dark = mode != "light";
    if (dark != m_dark) { m_dark = dark; any = true; }
    color(m_surface, colors, {}, {"lighter_background", "lighter_bg", "selection", "background", "bg", "color0"},
          DefaultSurface);
    color(m_foreground, colors, {}, {"foreground", "fg", "color7"}, DefaultForeground);
    color(m_themeMuted, colors, {}, {"muted", "dark_foreground", "dark_fg", "color8"}, DefaultMuted);
    color(m_accent, colors, {}, {"accent", "color4"}, DefaultAccent);
    color(m_selection, colors, {},
          {"selection", "selection_background", "color8", "color0", "background", "bg"}, DefaultSelection);
    color(m_error, colors, {}, {"red", "color1"}, DefaultError);
    color(m_controlColor, shell, "controls", {"normal-color"}, DefaultControl);
    color(m_borderColor, shell, "controls", {"normal-border"}, DefaultBorder);
    assign(m_normalFill, number("controls", "normal-fill-alpha", DefaultNormalFill, 0, 1));
    assign(m_normalBorder, number("controls", "normal-border-alpha", DefaultNormalBorder, 0, 1));
    assign(m_hoverFill, number("controls", "hover-cursor-fill-alpha", DefaultHoverFill, 0, 1));
    assign(m_hoverBorder, number("controls", "hover-cursor-border-alpha", DefaultHoverBorder, 0, 1));
    assign(m_pressedFill, number("controls", "pressed-fill-alpha", DefaultPressedFill, 0, 1));
    assign(m_selectedFill, number("controls", "selected-fill-alpha", DefaultSelectedFill, 0, 1));
    const int width = int(number("controls", "normal-border-width", DefaultBorderWidth, 0, 8));
    const int size = int(number("font", "base-size", DefaultFontSize, 6, 72));
    if (width != m_borderWidth) { m_borderWidth = width; any = true; }
    if (size != m_fontSize) { m_fontSize = size; any = true; }

    // G216: grey text stands on the window and on menus and lists.
    const QColor muted = readable(m_themeMuted, {m_background, m_surface}, m_foreground, m_dark);
    if (muted != m_muted) { m_muted = muted; any = true; }

    if (any)
        emit changed();
}

namespace {

double luminance(const QColor &color) {
    auto channel = [](double c) { return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4); };
    return 0.2126 * channel(color.redF()) + 0.7152 * channel(color.greenF()) + 0.0722 * channel(color.blueF());
}

QColor mixed(const QColor &from, const QColor &to, double t) {
    auto part = [t](int a, int b) { return int(std::lround(a + (b - a) * t)); };
    return QColor(part(from.red(), to.red()), part(from.green(), to.green()), part(from.blue(), to.blue()));
}

bool reaches(const QColor &text, const QList<QColor> &grounds, double minimum) {
    for (const QColor &ground : grounds)
        if (Theme::contrast(text, ground) < minimum)
            return false;
    return true;
}

} // namespace

double Theme::contrast(const QColor &a, const QColor &b) {
    const double la = luminance(a), lb = luminance(b);
    return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}

QColor Theme::readable(const QColor &text, const QList<QColor> &grounds, const QColor &toward, bool dark,
                       double minimum) {
    if (reaches(text, grounds, minimum))
        return text;
    // Towards the foreground, which the theme made to be read; where even
    // that falls short, towards white (dark theme) or black (light theme),
    // and where even that falls short (a middle grey ground), the other way.
    const QColor side = dark ? QColor(Qt::white) : QColor(Qt::black);
    const QColor other = dark ? QColor(Qt::black) : QColor(Qt::white);
    const QColor target = reaches(toward, grounds, minimum) ? toward
                          : reaches(side, grounds, minimum) || !reaches(other, grounds, minimum) ? side
                                                                                                 : other;
    if (!reaches(target, grounds, minimum))
        return target;
    // The smallest step that reaches it: halve the interval, then make sure
    // the rounding to whole colour values did not fall back below.
    double low = 0, high = 1;
    for (int i = 0; i < 30; ++i) {
        const double middle = (low + high) / 2;
        (reaches(mixed(text, target, middle), grounds, minimum) ? high : low) = middle;
    }
    double t = high;
    QColor result = mixed(text, target, t);
    while (!reaches(result, grounds, minimum) && t < 1) {
        t = std::min(1.0, t + 1.0 / 255);
        result = mixed(text, target, t);
    }
    return result;
}
