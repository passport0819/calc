#include <QtTest>
#include <QLocalServer>
#include <QLocalSocket>
#include <QTemporaryDir>

#include <cerrno>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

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
        const QByteArray instance = qgetenv("HYPRLAND_INSTANCE_SIGNATURE"), runtime = qgetenv("XDG_RUNTIME_DIR");
        const bool hadInstance = qEnvironmentVariableIsSet("HYPRLAND_INSTANCE_SIGNATURE");
        const bool hadRuntime = qEnvironmentVariableIsSet("XDG_RUNTIME_DIR");
        qputenv("HYPRLAND_INSTANCE_SIGNATURE", "abc_123");
        qputenv("XDG_RUNTIME_DIR", "/run/user/4242");
        QCOMPARE(Theme::hyprlandEventSocket(), QString("/run/user/4242/hypr/abc_123/.socket2.sock"));
        qputenv("XDG_RUNTIME_DIR", "");
        QCOMPARE(Theme::hyprlandEventSocket(),
                 QString("/run/user/%1/hypr/abc_123/.socket2.sock").arg(getuid()));
        qunsetenv("HYPRLAND_INSTANCE_SIGNATURE");
        QCOMPARE(Theme::hyprlandEventSocket(), QString());
        if (hadInstance) qputenv("HYPRLAND_INSTANCE_SIGNATURE", instance); else qunsetenv("HYPRLAND_INSTANCE_SIGNATURE");
        if (hadRuntime) qputenv("XDG_RUNTIME_DIR", runtime); else qunsetenv("XDG_RUNTIME_DIR");
    }

    void withoutHyprlandNothingIsAsked() {
        // No hyprctl and no socket: the corners stay as the fallback.
        Theme theme(themeDirectory());
        QTest::qWait(300);
        QCOMPARE(theme.radius(), 0);
    }
};

CALC_TEST(ThemeTests)
#include "test_theme.moc"
