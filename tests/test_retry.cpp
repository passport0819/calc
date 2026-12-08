#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include "notepad.h"
#include "qalc.h"
#include "testregistry.h"

// A line that ran out of its time ("Too complex" by the clock, on a busy
// machine) is calculated once more a moment after the last change, instead
// of staying "Too complex" until it is typed in again. A line too large to
// print, decided by its size alone, is not tried again.
class RetryTests : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;

    static QVariantMap at(const Notepad &pad, int i) { return pad.lines().at(i).toMap(); }
    static QString shown(const Notepad &pad, int i) {
        const QVariantMap map = at(pad, i);
        return map.value("state").toString() == QLatin1String("ok") ? map.value("result").toString()
                                                                      : QStringLiteral("<%1>").arg(map.value("message").toString());
    }

private slots:
    void initTestCase() {
        QVERIFY(m_dir.isValid());
        Qalc::instance().loadRates(m_dir.filePath("qalculate"), {});
        Notepad::setRetryDelay(20);
    }
    // Also after a test that failed half way: the next one starts with the
    // time limit and retry delay of the class.
    void cleanup() {
        Qalc::setTimeLimit(Qalc::TimeoutMs);
        Notepad::setRetryDelay(20);
    }
    void cleanupTestCase() { Notepad::setRetryDelay(-1); }

    void outOfTimeIsCalculatedAgain() {
        Notepad pad(m_dir.filePath("none.json"));
        Qalc::setTimeLimit(0); // no time at all: every line runs out of it
        pad.setText("2 + 3\nPreis = 4\nPreis × 2");
        QCOMPARE(shown(pad, 0), QString("<Too complex>"));
        QCOMPARE(shown(pad, 2), QString("<“Preis” has no result>"));
        QVERIFY(pad.retryPending());
        Qalc::setTimeLimit(Qalc::TimeoutMs);
        QTRY_COMPARE(shown(pad, 0), QString("5"));
        // The lines below that use a line tried again follow it.
        QCOMPARE(shown(pad, 2), QString("8"));
        QVERIFY(!pad.retryPending());
    }

    // F-001 (review of 0.10.2): saving all sheets calculates the other
    // sheets apart from the one shown. A name on another sheet in the same
    // line used to make the shown sheet calculate again behind the page's
    // back (a line out of its time came out "ok" with no signal).
    void exportLeavesTheShownSheetAlone() {
        Notepad::setRetryDelay(1000000); // the retry waits; this test does not (cleanup() puts 20 back)
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText("Menge = 2\nMenge × 3");
        pad.addSheet();
        Qalc::setTimeLimit(0);
        pad.setText("Preis = 4\nPreis × 2");
        QCOMPARE(shown(pad, 1), QString("<“Preis” has no result>"));
        QVERIFY(pad.retryPending());
        const QVariantList before = pad.lines();
        Qalc::setTimeLimit(Qalc::TimeoutMs);
        QSignalSpy changed(&pad, &Notepad::linesChanged);
        const QString all = pad.exportAllText();
        QVERIFY2(all.contains("| `Menge × 3` | 6 |"), qPrintable(all));
        QCOMPARE(changed.count(), 0);
        QCOMPARE(pad.lines(), before);
        QVERIFY(pad.retryPending());
    }

    void onlyOnce() {
        Notepad pad(m_dir.filePath("none.json"));
        Qalc::setTimeLimit(0);
        QSignalSpy changed(&pad, &Notepad::linesChanged);
        pad.setText("7 + 1");
        QCOMPARE(changed.count(), 1);
        QVERIFY(pad.retryPending());
        QTRY_VERIFY(!pad.retryPending());
        // Tried once, out of time again: it stays and is not tried again.
        QCOMPARE(changed.count(), 2);
        QCOMPARE(shown(pad, 0), QString("<Too complex>"));
        // Typed in again, it gets its one more try again.
        pad.setText("7 + 2");
        QVERIFY(pad.retryPending());
    }

    // Two lines with the same text (and so the same key) are both tried
    // again, not only the first.
    void sameLinesAreBothTriedAgain() {
        Notepad pad(m_dir.filePath("none.json"));
        Qalc::setTimeLimit(0);
        pad.setText("1\n7 + 1\n\n7 + 1");
        QCOMPARE(shown(pad, 1), QString("<Too complex>"));
        QCOMPARE(shown(pad, 3), QString("<Too complex>"));
        Qalc::setTimeLimit(Qalc::TimeoutMs);
        QTRY_VERIFY(!pad.retryPending());
        QCOMPARE(shown(pad, 1), QString("8"));
        QCOMPARE(shown(pad, 3), QString("8"));
    }

    // A line tried in vain on one sheet still gets its try on another.
    void eachSheetGetsItsTry() {
        Notepad pad(m_dir.filePath("none.json"));
        Qalc::setTimeLimit(0);
        pad.setText("7 + 1");
        QTRY_VERIFY(!pad.retryPending());
        QCOMPARE(shown(pad, 0), QString("<Too complex>"));
        QVERIFY(pad.addSheet() >= 0);
        pad.setText("7 + 1");
        QVERIFY(pad.retryPending());
    }

    void tooLargeIsNotTriedAgain() {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText("10^(10^6)");
        QCOMPARE(shown(pad, 0), QString("<Too complex>"));
        QVERIFY(!pad.retryPending());
    }
};

CALC_TEST(RetryTests)
#include "test_retry.moc"
