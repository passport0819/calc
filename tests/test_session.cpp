#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QElapsedTimer>
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUrl>
#include <QtTest>

#include <clocale>
#include <sys/stat.h>

#include "calcengine.h"
#include "converter.h"
#include "notepad.h"
#include "programmer.h"
#include "real.h"
#include "session.h"
#include "testregistry.h"

namespace {

void keys(CalcEngine &calc, const QString &sequence) {
    for (const QString &token : sequence.split(' ', Qt::SkipEmptyParts)) {
        static const QRegularExpression number(QStringLiteral("^[0-9.]{2,}$"));
        if (number.match(token).hasMatch()) {
            for (const QChar ch : token)
                calc.press(QString(ch));
        } else {
            calc.press(token);
        }
    }
}

QByteArray readFile(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

void writeFile(const QString &path, const QByteArray &data) {
    QDir().mkpath(QFileInfo(path).path());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write(data);
}

QStringList historyLines(const CalcEngine &calc) {
    QStringList lines;
    for (const QVariant &item : calc.history()) {
        const QVariantMap map = item.toMap();
        lines << map.value("expression").toString() + " " + map.value("result").toString();
    }
    return lines;
}

// Sets an environment variable for one scope and puts the old value back,
// also when a check returns early.
class EnvGuard {
public:
    EnvGuard(const char *name, const QByteArray &value, bool unset = false)
        : m_name(name), m_had(qEnvironmentVariableIsSet(name)), m_old(qgetenv(name)) {
        if (unset)
            qunsetenv(name);
        else
            qputenv(name, value);
    }
    ~EnvGuard() {
        if (m_had)
            qputenv(m_name, m_old);
        else
            qunsetenv(m_name);
    }

private:
    const char *m_name;
    bool m_had;
    QByteArray m_old;
};

// Switches LC_NUMERIC for one scope, like QGuiApplication does from LANG.
class NumericLocale {
public:
    explicit NumericLocale(const char *name) : m_old(setlocale(LC_NUMERIC, nullptr)) {
        m_ok = setlocale(LC_NUMERIC, name) != nullptr;
    }
    ~NumericLocale() { setlocale(LC_NUMERIC, m_old.constData()); }
    bool ok() const { return m_ok; }

private:
    QByteArray m_old;
    bool m_ok = false;
};

QJsonObject readJson(const QString &path) {
    return QJsonDocument::fromJson(readFile(path)).object();
}

// One running calc: its engines and its session, all reading and writing the
// same state folder.
struct App {
    CalcEngine calc;
    ProgrammerEngine programmer;
    Converter converter;
    Session session;

    App(const QString &stateDir, const QString &ratesDir)
        // No network and no shipped rates: the session needs none.
        : converter(ratesDir, QUrl::fromLocalFile(ratesDir + "/none.json"),
                    QUrl::fromLocalFile(ratesDir + "/none-market.json"), QString()),
          session(&calc, &programmer, &converter, stateDir) {}
};

} // namespace

class SessionTests : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;
    int m_run = 0;
    QString m_state;

    QString rates() const { return m_dir.filePath("rates"); }
    QString file() const { return m_state + "/session.json"; }

private slots:
    void initTestCase() {
        QVERIFY(m_dir.isValid());
        QVERIFY(QDir(m_dir.path()).mkpath("rates"));
    }

    // Every test gets a fresh, empty state folder.
    void init() {
        m_state = m_dir.filePath(QStringLiteral("state%1").arg(++m_run));
    }

