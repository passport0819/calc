#include <QtTest>

#include <QMutex>
#include <QProcess>
#include <QSemaphore>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QThread>

#include <atomic>
#include <csignal>
#include <memory>
#include <sys/types.h>
#include <unistd.h>

#include "aihelper.h"
#include "converter.h"
#include "fakeserver.h"
#include "finance.h"
#include "notepad.h"
#include "programmer.h"
#include "qalc.h"
#include "session.h"
#include "testregistry.h"
#include "theme.h"
#include "tls.h"
#include "uiwindow.h"

// Findings of the reviews of 0.16.0 in what surrounds the calculating: the AI
// fallback and its key, the theme, the saved session, Finance and the
// converter's paste.
class ServicesFixTests : public UiWindow {
    Q_OBJECT

    // A sentence calc does not understand, and what a model makes of it.
    static constexpr char Sentence[] = "19 Prozent Mehrwertsteuer auf 240";

    // A stand-in for the desktop keyring. While it is locked, a lookup
    // answers only once unlock() is called, with the key there was when it
    // was asked. Asked in the thread of the window, which must never happen,
    // it says so and does not wait. Shared, because a lookup may still be
    // under way when the test is over.
    struct Keyring {
        QMutex mutex;
        QString key;
        QSemaphore gate;
        std::atomic<bool> locked{false};
        std::atomic<int> lookups{0};
        std::atomic<int> answered{0};
        std::atomic<int> inWindowThread{0};

        QString load() {
            ++lookups;
            QString found;
            {
                const QMutexLocker lock(&mutex);
                found = key;
            }
            if (QThread::currentThread() == qApp->thread())
                ++inWindowThread;
            else if (locked)
                gate.acquire();
            ++answered;
            return found;
        }
        bool store(const QString &k) {
            const QMutexLocker lock(&mutex);
            key = k;
            return true;
        }
        void unlock() {
            locked = false;
            gate.release(1000);
        }
    };
    using KeyringPtr = std::shared_ptr<Keyring>;

    static KeyringPtr keyring(const QString &key, bool locked = false) {
        auto k = std::make_shared<Keyring>();
        k->key = key;
        k->locked = locked;
        return k;
    }

    // As main() does it: the key store may take its time.
    static void use(Notepad &pad, const KeyringPtr &k) {
        pad.setKeyStore([k] { return k->load(); }, [k](const QString &key) { return k->store(key); },
                        Notepad::KeyStore::MayBlock);
    }

    static QByteArray says(const QString &expression) {
        return completion(QStringLiteral(R"({"understood": true, "expression": "%1"})").arg(expression));
    }

    static QVariantMap line(const Notepad &pad, int i) { return pad.lines().value(i).toMap(); }
    static QString state(const Notepad &pad, int i) { return line(pad, i).value("state").toString(); }
    static QString note(const Notepad &pad, int i) { return line(pad, i).value("aiNote").toString(); }

    // The key a request carried, compared without ever printing one.
    static bool carries(const FakeServer &server, const QByteArray &key) {
        return (server.headers() + "\r\n").contains("Bearer " + key + "\r\n");
    }

    static bool writeAll(const QString &path, const QByteArray &data) {
        QDir().mkpath(QFileInfo(path).path());
        QFile file(path);
        return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(data) == data.size();
    }

    // Starts the real calc with folders of its own; ended with the test.
    struct App {
        QProcess process;
        QByteArray out;

        explicit App(const QTemporaryDir &dir, const QString &bus = QString()) {
            QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
            env.insert("XDG_STATE_HOME", dir.filePath("state"));
            env.insert("XDG_CONFIG_HOME", dir.filePath("config"));
            env.insert("QT_QPA_PLATFORM", "offscreen");
            env.insert("QT_QPA_PLATFORMTHEME", "");
            env.insert("QT_FORCE_STDERR_LOGGING", "1");
            env.remove("HYPRLAND_INSTANCE_SIGNATURE");
            // Never the desktop's keyring.
            env.insert("DBUS_SESSION_BUS_ADDRESS", bus.isEmpty() ? "unix:path=" + dir.filePath("no-bus") : bus);
            // Nor is anything else asked on that bus: Qt looks for the proxy
            // through GIO, and an input method would come from there.
            env.insert("GIO_USE_VFS", "local");
            env.insert("GSETTINGS_BACKEND", "memory");
            env.insert("QT_IM_MODULE", "compose");
            env.insert("QT_IM_MODULES", "compose");
            process.setProcessEnvironment(env);
            process.setProcessChannelMode(QProcess::MergedChannels);
            process.start(path(), {});
        }
        ~App() {
            if (process.state() != QProcess::NotRunning) {
                process.kill();
                process.waitForFinished();
            }
        }
        static QString path() { return QCoreApplication::applicationDirPath() + "/../calc"; }
        bool says(const char *text) {
            out += process.readAll();
            return out.contains(text);
        }
        bool terminate() {
            const pid_t pid = pid_t(process.processId());
            return pid > 0 && ::kill(pid, SIGTERM) == 0;
        }
    };

private slots:
    void initTestCase() { Qalc::instance(); }

    // ---- services-1: thousands grouped with spaces ----

