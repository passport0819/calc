#include <QtTest>

#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QUrl>

#include <sys/stat.h>

#include "aihelper.h"
#include "fakeserver.h"
#include "notepad.h"
#include "notepadimport.h"
#include "qalc.h"
#include "testregistry.h"

namespace {

void writeBytes(const QString &path, const QByteArray &data) {
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QCOMPARE(file.write(data), data.size());
}

QVariantMap lineOf(const Notepad &pad, int i) { return pad.lines().value(i).toMap(); }

// Lets the notepad's queued work (an AI request it would start) run.
void settleEvents() {
    for (int i = 0; i < 5; ++i)
        QCoreApplication::processEvents();
}

} // namespace

// G232 (E15): "Open …" in the notepad. A file calc saved comes back as the
// same lines in a new sheet named after the file; a file that is too large
// or not UTF-8 text opens nothing and says why.
class OpenFileTests : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;

    QString settings() const { return m_dir.filePath("settings.json"); }
    QUrl url(const QString &name) const { return QUrl::fromLocalFile(m_dir.filePath(name)); }

    // The lines of a notepad as "Save as …" sees them: calculated, saved
    // to `name`, opened again; the opened sheet's text.
    QString roundTrip(const QString &text, const QString &name) {
        Notepad pad(settings());
        pad.setText(text);
        pad.setCursorLine(0);
        const QString saved = pad.saveExport(url(name));
        if (!saved.isEmpty())
            return QStringLiteral("<save failed: %1>").arg(saved);
        const QString opened = pad.openFile(url(name));
        if (!opened.isEmpty())
            return QStringLiteral("<open failed: %1>").arg(opened);
        if (pad.sheets().size() != 2 || pad.currentSheet() != 1)
            return QStringLiteral("<no new sheet>");
        return pad.text();
    }

    static QString longLine() {
        QString line = QStringLiteral("1");
        for (int i = 0; i < 20; ++i)
            line += QStringLiteral(" + 1");
        return line;
    }

