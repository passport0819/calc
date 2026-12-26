#include <QFileInfo>
#include <QGuiApplication>
#include <QtTest>

#include <vector>

#include "qalc.h"
#include "ratetable.h"
#include "testregistry.h"

// "-o results.xml,junitxml" for the class Foo becomes
// "-o results.Foo.xml,junitxml": QtTest opens the log file anew for every
// qExec and truncates it, so with one shared file each class would overwrite
// the report of the one before. "-" (standard output) is left alone.
static QByteArray logFileFor(const QByteArray &option, const QByteArray &className) {
    const int comma = option.lastIndexOf(',');
    const QByteArray file = comma < 0 ? option : option.left(comma);
    const QByteArray format = comma < 0 ? QByteArray() : option.mid(comma);
    if (file.isEmpty() || file == "-")
        return option;
    const QFileInfo info(QString::fromLocal8Bit(file));
    const QString suffix = info.completeSuffix();
    QString name = info.baseName() + '.' + QString::fromLatin1(className);
    if (!suffix.isEmpty())
        name += '.' + suffix;
    const QString path = info.path() == "." && !file.startsWith("./") ? name : info.path() + '/' + name;
    return path.toLocal8Bit() + format;
}

// Runs every registered test class and fails if any of them fails. Arguments
// are passed to each class; a function name only makes sense together with
// CALC_ONLY=<ClassName>. A log file given with -o gets one file per class
// (see logFileFor) unless CALC_ONLY picks a single class.
int main(int argc, char *argv[]) {
    QGuiApplication app(argc, argv);
    // libqalculate's rate files go to a directory of the test run, never
    // to the real ~/.local/state/calc.
    QTemporaryDir rates;
    Qalc::setRatesDir(rates.filePath("qalculate"));
    // The rates in the tests carry fixed dates (Nov 11 to 14, 2026); the day
    // they are judged from is fixed with them, so none of them is ever
    // called outdated only because the calendar moved on. Set before every
    // class: they run in one process, and one that leaves another day behind
    // would fail those after it.
    const QDate today(2026, 11, 13);
    const QByteArray only = qgetenv("CALC_ONLY");
    int failed = 0;
    int ran = 0;
    QStringList available;
    for (const TestFactory &factory : testRegistry()) {
        QObject *test = factory();
        const QByteArray className = test->metaObject()->className();
        available << QString::fromLatin1(className);
        if (only.isEmpty() || only == className) {
            QList<QByteArray> args;
            for (int i = 0; i < argc; ++i)
                args << QByteArray(argv[i]);
            if (only.isEmpty())
                for (int i = 1; i + 1 < args.size(); ++i)
                    if (args[i] == "-o")
                        args[i + 1] = logFileFor(args[i + 1], className);
            std::vector<char *> pointers;
            for (QByteArray &arg : args)
                pointers.push_back(arg.data());
            RateTable::setToday(today);
            failed += QTest::qExec(test, int(pointers.size()), pointers.data()) != 0 ? 1 : 0;
            ++ran;
        }
        delete test;
    }
    if (!only.isEmpty() && ran == 0) {
        // A typo or a renamed class must not look like a green run.
        available.sort();
        qWarning("CALC_ONLY=%s matches no test class; available: %s", only.constData(),
                 qPrintable(available.join(", ")));
        return 1;
    }
    if (failed)
        qWarning("%d test class(es) failed", failed);
    return failed ? 1 : 0;
}