    void groupedNumberIsOnePlaceholder_data() {
        QTest::addColumn<QString>("typed");
        QTest::addColumn<QString>("masked");
        QTest::addColumn<QStringList>("numbers");
        const auto row = [](const char *typed, const char *masked, const QStringList &numbers) {
            QTest::newRow(typed) << QString::fromUtf8(typed) << QString::fromUtf8(masked) << numbers;
        };
        row("Umzug 12 500 € auf 5 Leute aufteilen", "Umzug N1 € auf N2 Leute aufteilen", {"12500", "5"});
        row("10 000 € auf 4 Leute verteilt", "N1 € auf N2 Leute verteilt", {"10000", "4"});
        row("12 345,50 Euro auf 4 Leute verteilt", "N1 Euro auf N2 Leute verteilt", {"12345,50", "4"});
        row("Haus 1\u202f234\u202f567 € in 20 Jahren", "Haus N1 € in N2 Jahren", {"1234567", "20"});
        row("Auto 12\u00a0500 € in 48 Raten", "Auto N1 € in N2 Raten", {"12500", "48"});
        // Numbers side by side that are no thousands stay one each.
        row("Zimmer 3 45 € pro Nacht", "Zimmer N1 N2 € pro Nacht", {"3", "45"});
        row("Jahr 2024 500 € gespart", "Jahr N1 N2 € gespart", {"2024", "500"});
        row("Umzug 12500 € auf 5 Leute", "Umzug N1 € auf N2 Leute", {"12500", "5"});
        row("Umzug 12.500 € auf 5 Leute", "Umzug N1 € auf N2 Leute", {"12.500", "5"});
    }
    void groupedNumberIsOnePlaceholder() {
        QFETCH(QString, typed);
        QFETCH(QString, masked);
        QFETCH(QStringList, numbers);
        const Ai::Masked m = Ai::mask(typed);
        QCOMPARE(m.text, masked);
        QCOMPARE(m.numbers, numbers);
        QVERIFY(Ai::clean(m));
    }

    // Digits in groups of three that calc does not read as one number: the
    // model could not know that they belong together, so the line stays here.
    void unclearGroupsAreNotSent() {
        for (const char *typed : {"Umzug 10 000,500 € auf 4 Leute", "Umzug 12  500 € auf 5 Leute",
                                  "Umzug 1 234\u00a0567 € auf 5 Leute", "Umzug 0 500 € auf 5 Leute"})
            QVERIFY2(!Ai::clean(Ai::mask(QString::fromUtf8(typed))), typed);
    }

    void groupedAmountGivesTheRightShare() {
        QTemporaryDir dir;
        FakeServer server(200, says("N1 EUR / N2"));
        AiClient client(server.url());
        Notepad pad(dir.filePath("settings.json"));
        use(pad, keyring("k"));
        pad.setAi(&client);
        pad.setText("Umzug 12 500 € auf 5 Leute aufteilen\n");
        pad.setCursorLine(1);
        QTRY_COMPARE(state(pad, 0), QString("ok"));
        QCOMPARE(line(pad, 0).value("result").toString(), QString("2,500 €"));
        QCOMPARE(server.body()["messages"].toArray()[1].toObject()["content"].toString(),
                 QString("Umzug N1 € auf N2 Leute aufteilen"));
        pad.setAi(nullptr);
    }

    // ---- services-4: number words with a capital, halves ----

    void numberWordsInAnyCase_data() {
        QTest::addColumn<QString>("typed");
        QTest::addColumn<QString>("masked");
        QTest::addColumn<QStringList>("numbers");
        const auto row = [](const char *typed, const char *masked, const QStringList &numbers) {
            QTest::newRow(typed) << QString::fromUtf8(typed) << QString::fromUtf8(masked) << numbers;
        };
        row("Miete ist Achthundert Euro durch 3 Leute", "Miete ist N1 Euro durch N2 Leute", {"800", "3"});
        row("Miete ist Achthundert durch 3 Leute", "Miete ist N1 durch N2 Leute", {"800", "3"});
        row("Miete ist Acht Hundert Euro durch 3 Leute", "Miete ist N1 Euro durch N2 Leute", {"800", "3"});
        row("Parken für Vier Stunden zu 2 Euro", "Parken für N1 Stunden zu N2 Euro", {"4", "2"});
        row("Trinkgeld Zehn % auf 40 Euro", "Trinkgeld N1 % auf N2 Euro", {"10", "40"});
        row("rent is Eight Hundred Dollars for 3 people", "rent is N1 Dollars for N2 people", {"800", "3"});
        row("tip of Twenty-Three Percent on 80", "tip of N1 Percent on N2", {"23", "80"});
        row("FÜNFHUNDERT EURO DURCH 3 LEUTE", "N1 EURO DURCH N2 LEUTE", {"500", "3"});
        row("ZWEI MAL DREIßIG PLUS EIN BIER", "N1 MAL N2 PLUS EIN BIER", {"2", "30"});
        row("anderthalb Stunden zu 40 Euro", "N1 Stunden zu N2 Euro", {"1.5", "40"});
        row("eineinhalb Stunden zu 40 Euro", "N1 Stunden zu N2 Euro", {"1.5", "40"});
        row("Anderthalb Stunden zu 40 Euro", "N1 Stunden zu N2 Euro", {"1.5", "40"});
        row("zweiundeinhalb Stunden zu 40 Euro", "N1 Stunden zu N2 Euro", {"2.5", "40"});
        row("eineinhalb tausend Euro durch 3", "N1 Euro durch N2", {"1500", "3"});
        row("dreieinhalbtausend Euro durch 3 Leute", "N1 Euro durch N2 Leute", {"3500", "3"});
        // Nouns of the same spelling, the article and vague amounts stay.
        row("die Elf zahlt 30 Euro", "die Elf zahlt N1 Euro", {"30"});
        row("eine Vier in Mathe bei 5 Noten", "eine Vier in Mathe bei N1 Noten", {"5"});
        row("eine Zwei minus bei 5 Noten", "eine Zwei minus bei N1 Noten", {"5"});
        row("ein paar Hundert Euro durch 4", "ein paar Hundert Euro durch N1", {"4"});
        row("EIN EIS FÜR 3 EURO", "EIN EIS FÜR N1 EURO", {"3"});
        row("eine halbe Stunde zu 40 Euro", "eine halbe Stunde zu N1 Euro", {"40"});
    }
    void numberWordsInAnyCase() {
        QFETCH(QString, typed);
        QFETCH(QString, masked);
        QFETCH(QStringList, numbers);
        const Ai::Masked m = Ai::mask(typed);
        QCOMPARE(m.text, masked);
        QCOMPARE(m.numbers, numbers);
        QVERIFY(Ai::clean(m));
    }

