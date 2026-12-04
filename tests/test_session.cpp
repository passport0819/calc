#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QElapsedTimer>
#include <QLockFile>
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUrl>
#include <QtTest>

#include <clocale>
#include <csignal>
#include <sys/resource.h>
#include <sys/stat.h>

#include "calcengine.h"
#include "converter.h"
#include "datecalc.h"
#include "finance.h"
#include "modesheets.h"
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

// While it lives no file of this process can grow, as on a full disk: every
// write to a file fails (EFBIG), while names can still be made and removed.
class NoFileGrows {
public:
    NoFileGrows() {
        m_handler = std::signal(SIGXFSZ, SIG_IGN);
        m_active = getrlimit(RLIMIT_FSIZE, &m_before) == 0;
        rlimit none = m_before;
        none.rlim_cur = 0;
        m_active = m_active && setrlimit(RLIMIT_FSIZE, &none) == 0;
    }
    ~NoFileGrows() {
        if (m_active)
            setrlimit(RLIMIT_FSIZE, &m_before);
        std::signal(SIGXFSZ, m_handler);
    }
    Q_DISABLE_COPY(NoFileGrows)
    bool active() const { return m_active; }

private:
    rlimit m_before {};
    bool m_active = false;
    void (*m_handler)(int) = SIG_DFL;
};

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

    // G159: Finance is a mode the session keeps (its fields are not saved).
    void financeModeSurvives() {
        QVERIFY(Session::modes().contains("finance"));
        {
            App app(m_state, rates());
            app.session.setMode("finance");
            QCOMPARE(app.session.mode(), QString("finance"));
        }
        App app(m_state, rates());
        QCOMPARE(app.session.mode(), QString("finance"));
    }

    // G179: Simple is a mode the session keeps, and it comes right after
    // Standard in the list of modes.
    void simpleModeSurvives() {
        QVERIFY(Session::modes().contains("standard"));
        QCOMPARE(Session::modes().indexOf("simple"), Session::modes().indexOf("standard") + 1);
        {
            App app(m_state, rates());
            app.session.setMode("simple");
            QCOMPARE(app.session.mode(), QString("simple"));
        }
        App app(m_state, rates());
        QCOMPARE(app.session.mode(), QString("simple"));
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

    // 0.12.1 (F-021): a failing save is known to the window (saveFailed),
    // and clears once a save worked again.
    void failedSaveIsKnown() {
        App app(m_state, rates());
        QSignalSpy changed(&app.session, &Session::saveFailedChanged);
        keys(app.calc, "4 + 4 =");
        QVERIFY(app.session.flush());
        QVERIFY(!app.session.saveFailed());
        QFile::setPermissions(m_state, QFileDevice::ReadOwner | QFileDevice::ExeOwner);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("cannot save .*session.json"));
        keys(app.calc, "C 5 + 5 =");
        QVERIFY(!app.session.flush());
        QVERIFY(app.session.saveFailed());
        QCOMPARE(changed.count(), 1);
        QFile::setPermissions(m_state, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        QVERIFY(app.session.flush());
        QVERIFY(!app.session.saveFailed());
        QCOMPARE(changed.count(), 2);
    }

    // 0.12.1 (F-021, rest): a session that cannot save from the start (its
    // file unreadable) says so as well; a second window, which never
    // saves on purpose, does not.
    void saveImpossibleFromTheStartIsKnown() {
        {
            App app(m_state, rates());
            keys(app.calc, "4 + 4 =");
            QVERIFY(app.session.flush());
        }
        const QString file = m_state + "/session.json";
        QFile::setPermissions(file, QFileDevice::Permissions());
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("cannot read .*session.json"));
        {
            App app(m_state, rates());
            QVERIFY(!app.session.saving());
            QVERIFY(app.session.saveFailed());
            QVERIFY(app.session.cannotSaveThisRun());
        }
        QFile::setPermissions(file, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        App first(m_state, rates());
        App second(m_state, rates());
        QVERIFY(first.session.saving());
        QVERIFY(!second.session.saving());
        QVERIFY(!second.session.saveFailed());
        QVERIFY(!second.session.cannotSaveThisRun());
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
        writeFile(file(), R"({"version": 4, "calculator": {"history": []}})");
        App app(m_state, rates());
        QVERIFY(app.session.brokenFilePath().startsWith(file() + ".broken-"));
        QVERIFY(readFile(app.session.brokenFilePath()).contains("\"version\": 4"));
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

    // G154: every sheet survives a restart, with the one shown; the file
    // says version 2.
    void sheetsSurviveRestart() {
        const QString settings = m_dir.filePath("settings-none.json");
        {
            App app(m_state, rates());
            Notepad notepad(settings);
            app.session.attachNotepad(&notepad);
            notepad.setText("Miete = 850\nMiete × 12");
            QVERIFY(notepad.renameSheet(0, "Rent"));
            notepad.addSheet(4);
            notepad.setText("1,000 + 1");
            notepad.answer(0, "comma3", "thousands", false);
            notepad.addSheet(0);
            notepad.setText("2 + 2");
            QVERIFY(notepad.switchSheet(1, 3));
            QVERIFY(app.session.flush());
            const QJsonObject root = readJson(file());
            QCOMPARE(root.value("version").toInt(), Session::Version);
            const QJsonObject saved = root.value("notepad").toObject();
            QCOMPARE(saved.value("current").toInt(), 1);
            QCOMPARE(saved.value("sheets").toArray().size(), 3);
            QCOMPARE(saved.value("sheets").toArray().at(0).toObject().value("title").toString(), QString("Rent"));
        }
        App again(m_state, rates());
        Notepad notepad(settings);
        again.session.attachNotepad(&notepad);
        QCOMPARE(notepad.sheets(), QStringList({"Rent", "Sheet 1", "Sheet 2"}));
        QCOMPARE(notepad.currentSheet(), 1);
        QCOMPARE(notepad.text(), QString("1,000 + 1"));
        QCOMPARE(notepad.lines().at(0).toMap().value("result").toString(), QString("1,001"));
        QVERIFY(notepad.switchSheet(0));
        QCOMPARE(notepad.lines().at(1).toMap().value("result").toString(), QString("10,200"));
        QVERIFY(notepad.switchSheet(2));
        QCOMPARE(notepad.text(), QString("2 + 2"));
        // A switch alone is saved too.
        QVERIFY(again.session.flush());
        QCOMPARE(readJson(file()).value("notepad").toObject().value("current").toInt(), 2);
    }

    // G154: a file of 0.9.0 (version 1, one notepad) opens as one sheet
    // "Sheet 1" with its text and answers, and is written back as the
    // version of today (3 since 0.12.0).
    void version1NotepadOpensAsOneSheet() {
        writeFile(file(), R"({"version": 1, "mode": "standard", "calculator": {"history": [], "memory": []},
                              "notepad": {"text": "1,000 + 1\nMiete = 850\nMiete × 2",
                                          "choices": {"1,000 + 1": {"comma3": "thousands"}}}})");
        App app(m_state, rates());
        QCOMPARE(app.session.brokenFilePath(), QString());
        Notepad notepad(m_dir.filePath("settings-none.json"));
        app.session.attachNotepad(&notepad);
        QCOMPARE(notepad.sheets(), QStringList({"Sheet 1"}));
        QCOMPARE(notepad.text(), QString("1,000 + 1\nMiete = 850\nMiete × 2"));
        QCOMPARE(notepad.lines().at(0).toMap().value("result").toString(), QString("1,001"));
        QCOMPARE(notepad.lines().at(2).toMap().value("result").toString(), QString("1,700"));
        notepad.addSheet();
        QVERIFY(app.session.flush());
        const QJsonObject root = readJson(file());
        QCOMPARE(root.value("version").toInt(), 3);
        const QJsonArray sheets = root.value("notepad").toObject().value("sheets").toArray();
        QCOMPARE(sheets.size(), 2);
        QCOMPARE(sheets.at(0).toObject().value("text").toString(), QString("1,000 + 1\nMiete = 850\nMiete × 2"));
        QCOMPARE(sheets.at(0).toObject().value("choices").toObject().value("1,000 + 1").toObject().value("comma3").toString(),
                 QString("thousands"));
    }

    // G154: a file from a newer calc is moved aside with all its sheets,
    // never read in part or overwritten.
    void newerFileKeepsItsSheets() {
        const QByteArray newer = R"({"version": 4, "mode": "standard", "notepad": {"sheets": [{"title": "A", "text": "1 + 1"},)"
                                 R"( {"title": "B", "text": "2 + 2"}], "current": 1}})";
        writeFile(file(), newer);
        {
            App app(m_state, rates());
            QVERIFY(!app.session.brokenFilePath().isEmpty());
            Notepad notepad(m_dir.filePath("settings-none.json"));
            app.session.attachNotepad(&notepad);
            QCOMPARE(notepad.sheets(), QStringList({"Sheet 1"}));
            QCOMPARE(notepad.text(), QString());
            notepad.setText("3 + 3");
            QVERIFY(app.session.flush());
            QCOMPARE(readFile(app.session.brokenFilePath()), newer);
        }
        QVERIFY(readFile(file()).contains("3 + 3"));
        QVERIFY(QFileInfo::exists(file() + ".broken"));
        QCOMPARE(readFile(file() + ".broken"), newer);
    }

    // 0.12.0 (G210 to G213): the tabs of the other modes and the converter's
    // list are saved, as version 3, and come back after a restart.
    void modeSheetsSurviveRestart() {
        DateCalc date;
        Finance finance;
        {
            App app(m_state, rates());
            ModeSheets sheets(&app.calc, &app.programmer, &date, &finance, &app.converter);
            app.session.attachSheets(&sheets);
            keys(app.calc, "5 + 3 =");
            sheets.simple()->renameSheet(0, "Shopping");
            sheets.simple()->addSheet();
            sheets.programmer()->addEntry("F + 1", "10", "HEX");
            sheets.converter()->addEntry("5 km", "3.107 mi");
            QVERIFY(app.session.flush());
            const QJsonObject root = readJson(file());
            QCOMPARE(root.value("version").toInt(), 3);
            QCOMPARE(root.value("sheets").toObject().value("simple").toObject().value("sheets").toArray().size(), 2);
        }
        App app(m_state, rates());
        ModeSheets sheets(&app.calc, &app.programmer, &date, &finance, &app.converter);
        app.session.attachSheets(&sheets);
        QCOMPARE(sheets.simple()->sheets(), QStringList({"Shopping", "Sheet 1"}));
        QCOMPARE(sheets.simple()->currentSheet(), 1);
        sheets.simple()->switchSheet(0);
        QCOMPARE(sheets.simple()->entryText(0), QString("5 + 3 = 8"));
        QCOMPARE(sheets.programmer()->entryText(0), QString("F + 1 = 10"));
        QCOMPARE(sheets.converter()->entryText(0), QString("5 km = 3.107 mi"));
        // A switch alone is saved too.
        QVERIFY(app.session.flush());
        QCOMPARE(readJson(file()).value("sheets").toObject().value("simple").toObject().value("current").toInt(), 0);
    }

    // A file of 0.10 to 0.11 (version 2) opens without loss: the notepad's
    // sheets and the history as they were, every other mode with one empty
    // "Sheet 1"; it is written back as version 3 with the notepad unchanged.
    void version2FileOpensWithEmptyTabs() {
        writeFile(file(), R"({"version": 2, "mode": "scientific", "calculator": {"history": [], "memory": []},
                              "notepad": {"sheets": [{"title": "Rent", "text": "850 * 12"}, {"title": "B", "text": "2 + 2"}],
                                          "current": 1}})");
        DateCalc date;
        Finance finance;
        App app(m_state, rates());
        QCOMPARE(app.session.brokenFilePath(), QString());
        QCOMPARE(app.session.mode(), QString("scientific"));
        Notepad notepad(m_dir.filePath("settings-none.json"));
        app.session.attachNotepad(&notepad);
        ModeSheets sheets(&app.calc, &app.programmer, &date, &finance, &app.converter);
        app.session.attachSheets(&sheets);
        QCOMPARE(notepad.sheets(), QStringList({"Rent", "B"}));
        QCOMPARE(notepad.text(), QString("2 + 2"));
        for (const char *mode : {"simple", "scientific", "programmer", "date", "finance", "converter"}) {
            QCOMPARE(sheets.forMode(mode)->sheets(), QStringList{"Sheet 1"});
            QVERIFY(sheets.forMode(mode)->entries().isEmpty());
        }
        keys(app.calc, "1 + 1 =");
        QVERIFY(app.session.flush());
        const QJsonObject root = readJson(file());
        QCOMPARE(root.value("version").toInt(), 3);
        QCOMPARE(root.value("notepad").toObject().value("sheets").toArray().size(), 2);
        QCOMPARE(root.value("sheets").toObject().value("simple").toObject().value("sheets").toArray().at(0)
                     .toObject().value("entries").toArray().size(), 1);
    }

    // G214: the window Super+Calculator opens is a scratch pad. It reads no
    // state, takes no lock, writes nothing and asks nobody to come forward;
    // the calc that runs keeps its lock and its file.
    void scratchSessionTouchesNothing() {
        App first(m_state, rates());
        keys(first.calc, "12 + 34 =");
        first.session.setMode("programmer");
        QVERIFY(first.session.flush());
        const QByteArray saved = readFile(file());
        DateCalc date;
        Finance finance;
        {
            CalcEngine calc;
            ProgrammerEngine programmer;
            Converter converter(rates(), QUrl::fromLocalFile(rates() + "/none.json"),
                                QUrl::fromLocalFile(rates() + "/none-market.json"), QString());
            Session scratch(&calc, &programmer, &converter, m_state, Session::Kind::Scratch);
            QVERIFY(scratch.scratch());
            QVERIFY(!scratch.saving());
            QCOMPARE(scratch.otherInstance(), qint64(0));
            QCOMPARE(scratch.mode(), QString("standard"));
            QVERIFY(calc.history().isEmpty());
            Notepad notepad(m_dir.filePath("settings-none.json"));
            scratch.attachNotepad(&notepad);
            QCOMPARE(notepad.text(), QString());
            ModeSheets sheets(&calc, &programmer, &date, &finance, &converter);
            scratch.attachSheets(&sheets);
            keys(calc, "7 * 6 =");
            notepad.setText("1 + 1");
            scratch.setMode("finance");
            // PR #5 review: nothing is ever written, so no save is waited
            // for either (the timer had no receiver and repeated).
            QVERIFY(!scratch.saveScheduled());
            QVERIFY(!scratch.flush());
        }
        QCOMPARE(readFile(file()), saved);
        QVERIFY(!QFile::exists(m_state + "/raise-request"));
        QVERIFY(first.session.saving());
        first.calc.clearHistory();
        QVERIFY(first.session.flush());
        QVERIFY(!readFile(file()).contains("12 + 34"));

        // With no calc running it creates nothing at all.
        const QString empty = m_dir.filePath(QStringLiteral("scratch-only%1").arg(m_run));
        {
            CalcEngine calc;
            ProgrammerEngine programmer;
            Converter converter(rates(), QUrl::fromLocalFile(rates() + "/none.json"),
                                QUrl::fromLocalFile(rates() + "/none-market.json"), QString());
            Session scratch(&calc, &programmer, &converter, empty, Session::Kind::Scratch);
            keys(calc, "1 + 1 =");
            QVERIFY(!scratch.flush());
        }
        QVERIFY(!QFileInfo::exists(empty));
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

    // A lock left by a calc that no longer runs, written under another
    // hostname (the name changed after a crash, or the folder came back from
    // a backup), is taken over: calc opens and saves.
    void staleLockFromAnotherHostIsTakenOver() {
        writeFile(m_state + "/session.json.lock", "999999\ncalc\notherhost\n");
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("removed a lock left by process 999999 on \"otherhost\""));
        App app(m_state, rates());
        QVERIFY(app.session.saving());
        QCOMPARE(app.session.otherInstance(), qint64(0));
        keys(app.calc, "6 + 6 =");
        QVERIFY(app.session.flush());
        QVERIFY(readFile(file()).contains("6 + 6"));
        // The lock is now this calc's.
        QVERIFY(readFile(m_state + "/session.json.lock")
                    .startsWith(QByteArray::number(QCoreApplication::applicationPid()) + "\n"));
    }

    // Control: a lock under another hostname that a running calc still holds
    // (a home folder shared with another machine, or the hostname changed
    // while calc ran) is never taken.
    void heldLockFromAnotherHostIsKept() {
        QDir().mkpath(m_state);
        QLockFile holder(m_state + "/session.json.lock");
        QVERIFY(holder.tryLock(0));
        // Same lock, other content: the flock on it stays.
        writeFile(m_state + "/session.json.lock", "4242\ncalc\notherhost\n");
        App app(m_state, rates());
        QVERIFY(!app.session.saving());
        QCOMPARE(app.session.otherInstance(), qint64(4242));
        QVERIFY(readFile(m_state + "/session.json.lock").startsWith("4242\n"));
    }

    // A settings file that cannot be read never switches the AI fallback on:
    // it stays off for the run, the file is moved aside before a new one is
    // written, and what calc knows of the file (the AI switch) is written as
    // it is now.
    void brokenSettingsKeepTheAiOff() {
        const QString settings = m_dir.filePath(QStringLiteral("settings%1/settings.json").arg(m_run));
        const QByteArray broken = R"({"ai":{"enabled":false,"model":"x/y"},"freetext":{"always":{}},"mine":1,})";
        writeFile(settings, broken);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("cannot read .*settings.json, the AI fallback is off"));
        Notepad notepad(settings);
        QVERIFY(!notepad.aiEnabled());
        // Only read: the file stays as it is.
        QCOMPARE(readFile(settings), broken);

        notepad.setText("1,234 + 1");
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("settings.json was unreadable, kept as .*settings.json.broken"));
        notepad.answer(0, "comma3", "thousands", true);
        QCOMPARE(readFile(settings + ".broken"), broken);
        const QJsonObject root = readJson(settings);
        QCOMPARE(root.value("ai").toObject().value("enabled"), QJsonValue(false));
        QCOMPARE(root.value("freetext").toObject().value("always").toObject().value("comma3").toString(),
                 QString("thousands"));
        // The AI can be switched on again by hand.
        notepad.setAiEnabled(true);
        QCOMPARE(readJson(settings).value("ai").toObject().value("enabled"), QJsonValue(true));

        // A file that is JSON but no object is unreadable too.
        const QString list = m_dir.filePath(QStringLiteral("settings%1/list.json").arg(m_run));
        writeFile(list, "[1, 2]");
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("cannot read .*list.json"));
        QVERIFY(!Notepad(list).aiEnabled());

        // A link to a file that is not there (a volume not mounted) is
        // unreadable, not missing: the AI stays off, and nothing is written
        // through or over the link.
        const QString link = m_dir.filePath(QStringLiteral("settings%1/linked.json").arg(m_run));
        QVERIFY(QFile::link(m_dir.filePath(QStringLiteral("settings%1/not-mounted/settings.json").arg(m_run)), link));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("cannot read .*linked.json, the AI fallback is off"));
        {
            Notepad linked(link);
            QVERIFY(!linked.aiEnabled());
        }
        QVERIFY(QFileInfo(link).isSymLink());
    }

    // Saving the settings fails while a name in the folder can still be made
    // (a full disk): an unreadable file that said "off" must still be there
    // at the next start and keep the AI off. Moved away before the write, it
    // would be missing, and a missing file means on.
    void failedSaveKeepsTheAiOff() {
        const QString settings = m_dir.filePath(QStringLiteral("settings%1/full.json").arg(m_run));
        const QByteArray broken = R"({"ai":{"enabled":false},})";
        writeFile(settings, broken);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("cannot read .*full.json, the AI fallback is off"));
        {
            Notepad notepad(settings);
            notepad.setText("1,234 + 1");
            QTest::ignoreMessage(QtWarningMsg, QRegularExpression("full.json was unreadable, kept as .*full.json.broken"));
            QTest::ignoreMessage(QtWarningMsg, QRegularExpression("cannot save .*full.json"));
            {
                const NoFileGrows full;
                QVERIFY(full.active());
                notepad.answer(0, "comma3", "thousands", true);
            }
            QVERIFY(!notepad.settingsSaved());
        }
        QCOMPARE(readFile(settings), broken);
        QCOMPARE(readFile(settings + ".broken"), broken);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("cannot read .*full.json, the AI fallback is off"));
        QVERIFY(!Notepad(settings).aiEnabled());
    }

    // The switch itself cannot be saved: it holds for this run, the file
    // stays whole, calc says that it was not saved, and the next save that
    // works writes it.
    void unsavedSwitchIsSaid() {
        const QString settings = m_dir.filePath(QStringLiteral("settings%1/unsaved.json").arg(m_run));
        const QByteArray before = R"({"ai":{"enabled":true},"mine":1})";
        writeFile(settings, before);
        Notepad notepad(settings);
        QVERIFY(notepad.aiEnabled());
        QVERIFY(notepad.settingsSaved());
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("cannot save .*unsaved.json"));
        {
            const NoFileGrows full;
            QVERIFY(full.active());
            notepad.setAiEnabled(false);
        }
        QVERIFY(!notepad.aiEnabled());
        QVERIFY(!notepad.settingsSaved());
        QCOMPARE(readFile(settings), before);

        notepad.setText("1,234 + 1");
        notepad.answer(0, "comma3", "thousands", true);
        QVERIFY(notepad.settingsSaved());
        const QJsonObject root = readJson(settings);
        QCOMPARE(root.value("ai").toObject().value("enabled"), QJsonValue(false));
        QCOMPARE(root.value("mine").toInt(), 1);
        QVERIFY(!Notepad(settings).aiEnabled());
    }

    // Controls: a readable file keeps its switch, its model and keys calc
    // does not know; no file at all means the AI is on (the default).
    void readableSettingsAreKept() {
        const QString settings = m_dir.filePath(QStringLiteral("settings%1/settings.json").arg(m_run));
        writeFile(settings, R"({"ai":{"enabled":false,"model":"x/y"},"freetext":{"always":{}},"mine":1})");
        {
            Notepad notepad(settings);
            QVERIFY(!notepad.aiEnabled());
            QCOMPARE(notepad.aiModel(), QString("x/y"));
            notepad.setText("1,234 + 1");
            notepad.answer(0, "comma3", "thousands", true);
        }
        const QJsonObject root = readJson(settings);
        QCOMPARE(root.value("mine").toInt(), 1);
        QCOMPARE(root.value("ai").toObject().value("model").toString(), QString("x/y"));
        QCOMPARE(root.value("ai").toObject().value("enabled"), QJsonValue(false));
        QVERIFY(!QFileInfo::exists(settings + ".broken"));

        const QString none = m_dir.filePath(QStringLiteral("settings%1/none.json").arg(m_run));
        Notepad fresh(none);
        QVERIFY(fresh.aiEnabled());
        QVERIFY(!QFileInfo::exists(none));
    }

    // RSE-2: a readable file whose AI switch is there but in a form calc
    // cannot read as on or off ("ai" no object, "enabled" no true/false)
    // keeps the AI off for the run with the warning an unreadable file
    // gets, and saving writes the switch as off, never as on.
    void unreadableAiSwitchKeepsTheAiOff() {
        const QList<QByteArray> cases {
            R"({"ai":{"enabled":"false"}})",
            R"({"ai":{"enabled":"true"}})",
            R"({"ai":{"enabled":0}})",
            R"({"ai":{"enabled":1}})",
            R"({"ai":{"enabled":null}})",
            R"({"ai":{"enabled":{}}})",
            R"({"ai":false})",
            R"({"ai":true})",
            R"({"ai":"off"})",
            R"({"ai":null})",
            R"({"ai":[]})",
            R"({"ai":0})",
        };
        int n = 0;
        for (const QByteArray &content : cases) {
            const QString settings = m_dir.filePath(QStringLiteral("settings%1/switch%2.json").arg(m_run).arg(++n));
            writeFile(settings, content);
            QTest::ignoreMessage(QtWarningMsg,
                                 QRegularExpression("cannot read .*switch\\d+.json, the AI fallback is off"));
            Notepad notepad(settings);
            QVERIFY2(!notepad.aiEnabled(), content.constData());
            // Only read: the file stays as it is.
            QCOMPARE(readFile(settings), content);
        }

        // Saving keeps everything else and writes the switch as off.
        const QString settings = m_dir.filePath(QStringLiteral("settings%1/save.json").arg(m_run));
        writeFile(settings, R"({"ai":{"enabled":"false","model":"x/y"},"mine":1})");
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("cannot read .*save.json, the AI fallback is off"));
        {
            Notepad notepad(settings);
            QVERIFY(!notepad.aiEnabled());
            QCOMPARE(notepad.aiModel(), QString("x/y"));
            notepad.setText("1,234 + 1");
            notepad.answer(0, "comma3", "thousands", true);
        }
        QJsonObject root = readJson(settings);
        QCOMPARE(root.value("mine").toInt(), 1);
        QCOMPARE(root.value("ai").toObject().value("model").toString(), QString("x/y"));
        QCOMPARE(root.value("ai").toObject().value("enabled"), QJsonValue(false));
        QCOMPARE(root.value("freetext").toObject().value("always").toObject().value("comma3").toString(),
                 QString("thousands"));

        const QString plain = m_dir.filePath(QStringLiteral("settings%1/plain.json").arg(m_run));
        writeFile(plain, R"({"ai":false,"mine":2})");
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("cannot read .*plain.json, the AI fallback is off"));
        {
            Notepad notepad(plain);
            notepad.setText("1,234 + 1");
            notepad.answer(0, "comma3", "thousands", true);
            QCOMPARE(readJson(plain).value("ai").toObject().value("enabled"), QJsonValue(false));
            // Switched on by hand, it is on and written as on.
            notepad.setAiEnabled(true);
        }
        root = readJson(plain);
        QCOMPARE(root.value("mine").toInt(), 2);
        QCOMPARE(root.value("ai").toObject().value("enabled"), QJsonValue(true));
        QVERIFY(Notepad(plain).aiEnabled());
    }

    // Controls for RSE-2: a missing "ai" or a missing "enabled" still means
    // the default (on), without a warning; a real true or false is read.
    void missingAiSwitchMeansOn() {
        const QList<QPair<QByteArray, bool>> cases {
            {R"({})", true},
            {R"({"mine":1})", true},
            {R"({"ai":{}})", true},
            {R"({"ai":{"model":"x/y"}})", true},
            {R"({"ai":{"Enabled":false}})", true}, // another key; "enabled" itself is missing
            {R"({"ai":{"enabled":true}})", true},
            {R"({"ai":{"enabled":false}})", false},
        };
        int n = 0;
        for (const auto &[content, on] : cases) {
            const QString settings = m_dir.filePath(QStringLiteral("settings%1/missing%2.json").arg(m_run).arg(++n));
            writeFile(settings, content);
            Notepad notepad(settings);
            QVERIFY2(notepad.aiEnabled() == on, content.constData());
        }
    }
};

