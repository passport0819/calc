#include <QtTest>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QNetworkProxy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>

#include <csignal>
#include <sys/resource.h>

#include "aihelper.h"
#include "calcengine.h"
#include "converter.h"
#include "fakeserver.h"
#include "notepad.h"
#include "programmer.h"
#include "ratetable.h"
#include "session.h"
#include "testregistry.h"
#include "theme.h"

// Regression tests for the cloud audit of 4ce0abf, package A (services and
// security): the AI client, the exchange rates, the session lock, the
// settings file and the theme.
namespace {

QByteArray readAll(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

bool writeAll(const QString &path, const QByteArray &data) {
    QDir().mkpath(QFileInfo(path).path());
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    return file.write(data) == data.size();
}

// While it lives no file of this process can grow, as on a full disk.
class FullDisk {
public:
    FullDisk() {
        m_handler = std::signal(SIGXFSZ, SIG_IGN);
        m_active = getrlimit(RLIMIT_FSIZE, &m_before) == 0;
        rlimit none = m_before;
        none.rlim_cur = 0;
        m_active = m_active && setrlimit(RLIMIT_FSIZE, &none) == 0;
    }
    ~FullDisk() {
        if (m_active)
            setrlimit(RLIMIT_FSIZE, &m_before);
        std::signal(SIGXFSZ, m_handler);
    }
    Q_DISABLE_COPY(FullDisk)
    bool active() const { return m_active; }

private:
    rlimit m_before {};
    bool m_active = false;
    void (*m_handler)(int) = SIG_DFL;
};

AiClient::Answer answerOf(AiClient &client, const std::function<void()> &start, int timeoutMs = 10000) {
    AiClient::Answer answer;
    bool done = false;
    QObject::connect(&client, &AiClient::answered, &client, [&](const QString &, const AiClient::Answer &a) {
        answer = a;
        done = true;
    });
    start();
    QElapsedTimer clock;
    clock.start();
    while (!done && clock.elapsed() < timeoutMs)
        QTest::qWait(10);
    if (!done)
        answer.detail = QStringLiteral("no answer");
    return answer;
}

struct App {
    CalcEngine calc;
    ProgrammerEngine programmer;
    Converter converter;
    Session session;

    App(const QString &stateDir, const QString &ratesDir)
        : converter(ratesDir, QUrl::fromLocalFile(ratesDir + "/none.json"),
                    QUrl::fromLocalFile(ratesDir + "/none-market.json"), QString()),
          session(&calc, &programmer, &converter, stateDir) {}
};

void press(CalcEngine &calc, const QString &keys) {
    for (const QString &key : keys.split(' ', Qt::SkipEmptyParts))
        calc.press(key);
}

QByteArray ecbJson(const QDateTime &fetched) {
    return QJsonDocument(QJsonObject{{"amount", 1.0}, {"base", "EUR"}, {"date", "2026-11-11"},
                                     {"rates", QJsonObject{{"USD", 1.25}, {"CHF", 0.8}, {"GBP", 0.5}, {"JPY", 160}}},
                                     {"fetched", fetched.toString(Qt::ISODate)}})
        .toJson();
}

QByteArray marketJson(const QDateTime &fetched) {
    return QJsonDocument(QJsonObject{{"date", "2026-11-12"},
                                     {"eur", QJsonObject{{"afn", 80}, {"btc", 0.00001}, {"kwd", 0.4}, {"usd", 7}}},
                                     {"fetched", fetched.toString(Qt::ISODate)}})
        .toJson();
}

} // namespace

class AuditATests : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;
    int m_run = 0;

    QString fresh(const QString &name) { return m_dir.filePath(QStringLiteral("%1%2").arg(name).arg(++m_run)); }
    QString rates() const { return m_dir.filePath("rates"); }

private slots:
    void initTestCase() {
        QVERIFY(m_dir.isValid());
        QVERIFY(QDir(m_dir.path()).mkpath("rates"));
        QNetworkProxy::setApplicationProxy(QNetworkProxy::NoProxy);
    }