    // What calc cannot read as one number keeps the line home in any case.
    void unclearNumberWordsInAnyCaseAreNotSent() {
        for (const char *typed : {"ZEHN ZWANZIG EURO MAL 3", "ZWEI,FÜNF MAL 3", "Miete Zwanzig,Fünf Euro mal 3",
                                  "ZWEI KOMMA FÜNF MAL 3", "anderthalb zwei Euro mal 3"})
            QVERIFY2(!Ai::clean(Ai::mask(QString::fromUtf8(typed))), typed);
    }

    // ---- services-3 and services-6: the key in the keyring ----

    // A locked keyring holds nothing up: it is asked in another thread, the
    // rest of the notepad calculates, the line waits and is sent once the
    // key is there.
    void lockedKeyringHoldsNothingUp() {
        QTemporaryDir dir;
        FakeServer server(200, says("N2 * N1%"));
        AiClient client(server.url());
        Notepad pad(dir.filePath("settings.json"));
        const KeyringPtr k = keyring("k-one", true);
        use(pad, k);
        // As at the start of calc: the sentence is in the saved sheet.
        pad.setText(QString(Sentence) + "\n");
        pad.setCursorLine(1);
        pad.setAi(&client);
        QCOMPARE(k->inWindowThread.load(), 0);
        QCOMPARE(state(pad, 0), QString("asking"));
        QTRY_VERIFY(k->lookups > 0);
        // Not "none": nobody knows yet.
        QVERIFY(!pad.aiKeyKnown());
        pad.edit(QString(Sentence) + "\n5 + 3\n", int(qstrlen(Sentence)) + 6);
        QCOMPARE(line(pad, 1).value("result").toString(), QString("8"));
        QCOMPARE(state(pad, 0), QString("asking"));
        QCOMPARE(server.requests, 0);
        k->unlock();
        QTRY_COMPARE(state(pad, 0), QString("ok"));
        QCOMPARE(line(pad, 0).value("result").toString(), QString("45.6"));
        QCOMPARE(server.requests, 1);
        QVERIFY(carries(server, "k-one"));
        QVERIFY(pad.aiKeyKnown() && pad.aiHasKey());
        QCOMPARE(k->inWindowThread.load(), 0);
        pad.setAi(nullptr);
    }

    // The line goes when the user takes it back while the keyring is asked.
    void lineGoneWhileTheKeyringIsAsked() {
        QTemporaryDir dir;
        FakeServer server(200, says("N2 * N1%"));
        AiClient client(server.url());
        Notepad pad(dir.filePath("settings.json"));
        const KeyringPtr k = keyring("k", true);
        use(pad, k);
        pad.setAi(&client);
        pad.setText(QString(Sentence) + "\n");
        pad.setCursorLine(1);
        QTRY_VERIFY(k->lookups > 0);
        pad.edit("5 + 3\n", 6);
        k->unlock();
        QTRY_VERIFY(pad.aiHasKey());
        // A sentence left after it is the first to go out.
        pad.edit("5 + 3\nTrinkgeld 10 Prozent auf 50 Euro\n", 40);
        QTRY_COMPARE(server.requests, 1);
        QCOMPARE(server.body()["messages"].toArray()[1].toObject()["content"].toString(),
                 QString("Trinkgeld N1 Prozent auf N2 Euro"));
        pad.setAi(nullptr);
    }

    // The same while the certificates are read before the first https
    // request, when the line is with the client already. (The server only
    // counts as somebody to talk to; it hangs up at once.)
    void lineGoneWhileTheCertificatesAreRead() {
        const auto readerBack = qScopeGuard([] { Tls::setReader({}); });
        auto go = std::make_shared<QSemaphore>();
        auto reads = std::make_shared<std::atomic<int>>(0);
        Tls::setReader([go, reads] {
            ++*reads;
            go->acquire();
        });
        const auto letGo = qScopeGuard([&] { go->release(100); });
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        connect(&server, &QTcpServer::newConnection, &server, [&server] {
            while (QTcpSocket *socket = server.nextPendingConnection())
                delete socket;
        });
        QTemporaryDir dir;
        AiClient client(QUrl(QString("https://127.0.0.1:%1/").arg(server.serverPort())));
        QSignalSpy answered(&client, &AiClient::answered);
        Notepad pad(dir.filePath("settings.json"));
        use(pad, keyring("k"));
        pad.setAi(&client);
        pad.setText(QString(Sentence) + "\n");
        pad.setCursorLine(1);
        QTRY_VERIFY(*reads > 0);
        QCOMPARE(state(pad, 0), QString("asking"));
        // Gone, and another sentence waits behind it: that one goes out.
        const QString other = "5 + 3\nTrinkgeld 10 Prozent auf 50 Euro\n";
        pad.edit(other, int(other.size()));
        go->release(100);
        QTRY_COMPARE(answered.count(), 1);
        QCOMPARE(answered.at(0).at(0).toString(), QString("Trinkgeld N1 Prozent auf N2 Euro"));
        QTRY_COMPARE(state(pad, 1), QString("error"));
        pad.setAi(nullptr);
    }

