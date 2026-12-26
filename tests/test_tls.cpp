#include <QtTest>

#include <QSemaphore>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QThread>

#include <atomic>
#include <memory>

#include "aihelper.h"
#include "ratetable.h"
#include "testregistry.h"
#include "tls.h"

// 0.17.0: the certificates are read in another thread before the first https
// request, and everybody who waits for that is told, not only the last.
class TlsTests : public QObject {
    Q_OBJECT

    // What the reading of the certificates waits for. Shared with the
    // reader, which may outlive a test that fails, and always let go.
    struct Gate {
        std::shared_ptr<QSemaphore> semaphore = std::make_shared<QSemaphore>();
        void open() { semaphore->release(100); }
        ~Gate() { open(); }
    };

private slots:
    void cleanup() { Tls::setReader({}); }

    void onlyHttpsHasToWait() {
        Tls::setReader([] {});
        QVERIFY(Tls::ready(QUrl("file:///tmp/rates.json")));
        QVERIFY(Tls::ready(QUrl("http://127.0.0.1:1/")));
        QVERIFY(!Tls::ready(QUrl("https://127.0.0.1:1/")));
    }

    void everyoneWaitingIsTold() {
        Gate go;
        struct Seen {
            std::atomic<QThread *> reader{nullptr};
            std::atomic<int> reads{0};
        };
        auto seen = std::make_shared<Seen>();
        Tls::setReader([seen, gate = go.semaphore] {
            seen->reader = QThread::currentThread();
            ++seen->reads;
            gate->acquire();
        });
        QStringList told;
        QObject context;
        auto *gone = new QObject;
        Tls::whenReady(&context, [&] { told << "first"; });
        Tls::whenReady(gone, [&] { told << "gone"; });
        Tls::whenReady(&context, [&] { told << "second"; });
        delete gone;
        QCoreApplication::processEvents();
        QVERIFY(told.isEmpty());
        go.open();
        QTRY_COMPARE(told, QStringList({"first", "second"}));
        QVERIFY(Tls::ready(QUrl("https://127.0.0.1:1/")));
        // Asked again: from the event loop, without reading again.
        Tls::whenReady(&context, [&] { told << "third"; });
        QCOMPARE(told.size(), 2);
        QTRY_COMPARE(told.size(), 3);
        QCOMPARE(seen->reads.load(), 1);
        QVERIFY(seen->reader && seen->reader != QThread::currentThread());
    }

    // A reading that ends after another reader was set (a test that failed
    // left it waiting) says nothing about the new one.
    void anEarlierReadingDoesNotCount() {
        Gate first, second;
        auto ended = std::make_shared<std::atomic<bool>>(false);
        QStringList told;
        QObject context;
        Tls::setReader([ended, gate = first.semaphore] {
            gate->acquire();
            *ended = true;
        });
        Tls::whenReady(&context, [&] { told << "first"; });
        Tls::setReader([gate = second.semaphore] { gate->acquire(); });
        Tls::whenReady(&context, [&] { told << "second"; });
        first.open();
        QTRY_VERIFY(*ended);
        QTest::qWait(20);
        QVERIFY(!Tls::ready(QUrl("https://127.0.0.1:1/")));
        QVERIFY(told.isEmpty());
        second.open();
        QTRY_COMPARE(told, QStringList({"second"}));
    }

    // Both sources of the rates are asked, and it counts as loading while
    // they wait. (Nobody listens at these addresses.)
    void bothRateSourcesAreAsked() {
        QTemporaryDir dir;
        Gate go;
        Tls::setReader([gate = go.semaphore] { gate->acquire(); });
        RateTable table(dir.path(), QUrl("https://127.0.0.1:1/ecb"), QUrl("https://127.0.0.1:1/market"), {});
        QVERIFY(table.loading());
        QCOMPARE(table.findChildren<QNetworkReply *>().size(), 0);
        QSignalSpy changed(&table, &RateTable::statusChanged);
        go.open();
        QTRY_VERIFY(!table.loading());
        // Two requests went out, two failed.
        QVERIFY2(changed.count() >= 4, qPrintable(QString::number(changed.count())));
    }

    // A question to the AI that is taken back while it waits is never sent.
    void aQuestionTakenBackIsNotSent() {
        Gate go;
        Tls::setReader([gate = go.semaphore] { gate->acquire(); });
        // Counts who comes, and hangs up at once.
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        int connections = 0;
        connect(&server, &QTcpServer::newConnection, &server, [&] {
            while (QTcpSocket *socket = server.nextPendingConnection()) {
                ++connections;
                delete socket;
            }
        });
        AiClient client(QUrl(QString("https://127.0.0.1:%1/").arg(server.serverPort())));
        client.setKey("test");
        QSignalSpy answered(&client, &AiClient::answered);
        client.ask("N1 apples");
        client.cancel();
        client.ask("N1 pears");
        go.open();
        QTRY_COMPARE(answered.count(), 1);
        QCOMPARE(answered.at(0).at(0).toString(), QString("N1 pears"));
        QTest::qWait(50);
        QCOMPARE(answered.count(), 1);
        QCOMPARE(connections, 1);
    }
};

CALC_TEST(TlsTests)
#include "test_tls.moc"
