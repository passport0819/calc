#include <QtTest>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>

#include "aihelper.h"
#include "calcengine.h"
#include "fakeserver.h"
#include "notepad.h"
#include "qalc.h"
#include "testregistry.h"

// G154: several sheets in the notepad. Each sheet has its own text, its own
// names, its own "this time" answers and its own cursor; switching sheets
// finishes no line, so nothing goes to the AI or into the history.
class SheetTests : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;

    QString settings() const { return m_dir.filePath("settings.json"); }

    static QVariantMap line(const Notepad &pad, int i) { return pad.lines().value(i).toMap(); }
    static QString result(const Notepad &pad, int i) { return line(pad, i).value("result").toString(); }
    static QString state(const Notepad &pad, int i) { return line(pad, i).value("state").toString(); }

    // Lets the notepad's "decided once the event is over" checks run.
    static void settle() {
        for (int i = 0; i < 3; ++i)
            QCoreApplication::processEvents();
    }

    static QByteArray says(const QString &expression) {
        return completion(QStringLiteral(R"({"understood": true, "expression": "%1"})").arg(expression));
    }

private slots:
    // As in the AI tests: calc's calculator (with its currencies) is up
    // before the first line is read.
    void initTestCase() {
        QVERIFY(m_dir.isValid());
        Qalc::instance();
    }
    void init() { QFile::remove(m_dir.filePath("ai-cache.json")); }

    void startsWithOneSheet() {
        Notepad pad(settings());
        QCOMPARE(pad.sheets(), QStringList({"Sheet 1"}));
        QCOMPARE(pad.currentSheet(), 0);
        QVERIFY(pad.sheetIsEmpty(0));
        QVERIFY(!pad.sheetIsEmpty(1));
        QVERIFY(!pad.sheetIsEmpty(-1));
    }

    // A new sheet comes after the others, is empty and is the one shown; it
    // is named "Sheet N" with the smallest N no sheet has.
    void addSheetNamesTheSmallestFreeNumber() {
        Notepad pad(settings());
        pad.setText("1 + 1");
        QSignalSpy sheets(&pad, &Notepad::sheetsChanged);
        QSignalSpy saved(&pad, &Notepad::stateChanged);
        QCOMPARE(pad.addSheet(), 1);
        QCOMPARE(pad.sheets(), QStringList({"Sheet 1", "Sheet 2"}));
        QCOMPARE(pad.currentSheet(), 1);
        QCOMPARE(pad.text(), QString());
        QCOMPARE(pad.lines().size(), 1);
        QVERIFY(!sheets.isEmpty());
        QVERIFY(!saved.isEmpty());
        QVERIFY(pad.renameSheet(0, "Rent"));
        QCOMPARE(pad.addSheet(), 2);
        QCOMPARE(pad.sheets(), QStringList({"Rent", "Sheet 2", "Sheet 1"}));
        QCOMPARE(pad.addSheet(), 3);
        QCOMPARE(pad.sheets().last(), QString("Sheet 3"));
        // At most 20.
        while (pad.sheets().size() < Notepad::MaxSheets)
            QVERIFY(pad.addSheet() > 0);
        QCOMPARE(pad.sheets().size(), 20);
        const int current = pad.currentSheet();
        QCOMPARE(pad.addSheet(), -1);
        QCOMPARE(pad.sheets().size(), 20);
        QCOMPARE(pad.currentSheet(), current);
    }

    void eachSheetHasItsOwnText() {
        Notepad pad(settings());
        pad.setText("Miete = 850\nMiete × 12");
        QCOMPARE(result(pad, 1), QString("10,200"));
        pad.addSheet();
        pad.setText("2 + 3");
        QCOMPARE(result(pad, 0), QString("5"));
        QSignalSpy textChanged(&pad, &Notepad::textChanged);
        QVERIFY(pad.switchSheet(0));
        QCOMPARE(pad.text(), QString("Miete = 850\nMiete × 12"));
        QCOMPARE(pad.lines().size(), 2);
        QCOMPARE(result(pad, 1), QString("10,200"));
        QVERIFY(!textChanged.isEmpty());
        QVERIFY(pad.switchSheet(1));
        QCOMPARE(pad.text(), QString("2 + 3"));
        QCOMPARE(pad.lines().size(), 1);
        QCOMPARE(result(pad, 0), QString("5"));
        // The sheet shown already, or one that is not there: nothing.
        QVERIFY(!pad.switchSheet(1));
        QVERIFY(!pad.switchSheet(2));
        QVERIFY(!pad.switchSheet(-1));
        QCOMPARE(pad.currentSheet(), 1);
        // The export takes the sheet shown.
        QCOMPARE(pad.exportText("text"), QString("2 + 3  5\n"));
        pad.switchSheet(0);
        QVERIFY(pad.exportText("text").startsWith("Miete = 850"));
    }

    // A name defined on one sheet does not exist on another.
    void namesStayOnTheirSheet() {
        Notepad pad(settings());
        pad.setText("Miete = 850");
        pad.addSheet();
        pad.setText("Miete × 12");
        QVERIFY2(state(pad, 0) != "ok", qPrintable(state(pad, 0)));
        QVERIFY(result(pad, 0) != "10,200");
        pad.setText("Miete = 900\nMiete × 12");
        QCOMPARE(result(pad, 1), QString("10,800"));
        pad.switchSheet(0);
        pad.setText("Miete = 850\nMiete × 12");
        QCOMPARE(result(pad, 1), QString("10,200"));
        pad.switchSheet(1);
        QCOMPARE(result(pad, 1), QString("10,800"));
    }

    // Review F-008 of 03.12.2026: the references of two notepads never
    // meet, however many lines they have. Since 0.17.0 a line takes a slot
    // when it is calculated and gives it back.
    void referencesNeverOverlap() {
        Notepad a(settings());
        Notepad b(settings());
        const auto named = [](int count) {
            QStringList lines;
            for (int i = 0; i < count; ++i)
                lines << QString("n%1 = %1").arg(i);
            return lines.join('\n');
        };
        a.setText(named(40));
        b.setText(named(30));
        a.setText(named(60));
        a.addSheet();
        a.setText(named(20));
        QSet<int> taken;
        int lines = 0;
        const auto take = [&](const Notepad &pad) {
            for (int line = 0; line < pad.lines().size(); ++line, ++lines) {
                QVERIFY(pad.referenceSlot(line) >= 0);
                taken.insert(pad.referenceSlot(line));
            }
        };
        take(a);
        take(b);
        a.switchSheet(0);
        take(a);
        QCOMPARE(lines, 20 + 30 + 60);
        QCOMPARE(taken.size(), lines);
        // A line without a name keeps no value.
        a.setText("2 + 2\n3 + 3");
        QCOMPARE(a.referenceSlot(0), -1);
        QCOMPARE(a.referenceSlot(1), -1);
    }

    // Saving all sheets calculates them in a notepad of its own; the sheet
    // shown keeps its values when it is changed afterwards.
    void exportAllThenEditKeepsValues() {
        Notepad pad(settings());
        pad.setText("price = 10 €\nprice × 2");
        pad.addSheet();
        pad.setText("price = 99 €\nprice × 2");
        pad.switchSheet(0);
        QVERIFY(pad.exportAllText().contains("198 €"));
        pad.setText("price = 10 €\nprice × 2\nprice + 1 €");
        QCOMPARE(result(pad, 1), QString("20 €"));
        QCOMPARE(result(pad, 2), QString("11 €"));
    }

    // Review F-009 of 03.12.2026: where each line starts, after every kind
    // of change, as counted from the text.
    void lineStartsFollowEveryChange() {
        Notepad pad(settings());
        const auto check = [&pad](const QString &text, const char *what) {
            int pos = 0;
            const QStringList lines = text.split('\n');
            for (int i = 0; i < lines.size(); ++i) {
                QVERIFY2(pad.lineStart(i) == pos, qPrintable(QString("%1, line %2").arg(what).arg(i)));
                pos += int(lines.at(i).size()) + 1;
            }
            QCOMPARE(pad.lineStart(int(lines.size()) + 3), int(text.size()));
        };
        pad.setText("1 + 1\n\nprice = 10 €\nprice × 2");
        check("1 + 1\n\nprice = 10 €\nprice × 2", "setText");
        pad.edit("1 + 12\n\nprice = 10 €\nprice × 2", 6);
        check("1 + 12\n\nprice = 10 €\nprice × 2", "edit");
        pad.edit("1 + 12\n\n", 8);
        check("1 + 12\n\n", "edit shorter");
        pad.addSheet();
        check("", "new sheet");
        pad.setText("ab\ncd");
        check("ab\ncd", "second sheet");
        pad.switchSheet(0);
        check("1 + 12\n\n", "switched back");
    }

    // "This time" answers belong to their sheet; "always" answers to all.
    void answersStayOnTheirSheet() {
        QFile::remove(settings());
        Notepad pad(settings());
        pad.setText("1,000 + 1");
        QCOMPARE(state(pad, 0), QString("question"));
        pad.answer(0, "comma3", "thousands", false);
        QCOMPARE(result(pad, 0), QString("1,001"));
        pad.addSheet();
        pad.setText("1,000 + 1");
        QCOMPARE(state(pad, 0), QString("question"));
        pad.switchSheet(0);
        QCOMPARE(result(pad, 0), QString("1,001"));
        pad.switchSheet(1);
        QCOMPARE(state(pad, 0), QString("question"));
        pad.answer(0, "comma3", "thousands", true);
        QCOMPARE(result(pad, 0), QString("1,001"));
        pad.addSheet();
        pad.setText("2,000 + 1");
        QCOMPARE(result(pad, 0), QString("2,001"));
        pad.forget("comma3");
        QFile::remove(settings());
    }

    // The cursor of the sheet left is kept; the sheet shown says where its
    // own cursor goes (sheetSwitched), and its line is the cursor line.
    void eachSheetKeepsItsCursor() {
        Notepad pad(settings());
        pad.edit("1 + 1\n2 + 2\n3 + 3", 9);
        QCOMPARE(pad.cursorLine(), 1);
        QSignalSpy switched(&pad, &Notepad::sheetSwitched);
        QCOMPARE(pad.addSheet(9), 1);
        QCOMPARE(switched.size(), 1);
        QCOMPARE(switched.last().at(0).toInt(), 0);
        QCOMPARE(pad.cursorLine(), 0);
        pad.edit("4 + 4\n5 + 5", 11);
        QCOMPARE(pad.cursorLine(), 1);
        QVERIFY(pad.switchSheet(0, 3));
        QCOMPARE(switched.last().at(0).toInt(), 9);
        QCOMPARE(pad.cursorLine(), 1);
        QVERIFY(pad.switchSheet(1, 2));
        QCOMPARE(switched.last().at(0).toInt(), 3);
        QCOMPARE(pad.cursorLine(), 0);
        // Without a position, the one of the last change is kept.
        pad.edit("4 + 4\n5 + 5\n", 12);
        QVERIFY(pad.switchSheet(0));
        QVERIFY(pad.switchSheet(1, 0));
        QCOMPARE(switched.last().at(0).toInt(), 12);
        QCOMPARE(pad.cursorLine(), 2);
        // A position past the end of the text is the end.
        QVERIFY(pad.switchSheet(0, 999));
        QVERIFY(pad.switchSheet(1));
        QCOMPARE(switched.last().at(0).toInt(), 12);
    }

    void renameRules() {
        Notepad pad(settings());
        QSignalSpy saved(&pad, &Notepad::stateChanged);
        QVERIFY(pad.renameSheet(0, "  Holiday  "));
        QCOMPARE(pad.sheets(), QStringList({"Holiday"}));
        QVERIFY(!saved.isEmpty());
        // An empty title keeps the old one.
        QVERIFY(!pad.renameSheet(0, "   "));
        QVERIFY(!pad.renameSheet(0, ""));
        QCOMPARE(pad.sheets(), QStringList({"Holiday"}));
        // Line breaks and tabs become spaces; at most 40 characters.
        QVERIFY(pad.renameSheet(0, "Trip\nto\tRome"));
        QCOMPARE(pad.sheets().first(), QString("Trip to Rome"));
        QVERIFY(pad.renameSheet(0, QString(60, 'x')));
        QCOMPARE(pad.sheets().first(), QString(40, 'x'));
        // A character outside the BMP is not cut in half.
        QVERIFY(pad.renameSheet(0, QString(39, 'a') + QString::fromUtf8("😀")));
        QCOMPARE(pad.sheets().first(), QString(39, 'a'));
        QVERIFY(!pad.renameSheet(1, "None"));
        QVERIFY(!pad.renameSheet(-1, "None"));
        QCOMPARE(pad.sheets().size(), 1);
    }

    void closeRules() {
        Notepad pad(settings());
        // The last sheet cannot be closed.
        QVERIFY(!pad.closeSheet(0));
        pad.setText("1 + 1");
        pad.addSheet();
        pad.setText("2 + 2");
        pad.addSheet();
        pad.setText("3 + 3");
        QVERIFY(!pad.sheetIsEmpty(0));
        pad.addSheet();
        QVERIFY(pad.sheetIsEmpty(3));
        pad.setText("  \n ");
        QVERIFY(pad.sheetIsEmpty(3));
        QCOMPARE(pad.sheets(), QStringList({"Sheet 1", "Sheet 2", "Sheet 3", "Sheet 4"}));
        // Closing one that is not shown keeps the one shown.
        QVERIFY(pad.switchSheet(2));
        QVERIFY(pad.closeSheet(0));
        QCOMPARE(pad.sheets(), QStringList({"Sheet 2", "Sheet 3", "Sheet 4"}));
        QCOMPARE(pad.currentSheet(), 1);
        QCOMPARE(pad.text(), QString("3 + 3"));
        // Closing the one shown shows the next one, or the one before at the end.
        QSignalSpy switched(&pad, &Notepad::sheetSwitched);
        QVERIFY(pad.closeSheet(1));
        QCOMPARE(pad.sheets(), QStringList({"Sheet 2", "Sheet 4"}));
        QCOMPARE(pad.currentSheet(), 1);
        QCOMPARE(pad.text(), QString("  \n "));
        QCOMPARE(switched.size(), 1);
        QVERIFY(pad.closeSheet(1));
        QCOMPARE(pad.sheets(), QStringList({"Sheet 2"}));
        QCOMPARE(pad.currentSheet(), 0);
        QCOMPARE(pad.text(), QString("2 + 2"));
        QCOMPARE(result(pad, 0), QString("4"));
        QVERIFY(!pad.closeSheet(0));
        QVERIFY(!pad.closeSheet(5));
        // The freed number is given again.
        QCOMPARE(pad.addSheet(), 1);
        QCOMPARE(pad.sheets(), QStringList({"Sheet 2", "Sheet 1"}));
    }

    // 0.10.2: Ctrl+Shift+T brings closed sheets back, the last closed first,
    // at the place they had, with title and text; an empty sheet is not
    // kept, and nothing is kept past the run.
    void reopenBringsClosedSheetsBack() {
        Notepad pad(settings());
        QCOMPARE(pad.reopenSheet(), -1);
        pad.setText("1 + 1");
        QVERIFY(pad.renameSheet(0, "Rent"));
        pad.addSheet();
        pad.setText("2 + 2");
        pad.addSheet();
        // Typed on the sheet shown and not stored anywhere else yet; the
        // cursor was moved to the start since (F-002: it comes back there).
        pad.edit("3 + 3\n4 + 4", 11);
        QVERIFY(pad.closeSheet(2, 0));
        QVERIFY(pad.closeSheet(0));
        QCOMPARE(pad.sheets(), QStringList({"Sheet 1"}));
        QSignalSpy saved(&pad, &Notepad::stateChanged);
        QSignalSpy switched(&pad, &Notepad::sheetSwitched);
        QCOMPARE(pad.reopenSheet(), 0);
        QCOMPARE(pad.sheets(), QStringList({"Rent", "Sheet 1"}));
        QCOMPARE(pad.currentSheet(), 0);
        QCOMPARE(pad.text(), QString("1 + 1"));
        QCOMPARE(result(pad, 0), QString("2"));
        QVERIFY(!saved.isEmpty());
        QCOMPARE(switched.size(), 1);
        QCOMPARE(pad.reopenSheet(), 2);
        QCOMPARE(pad.sheets(), QStringList({"Rent", "Sheet 1", "Sheet 2"}));
        QCOMPARE(pad.text(), QString("3 + 3\n4 + 4"));
        QCOMPARE(result(pad, 0), QString("6"));
        QCOMPARE(pad.cursorLine(), 0);
        QCOMPARE(switched.last().value(0).toInt(), 0);
        QCOMPARE(pad.reopenSheet(), -1);
        QCOMPARE(pad.sheets().size(), 3);
        // An empty sheet is not worth bringing back.
        pad.addSheet();
        pad.setText(" \n ");
        QVERIFY(pad.closeSheet(3));
        QCOMPARE(pad.reopenSheet(), -1);
        // A sheet that closes the one before it in the list goes back where it was.
        QVERIFY(pad.switchSheet(1));
        QVERIFY(pad.closeSheet(1));
        QCOMPARE(pad.sheets(), QStringList({"Rent", "Sheet 2"}));
        QCOMPARE(pad.reopenSheet(), 1);
        QCOMPARE(pad.sheets(), QStringList({"Rent", "Sheet 1", "Sheet 2"}));
        QCOMPARE(pad.text(), QString("2 + 2"));
        // With MaxSheets open nothing comes back, and the closed one waits.
        pad.closeSheet(2);
        while (pad.sheets().size() < Notepad::MaxSheets)
            pad.addSheet();
        QCOMPARE(pad.reopenSheet(), -1);
        pad.closeSheet(pad.currentSheet());
        QCOMPARE(pad.reopenSheet(), 2);
        QCOMPARE(pad.text(), QString("3 + 3\n4 + 4"));
        // A notepad started anew has nothing to bring back.
        Notepad again(settings());
        QCOMPARE(again.reopenSheet(), -1);
    }

    // F-006 (review of 0.10.2): a reopened sheet keeps its "this time"
    // answers; only the last MaxSheets closed ones wait; canReopenSheet
    // (0.10.3, the "⋯" menu) says when one can come back.
    void reopenKeepsAnswersAndLimit() {
        QFile::remove(settings());
        Notepad pad(settings());
        QVERIFY(!pad.canReopenSheet());
        pad.setText("1,000 + 1");
        QCOMPARE(state(pad, 0), QString("question"));
        pad.answer(0, "comma3", "thousands", false);
        QCOMPARE(result(pad, 0), QString("1,001"));
        QSignalSpy sheets(&pad, &Notepad::sheetsChanged);
        pad.addSheet();
        QVERIFY(pad.closeSheet(0));
        QVERIFY(!sheets.isEmpty());
        QVERIFY(pad.canReopenSheet());
        QCOMPARE(pad.reopenSheet(), 0);
        QVERIFY(!pad.canReopenSheet());
        QCOMPARE(result(pad, 0), QString("1,001"));
        // The answer was this sheet's only: a new sheet asks again.
        pad.addSheet();
        pad.setText("1,000 + 1");
        QCOMPARE(state(pad, 0), QString("question"));
        // MaxSheets + 5 closed, one after the other: the last MaxSheets wait,
        // the newest first.
        for (int i = 0; i < Notepad::MaxSheets + 5; ++i) {
            pad.addSheet();
            pad.setText(QString::number(i) + " + 0");
            QVERIFY(pad.closeSheet(pad.currentSheet()));
        }
        QStringList back;
        while (pad.sheets().size() < Notepad::MaxSheets && pad.canReopenSheet()) {
            QVERIFY(pad.reopenSheet() >= 0);
            back << pad.text();
        }
        QCOMPARE(back.first(), QString::number(Notepad::MaxSheets + 4) + " + 0");
        QCOMPARE(pad.sheets().size(), Notepad::MaxSheets);
        // Full: one waits, but there is no room for it.
        QVERIFY(!pad.canReopenSheet());
        QCOMPARE(pad.reopenSheet(), -1);
        pad.closeSheet(pad.currentSheet());
        QVERIFY(pad.canReopenSheet());
        // cubic on 0.10.3: the waiting list itself keeps MaxSheets, the
        // newest; the oldest closed ones are gone. Each sheet brought back is
        // emptied and closed again, so there is always room and an emptied
        // sheet does not wait again.
        Notepad other(settings());
        for (int i = 0; i < Notepad::MaxSheets + 2; ++i) {
            other.addSheet();
            other.setText(QString::number(i));
            QVERIFY(other.closeSheet(other.currentSheet()));
        }
        QStringList reopened;
        while (other.reopenSheet() >= 0) {
            reopened << other.text();
            other.setText("");
            QVERIFY(other.closeSheet(other.currentSheet()));
        }
        QCOMPARE(reopened.size(), int(Notepad::MaxSheets));
        QCOMPARE(reopened.first(), QString::number(Notepad::MaxSheets + 1));
        QCOMPARE(reopened.last(), QString("2"));
        QVERIFY(!other.canReopenSheet());
        QFile::remove(settings());
    }

    // I-003 (review of 0.10.2): a state restored forgets the sheets closed
    // before it; they belonged to the notepad as it was.
    void restoreForgetsClosedSheets() {
        Notepad pad(settings());
        pad.setText("1 + 1");
        pad.addSheet();
        pad.setText("2 + 2");
        const QJsonObject saved = pad.saveState();
        QVERIFY(pad.closeSheet(0));
        QVERIFY(pad.canReopenSheet());
        QSignalSpy sheets(&pad, &Notepad::sheetsChanged);
        pad.restoreState(saved);
        QVERIFY(!sheets.isEmpty());
        QCOMPARE(pad.sheets(), QStringList({"Sheet 1", "Sheet 2"}));
        QVERIFY(!pad.canReopenSheet());
        QCOMPARE(pad.reopenSheet(), -1);
    }

    // F-006: sheets with nothing on them give an empty export; a sheet with
    // text between empty ones is the only one in it.
    void exportAllSkipsEmptySheets() {
        Notepad pad(settings());
        pad.setText("  \n");
        pad.addSheet();
        QCOMPARE(pad.exportAllText(), QString());
        pad.setText("2 + 3");
        pad.addSheet();
        const QString all = pad.exportAllText();
        QVERIFY(all.startsWith("## Sheet 2\n\n"));
        QVERIFY(all.contains("| `2 + 3` | 5 |"));
        QVERIFY(!all.contains("## Sheet 1") && !all.contains("## Sheet 3"));
    }

    // 0.10.2: every sheet with text into one Markdown file, a heading per
    // sheet, each sheet as "Save as …" would write it. The sheets not shown
    // are calculated for it without the AI, and the sheet shown stays as it
    // was: nothing is switched, nothing goes out.
    void exportAllSheets() {
        FakeServer server(200, says("N2 * N1%"));
        AiClient client(server.url());
        Notepad pad(settings());
        pad.setKeyStore([] { return QString("k"); }, [](const QString &) { return true; });
        pad.setAi(&client);
        // The same name on two sheets: calc keeps a name's value in a slot,
        // and the sheet shown must still find its own value afterwards.
        pad.setText("Miete = 850\nMiete × 12");
        QVERIFY(pad.renameSheet(0, "Rent *2026*"));
        pad.addSheet();
        pad.addSheet();
        // The sentence is the line being typed: it was never sent.
        const QString typed = "2 + 2\n19 Prozent Mehrwertsteuer auf 240";
        pad.edit(typed, int(typed.size()));
        pad.addSheet(int(typed.size()));
        pad.setText("Miete = 5\nMiete * 3");
        QCOMPARE(server.requests, 0);
        // What each sheet gives alone.
        pad.switchSheet(0);
        const QString rent = pad.exportText("markdown");
        pad.switchSheet(2);
        const QString sentence = pad.exportText("markdown");
        pad.switchSheet(3);
        const QString shown = pad.exportText("markdown");
        QVERIFY(rent.contains("10,200"));
        QVERIFY(shown.contains("| `Miete = 5` | 5 |"));
        QVERIFY(shown.contains("| `Miete * 3` | 15 |"));
        const int requests = server.requests;
        QSignalSpy switched(&pad, &Notepad::sheetSwitched);
        QSignalSpy text(&pad, &Notepad::textChanged);
        QSignalSpy sheets(&pad, &Notepad::sheetsChanged);
        const QVariantList before = pad.lines();
        const QString all = pad.exportAllText();
        QCOMPARE(all, QString("## Rent \\*2026\\*\n\n" + rent + "\n## Sheet 2\n\n" + sentence
                              + "\n## Sheet 3\n\n" + shown));
        // The sentence was not read by the AI for it.
        QVERIFY(!all.contains("45.6"));
        QVERIFY(all.contains("| `2 + 2` | 4 |"));
        QTest::qWait(200);
        QCOMPARE(server.requests, requests);
        QCOMPARE(switched.size(), 0);
        QCOMPARE(text.size(), 0);
        QCOMPARE(sheets.size(), 0);
        QCOMPARE(pad.currentSheet(), 3);
        QCOMPARE(pad.lines(), before);
        // Miete is still this sheet's 5 when typing goes on (not 850).
        const QString more = "Miete = 5\nMiete * 3\nMiete * 2";
        pad.edit(more, int(more.size()));
        QCOMPARE(result(pad, 2), QString("10"));
        QCOMPARE(result(pad, 1), QString("15"));
        // Saved as a file, whole.
        const QString path = m_dir.filePath("all sheets.md");
        QCOMPARE(pad.saveAllExport(QUrl::fromLocalFile(path)), QString());
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(file.readAll()), pad.exportAllText());
        QVERIFY(pad.saveAllExport(QUrl::fromLocalFile(m_dir.filePath("no/such/dir.md"))).startsWith("Could not save"));
        pad.setAi(nullptr);
    }

    // Leaving a sheet does not leave the line being typed: it does not go
    // into the history, and it is still being typed when the sheet comes
    // back (leaving it then puts it in, as on a single sheet).
    void switchPutsNothingIntoTheHistory() {
        CalcEngine calc;
        Notepad pad(settings());
        pad.setCalculator(&calc);
        pad.edit("2 + 3", 5);
        settle();
        QCOMPARE(calc.history().size(), 0);
        pad.addSheet(5);
        settle();
        QCOMPARE(calc.history().size(), 0);
        pad.edit("7 * 6", 5);
        pad.switchSheet(0, 5);
        settle();
        QCOMPARE(calc.history().size(), 0);
        QCOMPARE(pad.cursorLine(), 0);
        pad.edit("2 + 3\n", 6);
        settle();
        QCOMPARE(calc.history().size(), 1);
        QCOMPARE(calc.history().value(0).toMap().value("expression").toString(), QString("2 + 3"));
        // The other sheet's line is still being typed there.
        pad.switchSheet(1, 0);
        settle();
        QCOMPARE(calc.history().size(), 1);
        pad.setCursorLine(0);
        pad.edit("7 * 6\n", 6);
        settle();
        QCOMPARE(calc.history().size(), 2);
        QCOMPARE(calc.history().value(0).toMap().value("result").toString(), QString("42"));
        // A line finished by Enter right before a switch still goes in, once.
        pad.edit("7 * 6\n9 - 1", 11);
        pad.edit("7 * 6\n9 - 1\n", 12);
        pad.switchSheet(0, 6);
        settle();
        QCOMPARE(calc.history().size(), 3);
        QCOMPARE(calc.history().value(0).toMap().value("result").toString(), QString("8"));
        // Moving between sheets adds nothing more.
        for (int i = 0; i < 4; ++i) {
            pad.switchSheet(1, 12);
            pad.switchSheet(0, 6);
        }
        settle();
        QCOMPARE(calc.history().size(), 3);
        // A closed sheet's line being typed goes nowhere.
        pad.switchSheet(1, 12);
        pad.edit("7 * 6\n9 - 1\n5 * 5", 17);
        pad.closeSheet(1);
        settle();
        QCOMPARE(calc.history().size(), 3);
    }

    // A sentence being typed is not sent when the sheet is left, nor when
    // it comes back; it is once the line is left.
    void switchSendsNothingToTheAi() {
        FakeServer server(200, says("N2 * N1%"));
        AiClient client(server.url());
        Notepad pad(settings());
        pad.setKeyStore([] { return QString("k"); }, [](const QString &) { return true; });
        pad.setAi(&client);
        const QString sentence = "19 Prozent Mehrwertsteuer auf 240";
        pad.edit(sentence, int(sentence.size()));
        QVERIFY(line(pad, 0).value("aiHint").toBool());
        pad.addSheet(int(sentence.size()));
        pad.edit("1 + 1", 5);
        QTest::qWait(200);
        QCOMPARE(server.requests, 0);
        pad.switchSheet(0, 0);
        QTest::qWait(200);
        QCOMPARE(server.requests, 0);
        QCOMPARE(state(pad, 0), QString("error"));
        QVERIFY(line(pad, 0).value("aiHint").toBool());
        pad.edit(sentence + "\n", int(sentence.size()) + 1);
        QTRY_COMPARE(result(pad, 0), QString("45.6"));
        QCOMPARE(server.requests, 1);
        // The answer is kept for every sheet: back and forth, nothing goes out.
        pad.switchSheet(1, 5);
        pad.switchSheet(0, 0);
        QCOMPARE(result(pad, 0), QString("45.6"));
        QTest::qWait(200);
        QCOMPARE(server.requests, 1);
        pad.setAi(nullptr);
    }

    // Every sheet in the saved state; a state without sheets (0.9.0) is one
    // sheet called "Sheet 1".
    void stateHoldsEverySheet() {
        QFile::remove(settings());
        QJsonObject saved;
        {
            Notepad pad(settings());
            pad.setText("1,000 + 1\nMiete = 850");
            pad.answer(0, "comma3", "thousands", false);
            QVERIFY(pad.renameSheet(0, "Budget"));
            pad.addSheet(5);
            pad.edit("2 + 2\n3 + 3", 7);
            pad.addSheet(7);
            pad.switchSheet(1, 9);
            saved = pad.saveState();
        }
        const QJsonArray sheets = saved.value("sheets").toArray();
        QCOMPARE(sheets.size(), 3);
        QCOMPARE(saved.value("current").toInt(), 1);
        QCOMPARE(sheets.at(0).toObject().value("title").toString(), QString("Budget"));
        QCOMPARE(sheets.at(0).toObject().value("text").toString(), QString("1,000 + 1\nMiete = 850"));
        QCOMPARE(sheets.at(0).toObject().value("cursor").toInt(), 5);
        QCOMPARE(sheets.at(0).toObject().value("choices").toObject().value("1,000 + 1").toObject().value("comma3").toString(),
                 QString("thousands"));
        QCOMPARE(sheets.at(1).toObject().value("title").toString(), QString("Sheet 1"));
        QCOMPARE(sheets.at(1).toObject().value("text").toString(), QString("2 + 2\n3 + 3"));
        QCOMPARE(sheets.at(2).toObject().value("text").toString(), QString());

        Notepad again(settings());
        again.restoreState(saved);
        QCOMPARE(again.sheets(), QStringList({"Budget", "Sheet 1", "Sheet 2"}));
        QCOMPARE(again.currentSheet(), 1);
        QCOMPARE(again.text(), QString("2 + 2\n3 + 3"));
        QCOMPARE(result(again, 1), QString("6"));
        QCOMPARE(again.cursorLine(), 1);
        QSignalSpy switched(&again, &Notepad::sheetSwitched);
        again.switchSheet(0, 0);
        QCOMPARE(switched.last().at(0).toInt(), 5);
        QCOMPARE(result(again, 0), QString("1,001"));
        QCOMPARE(again.saveState(), [&] {
            QJsonObject s = saved;
            s["current"] = 0;
            QJsonArray a = s["sheets"].toArray();
            QJsonObject second = a.at(1).toObject();
            second["cursor"] = 0;
            a[1] = second;
            s["sheets"] = a;
            return s;
        }());
    }

    void stateOf090OpensAsOneSheet() {
        QFile::remove(settings());
        Notepad pad(settings());
        pad.restoreState(QJsonObject{{"text", "1,000 + 1\nMiete = 850\nMiete × 2"},
                                     {"choices", QJsonObject{{"1,000 + 1", QJsonObject{{"comma3", "thousands"}}}}}});
        QCOMPARE(pad.sheets(), QStringList({"Sheet 1"}));
        QCOMPARE(pad.currentSheet(), 0);
        QCOMPARE(pad.text(), QString("1,000 + 1\nMiete = 850\nMiete × 2"));
        QCOMPARE(result(pad, 0), QString("1,001"));
        QCOMPARE(result(pad, 2), QString("1,700"));
        const QJsonArray sheets = pad.saveState().value("sheets").toArray();
        QCOMPARE(sheets.size(), 1);
        QCOMPARE(sheets.at(0).toObject().value("title").toString(), QString("Sheet 1"));
        QCOMPARE(sheets.at(0).toObject().value("text").toString(), pad.text());
        // An empty state (no notepad saved yet) is one empty sheet.
        Notepad empty(settings());
        empty.restoreState(QJsonObject());
        QCOMPARE(empty.sheets(), QStringList({"Sheet 1"}));
        QCOMPARE(empty.text(), QString());
    }

    // What a hand-edited or damaged state holds is taken as far as it can
    // be: no sheet is dropped for a bad title or cursor.
    void stateWithOddValues() {
        Notepad pad(settings());
        pad.restoreState(QJsonObject{
            {"sheets", QJsonArray{QJsonObject{{"title", ""}, {"text", "1 + 1"}, {"cursor", -4}},
                                  7,
                                  QJsonObject{{"title", "  Long " + QString(50, 'y')}, {"text", "2 + 2"}, {"cursor", 99}},
                                  QJsonObject{{"title", "Sheet 1"}}}},
            {"current", 12}});
        QCOMPARE(pad.sheets().size(), 3);
        QCOMPARE(pad.sheets().at(0), QString("Sheet 2"));
        QCOMPARE(pad.sheets().at(1), ("Long " + QString(50, 'y')).left(40));
        QCOMPARE(pad.sheets().at(2), QString("Sheet 1"));
        QCOMPARE(pad.currentSheet(), 2);
        QCOMPARE(pad.text(), QString());
        QSignalSpy switched(&pad, &Notepad::sheetSwitched);
        pad.switchSheet(1, 0);
        QCOMPARE(switched.last().at(0).toInt(), 5);
        QCOMPARE(result(pad, 0), QString("4"));
        pad.switchSheet(0, 0);
        QCOMPARE(switched.last().at(0).toInt(), 0);
        // An empty list of sheets: the text beside it, as from 0.9.0.
        Notepad old(settings());
        old.restoreState(QJsonObject{{"sheets", QJsonArray{}}, {"text", "3 + 3"}});
        QCOMPARE(old.sheets(), QStringList({"Sheet 1"}));
        QCOMPARE(old.text(), QString("3 + 3"));
    }
};

CALC_TEST(SheetTests)
#include "test_sheets.moc"