    // Nor when the client is taken away from the notepad meanwhile; a client
    // given to it later is asked.
    void clientTakenAwayWhileTheCertificatesAreRead() {
        const auto readerBack = qScopeGuard([] { Tls::setReader({}); });
        auto go = std::make_shared<QSemaphore>();
        auto reads = std::make_shared<std::atomic<int>>(0);
        Tls::setReader([go, reads] {
            ++*reads;
            go->acquire();
        });
        const auto letGo = qScopeGuard([&] { go->release(100); });
        QTemporaryDir dir;
        AiClient client(QUrl("https://127.0.0.1:1/")), later(QUrl("https://127.0.0.1:1/"));
        QSignalSpy answered(&client, &AiClient::answered), laterAnswered(&later, &AiClient::answered);
        Notepad pad(dir.filePath("settings.json"));
        use(pad, keyring("k"));
        pad.setAi(&client);
        pad.setText(QString(Sentence) + "\n");
        pad.setCursorLine(1);
        QTRY_VERIFY(*reads > 0);
        pad.setAi(&later);
        go->release(100);
        QTRY_COMPARE(laterAnswered.count(), 1);
        QCOMPARE(answered.count(), 0);
        pad.setAi(nullptr);
    }

    // The cursor comes back to the line meanwhile: it is being typed again,
    // and goes out once it is left.
    void lineTypedAgainWhileTheCertificatesAreRead() {
        const auto readerBack = qScopeGuard([] { Tls::setReader({}); });
        auto go = std::make_shared<QSemaphore>();
        auto reads = std::make_shared<std::atomic<int>>(0);
        Tls::setReader([go, reads] {
            ++*reads;
            go->acquire();
        });
        const auto letGo = qScopeGuard([&] { go->release(100); });
        QTemporaryDir dir;
        AiClient client(QUrl("https://127.0.0.1:1/")); // nobody listens there
        QSignalSpy answered(&client, &AiClient::answered);
        Notepad pad(dir.filePath("settings.json"));
        use(pad, keyring("k"));
        pad.setAi(&client);
        pad.setText(QString(Sentence) + "\n");
        pad.setCursorLine(1);
        QTRY_VERIFY(*reads > 0);
        pad.setCursorLine(0);
        go->release(100);
        QTRY_VERIFY(line(pad, 0).value("aiHint").toBool());
        QCOMPARE(answered.count(), 0);
        pad.setCursorLine(1);
        QTRY_COMPARE(answered.count(), 1);
        pad.setAi(nullptr);
    }

    // Nor is a line sent a second time ("too many requests") once it is gone.
    void lineGoneBeforeTheSecondTry() {
        QTemporaryDir dir;
        FakeServer server(200, says("N2 * N1%"));
        server.setReplies({{429, "{}", 0, {}}, {200, says("N2 * N1%"), 0, {}}});
        AiClient client(server.url());
        QSignalSpy answered(&client, &AiClient::answered);
        Notepad pad(dir.filePath("settings.json"));
        use(pad, keyring("k"));
        pad.setAi(&client);
        pad.setText(QString(Sentence) + "\n");
        pad.setCursorLine(1);
        QTRY_COMPARE(server.requests, 1);
        const QString other = "5 + 3\nTrinkgeld 10 Prozent auf 50 Euro\n";
        pad.edit(other, int(other.size()));
        QTRY_COMPARE(server.requests, 2);
        QCOMPARE(server.body()["messages"].toArray()[1].toObject()["content"].toString(),
                 QString("Trinkgeld N1 Prozent auf N2 Euro"));
        QTRY_COMPARE(answered.count(), 1);
        pad.setAi(nullptr);
    }

    // Closing calc does not wait for the keyring, and its late answer finds
    // nobody.
    void notepadGoesWhileTheKeyringIsAsked() {
        QTemporaryDir dir;
        const KeyringPtr k = keyring("k", true);
        {
            FakeServer server(200, says("N2 * N1%"));
            AiClient client(server.url());
            Notepad pad(dir.filePath("settings.json"));
            use(pad, k);
            pad.setAi(&client);
            pad.setText(QString(Sentence) + "\n");
            pad.setCursorLine(1);
            QTRY_VERIFY(k->lookups > 0);
            pad.setAi(nullptr);
        }
        QCOMPARE(k->answered.load(), 0);
        k->unlock();
        QTRY_COMPARE(k->answered.load(), k->lookups.load());
        QCOMPARE(k->inWindowThread.load(), 0);
    }

    // The real program with its real way to ask, and a keyring that never
    // answers (a session bus that takes the connection and stays silent): the
    // window comes up, and calc ends when told to.
    void calcStartsAndEndsWhileTheKeyringIsSilent() {
        QVERIFY2(QFileInfo::exists(App::path()), qPrintable("build the app first (bin/build): " + App::path()));
        QTemporaryDir dir;
        QVERIFY(writeAll(dir.filePath("state/calc/session.json"),
                         R"({"version": 1, "mode": "standard",
                             "notepad": {"text": "5 + 3\n19 Prozent Mehrwertsteuer auf 240\n"}})"));
        QTcpServer bus;
        QVERIFY(bus.listen(QHostAddress::LocalHost));
        App calc(dir, QString("tcp:host=127.0.0.1,port=%1").arg(bus.serverPort()));
        QVERIFY(calc.process.waitForStarted(60000));
        QVERIFY2(QTest::qWaitFor([&] { calc.says(""); return bus.hasPendingConnections(); }, 60000), calc.out.constData());
        // Read in the event loop, which runs once the window is built.
        QVERIFY(calc.terminate());
        QVERIFY2(QTest::qWaitFor([&] { return calc.says("received SIGTERM"); }, 60000), "calc waits for the keyring");
        QVERIFY2(calc.process.waitForFinished(20000), "calc still runs after the signal");
        QCOMPARE(calc.process.exitStatus(), QProcess::NormalExit);
        QCOMPARE(calc.process.exitCode(), 0);
    }