    void exactNumbersRoundTrip() {
        const QList<Real> values {Real(1) / Real(3), Real::pi(), -Real::e(), Real(0), -Real(0),
                                  Real::parse("1e-300"), Real::parse("9.99e+9999"), Real(-42),
                                  Real(1) / Real(0), Real::nan()};
        for (const Real &value : values) {
            bool ok = false;
            const Real back = Real::fromExact(value.toExact(), &ok);
            QVERIFY2(ok, qPrintable(value.toExact()));
            QCOMPARE(back.toExact(), value.toExact());
            if (!value.isNaN())
                QVERIFY(back == value);
        }
        // Every bit, not just the digits on screen: a third keeps all 256.
        QVERIFY(Real::fromExact((Real(1) / Real(3)).toExact()) * Real(3) == Real(1)
                || ((Real::fromExact((Real(1) / Real(3)).toExact()) * Real(3)) - Real(1)).abs()
                       < Real::parse("1e-70"));
        for (const char *bad : {"", "abc", "0x1p", "1 2", "0x1.8p+3 ", "0x1.8p+3;"}) {
            bool ok = true;
            Real::fromExact(QString::fromLatin1(bad), &ok);
            QVERIFY2(!ok, bad);
        }
    }

    // G32: the history comes back in order, and a recalled entry repeats its
    // operation on '=' as before.
    void historySurvivesRestart() {
        QStringList before;
        {
            App app(m_state, rates());
            keys(app.calc, "5 + 3 =");
            keys(app.calc, "C 7 * 6 =");
            before = historyLines(app.calc);
            QCOMPARE(before.size(), 2);
        }
        App app(m_state, rates());
        QCOMPARE(historyLines(app.calc), before);
        app.calc.recallHistory(1);
        QCOMPARE(app.calc.display(), QString("8"));
        app.calc.press("=");
        QCOMPARE(app.calc.display(), QString("11"));
    }

    // G33: the memory keeps every bit, so a third times three is one again.
    void memorySurvivesExactly() {
        {
            App app(m_state, rates());
            keys(app.calc, "1 / 3 =");
            app.calc.memoryAction("MS");
            keys(app.calc, "C 2.5");
            app.calc.memoryAction("MS");
        }
        App app(m_state, rates());
        QCOMPARE(app.calc.memory().size(), 2);
        QCOMPARE(app.calc.memory().at(0).toString(), QString("2.5"));
        // Not just what the screen shows: the restored state is the saved one.
        QCOMPARE(QJsonDocument(QJsonObject {{"calculator", app.calc.saveState()}}).toJson(),
                 QJsonDocument(QJsonObject {{"calculator",
                     QJsonDocument::fromJson(readFile(file())).object().value("calculator")}}).toJson());
        app.calc.memoryAction("MR", 1);
        keys(app.calc, "* 3 =");
        QCOMPARE(app.calc.display(), QString("1"));
    }

    // G34
    void programmerMemorySurvives() {
        QVariantList before;
        {
            App app(m_state, rates());
            app.programmer.press("2");
            app.programmer.press("5");
            app.programmer.press("5");
            app.programmer.memoryAction("MS");
            app.programmer.press("negate");
            app.programmer.memoryAction("MS");
            before = app.programmer.memory();
            QCOMPARE(before.size(), 2);
        }
        App app(m_state, rates());
        QCOMPARE(app.programmer.memory(), before);
        app.programmer.memoryAction("MR", 0);
        QCOMPARE(app.programmer.copyText(), QString("-255"));
    }

    // G35, the engine side; the window side is UiTests::opensInSavedMode.
    void modeAndCategorySurvive() {
        {
            App app(m_state, rates());
            QCOMPARE(app.session.mode(), QString("standard"));
            app.session.setMode("converter");
            app.converter.setCategory(5);
            app.session.setMode("nonsense");
            QCOMPARE(app.session.mode(), QString("converter"));
        }
        App app(m_state, rates());
        QCOMPARE(app.session.mode(), QString("converter"));
        QCOMPARE(app.converter.category(), 5);
    }