CALC_TEST(SessionTests)

// G55 with real programs: the second calc quits at once, the first one hears
// about it. Needs the app built (bin/test builds it).
class SingleWindowTests : public QObject {
    Q_OBJECT

    // A calc of its own: state and settings in dir, no real screen.
    static QProcessEnvironment appEnvironment(const QTemporaryDir &dir) {
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert("XDG_STATE_HOME", dir.filePath("state"));
        env.insert("XDG_CONFIG_HOME", dir.filePath("config"));
        env.insert("QT_QPA_PLATFORM", "offscreen");
        env.insert("QT_QPA_PLATFORMTHEME", "");
        env.insert("QT_FORCE_STDERR_LOGGING", "1");
        env.remove("HYPRLAND_INSTANCE_SIGNATURE"); // no real window to focus here
        return env;
    }

    // How long a calc may take to start or to end. Generous on purpose:
    // these tests ask whether it happens, and on a busy machine a program
    // takes many times longer to start than on an idle one.
    static constexpr int StartMs = 60000;

private slots:
    void secondCalcQuitsAndRaisesTheFirst() {
        const QString app = QCoreApplication::applicationDirPath() + "/../calc";
        QVERIFY2(QFileInfo::exists(app), qPrintable("build the app first (bin/build): " + app));
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QProcessEnvironment env = appEnvironment(dir);

        QProcess first;
        first.setProcessEnvironment(env);
        first.setProcessChannelMode(QProcess::MergedChannels);
        first.start(app, {});
        QVERIFY(first.waitForStarted(StartMs));
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(dir.filePath("state/calc/session.json.lock")), StartMs);

