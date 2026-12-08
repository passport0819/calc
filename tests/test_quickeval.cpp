// 0.13.0 (E17, G234): calculating without a window for the desktop search.
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QtTest>

#include "qalc.h"
#include "quickeval.h"
#include "testregistry.h"

namespace {

QStringList filesIn(const QString &dir) {
    QStringList found;
    QDir root(dir);
    if (!root.exists())
        return found;
    const QFileInfoList all = root.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden);
    for (const QFileInfo &info : all) {
        found << info.fileName();
        if (info.isDir())
            for (const QString &inner : filesIn(info.filePath()))
                found << info.fileName() + "/" + inner;
    }
    return found;
}

void writeScript(const QString &path, const QString &body) {
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(("#!/bin/sh\n" + body).toUtf8());
    file.close();
    QVERIFY(file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
}

} // namespace

class QuickEvalTests : public QObject {
    Q_OBJECT

    // The calc of the build and an environment whose state and settings
    // are in dir: whatever the program writes there, the test sees.
    static QString app() { return QCoreApplication::applicationDirPath() + "/../calc"; }
    static QProcessEnvironment environment(const QTemporaryDir &dir) {
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert("XDG_STATE_HOME", dir.filePath("state"));
        env.insert("XDG_CONFIG_HOME", dir.filePath("config"));
        env.insert("QT_QPA_PLATFORM", "offscreen");
        env.insert("QT_QPA_PLATFORMTHEME", "");
        env.remove("HYPRLAND_INSTANCE_SIGNATURE");
        return env;
    }
    static constexpr int RunMs = 60000;

private slots:
    void calculatesLikeASheet() {
        QTemporaryDir state;
        QVERIFY(state.isValid());
        QuickEval::Result r = QuickEval::evaluate("2 + 3", state.path());
        QVERIFY2(r.ok, qPrintable(r.text));
        QCOMPARE(r.text, QString("5"));
        r = QuickEval::evaluate("width = 4 m\nwidth * 3", state.path());
        QVERIFY2(r.ok, qPrintable(r.text));
        QCOMPARE(r.text, QString("12 m"));
        r = QuickEval::evaluate("2 +", state.path());
        QVERIFY(!r.ok);
        QVERIFY(!r.text.isEmpty());
        r = QuickEval::evaluate("   \n", state.path());
        QVERIFY(!r.ok);
        // Internal review I-06: trailing lines of spaces are no calculation.
        r = QuickEval::evaluate("5+5\n\n   \n", state.path());
        QVERIFY2(r.ok, qPrintable(r.text));
        QCOMPARE(r.text, QString("10"));
        // G236: a line with two readings, which the notepad would ask about,
        // says so instead of "cannot calculate this".
        for (const char *twoWays : {"1,000 + 1", "2026-12-24 - 10 days"}) {
            r = QuickEval::evaluate(QString::fromUtf8(twoWays), state.path());
            QVERIFY(!r.ok);
            QVERIFY2(r.text.contains("two ways"), qPrintable(r.text));
        }
        // Nothing was written into calc's state folder.
        QCOMPARE(filesIn(state.path()), QStringList());
    }

    void evalPrintsAndTouchesNoState() {
        QVERIFY2(QFileInfo::exists(app()), "build the app first (bin/build)");
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QProcess process;
        process.setProcessEnvironment(environment(dir));
        process.start(app(), {"--eval", "6 * 7"});
        QVERIFY(process.waitForFinished(RunMs));
        QCOMPARE(process.exitStatus(), QProcess::NormalExit);
        QCOMPARE(process.exitCode(), 0);
        QCOMPARE(QString::fromUtf8(process.readAllStandardOutput()).trimmed(), QString("42"));
        // No session, no settings, no lock: nothing in state or config.
        QCOMPARE(filesIn(dir.filePath("state")), QStringList());
        QCOMPARE(filesIn(dir.filePath("config")), QStringList());

        process.start(app(), {"--eval", "2 +"});
        QVERIFY(process.waitForFinished(RunMs));
        QCOMPARE(process.exitCode(), 1);
        QVERIFY(process.readAllStandardOutput().isEmpty());
        QVERIFY(QString::fromUtf8(process.readAllStandardError()).startsWith("calc: "));
    }

    void quickAsksShowsAndCopies() {
        QVERIFY2(QFileInfo::exists(app()), "build the app first (bin/build)");
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        // Stand-ins for "omarchy menu input/select" and wl-copy: the input
        // is "6 * 7", the choice is "Copy result"; what each was asked is
        // logged.
        const QString log = dir.filePath("menu.log");
        const QString copied = dir.filePath("copied.txt");
        writeScript(dir.filePath("menu"), QString("printf '%s\\n' \"$*\" >> '%1'\n"
                                                  "case \"$2\" in input) echo '6 * 7';; select) echo 'Copy result';; esac\n")
                                              .arg(log));
        writeScript(dir.filePath("copy"), QString("cat > '%1'\n").arg(copied));
        QProcessEnvironment env = environment(dir);
        env.insert("CALC_QUICK_MENU", dir.filePath("menu"));
        env.insert("CALC_QUICK_COPY", dir.filePath("copy"));
        QProcess process;
        process.setProcessEnvironment(env);
        process.start(app(), {"--quick"});
        QVERIFY(process.waitForFinished(RunMs));
        QCOMPARE(process.exitCode(), 0);
        QFile out(copied);
        QVERIFY(out.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(out.readAll()), QString("42"));
        QFile asked(log);
        QVERIFY(asked.open(QIODevice::ReadOnly));
        const QStringList calls = QString::fromUtf8(asked.readAll()).split('\n', Qt::SkipEmptyParts);
        QCOMPARE(calls.size(), 2);
        QCOMPARE(calls.at(0), QString("menu input Calculate"));
        QVERIFY2(calls.at(1).startsWith("menu select Result 6 * 7 = 42 Copy result"), qPrintable(calls.at(1)));
        QCOMPARE(filesIn(dir.filePath("state")), QStringList());

        // An empty field ends at once, nothing copied.
        QFile::remove(copied);
        writeScript(dir.filePath("menu"), "echo ''\n");
        process.start(app(), {"--quick"});
        QVERIFY(process.waitForFinished(RunMs));
        QCOMPARE(process.exitCode(), 0);
        QVERIFY(!QFileInfo::exists(copied));

        // Review calc-2026-12-02-wip F-013: a menu that cannot start is an
        // error with a reason, not a quiet success.
        env.insert("CALC_QUICK_MENU", dir.filePath("no-such-menu"));
        process.setProcessEnvironment(env);
        process.start(app(), {"--quick"});
        QVERIFY(process.waitForFinished(RunMs));
        QCOMPARE(process.exitCode(), 1);
        QVERIFY2(QString::fromUtf8(process.readAllStandardError()).contains("calc: cannot show the Omarchy menu"),
                 "no reason on stderr");
    }

    // F-005: a calculation without a window leaves libqalculate's time
    // limit as it found it.
    void timeLimitIsPutBack() {
        QTemporaryDir state;
        QVERIFY(state.isValid());
        // A limit that is neither the default nor QuickEval's own, so
        // "put back" cannot be confused with "reset to the default".
        const auto reset = qScopeGuard([] { Qalc::setTimeLimit(Qalc::TimeoutMs); });
        constexpr int before = 1234;
        static_assert(before != Qalc::TimeoutMs);
        Qalc::setTimeLimit(before);
        QuickEval::evaluate("2 + 3", state.path());
        QCOMPARE(Qalc::currentTimeLimit(), before);
    }
};

CALC_TEST(QuickEvalTests)
#include "test_quickeval.moc"