private slots:
    void initTestCase() {
        QVERIFY(m_dir.isValid());
        Qalc::instance();
    }

    // Text: the results calc wrote beside the lines are not read as text
    // again; lines with no result, notes, comments, empty lines, a line
    // with two spaces inside and one longer than the result column stay.
    void savedTextComesBackAsTheSameLines() {
        const QString text = QStringList{"Rent = 850", "Rent × 12", "# a note", "Groceries", "", "2 + 3",
                                         "5  + 1", "1 km in m", "5 +", longLine(), "total = Rent + 50  # with a comment"}
                                 .join('\n');
        // What "Save as …" wrote has the results in it.
        {
            Notepad pad(settings());
            pad.setText(text);
            QVERIFY(pad.saveExport(url("plan.txt")).isEmpty());
            QFile file(m_dir.filePath("plan.txt"));
            QVERIFY(file.open(QIODevice::ReadOnly));
            const QString written = QString::fromUtf8(file.readAll());
            QVERIFY2(written.contains("10,200") && written.contains("1,000 m"), qPrintable(written));
        }
        QCOMPARE(roundTrip(text, "plan.txt"), text);
    }

    void savedMarkdownComesBackAsTheSameLines() {
        const QString text = QStringList{"price = 4", "price × 2 # double", "a | b", "tick ` here", "`start",
                                         "", "``two``", "x \\| y", "  indented = 3", "Groceries"}
                                 .join('\n');
        QCOMPARE(roundTrip(text, "plan.md"), text);
    }

    // "Save all sheets as …": each sheet's lines under a comment with its
    // title, an empty line between two sheets, all in the one new sheet.
    void savedAllSheetsComeBackUnderTheirTitles() {
        Notepad pad(settings());
        pad.setText("Rent = 850\nRent × 12");
        pad.addSheet();
        pad.renameSheet(1, "Shop *list* #2");
        pad.setText("milk = 1.20 €\nmilk × 3");
        QVERIFY(pad.saveAllExport(url("all.md")).isEmpty());
        QCOMPARE(pad.openFile(url("all.md")), QString());
        QCOMPARE(pad.sheets(), QStringList({"Sheet 1", "Shop *list* #2", "all"}));
        QCOMPARE(pad.currentSheet(), 2);
        QCOMPARE(pad.text(), QString("# Sheet 1\nRent = 850\nRent × 12\n\n# Shop *list* #2\nmilk = 1.20 €\nmilk × 3"));
    }

    // A text file calc did not write keeps every number in it: only a
    // result that calc gets for the line again is taken off.
    void otherTextKeepsItsNumbers() {
        const QByteArray data = "Rent  850\n"
                                "5 + 3  9\n"
                                "Groceries:  20  30\n"
                                "| Line | Result |\n"
                                "| `2` | 3 |\n"
                                "notes  (see above)\n"
                                "5 + 3  8\n";
        writeBytes(m_dir.filePath("notes.txt"), data);
        Notepad pad(settings());
        QCOMPARE(pad.openFile(url("notes.txt")), QString());
        QCOMPARE(pad.text(), QString("Rent  850\n5 + 3  9\nGroceries:  20  30\n| Line | Result |\n| `2` | 3 |\n"
                                     "notes  (see above)\n5 + 3"));
        // A Markdown file that is not calc's table opens as it is.
        writeBytes(m_dir.filePath("other.md"), "# Plan\n\n| Line | Result |\n| --- | ---: |\n| 2 | 3 |\n");
        QCOMPARE(pad.openFile(url("other.md")), QString());
        QCOMPARE(pad.text(), QString("# Plan\n\n| Line | Result |\n| --- | ---: |\n| 2 | 3 |"));
    }

    // Review calc-2026-12-02-wip F-006: a line calc would ask about keeps the
    // column beside it unless one answer gives exactly that result.
    void aQuestionLineKeepsAColumnThatIsNoAnswer() {
        writeBytes(m_dir.filePath("two.txt"), "1,000  7\n");
        Notepad pad(settings());
        QCOMPARE(pad.openFile(url("two.txt")), QString());
        QCOMPARE(pad.text(), QString("1,000  7"));
    }

    // F-002: a line answered "this time" before saving, and a name of it
    // used below, come back without their results.
    void answeredLinesComeBackWithoutResults() {
        Notepad pad(settings());
        pad.setText("price = 1,000\nprice * 2");
        pad.answer(0, "comma3", "thousands", false);
        QCOMPARE(lineOf(pad, 1)["result"].toString(), QString("2,000"));
        QVERIFY(pad.saveExport(url("asked.txt")).isEmpty());
        QCOMPARE(pad.openFile(url("asked.txt")), QString());
        QCOMPARE(pad.text(), QString("price = 1,000\nprice * 2"));
    }

    // F-002: a date line saved on another day comes back without the date
    // or the number of days of that day.
    void dateLinesFromAnotherDay() {
        writeBytes(m_dir.filePath("dates.txt"), "today + 6 weeks  Friday, January 1, 2027\n"
                                                "heute - 24.12.2026  -40 days\n"
                                                "deadline  Friday, January 1, 2027\n"
                                                "2026-12-24 - heute  -5 days\n");
        Notepad pad(settings());
        QCOMPARE(pad.openFile(url("dates.txt")), QString());
        // CodeRabbit: also a date line calc asks about first.
        QCOMPARE(pad.text(), QString("today + 6 weeks\nheute - 24.12.2026\ndeadline  Friday, January 1, 2027\n"
                                     "2026-12-24 - heute"));
    }

    // Review calc-2026-12-03-reaudit F-019: the column beside a date line is
    // calc's result of another day only when it is of the kind the line
    // gives: a date for a date, days for days. A duration the user wrote
    // beside a date (a list of appointments) stays.
    void aDateKeepsWhatIsNotItsResult() {
        writeBytes(m_dir.filePath("plan.txt"), "24.12.2026  14 days\n"
                                               "today + 6 weeks  3 days\n"
                                               "today - 24.12.2026  Friday, January 1, 2027\n");
        Notepad pad(settings());
        QCOMPARE(pad.openFile(url("plan.txt")), QString());
        QCOMPARE(pad.text(), QString("24.12.2026  14 days\ntoday + 6 weeks  3 days\n"
                                     "today - 24.12.2026  Friday, January 1, 2027"));
    }

    // Pull request 5 (cubic): a calculation with fixed dates gives the same
    // number of days on every day, so a column beside it that calc does not
    // get stays; only a line that counts from today (a word for a day, or a
    // name of such a line) may have been saved on another day.
    void fixedDatesKeepAColumnThatIsNoResult() {
        writeBytes(m_dir.filePath("fixed.txt"), "24.12.2026 - 23.12.2026  999 days\n"
                                                "24.12.2026 + 1 Tag  Friday, January 1, 2027\n"
                                                "24.12.2026 - 1.12.2026  23 days\n"
                                                "deadline = today + 6 weeks  Friday, January 1, 2027\n"
                                                "deadline - 24.12.2026  8 days\n");
        Notepad pad(settings());
        QCOMPARE(pad.openFile(url("fixed.txt")), QString());
        QCOMPARE(pad.text(), QString("24.12.2026 - 23.12.2026  999 days\n"
                                     "24.12.2026 + 1 Tag  Friday, January 1, 2027\n"
                                     "24.12.2026 - 1.12.2026\n"
                                     "deadline = today + 6 weeks\n"
                                     "deadline - 24.12.2026"));
    }

    // CodeRabbit on that: what counts from today is the calculated part
    // (no comment), a line going on from the line above, and a name as a
    // whole word as long as it still names a line counting from today.
    void whatCountsFromToday() {
        writeBytes(m_dir.filePath("today.txt"), "today + 1 day  Saturday, January 2, 2027\n"
                                                "+ 1 day  Sunday, January 3, 2027\n"
                                                "\n"
                                                "24.12.2026 + 1 day # today  Monday, December 28, 2026\n"
                                                "deadline = today + 6 weeks  Friday, January 1, 2027\n"
                                                "deadline = 24.12.2026\n"
                                                "deadline + 1 day  Friday, January 1, 2027\n");
        Notepad pad(settings());
        QCOMPARE(pad.openFile(url("today.txt")), QString());
        QCOMPARE(pad.text(), QString("today + 1 day\n"
                                     "+ 1 day\n"
                                     "\n"
                                     "24.12.2026 + 1 day # today  Monday, December 28, 2026\n"
                                     "deadline = today + 6 weeks\n"
                                     "deadline = 24.12.2026\n"
                                     "deadline + 1 day  Friday, January 1, 2027"));
    }

    // G250 (0.14.0): weekdays and "in 3 Tagen" count from today, too.
    void newDateWordsCountFromToday() {
        writeBytes(m_dir.filePath("weekdays.txt"), "nächster Freitag  Friday, January 1, 2027\n"
                                                   "in 3 Tagen  Friday, January 1, 2027\n"
                                                   "3 days ago  Friday, January 1, 2027\n"
                                                   "übermorgen + 1 Tag  Friday, January 1, 2027\n"
                                                   "24.12.2026 + 1 Tag  Friday, January 1, 2027\n");
        Notepad pad(settings());
        QCOMPARE(pad.openFile(url("weekdays.txt")), QString());
        QCOMPARE(pad.text(), QString("nächster Freitag\n"
                                     "in 3 Tagen\n"
                                     "3 days ago\n"
                                     "übermorgen + 1 Tag\n"
                                     "24.12.2026 + 1 Tag  Friday, January 1, 2027"));
    }

    // Review calc-2026-12-05-wip-2 F-001: amounts of two digits and more,
    // and amounts glued to the unit, count from today, too.
    void longerAmountsCountFromToday() {
        writeBytes(m_dir.filePath("longer.txt"), "in 14 Tagen  Friday, January 1, 2027\n"
                                                 "vor 30 Tagen  Friday, January 1, 2027\n"
                                                 "in 3Tagen  Friday, January 1, 2027\n");
        Notepad pad(settings());
        QCOMPARE(pad.openFile(url("longer.txt")), QString());
        QCOMPARE(pad.text(), QString("in 14 Tagen\nvor 30 Tagen\nin 3Tagen"));
    }

    // F-005: a name that is spelled like a weekday holds its own date.
    void aNameLikeAWeekdayIsFixed() {
        writeBytes(m_dir.filePath("named.txt"), "Freitag = 24.12.2026\n"
                                                "Freitag + 1 Tag  Friday, January 1, 2027\n");
        Notepad pad(settings());
        QCOMPARE(pad.openFile(url("named.txt")), QString());
        QCOMPARE(pad.text(), QString("Freitag = 24.12.2026\nFreitag + 1 Tag  Friday, January 1, 2027"));
    }

    // CodeRabbit on that: also a name of several words ("Freitag Termin").
    void aNameOfSeveralWordsIsFixed() {
        writeBytes(m_dir.filePath("named2.txt"), "Freitag Termin = 24.12.2026\n"
                                                 "Freitag Termin + 1 Tag  Friday, January 1, 2027\n");
        Notepad pad(settings());
        QCOMPARE(pad.openFile(url("named2.txt")), QString());
        QCOMPARE(pad.text(), QString("Freitag Termin = 24.12.2026\nFreitag Termin + 1 Tag  Friday, January 1, 2027"));
    }

    // Pull request 5 (cubic): a note with the word "rates" beside a line
    // that calculates with no currency does not make the column calc's.
    void aNoteAboutRatesIsNoRateLine() {
        writeBytes(m_dir.filePath("rates.txt"), "2 + 2  10  (rates are stale)\n"
                                                "2 + 2  4  (rates are stale)\n");
        Notepad pad(settings());
        QCOMPARE(pad.openFile(url("rates.txt")), QString());
        QCOMPARE(pad.text(), QString("2 + 2  10  (rates are stale)\n2 + 2"));
    }

    // Pull request 5 (cubic, not confirmed): rows are decided again after a
    // row above got its column back, at most 20 times. A chain of names
    // needs one round, however long: a row that got its column back has no
    // value, and every row counting on it fails in the same calculation.
    void aLongChainOfNamesKeepsItsColumns() {
        QByteArray chain = "rowa = 1  2\n";
        const int rows = 26;
        for (int i = 1; i < rows; ++i)
            chain += "row" + QByteArray(1, char('a' + i)) + " = row" + QByteArray(1, char('a' + i - 1)) + " + 1  "
                     + QByteArray::number(i + 1) + "\n";
        writeBytes(m_dir.filePath("chain.txt"), chain);
        Notepad pad(settings());
        QCOMPARE(pad.openFile(url("chain.txt")), QString());
        chain.chop(1);
        QCOMPARE(pad.text(), QString::fromUtf8(chain));
    }

    // Review calc-2026-12-03-reaudit F-020: a file with a question in every
    // row held the window for minutes (2,000 rows: 66 s), each try of an
    // answer going through the sheet. The tries of a file have a budget of
    // lines gone through; a row beyond it keeps its column. Counted, not
    // timed: the first rows lose calc's result, the last keep it.
    void manyQuestionRowsHaveABudget() {
        const int rows = 1000;
        QVERIFY(qint64(rows) * rows > NotepadImport::MaxAnswerTryLines);
        const QLocale english(QLocale::English, QLocale::UnitedStates);
        QByteArray many;
        for (int i = 1; i <= rows; ++i)
            many += "1,000 + " + QByteArray::number(i) + "  " + english.toString(1000 + i).toUtf8() + "\n";
        writeBytes(m_dir.filePath("asks.txt"), many);
        Notepad pad(settings());
        QCOMPARE(pad.openFile(url("asks.txt")), QString());
        const QStringList lines = pad.text().split('\n');
        QCOMPARE(lines.size(), rows);
        QCOMPARE(lines.first(), QString("1,000 + 1"));
        QCOMPARE(lines.last(), QString("1,000 + 1000  2,000"));
    }

    // Windows line ends and a byte order mark are not part of the lines.
    void lineEndsAndByteOrderMark() {
        writeBytes(m_dir.filePath("win.txt"), "\xEF\xBB\xBF" "2 + 3\r\nRent = 850\r\n");
        Notepad pad(settings());
        QCOMPARE(pad.openFile(url("win.txt")), QString());
        QCOMPARE(pad.text(), QString("2 + 3\nRent = 850"));
        QCOMPARE(lineOf(pad, 1)["result"].toString(), QString("850"));
    }

    void titleIsTheFileName() {
        writeBytes(m_dir.filePath("Trip budget.v2.md"), "2 + 3\n");
        writeBytes(m_dir.filePath(".md"), "2 + 3\n4 + 4\n");
        Notepad pad(settings());
        QCOMPARE(pad.openFile(url("Trip budget.v2.md")), QString());
        QSignalSpy switched(&pad, &Notepad::sheetSwitched);
        QCOMPARE(pad.openFile(url(".md")), QString());
        QCOMPARE(pad.sheets(), QStringList({"Sheet 1", "Trip budget.v2", "Sheet 2"}));
        // The cursor at the end, ready to go on: on the last line of a file
        // with two, at the last character.
        QCOMPARE(pad.text(), QString("2 + 3\n4 + 4"));
        QCOMPARE(pad.cursorLine(), 1);
        QCOMPARE(switched.count(), 1);
        QCOMPARE(switched.last().at(0).toInt(), int(pad.text().size()));
    }

    // Too large, not UTF-8, not text, not there: a short note, nothing opened.
    void refusesWhatIsNotAText() {
        Notepad pad(settings());
        pad.setText("1 + 1");
        writeBytes(m_dir.filePath("big.txt"), QByteArray(NotepadImport::MaxBytes + 1, 'x'));
        writeBytes(m_dir.filePath("latin1.txt"), "Gr\xF6\xDF" "e = 5\n");
        writeBytes(m_dir.filePath("binary.txt"), QByteArray("5 + 3\0\x01", 7));
        QVERIFY(QDir(m_dir.path()).mkpath("folder.txt"));
        // Internal review I-04: a named pipe would block on open.
        QCOMPARE(::mkfifo(QFile::encodeName(m_dir.filePath("pipe.txt")).constData(), 0600), 0);
        const QList<QPair<QString, QString>> cases = {
            {"pipe.txt", "Could not open “pipe.txt”: not a regular file"},
            {"big.txt", "Could not open “big.txt”: larger than 1 MiB"},
            {"latin1.txt", "Could not open “latin1.txt”: not a UTF-8 text file"},
            {"binary.txt", "Could not open “binary.txt”: not a text file"},
            {"missing.txt", "Could not open “missing.txt”: no such file"},
            {"folder.txt", "Could not open “folder.txt”: it is a folder"},
        };
        for (const auto &c : cases) {
            QCOMPARE(pad.openFile(url(c.first)), c.second);
            QCOMPARE(pad.sheets(), QStringList({"Sheet 1"}));
            QCOMPARE(pad.text(), QString("1 + 1"));
        }
        QCOMPARE(pad.openFile(QUrl("https://example.org/plan.txt")), QString("Could not open: choose a file on this computer"));
        // Review calc-2026-12-02-wip F-008, F-009: more lines than a sheet
        // calculates in a few seconds are refused; 5,000 still open (the
        // user's choice, 02.12.2026).
        QByteArray many;
        for (int i = 0; i < NotepadImport::MaxLines; ++i)
            many += "# x\n";
        writeBytes(m_dir.filePath("long.txt"), many);
        writeBytes(m_dir.filePath("longer.txt"), many + "1 + 1\n");
        QCOMPARE(pad.openFile(url("longer.txt")), QString("Could not open “longer.txt”: more than 5,000 lines"));
        // CodeRabbit: empty lines at the end count too.
        writeBytes(m_dir.filePath("tail.txt"), "1" + QByteArray(NotepadImport::MaxLines + 1, '\n'));
        QCOMPARE(pad.openFile(url("tail.txt")), QString("Could not open “tail.txt”: more than 5,000 lines"));
        QCOMPARE(pad.sheets(), QStringList({"Sheet 1"}));
        QCOMPARE(pad.openFile(url("long.txt")), QString());
        QVERIFY(pad.closeSheet(1));
        // Exactly 1 MiB is still opened.
        writeBytes(m_dir.filePath("full.txt"), "# " + QByteArray(NotepadImport::MaxBytes - 2, 'x'));
        QCOMPARE(pad.openFile(url("full.txt")), QString());
        QCOMPARE(pad.sheets().size(), 2);
    }

    void notWhenAllSheetsAreOpen() {
        writeBytes(m_dir.filePath("one.txt"), "2 + 3\n");
        Notepad pad(settings());
        while (pad.sheets().size() < Notepad::MaxSheets)
            pad.addSheet();
        QCOMPARE(pad.openFile(url("one.txt")), QString("Could not open “one.txt”: 20 sheets are open; close one first"));
        QCOMPARE(pad.sheets().size(), Notepad::MaxSheets);
    }

    // The opened sheet is kept like any other: in the session and after a
    // restart, with its title.
    void openedSheetIsKeptInTheSession() {
        writeBytes(m_dir.filePath("kept.txt"), "Rent = 850\nRent × 2\n");
        QJsonObject state;
        {
            Notepad pad(settings());
            QSignalSpy saved(&pad, &Notepad::stateChanged);
            QCOMPARE(pad.openFile(url("kept.txt")), QString());
            QVERIFY(saved.count() >= 1);
            state = pad.saveState();
        }
        Notepad again(settings());
        again.restoreState(state);
        QCOMPARE(again.sheets(), QStringList({"Sheet 1", "kept"}));
        QCOMPARE(again.currentSheet(), 1);
        QCOMPARE(again.text(), QString("Rent = 850\nRent × 2"));
        QCOMPARE(lineOf(again, 1)["result"].toString(), QString("1,700"));
    }
};