    // Two windows, one keyring: the key one of them removes is never used
    // again by the other, and one saved there is found.
    void aKeyRemovedInAnotherWindowIsNotUsed() {
        QTemporaryDir dir;
        FakeServer server(200, says("N2 * N1%"));
        AiClient client(server.url()), otherClient(server.url());
        const KeyringPtr k = keyring("k-old");
        Notepad pad(dir.filePath("settings.json")), other(dir.filePath("settings.json"));
        use(pad, k);
        use(other, k);
        pad.setAi(&client);
        other.setAi(&otherClient);
        pad.setText(QString(Sentence) + "\n");
        pad.setCursorLine(1);
        QTRY_COMPARE(state(pad, 0), QString("ok"));
        QCOMPARE(server.requests, 1);

        QVERIFY(other.removeAiKey());
        pad.setText(QString(Sentence) + "\nTrinkgeld 10 Prozent auf 50 Euro\n");
        pad.setCursorLine(2);
        QTRY_COMPARE(note(pad, 1), QString("no AI key"));
        QVERIFY(line(pad, 1).value("message").toString().contains("no OpenRouter key"));
        QCOMPARE(state(pad, 1), QString("error"));
        QVERIFY(!pad.aiHasKey());
        QCOMPARE(server.requests, 1);

        // Saved in the other window: the AI settings opening here find it,
        // and the line that had no key is asked about.
        QVERIFY(other.setAiKey("k-new"));
        pad.lookUpAiKey();
        QTRY_VERIFY(pad.aiHasKey());
        QTRY_COMPARE(server.requests, 2);
        QVERIFY(carries(server, "k-new"));
        QTRY_COMPARE(state(pad, 1), QString("ok"));
        QCOMPARE(k->inWindowThread.load(), 0);
        pad.setAi(nullptr);
        other.setAi(nullptr);
    }

    // A key saved elsewhere (another window, secret-tool) is also found by
    // the next sentence, without opening the settings, and then helps the
    // lines that went without one.
    void aKeySavedElsewhereIsFoundByTheNextSentence() {
        QTemporaryDir dir;
        FakeServer server(200, says("N2 * N1%"));
        AiClient client(server.url());
        const KeyringPtr k = keyring(QString());
        Notepad pad(dir.filePath("settings.json"));
        use(pad, k);
        pad.setAi(&client);
        pad.setText(QString(Sentence) + "\n");
        pad.setCursorLine(1);
        QTRY_COMPARE(note(pad, 0), QString("no AI key"));
        const int asked = k->lookups;
        // Going on typing does not ask the keyring at every key.
        QString text = QString(Sentence) + "\n";
        for (const char c : {'5', '+', '3', '*', '2'}) {
            text += QLatin1Char(c);
            pad.edit(text, int(text.size()));
            QCoreApplication::processEvents();
        }
        QCOMPARE(note(pad, 0), QString("no AI key"));
        QCOMPARE(k->lookups.load(), asked);

        k->store("k-new");
        text += "\nTrinkgeld 10 Prozent auf 50 Euro\n";
        pad.edit(text, int(text.size()));
        QTRY_COMPARE(state(pad, 2), QString("ok"));
        QTRY_COMPARE(state(pad, 0), QString("ok"));
        QCOMPARE(server.requests, 2);
        QVERIFY(carries(server, "k-new"));
        pad.setAi(nullptr);
    }

    // What the user does with the key counts more than a lookup that began
    // before it.
    void anOldAnswerDoesNotBringARemovedKeyBack() {
        QTemporaryDir dir;
        FakeServer server(200, says("N2 * N1%"));
        AiClient client(server.url());
        const KeyringPtr k = keyring("k-old", true);
        Notepad pad(dir.filePath("settings.json"));
        use(pad, k);
        pad.setAi(&client);
        pad.lookUpAiKey();
        QTRY_VERIFY(k->lookups > 0);
        QVERIFY(pad.removeAiKey());
        k->unlock();
        QTRY_COMPARE(k->answered.load(), k->lookups.load());
        QCoreApplication::processEvents();
        QVERIFY(!pad.aiHasKey());
        QVERIFY(!client.hasKey());
        pad.setText(QString(Sentence) + "\n");
        pad.setCursorLine(1);
        QTRY_COMPARE(note(pad, 0), QString("no AI key"));
        QCOMPARE(server.requests, 0);
        pad.setAi(nullptr);
    }

    // "Ask again" with a key another window removed: nothing goes out, the
    // earlier outcome stays and the button goes.
    void askAgainAfterTheKeyIsGone() {
        QTemporaryDir dir;
        FakeServer server(200, says("N1 * 2"));
        AiClient client(server.url());
        const KeyringPtr k = keyring("k");
        Notepad pad(dir.filePath("settings.json"));
        use(pad, k);
        pad.setAi(&client);
        pad.setText(QString(Sentence) + "\n");
        pad.setCursorLine(1);
        QTRY_COMPARE(note(pad, 0), QString("AI reading failed"));
        QVERIFY(line(pad, 0).value("aiAgain").toBool());
        k->store(QString());
        QVERIFY(pad.askAgain(0));
        QTRY_COMPARE(note(pad, 0), QString("AI reading failed"));
        QVERIFY(!line(pad, 0).value("aiAgain").toBool());
        QVERIFY(!pad.askAgain(0));
        QCOMPARE(server.requests, 1);
        pad.setAi(nullptr);
    }

    // The settings open while the keyring is locked and do not say that
    // there is no key.
    void settingsOpenWhileTheKeyringIsLocked() {
        openWindow("standard");
        const auto close = qScopeGuard([this] { closeWindow(); });
        if (QTest::currentTestFailed())
            return;
        const KeyringPtr k = keyring("k", true);
        const auto release = qScopeGuard([k] { k->unlock(); });
        use(*m_notepad, k);
        // Only the open dialog says anything about the key: the window alone
        // asks no keyring, which may want to be unlocked.
        QCoreApplication::processEvents();
        QVERIFY(!m_notepad->aiKeyKnown());
        QCOMPARE(k->lookups.load(), 0);
        QObject *dialog = root()->findChild<QObject *>("aiSettings");
        QVERIFY(dialog);
        QVERIFY(QMetaObject::invokeMethod(dialog, "open"));
        QTRY_VERIFY(find("aiKeyState"));
        QCOMPARE(k->inWindowThread.load(), 0);
        QCOMPARE(textOf("aiKeyState"), QString("OpenRouter key: asking the keyring…"));
        k->unlock();
        QTRY_COMPARE(textOf("aiKeyState"), QString("OpenRouter key: saved in the keyring"));
        QMetaObject::invokeMethod(dialog, "close");
        QTRY_VERIFY(!find("aiKeyState"));
        // Removed in another window: seen when the settings open again.
        k->store(QString());
        QVERIFY(QMetaObject::invokeMethod(dialog, "open"));
        QTRY_VERIFY(find("aiKeyState"));
        QTRY_COMPARE(textOf("aiKeyState"), QString("OpenRouter key: none yet"));
        QMetaObject::invokeMethod(dialog, "close");
        QTRY_VERIFY(!find("aiKeyState"));
        QCOMPARE(k->inWindowThread.load(), 0);
    }