        // The second calc quits by itself every time. The first one hears
        // about it once its window is there; how long that takes depends on
        // the machine, so the second start is repeated until it was heard
        // instead of waiting a fixed time for the window.
        QByteArray firstOut;
        bool heard = false;
        qint64 fastest = -1;
        for (int attempt = 0; attempt < 40 && !heard; ++attempt) {
            QProcess second;
            second.setProcessEnvironment(env);
            second.setProcessChannelMode(QProcess::MergedChannels);
            QElapsedTimer timer;
            timer.start();
            second.start(app, {});
            QVERIFY(second.waitForFinished(StartMs));
            const qint64 ms = timer.elapsed();
            fastest = fastest < 0 ? ms : qMin(fastest, ms);
            const QByteArray secondOut = second.readAll();
            QCOMPARE(second.exitStatus(), QProcess::NormalExit);
            QCOMPARE(second.exitCode(), 0);
            QVERIFY2(secondOut.contains("already running"), secondOut.constData());
            heard = QTest::qWaitFor([&] { return (firstOut += first.readAll()).contains("coming to the front"); }, 1000);
        }
        QVERIFY2(heard, firstOut.constData());
        QCOMPARE(first.state(), QProcess::Running);
        first.terminate();
        QVERIFY(first.waitForFinished(StartMs));
        qInfo("second start quit after %lld ms at best", fastest);
    }

    // G214: "calc --new-window" (Super+Calculator) opens a further window
    // beside the first, also a third: each starts empty, never asks the first
    // to come forward and leaves the session file and the lock alone.
    void newWindowRunsBesideTheFirst() {
        const QString app = QCoreApplication::applicationDirPath() + "/../calc";
        QVERIFY2(QFileInfo::exists(app), qPrintable("build the app first (bin/build): " + app));
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QProcessEnvironment env = appEnvironment(dir);
        const QString session = dir.filePath("state/calc/session.json");
        const QString lock = session + ".lock";
        QVERIFY(QDir().mkpath(dir.filePath("state/calc")));
        const QByteArray saved = R"({"version": 2, "mode": "programmer", "calculator": {"history": [], "memory": []}})";
        {
            QFile file(session);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(saved);
        }

        QProcess first;
        first.setProcessEnvironment(env);
        first.setProcessChannelMode(QProcess::MergedChannels);
        first.start(app, {});
        QVERIFY(first.waitForStarted(StartMs));
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(lock), StartMs);
        QByteArray lockBefore;
        {
            QFile file(lock);
            QVERIFY(file.open(QIODevice::ReadOnly));
            lockBefore = file.readAll();
        }

        QList<QProcess *> scratch;
        for (int i = 0; i < 2; ++i) {
            auto *process = new QProcess(this);
            process->setProcessEnvironment(env);
            process->setProcessChannelMode(QProcess::MergedChannels);
            process->start(app, {"--new-window"});
            QVERIFY(process->waitForStarted(StartMs));
            QByteArray out;
            QVERIFY2(QTest::qWaitFor([&] { return (out += process->readAll()).contains("not saved"); }, StartMs),
                     out.constData());
            QCOMPARE(process->state(), QProcess::Running);
            QVERIFY2(!out.contains("already running"), out.constData());
            scratch << process;
        }
        QCOMPARE(first.state(), QProcess::Running);
        for (QProcess *process : std::as_const(scratch)) {
            process->terminate();
            QVERIFY(process->waitForFinished(StartMs));
            QCOMPARE(process->exitStatus(), QProcess::NormalExit);
            QCOMPARE(process->exitCode(), 0);
            delete process;
        }
        // The first one heard nothing and still holds its lock.
        const QByteArray firstOut = first.readAll();
        QVERIFY2(!firstOut.contains("coming to the front"), firstOut.constData());
        QVERIFY(QFileInfo::exists(lock));
        {
            QFile file(lock);
            QVERIFY(file.open(QIODevice::ReadOnly));
            QCOMPARE(file.readAll(), lockBefore);
        }
        {
            QFile file(session);
            QVERIFY(file.open(QIODevice::ReadOnly));
            QCOMPARE(file.readAll(), saved);
        }
        QVERIFY(!QFileInfo::exists(dir.filePath("state/calc/raise-request")));
        first.terminate();
        QVERIFY(first.waitForFinished(StartMs));
    }

    // SIGTERM (logout, pkill), SIGINT (Ctrl+C) and SIGHUP (the terminal
    // closed) end calc like closing its window: the session is written and
    // the lock released, and the exit is a normal one.
    void terminationSignalsSaveAndQuit() {
        const QString app = QCoreApplication::applicationDirPath() + "/../calc";
        QVERIFY2(QFileInfo::exists(app), qPrintable("build the app first (bin/build): " + app));
        const QList<int> signalsToSend {SIGTERM, SIGINT, SIGHUP};
        for (const int signal : signalsToSend) {
            QTemporaryDir dir;
            QVERIFY(dir.isValid());
            QProcess calc;
            calc.setProcessEnvironment(appEnvironment(dir));
            calc.setProcessChannelMode(QProcess::MergedChannels);
            calc.start(app, {});
            QVERIFY(calc.waitForStarted(StartMs));
            const QString lock = dir.filePath("state/calc/session.json.lock");
            QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(lock), StartMs);
            QTest::qWait(500); // the window is up
            // 0 would be the test's own process group (the child is gone).
            const pid_t pid = pid_t(calc.processId());
            QVERIFY2(pid > 0, "calc ended before the signal");
            QCOMPARE(::kill(pid, signal), 0);
            QVERIFY(calc.waitForFinished(StartMs));
            const QByteArray out = calc.readAll();
            QVERIFY2(calc.exitStatus() == QProcess::NormalExit, qPrintable(QString::number(signal)));
            QCOMPARE(calc.exitCode(), 0);
            QVERIFY2(out.contains("saving and quitting"), out.constData());
            QVERIFY2(!QFileInfo::exists(lock), qPrintable(QString::number(signal)));
        }
    }

    // RSE-1: a signal that was set to "ignore" when calc started stays
    // ignored ("nohup calc &" outlives its terminal, a shell script ignores
    // Ctrl+C for "calc &"). SIGTERM, not ignored, still saves and quits.
    void ignoredSignalsStayIgnored() {
        const QString app = QCoreApplication::applicationDirPath() + "/../calc";
        QVERIFY2(QFileInfo::exists(app), qPrintable("build the app first (bin/build): " + app));
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QProcess calc;
        calc.setProcessEnvironment(appEnvironment(dir));
        calc.setProcessChannelMode(QProcess::MergedChannels);
        // What nohup and a non-interactive shell do before they start a
        // program: the ignore is inherited through exec.
        calc.setChildProcessModifier([] {
            ::signal(SIGHUP, SIG_IGN);
            ::signal(SIGINT, SIG_IGN);
        });
        calc.start(app, {});
        QVERIFY(calc.waitForStarted(StartMs));
        const QString lock = dir.filePath("state/calc/session.json.lock");
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(lock), StartMs);
        QTest::qWait(500); // the window is up
        const pid_t pid = pid_t(calc.processId());
        QVERIFY2(pid > 0, "calc ended before the signal");
        QCOMPARE(::kill(pid, SIGHUP), 0);
        QCOMPARE(::kill(pid, SIGINT), 0);
        QVERIFY2(!calc.waitForFinished(2000), calc.readAll().constData());
        QCOMPARE(calc.state(), QProcess::Running);
        QVERIFY(QFileInfo::exists(lock));

        QCOMPARE(::kill(pid, SIGTERM), 0);
        QVERIFY(calc.waitForFinished(StartMs));
        const QByteArray out = calc.readAll();
        QCOMPARE(calc.exitStatus(), QProcess::NormalExit);
        QCOMPARE(calc.exitCode(), 0);
        QVERIFY2(out.contains("received SIGTERM, saving and quitting"), out.constData());
        QVERIFY2(!out.contains("SIGHUP") && !out.contains("SIGINT"), out.constData());
        QVERIFY(!QFileInfo::exists(lock));
    }

    // "calc --version" and "calc -v" print the version and quit at once,
    // without a window and without touching the state folder.
    void versionIsPrinted() {
        const QString app = QCoreApplication::applicationDirPath() + "/../calc";
        QVERIFY2(QFileInfo::exists(app), qPrintable("build the app first (bin/build): " + app));
        for (const QString &option : {QStringLiteral("--version"), QStringLiteral("-v")}) {
            QTemporaryDir dir;
            QVERIFY(dir.isValid());
            QProcess calc;
            calc.setProcessEnvironment(appEnvironment(dir));
            calc.start(app, {option});
            QVERIFY(calc.waitForFinished(StartMs));
            QCOMPARE(calc.exitStatus(), QProcess::NormalExit);
            QCOMPARE(calc.exitCode(), 0);
            const QByteArray out = calc.readAllStandardOutput();
            QVERIFY2(QRegularExpression("^calc \\d+\\.\\d+\\.\\d+\n$").match(QString::fromUtf8(out)).hasMatch(),
                     out.constData());
            QCOMPARE(calc.readAllStandardError(), QByteArray());
            QVERIFY(!QFileInfo::exists(dir.filePath("state")));
            QVERIFY(!QFileInfo::exists(dir.filePath("config")));
        }
    }
};

CALC_TEST(SingleWindowTests)
#include "test_session.moc"