    // G36: what is deleted stays deleted, also in the file.
    void deletionsStayDeleted() {
        {
            App app(m_state, rates());
            keys(app.calc, "12 + 34 =");
            keys(app.calc, "C 56 + 78 =");
            keys(app.calc, "C 91");
            app.calc.memoryAction("MS");
            QVERIFY(app.session.flush());
            QVERIFY(readFile(file()).contains("12 + 34"));
            app.calc.deleteHistory(1);
        }
        {
            App app(m_state, rates());
            QCOMPARE(historyLines(app.calc), QStringList {"56 + 78 = 134"});
            QVERIFY(!readFile(file()).contains("12 + 34"));
            app.calc.clearHistory();
            app.calc.memoryAction("MC");
        }
        App app(m_state, rates());
        QVERIFY(app.calc.history().isEmpty());
        QVERIFY(app.calc.memory().isEmpty());
        QVERIFY(!readFile(file()).contains("56 + 78"));
    }

    // G37: written shortly after a change, without closing calc.
    void savesSoonAfterAChange() {
        App app(m_state, rates());
        QVERIFY(!QFileInfo::exists(file()));
        keys(app.calc, "2 + 2 =");
        QTRY_VERIFY_WITH_TIMEOUT(readFile(file()).contains("2 + 2"), Session::SaveDelayMs * 5);
        // A key that changes neither history nor memory writes nothing.
        QFile::remove(file());
        keys(app.calc, "7 back");
        QTest::qWait(Session::SaveDelayMs * 2);
        QVERIFY(!QFileInfo::exists(file()));
    }

    // G37: every kind of change reaches the file soon, with calc still open.
    void everyChangeIsSavedSoon() {
        App app(m_state, rates());
        const int wait = Session::SaveDelayMs * 5;
        auto calcPart = [this]() { return readJson(file()).value("calculator").toObject(); };

        keys(app.calc, "12 + 34 =");
        keys(app.calc, "C 56 + 78 =");
        QTRY_COMPARE_WITH_TIMEOUT(calcPart().value("history").toArray().size(), 2, wait);
        app.calc.memoryAction("MS");
        QTRY_COMPARE_WITH_TIMEOUT(calcPart().value("memory").toArray().size(), 1, wait);
        app.calc.memoryAction("M+");
        QTRY_COMPARE_WITH_TIMEOUT(calcPart().value("memory").toArray().at(0).toString(),
                                  (Real(134) * Real(2)).toExact(), wait);
        app.calc.deleteHistory(1);
        QTRY_COMPARE_WITH_TIMEOUT(calcPart().value("history").toArray().size(), 1, wait);
        app.calc.clearHistory();
        QTRY_COMPARE_WITH_TIMEOUT(calcPart().value("history").toArray().size(), 0, wait);
        app.calc.memoryAction("MC");
        QTRY_COMPARE_WITH_TIMEOUT(calcPart().value("memory").toArray().size(), 0, wait);
        app.programmer.press("9");
        app.programmer.memoryAction("MS");
        QTRY_COMPARE_WITH_TIMEOUT(readJson(file()).value("programmer").toObject().value("memory").toArray().size(),
                                  1, wait);
        app.session.setMode("date");
        QTRY_COMPARE_WITH_TIMEOUT(readJson(file()).value("mode").toString(), QString("date"), wait);
        app.converter.setCategory(7);
        QTRY_COMPARE_WITH_TIMEOUT(readJson(file()).value("converterCategory").toInt(), 7, wait);
    }

    // G37: the file is replaced in one step (a new file renamed over the old
    // one), so a crash mid-write never leaves half a file, and no temporary
    // file stays behind.
    void savesAtomically() {
        App app(m_state, rates());
        keys(app.calc, "1 + 1 =");
        QVERIFY(app.session.flush());
        struct stat before {};
        QCOMPARE(::stat(QFile::encodeName(file()).constData(), &before), 0);
        keys(app.calc, "C 2 + 2 =");
        QVERIFY(app.session.flush());
        struct stat after {};
        QCOMPARE(::stat(QFile::encodeName(file()).constData(), &after), 0);
        QVERIFY(before.st_ino != after.st_ino);
        QCOMPARE(QDir(m_state).entryList(QDir::Files | QDir::Hidden),
                 QStringList({"session.json", "session.json.lock"}));
    }