    // R01: text from the model or the server never reaches the screen with
    // markup in it ("<img src=...>" would be loaded by a rich text label).
    void r01_serverAndModelTextCarriesNoMarkup() {
        {
            FakeServer server(200, completion("<img src=\"http://127.0.0.1:9/p.png\"> N1"));
            AiClient client(server.url());
            client.setKey("k");
            const AiClient::Answer a = answerOf(client, [&] { client.ask("N1"); });
            QCOMPARE(a.status, AiClient::Failed);
            QVERIFY2(!a.detail.contains('<') && !a.detail.contains('>'), qPrintable(a.detail));
            QVERIFY2(a.detail.contains("img src"), qPrintable(a.detail));
        }
        {
            FakeServer server(500, "{\"error\": {\"message\": \"<img src='http://127.0.0.1:9/p.png'> down\"}}");
            AiClient client(server.url());
            client.setKey("k");
            const AiClient::Answer a = answerOf(client, [&] { client.ask("N1"); });
            QCOMPARE(a.status, AiClient::Failed);
            QVERIFY2(!a.detail.contains('<') && !a.detail.contains('>'), qPrintable(a.detail));
            QVERIFY2(a.detail.contains("down"), qPrintable(a.detail));
        }
        {
            FakeServer server(200, R"({"error": {"message": "<b>no</b>"}})");
            AiClient client(server.url());
            client.setKey("k");
            const AiClient::Answer a = answerOf(client, [&] { client.ask("N1"); });
            QVERIFY2(!a.detail.contains('<') && !a.detail.contains('>'), qPrintable(a.detail));
        }
    }

    // R03: a key removed while a request waits to be tried again (after
    // "too many requests") is never sent.
    void r03_removedKeyIsNotSentAgain() {
        FakeServer server;
        server.setReplies({{429, "{}", 0, {}}, {200, completion(R"({"understood": true, "expression": "N1"})"), 0, {}}});
        AiClient client(server.url());
        client.setKey("old-key");
        const AiClient::Answer a = answerOf(client, [&] {
            client.ask("N1");
            QTRY_COMPARE(server.requests, 1);
            QTest::qWait(100); // the 429 is in, the second try waits
            client.setKey(QString());
        });
        QTest::qWait(1500);
        QCOMPARE(server.requests, 1);
        QCOMPARE(a.status, AiClient::NoKey);
    }

    // R03: a new key while a request runs: the request goes out again with
    // it, and the old key's answer (401) is not reported against the new one.
    void r03_newKeyAsksAgainWithIt() {
        FakeServer server;
        server.setReplies({{401, "{}", 800, {}}, {200, completion(R"({"understood": true, "expression": "N1"})"), 0, {}}});
        AiClient client(server.url());
        client.setKey("bad-key");
        const AiClient::Answer a = answerOf(client, [&] {
            client.ask("N1");
            QTRY_COMPARE(server.requests, 1);
            client.setKey("good-key");
        });
        QCOMPARE(a.status, AiClient::Ok);
        QCOMPARE(server.requests, 2);
        QVERIFY2(server.headers(1).contains("Bearer good-key"), server.headers(1).constData());
    }

    // Review (cubic 4844965553): a key given while the "no key" answer of an
    // earlier ask() still waits in the queue takes that request over too;
    // the stale NoKey is never reported against the new key.
    void r03_newKeyTakesOverQueuedNoKey() {
        FakeServer server(200, completion(R"({"understood": true, "expression": "N1"})"));
        AiClient client(server.url());
        QList<AiClient::Status> statuses;
        connect(&client, &AiClient::answered, this,
                [&](const QString &, const AiClient::Answer &a) { statuses.append(a.status); });
        client.ask("N1");
        client.setKey("new-key");
        QTRY_COMPARE(statuses.size(), 1);
        QTest::qWait(100);
        QCOMPARE(statuses, QList<AiClient::Status>{AiClient::Ok});
        QCOMPARE(server.requests, 1);
    }