    // ---- services-7: HTTP 403 ----

    void forbiddenSaysWhy() {
        struct Case {
            int status;
            QByteArray body;
            AiClient::Status expected;
            QString detail;
        };
        const QList<Case> cases{
            {403, R"({"error":{"message":"Key limit exceeded (total limit). Manage it on the website","code":403}})",
             AiClient::Limit, "OpenRouter limit reached"},
            {403, R"({"error":{"message":"Your input was flagged","code":403}})", AiClient::Failed,
             "AI error 403: Your input was flagged"},
            {403, "", AiClient::Failed, "AI error 403"},
            {401, R"({"error":{"message":"No auth credentials found","code":401}})", AiClient::BadKey,
             "OpenRouter key not accepted"},
            {402, R"({"error":{"message":"Insufficient credits","code":402}})", AiClient::Limit,
             "OpenRouter limit reached"},
        };
        for (const Case &c : cases) {
            FakeServer server(c.status, c.body);
            AiClient client(server.url());
            client.setKey("k");
            QSignalSpy answered(&client, &AiClient::answered);
            client.ask("N1 Prozent Mehrwertsteuer auf N2");
            QTRY_COMPARE(answered.count(), 1);
            const auto answer = answered.first().at(1).value<AiClient::Answer>();
            QCOMPARE(answer.detail, c.detail);
            QCOMPARE(answer.status, c.expected);
        }
    }

    // ---- services-2 and services-5: the theme ----

    // A colors.toml of before Omarchy's semantic names: only the terminal's
    // colours, no mode. What is light is shown as light and can be read.
    void olderLightThemeIsLight() {
        const QByteArray colors =
            "accent = \"#1e66f5\"\ncursor = \"#dc8a78\"\nforeground = \"#4c4f69\"\nbackground = \"#eff1f5\"\n"
            "selection_background = \"#dcccd8\"\ncolor0 = \"#bcc0cc\"\ncolor1 = \"#d20f39\"\ncolor7 = \"#5c5f77\"\n"
            "color8 = \"#acb0be\"\ncolor15 = \"#6c6f85\"\n";
        QTemporaryDir dir;
        QVERIFY(writeAll(dir.filePath("current/theme/colors.toml"), colors));
        Theme theme(dir.filePath("current"), nullptr, "/nonexistent/hyprctl", "/nonexistent/socket");
        QVERIFY(!theme.dark());
        QCOMPARE(theme.background(), QColor("#eff1f5"));
        QCOMPARE(theme.surface(), QColor("#eff1f5"));
        QCOMPARE(theme.selection(), QColor("#dcccd8"));
        QVERIFY(Theme::contrast(theme.foreground(), theme.surface()) >= 4.5);
        QVERIFY(Theme::contrast(theme.muted(), theme.background()) >= 4.5);
        QVERIFY(Theme::contrast(theme.muted(), theme.surface()) >= 4.5);
        QVERIFY(Theme::contrast(theme.foreground(), theme.selection()) >= 4.5);
        // The short names Omarchy also takes for the same colours.
        QTemporaryDir brief;
        QVERIFY(writeAll(brief.filePath("current/theme/colors.toml"),
                         "bg = \"#eff1f5\"\nlighter_bg = \"#e6e9ef\"\nfg = \"#4c4f69\"\ndark_fg = \"#6c6f85\"\n"));
        Theme named(brief.filePath("current"), nullptr, "/nonexistent/hyprctl", "/nonexistent/socket");
        QVERIFY(!named.dark());
        QCOMPARE(named.background(), QColor("#eff1f5"));
        QCOMPARE(named.surface(), QColor("#e6e9ef"));
        QCOMPARE(named.foreground(), QColor("#4c4f69"));
        // Nothing says what a selection looks like: the background, as Omarchy.
        QCOMPARE(named.selection(), QColor("#eff1f5"));
        QVERIFY(Theme::contrast(named.muted(), named.surface()) >= 4.5);
        // It is the theme's own grey that was made readable, not another.
        QVERIFY2(theme.muted() != QColor("#8a8a8a") && theme.muted() != QColor("#000000"), qPrintable(theme.muted().name()));
    }

    // What says light or dark, in Omarchy's order: mode, theme_type, a file
    // light.mode, the background; without any of them it is dark.
    void lightOrDarkInOmarchysOrder() {
        struct Case {
            const char *colors;
            bool lightFile;
            bool dark;
        };
        const QList<Case> cases{
            {"background = \"#f4f4f4\"\n", false, false},
            {"background = \"#101014\"\n", false, true},
            {"background = \"#101014\"\n", true, false},
            {"background = \"#f4f4f4\"\ntheme_type = \"dark\"\n", true, true},
            {"background = \"#101014\"\ntheme_type = \"light\"\n", false, false},
            {"background = \"#f4f4f4\"\ntheme_type = \"light\"\nmode = \"dark\"\n", true, true},
            {"accent = \"#ff0000\"\n", false, true},
            {"", false, true},
        };
        for (const Case &c : cases) {
            QTemporaryDir dir;
            QVERIFY(writeAll(dir.filePath("current/theme/colors.toml"), c.colors));
            if (c.lightFile)
                QVERIFY(writeAll(dir.filePath("current/theme/light.mode"), QByteArray()));
            Theme theme(dir.filePath("current"), nullptr, "/nonexistent/hyprctl", "/nonexistent/socket");
            QVERIFY2(theme.dark() == c.dark, c.colors);
        }
    }

