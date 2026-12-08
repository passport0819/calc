#include <QtTest>
#include <QLocalServer>
#include <QLocalSocket>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include <cerrno>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "envguard.h"
#include "testregistry.h"
#include "theme.h"

// The window corners follow Hyprland's rounding. They are asked for when the
// theme changes and whenever Hyprland announces a config reload on its event
// socket, never on a timer. A fake hyprctl prints rounding.json; a local
// server stands in for Hyprland's event socket.
class ThemeTests : public QObject {
    Q_OBJECT

    // The fake hyprctl lives apart from the theme directory: the theme
    // watches its directory's parent, and a file written there would count
    // as a theme change (which rightly asks for the corners again).
    // themeDirectory() sits two levels down in its own temporary directory,
    // so the watched parent is quiet too (a bare temp dir's parent is /tmp,
    // where other programs write all the time).
    QTemporaryDir m_dir, m_themeDir;

    QString themeDirectory() {
        QDir().mkpath(m_themeDir.filePath("state"));
        return m_themeDir.filePath("state/omarchy");
    }

    void setRounding(int value) {
        QFile file(m_dir.filePath("rounding.json"));
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write(QByteArray("{\"option\": \"decoration:rounding\", \"int\": ") + QByteArray::number(value)
                   + ", \"set\": true}\n");
    }

    QString fakeHyprctl() {
        const QString path = m_dir.filePath("hyprctl");
        QFile file(path);
        if (!file.exists()) {
            if (!file.open(QIODevice::WriteOnly))
                return QString();
            file.write("#!/bin/sh\nexec cat \"$(dirname \"$0\")/rounding.json\"\n");
            file.close();
            file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        }
        return path;
    }

    // True when the system refuses to create a local socket at all (EPERM),
    // as Claude Code's sandbox does, rather than for a reason in this test.
    static bool localSocketsForbidden() {
        const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
        if (fd < 0)
            return errno == EPERM || errno == EACCES;
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        const QByteArray path = QDir::tempPath().toLocal8Bit() + "/calc-probe-" + QByteArray::number(getpid());
        qstrncpy(address.sun_path, path.constData(), sizeof address.sun_path);
        const int result = ::bind(fd, reinterpret_cast<sockaddr *>(&address), sizeof address);
        const int error = errno;
        ::close(fd);
        ::unlink(path.constData());
        return result != 0 && (error == EPERM || error == EACCES);
    }

private slots:
    // G216 (0.12.0): grey text (theme.muted) reaches 4.5 : 1 (WCAG AA for
    // small text) on the window's background and on menus and lists
    // (lighter_background). Where the theme's grey falls short, calc moves
    // it towards the foreground only as far as needed; where it is enough,
    // the theme's colour stays exactly.
    void greyTextIsReadable() {
        struct Case {
            const char *name;
            bool dark;
            const char *background, *surface, *foreground, *muted;
            bool changes;
        };
        const QList<Case> cases {
            // A black theme: 4.89 on black, 4.05 on the menus.
            {"black", true, "#000000", "#1a1a1a", "#ffffff", "#7a7a7a", true},
            {"enough already", true, "#101014", "#1c1c22", "#e8e8ec", "#9a9aa4", false},
            {"light", false, "#f4f4f4", "#ffffff", "#1a1a1a", "#9a9a9a", true},
            {"tinted", true, "#1e1e2e", "#313244", "#cdd6f4", "#6c7086", true},
        };
        for (const Case &c : cases) {
            QTemporaryDir dir;
            QVERIFY(dir.isValid());
            QVERIFY(QDir().mkpath(dir.filePath("current/theme")));
            QFile colors(dir.filePath("current/theme/colors.toml"));
            QVERIFY(colors.open(QIODevice::WriteOnly));
            colors.write(QStringLiteral("mode = \"%1\"\nbackground = \"%2\"\nlighter_background = \"%3\"\n"
                                        "foreground = \"%4\"\nmuted = \"%5\"\n")
                             .arg(c.dark ? "dark" : "light", c.background, c.surface, c.foreground, c.muted).toUtf8());
            colors.close();
            Theme theme(dir.filePath("current"), nullptr, "/nonexistent/hyprctl", "/nonexistent/socket");
            const QColor muted = theme.muted();
            const double onBackground = Theme::contrast(muted, theme.background());
            const double onSurface = Theme::contrast(muted, theme.surface());
            QVERIFY2(onBackground >= 4.5 && onSurface >= 4.5,
                     qPrintable(QStringLiteral("%1: %2 gives %3 and %4").arg(c.name, muted.name()).arg(onBackground).arg(onSurface)));
            if (!c.changes) {
                QCOMPARE(muted, QColor(c.muted));
                continue;
            }
            QVERIFY2(muted != QColor(c.muted), c.name);
            // Only as far as needed: one step less would fall short. A step
            // is one colour value back towards the theme's grey in every
            // channel that moved.
            const QColor original(c.muted);
            auto back = [](int now, int was) { return now == was ? now : now + (was > now ? 1 : -1); };
            const QColor oneLess(back(muted.red(), original.red()), back(muted.green(), original.green()),
                                 back(muted.blue(), original.blue()));
            const double lessOnBackground = Theme::contrast(oneLess, theme.background());
            const double lessOnSurface = Theme::contrast(oneLess, theme.surface());
            QVERIFY2(qMin(lessOnBackground, lessOnSurface) < 4.5,
                     qPrintable(QStringLiteral("%1: %2 is more than needed (%3 still reaches %4)")
                                    .arg(c.name, muted.name(), oneLess.name())
                                    .arg(qMin(lessOnBackground, lessOnSurface))));
            // Lighter on a dark theme, darker on a light one.
            QVERIFY2(c.dark ? muted.lightnessF() > QColor(c.muted).lightnessF()
                            : muted.lightnessF() < QColor(c.muted).lightnessF(), c.name);
        }
        // The formula itself: black on white is 21 : 1, a colour on itself 1 : 1.
        QCOMPARE(qRound(Theme::contrast(QColor("#000000"), QColor("#ffffff")) * 100), 2100);
        QCOMPARE(Theme::contrast(QColor("#777777"), QColor("#777777")), 1.0);
    }

