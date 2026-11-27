#include <QGuiApplication>
#include <QtTest>

#include "qalc.h"
#include "ratetable.h"
#include "testregistry.h"

// Runs every registered test class and fails if any of them fails. Arguments
// are passed to each class, so `bin/test -o -,txt` style options work; a
// function name only makes sense together with CALC_ONLY=<ClassName>.
int main(int argc, char *argv[]) {
    QGuiApplication app(argc, argv);
    // libqalculate's rate files go to a directory of the test run, never
    // to the real ~/.local/state/calc.
    QTemporaryDir rates;
    Qalc::setRatesDir(rates.filePath("qalculate"));
    // The rates in the tests carry fixed dates (Nov 11 to 14, 2026); the day
    // they are judged from is fixed with them, so none of them is ever
    // called outdated only because the calendar moved on.
    RateTable::setToday(QDate(2026, 11, 13));
    const QByteArray only = qgetenv("CALC_ONLY");
    int failed = 0;
    for (const TestFactory &factory : testRegistry()) {
        QObject *test = factory();
        if (only.isEmpty() || only == test->metaObject()->className())
            failed += QTest::qExec(test, argc, argv) != 0 ? 1 : 0;
        delete test;
    }
    if (failed)
        qWarning("%d test class(es) failed", failed);
    return failed ? 1 : 0;
}