    // Omarchy's shell keeps its clipboard history beside current/. Another
    // theme whose folder is not there yet watches that folder rightly; once
    // it has seen the change, this one would have seen it as well.
    void aCopyDoesNotReadTheThemeAgain() {
        QTemporaryDir dir, tools;
        const QString omarchy = dir.filePath("omarchy");
        QVERIFY(writeAll(omarchy + "/current/theme/colors.toml", "mode = \"dark\"\naccent = \"#7aa2f7\"\n"));
        const auto hyprctl = [&tools](const QString &name) {
            const QString path = tools.filePath(name);
            if (!writeAll(path, "#!/bin/sh\necho asked >> \"$0.log\"\necho '{\"int\": 0}'\n"))
                return QString();
            QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
            return path;
        };
        const auto asked = [&tools](const QString &name) {
            QFile log(tools.filePath(name + ".log"));
            return log.open(QIODevice::ReadOnly) ? int(log.readAll().count('\n')) : 0;
        };
        Theme theme(omarchy + "/current", nullptr, hyprctl("theme"), "/nonexistent/socket");
        Theme waiting(omarchy + "/later", nullptr, hyprctl("waiting"), "/nonexistent/socket");
        QTRY_COMPARE(asked("theme"), 1);
        QTRY_COMPARE(asked("waiting"), 1);
        for (int i = 0; i < 4; ++i) {
            const int before = asked("waiting");
            QVERIFY(writeAll(omarchy + "/clipboard-history.json.new", QByteArray::number(i)));
            QFile::remove(omarchy + "/clipboard-history.json");
            QVERIFY(QFile::rename(omarchy + "/clipboard-history.json.new", omarchy + "/clipboard-history.json"));
            QTRY_VERIFY(asked("waiting") > before);
        }
        QCOMPARE(asked("theme"), 1);

        // A theme switch still arrives: the folder theme/ is replaced ...
        QVERIFY(QDir(omarchy + "/current/theme").removeRecursively());
        QVERIFY(writeAll(omarchy + "/current/next/colors.toml", "mode = \"light\"\naccent = \"#3366cc\"\n"));
        QVERIFY(QDir().rename(omarchy + "/current/next", omarchy + "/current/theme"));
        QTRY_COMPARE(theme.accent(), QColor("#3366cc"));
        // ... or all of current/, ...
        QVERIFY(QDir().rename(omarchy + "/current", omarchy + "/before"));
        QTRY_COMPARE(theme.accent(), QColor("#ffd60a"));
        QVERIFY(writeAll(omarchy + "/current/theme/colors.toml", "mode = \"dark\"\naccent = \"#aa0000\"\n"));
        QTRY_COMPARE(theme.accent(), QColor("#aa0000"));
        // ... also in one step, or as a link that leads elsewhere, ...
        QVERIFY(writeAll(omarchy + "/other/theme/colors.toml", "mode = \"dark\"\naccent = \"#bb0000\"\n"));
        QVERIFY(QDir().rename(omarchy + "/current", omarchy + "/old") && QDir().rename(omarchy + "/other", omarchy + "/current"));
        QTRY_COMPARE(theme.accent(), QColor("#bb0000"));
        QVERIFY(QDir().rename(omarchy + "/current", omarchy + "/third") && QFile::link(omarchy + "/third", omarchy + "/current"));
        QVERIFY(QFile::remove(omarchy + "/current") && QFile::link(omarchy + "/old", omarchy + "/current"));
        QTRY_COMPARE(theme.accent(), QColor("#aa0000"));
        QVERIFY(QFile::remove(omarchy + "/current") && QFile::link(omarchy + "/third", omarchy + "/current"));
        QTRY_COMPARE(theme.accent(), QColor("#bb0000"));
        // ... and a theme that is there only now.
        QVERIFY(writeAll(omarchy + "/later/theme/colors.toml", "mode = \"dark\"\naccent = \"#00aa00\"\n"));
        QTRY_COMPARE(waiting.accent(), QColor("#00aa00"));
    }

    // ---- services-9 and services-10: the session ----