    // R04: a source that sends a byte now and then (never quiet long enough
    // for the transfer timeout) is given up after a fixed total time.
    void r04_tricklingSourceIsGivenUp() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QList<QTcpSocket *> sockets;
        QTimer drip;
        drip.setInterval(100);
        connect(&drip, &QTimer::timeout, this, [&] {
            for (QTcpSocket *s : std::as_const(sockets))
                if (s->state() == QAbstractSocket::ConnectedState)
                    s->write(" ");
        });
        connect(&server, &QTcpServer::newConnection, this, [&] {
            QTcpSocket *socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [socket, &sockets] {
                if (!socket->readAll().contains("\r\n") || sockets.contains(socket))
                    return;
                socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: 100000\r\n\r\n");
                sockets << socket;
            });
        });
        drip.start();
        QTemporaryDir dir;
        // Rates from two days ago: the table fetches, and has rates to show.
        const QDateTime old = QDateTime::currentDateTimeUtc().addDays(-2);
        QVERIFY(writeAll(dir.filePath("rates.json"), ecbJson(old)));
        QVERIFY(writeAll(dir.filePath("rates-market.json"), marketJson(old)));
        RateTable::setTotalTimeout(1000);
        const auto restore = qScopeGuard([] { RateTable::setTotalTimeout(-1); });
        RateTable table(dir.path(), QUrl(QStringLiteral("http://127.0.0.1:%1/rates").arg(server.serverPort())),
                        QUrl::fromLocalFile(dir.filePath("none-market.json")), QString());
        QVERIFY(table.loading());
        QTRY_VERIFY_WITH_TIMEOUT(!table.loading(), 5000);
        QVERIFY(table.offline());
    }

    // R05: an empty lock file (a calc that died before it wrote its process
    // id) does not leave calc running without saving: once no other calc is
    // found, the lock is taken and calc saves.
    void r05_emptyLockIsTakenOver() {
        const QString state = fresh("state");
        QVERIFY(writeAll(state + "/session.json.lock", QByteArray()));
        App app(state, rates());
        QVERIFY(!app.session.saving());
        QCOMPARE(app.session.otherInstance(), qint64(0));
        QVERIFY(app.session.retakeLock());
        QVERIFY(app.session.saving());
        QVERIFY(!app.session.saveFailed());
        press(app.calc, "6 + 6 =");
        QVERIFY(app.session.flush());
        QVERIFY(readAll(state + "/session.json").contains("6 + 6"));
        QVERIFY(readAll(state + "/session.json.lock")
                    .startsWith(QByteArray::number(QCoreApplication::applicationPid()) + "\n"));
    }

    // R05: the lock race. The calc closing still held the lock when this one
    // started, then let go: this one takes it, reads what the other wrote
    // last, and saves from then on.
    void r05_lockFreedMeanwhileIsTaken() {
        const QString state = fresh("state");
        auto first = std::make_unique<App>(state, rates());
        QVERIFY(first->session.saving());
        press(first->calc, "1 + 1 =");
        QVERIFY(first->session.flush());
        App second(state, rates());
        QVERIFY(!second.session.saving());
        // The first one's last change, written as it closes.
        press(first->calc, "2 + 2 =");
        first.reset();
        QVERIFY(readAll(state + "/session.json").contains("2 + 2"));
        QCOMPARE(second.session.otherInstance(), qint64(0));
        QVERIFY(second.session.retakeLock());
        QVERIFY(second.session.saving());
        bool found = false;
        for (const QVariant &entry : second.calc.history())
            found = found || entry.toMap().value("expression").toString().contains("2 + 2");
        QVERIFY2(found, "the history the first calc wrote last is read again");
        press(second.calc, "3 + 3 =");
        QVERIFY(second.session.flush());
        QVERIFY(readAll(state + "/session.json").contains("3 + 3"));
    }

    // R05, control: a lock somebody holds (a calc starting this moment that
    // has not written its process id yet) is never taken; this calc then
    // says that it cannot save, instead of saving nothing silently.
    void r05_heldLockIsNeverTaken() {
        const QString state = fresh("state");
        QDir().mkpath(state);
        QLockFile holder(state + "/session.json.lock");
        QVERIFY(holder.tryLock(0));
        QVERIFY(writeAll(state + "/session.json.lock", QByteArray())); // the flock stays
        App app(state, rates());
        QCOMPARE(app.session.otherInstance(), qint64(0));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("cannot lock"));
        QVERIFY(!app.session.retakeLock());
        QVERIFY(!app.session.saving());
        QVERIFY(app.session.saveFailed());
        QVERIFY(QFileInfo::exists(state + "/session.json.lock"));
        press(app.calc, "5 + 5 =");
        QVERIFY(!app.session.flush());
        QVERIFY(!QFileInfo::exists(state + "/session.json"));
    }

    // R06: the checks of the model's answer know every spelling calc reads
    // for dividing ("durch", "geteilt durch", "÷", ":") and for abs()
    // ("Betrag").
    void r06_checksReadWordOperators() {
        QString error;
        for (const QString &twice : {QString("N2 * N1% ÷ 100"), QString("N2 * N1% durch 100"),
                                     QString("N2 * N1% geteilt durch 100"), QString("N2 * N1% : 100"),
                                     QString("N2 * N1% dividiert durch 100"), QString("N2 * N1% DURCH 100")}) {
            QVERIFY2(Ai::unmask(twice, {"3", "5000"}, &error).isEmpty(), qPrintable(twice));
            QCOMPARE(error, QString("percent divided by 100 twice"));
        }
        for (const QString &perYear : {QString("N2 EUR * N1% durch Jahr"), QString("N2 EUR * N1% ÷ 1 year"),
                                       QString("N2 EUR * N1% geteilt durch 1 Jahr")}) {
            QVERIFY2(Ai::unmask(perYear, {"3", "5000"}, &error).isEmpty(), qPrintable(perYear));
            QCOMPARE(error, QString("divided by a time unit"));
        }
        for (const QString &taken : {QString("Betrag(-N1) + N2"), QString("betrag(-N1) + N2")}) {
            QVERIFY2(!Ai::signsKept("Kontostand -N1 Euro plus N2 Euro Eingang bitte", taken, {}, &error),
                     qPrintable(taken));
        }
        // Controls: what was right stays right.
        QCOMPARE(Ai::unmask("N2 * N1%", {"3", "5000"}), QString("5000 * 3%"));
        QCOMPARE(Ai::unmask("N2 durch N1", {"4", "12"}), QString("12 durch 4"));
        QVERIFY(Ai::signsKept("Kontostand -N1 Euro plus N2 Euro Eingang bitte", "-N1 + N2", {}));
    }

    // R10: a settings file that is a link to an unreadable file keeps that
    // file's content in settings.json.broken when it is saved again.
    void r10_linkedBrokenSettingsAreKept() {
        const QString folder = fresh("settings");
        const QString real = folder + "/dotfiles/settings.json";
        const QString settings = folder + "/config/settings.json";
        const QByteArray broken = R"({"ai": {"enabled": false}, "myKey": 1,,})";
        QVERIFY(writeAll(real, broken));
        QDir().mkpath(folder + "/config");
        QVERIFY(QFile::link("../dotfiles/settings.json", settings));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("cannot read .*settings.json, the AI fallback is off"));
        Notepad notepad(settings);
        QVERIFY(!notepad.aiEnabled());
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("was unreadable, kept as .*settings.json.broken"));
        notepad.setAiEnabled(true);
        QVERIFY(notepad.settingsSaved());
        QVERIFY(QFileInfo(settings).isSymLink());
        QCOMPARE(readAll(settings + ".broken"), broken);
        QVERIFY(readAll(real).contains("\"enabled\": true"));
    }

    // R10, found in review: a settings.json.broken that is itself a link to
    // the same file (left by a version before 0.16.0, which moved the link
    // aside) is no copy; the unreadable content still gets a real one.
    void r10_oldBrokenLinkIsNoCopy() {
        const QString folder = fresh("settings");
        const QString real = folder + "/dotfiles/settings.json";
        const QString settings = folder + "/config/settings.json";
        const QByteArray broken = R"({"ai": {"enabled": false}, "myKey": 2,,})";
        QVERIFY(writeAll(real, broken));
        QDir().mkpath(folder + "/config");
        QVERIFY(QFile::link("../dotfiles/settings.json", settings));
        QVERIFY(QFile::link("../dotfiles/settings.json", settings + ".broken"));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("cannot read .*settings.json, the AI fallback is off"));
        Notepad notepad(settings);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("was unreadable, kept as .*settings.json.broken-"));
        notepad.setAiEnabled(true);
        QVERIFY(notepad.settingsSaved());
        QVERIFY(readAll(real).contains("\"enabled\": true"));
        int copies = 0;
        const QFileInfoList kept = QDir(folder + "/config").entryInfoList({"settings.json.broken*"}, QDir::Files | QDir::System);
        for (const QFileInfo &file : kept)
            if (!file.isSymLink() && readAll(file.absoluteFilePath()) == broken)
                ++copies;
        QCOMPARE(copies, 1);
    }

    // Review (cubic 4844965766): a settings file that opens but cannot be
    // read to its end (here a link to a file whose read fails) is not taken
    // for an earlier kept copy whose content happens to equal what was read
    // (nothing): it is not kept, so nothing is saved over it.
    void r15_unreadableFileIsNoMatchOfAKeptCopy() {
        const QString folder = fresh("settings");
        QDir().mkpath(folder);
        const QString settings = folder + "/settings.json";
        QFile mem("/proc/self/mem");
        if (!mem.open(QIODevice::ReadOnly) || !mem.readAll().isEmpty() || mem.error() == QFileDevice::NoError)
            QSKIP("no file here that opens but cannot be read");
        QVERIFY(QFile::link("/proc/self/mem", settings));
        QVERIFY(writeAll(settings + ".broken", QByteArray()));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("cannot read .*settings.json, the AI fallback is off"));
        Notepad notepad(settings);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("is unreadable and cannot be moved aside"));
        notepad.setAiEnabled(true);
        QVERIFY(!notepad.settingsSaved());
        QCOMPARE(QDir(folder).entryList({"settings.json.broken*"}, QDir::Files | QDir::System),
                 QStringList{"settings.json.broken"});
    }

    // R15: a save that keeps failing keeps the unreadable file once, not a
    // further copy at every try; and a link to nothing has nothing to keep.
    void r15_failedSavesKeepTheFileOnce() {
        const QString folder = fresh("settings");
        const QString settings = folder + "/settings.json";
        QVERIFY(writeAll(settings, R"({"ai":{"enabled":false},})"));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("cannot read .*settings.json, the AI fallback is off"));
        Notepad notepad(settings);
        {
            const FullDisk full;
            QVERIFY(full.active());
            for (int i = 0; i < 3; ++i)
                notepad.setAiEnabled(i % 2 == 0);
        }
        QVERIFY(!notepad.settingsSaved());
        const QStringList kept = QDir(folder).entryList({"settings.json.broken*"}, QDir::Files | QDir::System);
        QCOMPARE(kept, QStringList{"settings.json.broken"});

        const QString linkFolder = fresh("settings");
        QDir().mkpath(linkFolder);
        const QString link = linkFolder + "/settings.json";
        QVERIFY(QFile::link(linkFolder + "/not-mounted/settings.json", link));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("cannot read .*settings.json, the AI fallback is off"));
        Notepad linked(link);
        for (int i = 0; i < 3; ++i)
            linked.setAiEnabled(i % 2 == 0);
        QCOMPARE(QDir(linkFolder).entryList({"settings.json.broken*"}, QDir::Files | QDir::System), QStringList());
        QVERIFY(QFileInfo(link).isSymLink());
    }

    // R19: a fetch the user asked for that failed, while the cache is still
    // fresh, is tried again at the next hourly check.
    void r19_failedFetchIsTriedAgainHourly() {
        QTemporaryDir dir;
        const QDateTime start = QDateTime::currentDateTimeUtc();
        QVERIFY(writeAll(dir.filePath("rates.json"), ecbJson(start.addSecs(-3600))));
        QVERIFY(writeAll(dir.filePath("rates-market.json"), marketJson(start.addSecs(-3600))));
        RateTable table(dir.path(), QUrl::fromLocalFile(dir.filePath("unreachable.json")),
                        QUrl::fromLocalFile(dir.filePath("unreachable-market.json")), QString());
        QVERIFY(!table.loading()); // fresh caches: nothing to fetch
        table.refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!table.loading(), 5000);
        QVERIFY(table.offline());
        const auto realTime = qScopeGuard([] { RateTable::setNow({}); });
        RateTable::setNow(start.addSecs(2 * 3600));
        table.checkClock();
        const bool asked = table.loading();
        QTRY_VERIFY_WITH_TIMEOUT(!table.loading(), 5000);
        QVERIFY(asked);
    }

    // R20: a theme that leaves a value out shows the default for it, also
    // after a live switch from a theme that set it.
    void r20_missingValuesFallBackAfterASwitch() {
        QTemporaryDir dir;
        const QString current = dir.filePath("state/omarchy");
        QVERIFY(writeAll(current + "/theme/colors.toml", "accent = \"#ff0000\"\nmuted = \"#123456\"\nselection = \"#000080\"\n"));
        QVERIFY(writeAll(current + "/theme/shell.toml",
                         "[controls]\nnormal-fill-alpha = 0.5\nnormal-border-width = 3\n[font]\nbase-size = 20\n"));
        Theme theme(current, nullptr, "/nonexistent/hyprctl", "/nonexistent/socket");
        QCOMPARE(theme.accent(), QColor("#ff0000"));
        QCOMPARE(theme.fontSize(), 20);
        QVERIFY(writeAll(current + "/theme/colors.toml", "background = \"#0e0e10\"\n"));
        QVERIFY(writeAll(current + "/theme/shell.toml", "[controls]\n"));
        theme.reload();
        Theme restarted(current, nullptr, "/nonexistent/hyprctl", "/nonexistent/socket");
        QCOMPARE(theme.accent(), restarted.accent());
        QCOMPARE(theme.accent(), QColor("#ffd60a"));
        QCOMPARE(theme.muted(), restarted.muted());
        QCOMPARE(theme.selection(), restarted.selection());
        QCOMPARE(theme.normalFillAlpha(), restarted.normalFillAlpha());
        QCOMPARE(theme.borderWidth(), restarted.borderWidth());
        QCOMPARE(theme.fontSize(), restarted.fontSize());
        QCOMPARE(theme.fontSize(), 12);
    }

    // R21: numbers in shell.toml stay in a sensible range; "inf" or "1e12"
    // never become INT_MIN.
    void r21_themeNumbersStayInRange() {
        QTemporaryDir dir;
        const QString current = dir.filePath("state/omarchy");
        QVERIFY(writeAll(current + "/theme/shell.toml",
                         "[controls]\nnormal-border-width = inf\nnormal-fill-alpha = 5\nhover-cursor-fill-alpha = nan\n"
                         "pressed-fill-alpha = -2\n[font]\nbase-size = 1e12\n"));
        Theme theme(current, nullptr, "/nonexistent/hyprctl", "/nonexistent/socket");
        QVERIFY2(theme.borderWidth() >= 0 && theme.borderWidth() <= 8, qPrintable(QString::number(theme.borderWidth())));
        QVERIFY2(theme.fontSize() >= 6 && theme.fontSize() <= 72, qPrintable(QString::number(theme.fontSize())));
        for (qreal alpha : {theme.normalFillAlpha(), theme.hoverFillAlpha(), theme.pressedFillAlpha()})
            QVERIFY2(alpha >= 0 && alpha <= 1, qPrintable(QString::number(alpha)));
        QVERIFY(writeAll(current + "/theme/shell.toml", "[controls]\nnormal-border-width = 1e12\n[font]\nbase-size = 500\n"));
        theme.reload();
        QVERIFY2(theme.borderWidth() >= 0 && theme.borderWidth() <= 8, qPrintable(QString::number(theme.borderWidth())));
        QVERIFY2(theme.fontSize() >= 6 && theme.fontSize() <= 72, qPrintable(QString::number(theme.fontSize())));
    }
};

CALC_TEST(AuditATests)
#include "test_audit_a.moc"