    // A failed save is reported and tried again without another key press.
    void failedSaveIsRetried() {
        App app(m_state, rates());
        keys(app.calc, "4 + 4 =");
        QVERIFY(app.session.flush());
        QFile::setPermissions(m_state, QFileDevice::ReadOwner | QFileDevice::ExeOwner);
        // The scheduled save fails and warns once; nothing else is pending.
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("cannot save .*session.json"));
        keys(app.calc, "C 5 + 5 =");
        QTest::qWait(Session::SaveDelayMs * 3);
        QVERIFY(!readFile(file()).contains("5 + 5"));
        // Space is back: the retry saves without another key press.
        QFile::setPermissions(m_state, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        QTRY_VERIFY_WITH_TIMEOUT(readFile(file()).contains("5 + 5"), Session::RetryDelayMs * 2);
    }

    // Two calc windows: only the first saves, so the second can neither
    // bring back what the first deleted nor be overwritten silently.
    void secondWindowDoesNotWrite() {
        App first(m_state, rates());
        keys(first.calc, "12 + 34 =");
        QVERIFY(first.session.flush());
        QVERIFY(first.session.saving());
        {
            App second(m_state, rates());
            QVERIFY(!second.session.saving());
            QCOMPARE(historyLines(second.calc), QStringList {"12 + 34 = 46"});
            second.calc.clearHistory();
            QVERIFY(!second.session.flush());
        }
        QVERIFY(readFile(file()).contains("12 + 34"));
        // The first window still saves.
        first.calc.clearHistory();
        QVERIFY(first.session.flush());
        QVERIFY(!readFile(file()).contains("12 + 34"));
    }

    // Saved under a German locale (decimal comma), read under English: MPFR
    // follows the locale, the file must not.
    void savedNumbersIgnoreTheLocale() {
        {
            NumericLocale german("de_DE.utf8");
            if (!german.ok())
                QSKIP("de_DE.utf8 is not installed");
            App app(m_state, rates());
            keys(app.calc, "1 / 3 =");
            app.calc.memoryAction("MS");
            keys(app.calc, "C 2.5");
            app.calc.memoryAction("MS");
        }
        QVERIFY(!readFile(file()).contains(",8p"));
        NumericLocale english("C");
        App app(m_state, rates());
        QCOMPARE(app.calc.memory().size(), 2);
        QCOMPARE(app.calc.memory().at(0).toString(), QString("2.5"));
        QCOMPARE(app.calc.history().size(), 1);
        // A comma written by an older writer still reads.
        bool ok = false;
        QVERIFY(Real::fromExact("0x2,8p+0", &ok) == Real::parse("2.5"));
        QVERIFY(ok);
    }

    // G37: an unreadable file is kept aside, calc starts empty and saves anew.
    void brokenFileIsMovedAside() {
        writeFile(file(), "{ this is not json");
        {
            App app(m_state, rates());
            QVERIFY(app.calc.history().isEmpty());
            QCOMPARE(app.session.brokenFilePath(), file() + ".broken");
            QCOMPARE(readFile(file() + ".broken"), QByteArray("{ this is not json"));
            QVERIFY(!QFileInfo::exists(file()));
            keys(app.calc, "1 + 1 =");
        }
        QVERIFY(readFile(file()).contains("1 + 1"));

        // A file from a newer calc is not overwritten either, and the first
        // .broken file stays.
        writeFile(file(), R"({"version": 2, "calculator": {"history": []}})");
        App app(m_state, rates());
        QVERIFY(app.session.brokenFilePath().startsWith(file() + ".broken-"));
        QVERIFY(readFile(app.session.brokenFilePath()).contains("\"version\": 2"));
        QCOMPARE(readFile(file() + ".broken"), QByteArray("{ this is not json"));
    }