    // A change that could not be saved and was taken back: the file holds
    // what the window shows, so nothing is unsaved.
    void takingAChangeBackClearsNotSaved() {
        if (::geteuid() == 0)
            QSKIP("the superuser may write anywhere");
        QTemporaryDir dir, rates;
        const QString folder = dir.filePath("state");
        CalcEngine calc;
        ProgrammerEngine programmer;
        Converter converter(rates.path(), QUrl::fromLocalFile(rates.filePath("none.json")),
                            QUrl::fromLocalFile(rates.filePath("none-market.json")), QString());
        Notepad pad(dir.filePath("config/settings.json"));
        Session session(&calc, &programmer, &converter, folder);
        session.attachNotepad(&pad);
        pad.setText("5 + 3");
        QVERIFY(session.flush());
        QSignalSpy changed(&session, &Session::saveFailedChanged);
        const auto writable = qScopeGuard([&] {
            QFile::setPermissions(folder, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        });
        QFile::setPermissions(folder, QFileDevice::ReadOwner | QFileDevice::ExeOwner);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("cannot save .*session.json"));
        pad.setText("5 + 31");
        QVERIFY(!session.flush());
        QVERIFY(session.saveFailed());
        pad.setText("5 + 3");
        QVERIFY(session.flush());
        QVERIFY(!session.saveFailed());
        QCOMPARE(changed.count(), 2);
        // The next failure is known again.
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("cannot save .*session.json"));
        pad.setText("5 + 32");
        QVERIFY(!session.flush());
        QVERIFY(session.saveFailed());
    }

    // Nobody can answer a question at logout: a signal ends calc also when
    // its session cannot be saved.
    void aSignalEndsCalcThatCannotSave() {
        if (::geteuid() == 0)
            QSKIP("the superuser may read anything");
        QVERIFY2(QFileInfo::exists(App::path()), qPrintable("build the app first (bin/build): " + App::path()));
        QTemporaryDir dir;
        const QString saved = dir.filePath("state/calc/session.json");
        QVERIFY(writeAll(saved, R"({"version": 1, "mode": "standard"})"));
        QVERIFY(QFile::setPermissions(saved, QFileDevice::Permissions()));
        App calc(dir);
        QVERIFY(calc.process.waitForStarted(60000));
        // The signals are watched before the session is read; one that
        // comes while calc still loads waits until its window is there.
        QVERIFY2(QTest::qWaitFor([&] { return calc.says("cannot read"); }, 60000), calc.out.constData());
        QVERIFY(calc.terminate());
        QVERIFY2(QTest::qWaitFor([&] { return calc.says("received SIGTERM"); }, 60000), calc.out.constData());
        QVERIFY2(calc.process.waitForFinished(20000), "calc still runs after the signal");
        QCOMPARE(calc.process.exitStatus(), QProcess::NormalExit);
        QCOMPARE(calc.process.exitCode(), 0);
        QVERIFY(!QFileInfo::exists(saved + ".lock"));
    }

    // ---- modes-2: Finance ----

    void unclearAmountWithAnySpaceIsRefused() {
        const auto loan = [](const QString &amount) {
            return Finance::evaluate(Finance::Loan,
                                     {{"loan.amount", amount}, {"loan.rate", "3,5"}, {"loan.years", "20"}});
        };
        for (const char *typed : {"200.000 €", "200.000\u00a0€", "€\u00a0200.000", "200.000\u202f€", "200.000\u2009€",
                                  "200.000 €€", "\u00a0200.000\u00a0", "€ +200.000", "+€\u00a0200,000"}) {
            const Finance::Outcome outcome = loan(QString::fromUtf8(typed));
            QVERIFY2(!outcome.ok, typed);
            QCOMPARE(outcome.mainValue, QString("—"));
            QVERIFY2(outcome.reason.contains("is unclear: type 200000 or 200"), qPrintable(outcome.reason));
        }
        // The sign behind the currency is kept in what is suggested.
        for (const char *typed : {"€-200.000", "€ \u2212200.000", "-€200.000"}) {
            const Finance::Outcome outcome = loan(QString::fromUtf8(typed));
            QVERIFY2(outcome.reason.contains("is unclear: type -200000 or -200"), qPrintable(outcome.reason));
        }
        // Clear amounts with the same spaces are read as before.
        for (const char *typed : {"200000\u00a0€", "200\u00a0000\u00a0€", "200.000,00\u00a0€", "€\u202f200,000.00", "200\u202f000"}) {
            const Finance::Outcome outcome = loan(QString::fromUtf8(typed));
            QVERIFY2(outcome.ok, qPrintable(QString::fromUtf8(typed) + ": " + outcome.reason));
            QCOMPARE(outcome.mainValue, QString("1,159.92"));
        }
    }

    // ---- modes-7: the converter ----

    // A currency without decimals: a separator before three digits can only
    // group thousands.
    void pasteIntoACurrencyWithoutDecimals() {
        QTemporaryDir dir;
        const QString now = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
        QVERIFY(writeAll(dir.filePath("rates.json"),
                         QJsonDocument(QJsonObject{{"amount", 1.0}, {"base", "EUR"}, {"date", "2026-11-11"},
                                                   {"rates", QJsonObject{{"JPY", 160.0}, {"USD", 1.08}}},
                                                   {"fetched", now}}).toJson()));
        QVERIFY(writeAll(dir.filePath("rates-market.json"),
                         QJsonDocument(QJsonObject{{"date", "2026-11-12"}, {"eur", QJsonObject{{"kwd", 0.34}}},
                                                   {"fetched", now}}).toJson()));
        Converter c(dir.path(), QUrl::fromLocalFile(dir.filePath("none.json")),
                    QUrl::fromLocalFile(dir.filePath("none-market.json")), QString());
        c.setCategory(Converter::Currency);
        const auto choose = [&c](const QString &code) {
            const QVariantList units = c.units(Converter::Currency);
            for (int i = 0; i < units.size(); ++i)
                if (units.at(i).toMap().value("abbreviation").toString() == code) {
                    c.setFromUnit(i);
                    return true;
                }
            return false;
        };
        QVERIFY(choose("JPY"));
        const QList<QPair<QString, QString>> yen{{"¥1,500", "1,500"}, {"12,800", "12,800"}, {"15.000", "15,000"},
                                                 {"1,012,800", "1,012,800"}, {"1500", "1,500"}, {"1500.00", "1,500"},
                                                 {"1.234,500", "1,234"}, {"0,500", "0"}};
        for (const auto &[text, shown] : yen) {
            QVERIFY2(c.paste(text), qPrintable(text));
            QCOMPARE(c.fromValue(), shown);
        }
        // Everywhere else a lone separator is the decimal sign.
        QVERIFY(choose("USD"));
        QVERIFY(c.paste("1,500"));
        QCOMPARE(c.fromValue(), QString("1.50"));
        QVERIFY(choose("KWD"));
        QVERIFY(c.paste("1,500"));
        QCOMPARE(c.fromValue(), QString("1.500"));
        c.setCategory(Converter::Length);
        QVERIFY(c.paste("1,500"));
        QCOMPARE(c.fromValue(), QString("1.500"));
    }
};

CALC_TEST(ServicesFixTests)
#include "test_fix_services.moc"
