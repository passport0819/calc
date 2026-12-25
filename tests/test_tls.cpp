#include <QtTest>

#include <QSemaphore>
#include <QTemporaryDir>
#include <QThread>

#include "aihelper.h"
#include "ratetable.h"
#include "testregistry.h"
#include "tls.h"

// 0.17.0: the certificates are read in another thread before the first https
// request, and everybody who waits for that is told, not only the last.
class TlsTests : public QObject {
    Q_OBJECT

private slots:
    void cleanup() { Tls::setReader({}); }

    void onlyHttpsHasToWait() {
        Tls::setReader([] {});
        QVERIFY(Tls::ready(QUrl("file:///tmp/rates.json")));
        QVERIFY(Tls::ready(QUrl("http://127.0.0.1:1/")));
        QVERIFY(!Tls::ready(QUrl("https://127.0.0.1:1/")));
    }

    void everyoneWaitingIsTold() {
        QSemaphore go;
        QThread *reader = nullptr;
        int reads = 0;
        Tls::setReader([&] {
            reader = QThread::currentThread();
            ++reads;
            go.acquire();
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
        go.release();
        QTRY_COMPARE(told, QStringList({"first", "second"}));
        QVERIFY(Tls::ready(QUrl("https://127.0.0.1:1/")));
        // Asked again: from the event loop, without reading again.
        Tls::whenReady(&context, [&] { told << "third"; });
        QCOMPARE(told.size(), 2);
        QTRY_COMPARE(told.size(), 3);
        QCOMPARE(reads, 1);
        QVERIFY(reader && reader != QThread::currentThread());
    }

    // Both sources of the rates are asked, and it counts as loading while
    // they wait. (Nobody listens at these addresses.)
    void bothRateSourcesAreAsked() {
        QTemporaryDir dir;
        QSemaphore go;
        Tls::setReader([&] { go.acquire(); });
        RateTable table(dir.path(), QUrl("https://127.0.0.1:1/ecb"), QUrl("https://127.0.0.1:1/market"), {});
        QVERIFY(table.loading());
        QCOMPARE(table.findChildren<QNetworkReply *>().size(), 0);
        QSignalSpy changed(&table, &RateTable::statusChanged);
        go.release();
        QTRY_VERIFY(!table.loading());
        // Two requests went out, two failed.
        QVERIFY2(changed.count() >= 4, qPrintable(QString::number(changed.count())));
    }

    // A question to the AI that is taken back while it waits is never sent.
    void aQuestionTakenBackIsNotSent() {
        QSemaphore go;
        Tls::setReader([&] { go.acquire(); });
        AiClient client(QUrl("https://127.0.0.1:1/"));
        client.setKey("test");
        QSignalSpy answered(&client, &AiClient::answered);
        client.ask("N1 apples");
        client.cancel();
        client.ask("N1 pears");
        go.release();
        QTRY_COMPARE(answered.count(), 1);
        QCOMPARE(answered.at(0).at(0).toString(), QString("N1 pears"));
        QTest::qWait(50);
        QCOMPARE(answered.count(), 1);
    }
};

CALC_TEST(TlsTests)
#include "test_tls.moc"