CALC_TEST(OpenFileTests)

// G232 (E15), the privacy part: the lines of an opened file never go to the
// AI by themselves; a line changed after opening is a typed line.
class OpenFileAiTests : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;

    struct Setup {
        FakeServer server;
        AiClient client;
        Notepad pad;
        Setup(const QString &dir, const QByteArray &body)
            : server(200, body), client(server.url()), pad(dir + "/settings.json") {
            pad.setKeyStore([] { return QString("k"); }, [](const QString &) { return true; });
            pad.setAi(&client);
        }
        QVariantMap line(int i) const { return lineOf(pad, i); }
    };

    static QByteArray says(const QString &expression) {
        return completion(QStringLiteral(R"({"understood": true, "expression": "%1"})").arg(expression));
    }

    QUrl sentence() {
        writeBytes(m_dir.filePath("vat.txt"), "19 Prozent Mehrwertsteuer auf 240\n2 + 3\nnoch eine Zeile mit 7 Wörtern\n");
        return QUrl::fromLocalFile(m_dir.filePath("vat.txt"));
    }

private slots:
    void initTestCase() {
        QVERIFY(m_dir.isValid());
        Qalc::instance();
    }
    void init() { QFile::remove(m_dir.filePath("ai-cache.json")); }

    void linesFromAFileAreNotSent() {
        Setup s(m_dir.path(), says("N2 * N1%"));
        QVERIFY(s.pad.aiEnabled());
        QCOMPARE(s.pad.openFile(sentence()), QString());
        settleEvents();
        // The cursor leaves and comes back: still nothing goes out.
        s.pad.setCursorLine(0);
        s.pad.setCursorLine(1);
        s.pad.setCursorLine(3);
        settleEvents();
        for (const int i : {0, 2}) {
            QCOMPARE(s.line(i)["state"].toString(), QString("error"));
            QCOMPARE(s.line(i)["aiNote"].toString(), QString("not sent to the AI"));
            QVERIFY2(s.line(i)["message"].toString().contains("from a file"), qPrintable(s.line(i)["message"].toString()));
        }
        QCOMPARE(s.line(1)["result"].toString(), QString("5"));
        QCOMPARE(s.server.requests, 0);

        // A line changed after opening is asked about once it is left.
        QString text = s.pad.text();
        text.replace("auf 240", "auf 250");
        s.pad.edit(text, 10);
        s.pad.setCursorLine(1);
        QTRY_COMPARE(s.line(0)["state"].toString(), QString("ok"));
        QCOMPARE(s.line(0)["result"].toString(), QString("47.5"));
        QCOMPARE(s.server.requests, 1);
        // The other line from the file still is not.
        settleEvents();
        QCOMPARE(s.line(2)["aiNote"].toString(), QString("not sent to the AI"));
        QCOMPARE(s.server.requests, 1);
    }

    // Kept so across a restart, and when the sheet comes back.
    void stillNotSentAfterARestart() {
        QJsonObject state;
        {
            Setup s(m_dir.path(), says("N2 * N1%"));
            QCOMPARE(s.pad.openFile(sentence()), QString());
            s.pad.addSheet();
            s.pad.switchSheet(1);
            settleEvents();
            QCOMPARE(s.server.requests, 0);
            state = s.pad.saveState();
        }
        Setup again(m_dir.path(), says("N2 * N1%"));
        again.pad.restoreState(state);
        again.pad.setCursorLine(1);
        settleEvents();
        QCOMPARE(again.line(0)["aiNote"].toString(), QString("not sent to the AI"));
        QCOMPARE(again.server.requests, 0);
        // A sheet closed and brought back keeps it too.
        QVERIFY(again.pad.closeSheet(1));
        QVERIFY(again.pad.reopenSheet() >= 0);
        again.pad.setCursorLine(2);
        settleEvents();
        QCOMPARE(again.line(0)["aiNote"].toString(), QString("not sent to the AI"));
        QCOMPARE(again.server.requests, 0);
    }

    // Internal review 0.13.0 (I-01): a no-break space or a line or paragraph
    // separator in the file is changed by the editor (TextEdit hands back a
    // plain space and a line break). The first keystroke must not make the
    // file's lines count as typed.
    void editorSpacesAndSeparatorsAreNotAChange() {
        Setup s(m_dir.path(), says("N2 * N1%"));
        writeBytes(m_dir.filePath("web.txt"),
                   "19 Prozent\xC2\xA0Mehrwertsteuer auf 240\n"
                   "noch eine\xE2\x80\xA8Zeile mit 7 W\xC3\xB6rtern\xE2\x80\xA9und mehr Text hier\n");
        QCOMPARE(s.pad.openFile(QUrl::fromLocalFile(m_dir.filePath("web.txt"))), QString());
        settleEvents();
        // What the editor gives back, plus one typed character on a new line.
        QString edited = s.pad.text();
        edited.replace(QChar(0x00a0), QLatin1Char(' '));
        edited.replace(QChar(0x2028), QLatin1Char('\n'));
        edited.replace(QChar(0x2029), QLatin1Char('\n'));
        edited += QStringLiteral("\n2");
        s.pad.edit(edited, int(edited.size()));
        for (int i = 0; i < s.pad.lines().size() - 1; ++i)
            s.pad.setCursorLine(i);
        s.pad.setCursorLine(int(s.pad.lines().size()) - 1);
        settleEvents();
        QCOMPARE(s.server.requests, 0);
        QCOMPARE(s.line(0)["aiNote"].toString(), QString("not sent to the AI"));
    }

    // The same sentence typed in another sheet is asked about as always.
    void typedLinesStillGoOut() {
        Setup s(m_dir.path(), says("N2 * N1%"));
        s.pad.setText("19 Prozent Mehrwertsteuer auf 300\n");
        s.pad.setCursorLine(1);
        QTRY_COMPARE(s.line(0)["state"].toString(), QString("ok"));
        QCOMPARE(s.server.requests, 1);
    }
};