    // G37: entries that cannot be read are skipped, the rest is kept.
    void unreadableEntriesAreSkipped() {
        const QString third = (Real(1) / Real(3)).toExact();
        const QJsonObject good {{"expression", "1 ÷ 3 ="}, {"result", "0.3333333333333333"},
                                {"value", third}, {"opCode", 0}, {"operand", Real(0).toExact()}};
        QJsonObject badValue = good;
        badValue["value"] = "abc";
        QJsonObject badOp = good;
        badOp["opCode"] = 4711;
        QJsonObject infinite = good;
        infinite["value"] = "inf";
        QJsonObject empty = good;
        empty["expression"] = "";
        const QJsonObject root {
            {"version", 1}, {"mode", "warp"}, {"converterCategory", 99},
            {"calculator", QJsonObject {{"history", QJsonArray {badValue, good, badOp, infinite, empty, 7}},
                                        {"memory", QJsonArray {"nan", "zz", third, 5}}}},
            {"programmer", QJsonObject {{"memory", QJsonArray {"ff", "xyz", "-1"}}}},
        };
        writeFile(file(), QJsonDocument(root).toJson());
        App app(m_state, rates());
        QCOMPARE(historyLines(app.calc), QStringList {"1 ÷ 3 = 0.3333333333333333"});
        QCOMPARE(app.calc.memory().size(), 1);
        QCOMPARE(app.programmer.memory().size(), 1);
        QCOMPARE(app.session.mode(), QString("standard"));
        QCOMPARE(app.converter.category(), 0);
        QVERIFY(app.session.brokenFilePath().isEmpty());
    }

    // G38: owner-only rights, and the default place.
    void fileIsPrivateAndInStateHome() {
        {
            App app(m_state, rates());
            keys(app.calc, "3 + 3 =");
            QVERIFY(app.session.flush());
        }
        const QFileDevice::Permissions perms = QFileInfo(file()).permissions();
        QVERIFY(perms & QFileDevice::ReadOwner);
        QVERIFY(perms & QFileDevice::WriteOwner);
        QVERIFY(!(perms & (QFileDevice::ReadGroup | QFileDevice::WriteGroup | QFileDevice::ReadOther
                           | QFileDevice::WriteOther | QFileDevice::ExeOwner)));

        CalcEngine calc;
        ProgrammerEngine programmer;
        Converter converter(rates(), QUrl::fromLocalFile(rates() + "/none.json"), QUrl::fromLocalFile(rates() + "/none-market.json"), QString());
        {
            EnvGuard xdg("XDG_STATE_HOME", m_dir.filePath("xdg").toUtf8());
            Session session(&calc, &programmer, &converter);
            QCOMPARE(session.filePath(), m_dir.filePath("xdg") + "/calc/session.json");
        }
        {
            // Without XDG_STATE_HOME: ~/.local/state/calc.
            EnvGuard xdg("XDG_STATE_HOME", {}, true);
            EnvGuard home("HOME", m_dir.filePath("home").toUtf8());
            Session session(&calc, &programmer, &converter);
            QCOMPARE(session.filePath(), m_dir.filePath("home") + "/.local/state/calc/session.json");
        }
    }

    // G54: the notepad (text and "this time" answers) survives a restart.
    void notepadSurvivesRestart() {
        const QString settings = m_dir.filePath("settings-none.json");
        {
            App app(m_state, rates());
            Notepad notepad(settings);
            app.session.attachNotepad(&notepad);
            notepad.setText("Miete = 850\nMiete × 12\n1,000 + 1");
            notepad.answer(2, "comma3", "thousands", false);
            // Saved soon after the change, not only at the end.
            QTRY_VERIFY_WITH_TIMEOUT(readFile(file()).contains("Miete"), 2000);
            QVERIFY(readFile(file()).contains("thousands"));
        }
        App again(m_state, rates());
        Notepad notepad(settings);
        again.session.attachNotepad(&notepad);
        QCOMPARE(notepad.text(), QString("Miete = 850\nMiete × 12\n1,000 + 1"));
        QCOMPARE(notepad.lines().at(1).toMap().value("result").toString(), QString("10,200"));
        QCOMPARE(notepad.lines().at(2).toMap().value("result").toString(), QString("1,001"));
    }