    // PR #5 review: where neither the foreground nor the colour of the
    // theme's side (white for a dark theme) reaches 4.5 : 1, as on a middle
    // grey, the grey goes the other way, which does reach it.
    void greyTextTakesTheOtherSideWhenNeeded() {
        const QColor ground("#777777");
        QVERIFY(Theme::contrast(QColor(Qt::white), ground) < 4.5);
        QVERIFY(Theme::contrast(QColor(Qt::black), ground) >= 4.5);
        const QColor dark = Theme::readable(QColor("#707070"), {ground}, QColor("#ffffff"), true);
        QVERIFY2(Theme::contrast(dark, ground) >= 4.5,
                 qPrintable(QStringLiteral("%1 gives %2").arg(dark.name()).arg(Theme::contrast(dark, ground))));
        // The same for a light theme on a ground where black falls short.
        const QColor light = Theme::readable(QColor("#606060"), {QColor("#595959")}, QColor("#000000"), false);
        QVERIFY2(Theme::contrast(light, QColor("#595959")) >= 4.5,
                 qPrintable(QStringLiteral("%1 gives %2").arg(light.name())
                                .arg(Theme::contrast(light, QColor("#595959")))));
    }

    void roundingFollowsHyprlandReloadsOnly() {
        QVERIFY(m_dir.isValid() && m_themeDir.isValid());
        const QString socketPath = m_dir.filePath("events.sock");
        QLocalServer server;
        // Claude Code's sandbox forbids local sockets; the test then cannot
        // stand in for Hyprland and says so instead of failing.
        if (!server.listen(socketPath) && localSocketsForbidden())
            QSKIP("local sockets are not allowed here (sandbox); run outside it");
        QVERIFY2(server.isListening(), qPrintable(server.errorString()));
        setRounding(5);

        Theme theme(themeDirectory(), nullptr, fakeHyprctl(), socketPath);
        QTRY_COMPARE(theme.radius(), 5);
        QTRY_VERIFY(server.hasPendingConnections());
        QPointer<QLocalSocket> client = server.nextPendingConnection();
        // Connecting asks once more on purpose (a reload may have been missed
        // before); let that answer arrive before the value changes.
        QTest::qWait(1000);
        QCOMPARE(theme.radius(), 5);

        // No polling: a changed value stays unseen while nothing is announced.
        setRounding(9);
        QTest::qWait(2500);
        QCOMPARE(theme.radius(), 5);

        // Other events are ignored.
        client->write("workspace>>2\nactivewindow>>foot,~\n");
        client->flush();
        QTest::qWait(400);
        QCOMPARE(theme.radius(), 5);

        // A reload is noticed, also when the line arrives in pieces.
        client->write("configrel");
        client->flush();
        QTest::qWait(200);
        QCOMPARE(theme.radius(), 5);
        client->write("oaded>>\n");
        client->flush();
        QTRY_COMPARE(theme.radius(), 9);

        // Hyprland goes away and comes back: the theme connects again and
        // asks once more, so a reload in between is not missed.
        client->disconnectFromServer();
        server.close();
        setRounding(3);
        QVERIFY(server.listen(socketPath));
        QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(), 8000);
        QTRY_COMPARE(theme.radius(), 3);
    }

    // A reload announced while hyprctl is still answering is not lost.
    void reloadDuringAQueryIsNotLost() {
        const QString socketPath = m_dir.filePath("events2.sock");
        QLocalServer server;
        if (!server.listen(socketPath) && localSocketsForbidden())
            QSKIP("local sockets are not allowed here (sandbox); run outside it");
        QVERIFY2(server.isListening(), qPrintable(server.errorString()));
        // A slow hyprctl: it reads the value at once but answers after 300 ms
        // (Theme gives up on hyprctl after 500 ms).
        const QString slow = m_dir.filePath("slow-hyprctl");
        QFile file(slow);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("#!/bin/sh\nv=$(cat \"$(dirname \"$0\")/rounding.json\")\nsleep 0.3\nprintf '%s\\n' \"$v\"\n");
        file.close();
        file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        setRounding(4);
        Theme theme(themeDirectory(), nullptr, slow, socketPath);
        QTRY_VERIFY(server.hasPendingConnections());
        QPointer<QLocalSocket> client = server.nextPendingConnection();
        QTRY_COMPARE_WITH_TIMEOUT(theme.radius(), 4, 5000);
        QTest::qWait(1500); // the queries from start-up and connecting are done
        // Hyprland reloads twice in a row; the second changes the value while
        // the query for the first has already read the old one.
        client->write("configreloaded>>\n");
        client->flush();
        QTest::qWait(100);
        setRounding(11);
        client->write("configreloaded>>\n");
        client->flush();
        QTRY_COMPARE_WITH_TIMEOUT(theme.radius(), 11, 5000);
    }

    void eventSocketPathFollowsHyprland() {
        // The guards put both variables back also when a check fails.
        EnvGuard instance("HYPRLAND_INSTANCE_SIGNATURE", "abc_123");
        EnvGuard runtime("XDG_RUNTIME_DIR", "/run/user/4242");
        QCOMPARE(Theme::hyprlandEventSocket(), QString("/run/user/4242/hypr/abc_123/.socket2.sock"));
        qputenv("XDG_RUNTIME_DIR", "");
        QCOMPARE(Theme::hyprlandEventSocket(),
                 QString("/run/user/%1/hypr/abc_123/.socket2.sock").arg(getuid()));
        qunsetenv("HYPRLAND_INSTANCE_SIGNATURE");
        QCOMPARE(Theme::hyprlandEventSocket(), QString());
    }

    // The path the app takes (Theme() with no directory and no test hooks):
    // without Hyprland, hyprctl is never started and the corners stay sharp.
    // A hyprctl on PATH leaves a mark when it runs and answers 7.
    void withoutHyprlandNothingIsAsked() {
        QTemporaryDir bin, home, runtime;
        QVERIFY(bin.isValid() && home.isValid() && runtime.isValid());
        const QString mark = bin.filePath("asked");
        {
            QFile script(bin.filePath("hyprctl"));
            QVERIFY(script.open(QIODevice::WriteOnly));
            script.write("#!/bin/sh\ntouch '" + mark.toLocal8Bit() + "'\necho '{\"int\": 7}'\n");
            script.close();
            QVERIFY(script.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        }
        EnvGuard path("PATH", bin.path().toLocal8Bit() + ':' + qgetenv("PATH"));
        EnvGuard homeDir("HOME", home.path().toLocal8Bit());
        EnvGuard runtimeDir("XDG_RUNTIME_DIR", runtime.path().toLocal8Bit());
        {
            // The same setup under Hyprland does ask, so the check below
            // can fail.
            EnvGuard instance("HYPRLAND_INSTANCE_SIGNATURE", "calc_test");
            Theme theme;
            QTRY_COMPARE_WITH_TIMEOUT(theme.radius(), 7, 5000);
            QVERIFY(QFile::exists(mark));
        }
        QVERIFY(QFile::remove(mark));
        EnvGuard instance("HYPRLAND_INSTANCE_SIGNATURE", {}, true);
        Theme theme;
        QTest::qWait(300);
        QVERIFY(!QFile::exists(mark));
        QCOMPARE(theme.radius(), 0);
    }
};

CALC_TEST(ThemeTests)
#include "test_theme.moc"