CALC_TEST(OpenFileAiTests)

// G231 (E14): the formula templates. Each one calculates in an empty sheet
// without an error line, with the result kept here.
class TemplateTests : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;

private slots:
    void initTestCase() {
        QVERIFY(m_dir.isValid());
        Qalc::instance();
    }

    void everyTemplateCalculates_data() {
        QTest::addColumn<QString>("title");
        QTest::addColumn<QString>("result");
        QTest::newRow("price per unit") << "Price per unit" << "9.98 €/kg";
        QTest::newRow("markup") << "Markup in percent" << "100 €";
        QTest::newRow("discount") << "Discount" << "102 €";
        QTest::newRow("vat") << "Gross and net with VAT" << "19 €";
        QTest::newRow("bill") << "Split a bill with tip" << "23.76 €";
        QTest::newRow("fuel") << "Fuel consumption l/100 km" << "7 L";
        QTest::newRow("wage") << "Hourly wage" << "20 €/h";
        QTest::newRow("change") << "Percent change" << "15 %";
        QTest::newRow("rule of three") << "Rule of three" << "12.50 €";
        QTest::newRow("interest") << "Interest for one year" << "175 €";
        QTest::newRow("margin") << "Margin in percent" << "20 %";
    }

    void everyTemplateCalculates() {
        QFETCH(QString, title);
        QFETCH(QString, result);
        Notepad pad(m_dir.filePath("settings.json"));
        const QVariantList all = pad.templates();
        QVariantMap found;
        for (const QVariant &t : all)
            if (t.toMap()["title"].toString() == title)
                found = t.toMap();
        QVERIFY2(!found.isEmpty(), qPrintable(title));
        const QVariantMap insert = pad.templateInsertion(int(all.indexOf(found)), 0);
        QCOMPARE(insert["start"].toInt(), 0);
        QCOMPARE(insert["end"].toInt(), 0);
        const QString text = insert["text"].toString();
        QCOMPARE(text, found["text"].toString());
        // The cursor below the last line: every line is finished.
        pad.setText(text + "\n");
        pad.setCursorLine(int(text.count('\n')) + 1);
        const QStringList lines = text.split('\n');
        for (int i = 0; i < lines.size(); ++i) {
            const QVariantMap map = lineOf(pad, i);
            QVERIFY2(map["state"].toString() == "ok",
                     qPrintable(QString("%1, line %2 “%3”: %4 %5").arg(title).arg(i).arg(lines.at(i),
                                    map["state"].toString(), map["message"].toString())));
        }
        QCOMPARE(lineOf(pad, int(lines.size()) - 1)["result"].toString(), result);
        // English names and example numbers, nothing else.
        for (const QString &line : lines)
            QVERIFY2(!line.contains("#"), qPrintable(line));
    }

    void listIsSmallAndSearchable() {
        Notepad pad(m_dir.filePath("settings.json"));
        const QVariantList all = pad.templates();
        QVERIFY2(all.size() >= 10 && all.size() <= 12, qPrintable(QString::number(all.size())));
        QStringList titles;
        for (const QVariant &t : all) {
            const QVariantMap map = t.toMap();
            QVERIFY(!map["title"].toString().isEmpty());
            QVERIFY(!map["keywords"].toString().isEmpty());
            QVERIFY(map["text"].toString().count('\n') >= 2);
            titles << map["title"].toString();
        }
        titles.removeDuplicates();
        QCOMPARE(titles.size(), all.size());
        QVERIFY(pad.templateInsertion(-1, 0).isEmpty());
        QVERIFY(pad.templateInsertion(int(all.size()), 0).isEmpty());
    }

    // PR #5 review: a margin is a share of the price, a markup a share of
    // the cost (25 % margin on 80 € is 106.67 €, 25 % markup is 100 €). No
    // template answers a search for "margin" (or "Marge") with a markup.
    void marginFindsNoMarkup() {
        Notepad pad(m_dir.filePath("settings.json"));
        for (const QVariant &t : pad.templates()) {
            const QVariantMap map = t.toMap();
            const QString words = map["title"].toString() + ' ' + map["keywords"].toString();
            if (!words.contains("markup", Qt::CaseInsensitive))
                continue;
            QVERIFY2(!words.contains("margin", Qt::CaseInsensitive) && !words.contains("marge", Qt::CaseInsensitive),
                     qPrintable(words));
        }
    }

    // A block of its own (review F-011 of 03.12.2026): in place of an empty
    // line, with an empty line to the lines above and below; after the
    // block with the cursor, never inside a block or a line.
    void insertsOnLinesOfTheirOwn() {
        Notepad pad(m_dir.filePath("settings.json"));
        const QString lines = pad.templates().value(2).toMap()["text"].toString();
        pad.setText("1 + 1\n\n2 + 2");
        // In the empty line 1, between two lines with text.
        QVariantMap r = pad.templateInsertion(2, 6);
        QCOMPARE(r["start"].toInt(), 6);
        QCOMPARE(r["end"].toInt(), 6);
        QCOMPARE(r["text"].toString(), "\n" + lines + "\n");
        QCOMPARE(r["cursor"].toInt(), 6 + 1 + int(lines.size()));
        // Cursor in the middle of "1 + 1": after its block.
        r = pad.templateInsertion(2, 2);
        QCOMPARE(r["start"].toInt(), 5);
        QCOMPARE(r["end"].toInt(), 5);
        QCOMPARE(r["text"].toString(), "\n\n" + lines);
        QCOMPARE(r["cursor"].toInt(), 5 + 2 + int(lines.size()));
        // At the end of the last line.
        r = pad.templateInsertion(2, 12);
        QCOMPARE(r["start"].toInt(), 12);
        QCOMPARE(r["text"].toString(), "\n\n" + lines);
        // An empty first line before a line with text.
        pad.setText("\n2 + 2");
        r = pad.templateInsertion(2, 0);
        QCOMPARE(r["start"].toInt(), 0);
        QCOMPARE(r["end"].toInt(), 0);
        QCOMPARE(r["text"].toString(), lines + "\n");
        QCOMPARE(r["cursor"].toInt(), int(lines.size()));
    }

    // Review F-011 of 03.12.2026: no result already in the sheet changes,
    // also not one of "+ 5 €" (the line above) or "sum" (the block).
    void resultsOfTheSheetStay() {
        Notepad pad(m_dir.filePath("settings.json"));
        const QString before = "price = 10 €\n+ 5 €\n\n1 €\n2 €\nsum\n\n10 €\n\n20 €\nsum";
        const QStringList wanted = {"10 €", "15 €", "1 €", "2 €", "3 €", "10 €", "20 €", "20 €"};
        // On "price", on "2 €", on the empty line before "20 €".
        for (const int position : {0, int(before.indexOf("2 €")), int(before.indexOf("\n\n20")) + 1}) {
            pad.setText(before);
            const QVariantMap r = pad.templateInsertion(2, position);
            QString text = before;
            text.replace(r["start"].toInt(), r["end"].toInt() - r["start"].toInt(), r["text"].toString());
            pad.setText(text + "\n");
            pad.setCursorLine(int(text.count('\n')) + 1);
            const QStringList lines = text.split('\n');
            QStringList got;
            QString templateResult;
            for (int i = 0; i < lines.size(); ++i) {
                const QString result = lineOf(pad, i)["result"].toString();
                if (lines.at(i) == "price2 - discount")
                    templateResult = result;
                else if (!lines.at(i).isEmpty() && !lines.at(i).startsWith("price2") && !lines.at(i).startsWith("discount"))
                    got << result;
            }
            const QString label = QString("at %1: %2").arg(position).arg(text);
            QVERIFY2(got == wanted, qPrintable(label + " | " + got.join(", ")));
            QVERIFY2(templateResult == "102 €", qPrintable(label + " | " + templateResult));
        }
    }

    // Review calc-2026-12-02-wip F-011: a name the sheet has already gets
    // another one in the template, so no line of the sheet changes.
    void namesOfTheSheetStayTheirs() {
        Notepad pad(m_dir.filePath("settings.json"));
        const QString before = "price = 10 €\nprice * 3\nPrice + 1 €";
        pad.setText(before);
        const QVariantMap r = pad.templateInsertion(2, 0); // "Discount": price, discount
        QString text = before;
        text.replace(r["start"].toInt(), r["end"].toInt() - r["start"].toInt(), r["text"].toString());
        QCOMPARE(text, QString("price = 10 €\nprice * 3\nPrice + 1 €\n\nprice2 = 120 €\ndiscount = 15 %\nprice2 - discount"));
        pad.setText(text + "\n");
        pad.setCursorLine(7);
        QCOMPARE(lineOf(pad, 1)["result"].toString(), QString("30 €"));
        QCOMPARE(lineOf(pad, 2)["result"].toString(), QString("11 €"));
        QCOMPARE(lineOf(pad, 6)["result"].toString(), QString("102 €"));
    }

    // A margin of its own (04.12.2026): found by "margin" and "Marge".
    void marginHasATemplate() {
        Notepad pad(m_dir.filePath("settings.json"));
        for (const QString &word : {QStringLiteral("margin"), QStringLiteral("Marge")}) {
            QStringList found;
            for (const QVariant &t : pad.templates()) {
                const QVariantMap map = t.toMap();
                if ((map["title"].toString() + ' ' + map["keywords"].toString()).contains(word, Qt::CaseInsensitive))
                    found << map["title"].toString();
            }
            QVERIFY2(found == QStringList{"Margin in percent"}, qPrintable(word + ": " + found.join(", ")));
        }
    }
};

CALC_TEST(TemplateTests)
#include "test_openfile.moc"