    // A file from 0.3.0 has no notepad: it opens empty, history intact, and
    // a session without a notepad keeps a saved one untouched.
    void oldFileWithoutNotepad() {
        writeFile(file(), R"({"version": 1, "mode": "standard", "calculator": {"history": [], "memory": []}})");
        {
            App app(m_state, rates());
            Notepad notepad(m_dir.filePath("settings-none.json"));
            app.session.attachNotepad(&notepad);
            QCOMPARE(notepad.text(), QString());
            QCOMPARE(app.session.brokenFilePath(), QString());
            notepad.setText("2 + 2");
            QVERIFY(app.session.flush());
        }
        {
            App app(m_state, rates());
            keys(app.calc, "1 + 1 =");
            QVERIFY(app.session.flush());
        }
        QVERIFY(readFile(file()).contains("2 + 2"));
    }

    // G55: a second calc finds the first one and asks it to come forward.
    void secondStartAsksTheFirstToRaise() {
        App first(m_state, rates());
        QCOMPARE(first.session.otherInstance(), qint64(0));
        QSignalSpy raised(&first.session, &Session::raiseRequested);
        {
            App second(m_state, rates());
            QCOMPARE(second.session.otherInstance(), QCoreApplication::applicationPid());
            QVERIFY(Session::requestRaise(m_state));
        }
        QTRY_COMPARE_WITH_TIMEOUT(raised.size(), 1, 2000);
        QVERIFY(!QFile::exists(m_state + "/raise-request"));
    }
};

CALC_TEST(SessionTests)

// G55 with real programs: the second calc quits at once, the first one hears
// about it. Needs the app built (bin/test builds it).
class SingleWindowTests : public QObject {
    Q_OBJECT

private slots:
    void secondCalcQuitsAndRaisesTheFirst() {
        const QString app = QCoreApplication::applicationDirPath() + "/../calc";
        QVERIFY2(QFileInfo::exists(app), qPrintable("build the app first (bin/build): " + app));
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert("XDG_STATE_HOME", dir.filePath("state"));
        env.insert("XDG_CONFIG_HOME", dir.filePath("config"));
        env.insert("QT_QPA_PLATFORM", "offscreen");
        env.insert("QT_QPA_PLATFORMTHEME", "");
        env.insert("QT_FORCE_STDERR_LOGGING", "1");
        env.remove("HYPRLAND_INSTANCE_SIGNATURE"); // no real window to focus here

        QProcess first;
        first.setProcessEnvironment(env);
        first.setProcessChannelMode(QProcess::MergedChannels);
        first.start(app, {});
        QVERIFY(first.waitForStarted(5000));
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(dir.filePath("state/calc/session.json.lock")), 10000);
        QTest::qWait(500); // the window is up

        QProcess second;
        second.setProcessEnvironment(env);
        second.setProcessChannelMode(QProcess::MergedChannels);
        QElapsedTimer timer;
        timer.start();
        second.start(app, {});
        QVERIFY(second.waitForFinished(5000));
        const qint64 ms = timer.elapsed();
        const QByteArray secondOut = second.readAll();
        QCOMPARE(second.exitCode(), 0);
        QVERIFY2(secondOut.contains("already running"), secondOut.constData());
        QVERIFY2(ms < 2000, qPrintable(QString::number(ms)));

        QByteArray firstOut;
        QTRY_VERIFY_WITH_TIMEOUT((firstOut += first.readAll()).contains("coming to the front"), 3000);
        QCOMPARE(first.state(), QProcess::Running);
        first.terminate();
        QVERIFY(first.waitForFinished(5000));
        qInfo("second start quit after %lld ms", ms);
    }
};

CALC_TEST(SingleWindowTests)
#include "test_session.moc"
