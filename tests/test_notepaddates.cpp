#include <QTemporaryDir>
#include <QtTest>

#include "calcengine.h"
#include "datecalc.h"
#include "notepad.h"
#include "qalc.h"
#include "ratetable.h"
#include "testregistry.h"

// G233 (E16): dates in the notepad, calculated with the Date mode's own
// rules (DateCalc). A date plus or minus days, weeks, months or years is a
// date, shown as the Date mode shows one; a date minus a date is a number
// of days. "today", "tomorrow", "yesterday" and their German words count
// from RateTable::today(), which tests/main.cpp fixes at Nov 13, 2026.
// Spellings with two readings ("1/2/2026", "2026-12-24") are asked first,
// as before; only a line answered "a date" is calculated as one.
class NotepadDateTests : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;
    int m_files = 0;

    QString settings() { return m_dir.filePath(QStringLiteral("settings%1.json").arg(++m_files)); }

    static QVariantMap at(const Notepad &pad, int i) { return pad.lines().at(i).toMap(); }
    static QString state(const Notepad &pad, int i = 0) { return at(pad, i).value("state").toString(); }
    static QString result(const Notepad &pad, int i = 0) { return at(pad, i).value("result").toString(); }
    static QString message(const Notepad &pad, int i = 0) { return at(pad, i).value("message").toString(); }

private slots:
    void initTestCase() {
        QVERIFY(m_dir.isValid());
        Qalc::instance().loadRates(m_dir.filePath("qalculate"), {});
        QCOMPARE(RateTable::today(), QDate(2026, 11, 13));
    }

    // ---- a date and a duration, with the words for today ----

    void dateAndDuration_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("result");
        QTest::newRow("today + 6 weeks") << "today + 6 weeks" << "Friday, December 25, 2026";
        QTest::newRow("heute + 3 Tage") << "heute + 3 Tage" << "Monday, November 16, 2026";
        QTest::newRow("upper case") << "Heute + 3 TAGE" << "Monday, November 16, 2026";
        QTest::newRow("one day") << "today + 1 day" << "Saturday, November 14, 2026";
        QTest::newRow("tomorrow") << "tomorrow - 1 day" << "Friday, November 13, 2026";
        QTest::newRow("morgen") << "morgen + 1 Tag" << "Sunday, November 15, 2026";
        QTest::newRow("yesterday") << "yesterday + 1 week" << "Thursday, November 19, 2026";
        QTest::newRow("gestern") << "gestern + 1 Woche" << "Thursday, November 19, 2026";
        QTest::newRow("a month") << "today + 1 month" << "Sunday, December 13, 2026";
        QTest::newRow("Monate") << "heute + 1 Monat" << "Sunday, December 13, 2026";
        QTest::newRow("years back") << "heute - 2 Jahre" << "Wednesday, November 13, 2024";
        QTest::newRow("years and months") << "today + 1 year 2 months" << "Thursday, January 13, 2028";
        QTest::newRow("two steps") << "today + 1 week - 1 day" << "Thursday, November 19, 2026";
        QTest::newRow("minus sign") << "heute − 2 Jahre" << "Wednesday, November 13, 2024";
        QTest::newRow("duration first") << "6 weeks + today" << "Friday, December 25, 2026";
        QTest::newRow("no spaces") << "today+6 weeks" << "Friday, December 25, 2026";
        QTest::newRow("trailing =") << "today + 6 weeks =" << "Friday, December 25, 2026";
        QTest::newRow("label") << "Abgabe: heute + 3 Tage" << "Monday, November 16, 2026";
    }
    void dateAndDuration() {
        QFETCH(QString, text);
        QFETCH(QString, result);
        Notepad pad(settings());
        pad.setText(text);
        QCOMPARE(state(pad), QString("ok"));
        QCOMPARE(NotepadDateTests::result(pad), result);
        // Calculated by calc itself: nothing for the AI.
        QVERIFY(!at(pad, 0).contains("aiHint"));
    }

    // "read as" shows the dates the words stand for.
    void readAs() {
        Notepad pad(settings());
        pad.setText("heute + 3 Tage");
        QCOMPARE(at(pad, 0).value("readAs").toString(), QString("2026-11-13 + 3 days"));
    }

    // ---- a date minus a date ----

    void difference_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("result");
        QTest::newRow("tomorrow - today") << "morgen - heute" << "1 day";
        QTest::newRow("today - yesterday, English") << "today - yesterday" << "1 day";
        QTest::newRow("backwards") << "yesterday - tomorrow" << "-2 days";
        QTest::newRow("same") << "heute - heute" << "0 days";
    }
    void difference() {
        QFETCH(QString, text);
        QFETCH(QString, result);
        Notepad pad(settings());
        pad.setText(text);
        QCOMPARE(state(pad), QString("ok"));
        QCOMPARE(NotepadDateTests::result(pad), result);
    }

    // ---- typed dates: asked first, as before ----

    void typedDateIsAskedFirst_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("result");
        QTest::newRow("ISO minus days") << "2026-12-24 - 10 days" << "Monday, December 14, 2026";
        QTest::newRow("date - today") << "2026-12-24 - today" << "41 days";
        QTest::newRow("today - date") << "today - 2026-12-24" << "-41 days";
        QTest::newRow("day first") << "24/12/2026 - 10 Tage" << "Monday, December 14, 2026";
        QTest::newRow("day/month when both fit") << "1/2/2026 + 1 day" << "Monday, February 2, 2026";
        QTest::newRow("month first only when it must") << "12/31/2026 + 1 day" << "Friday, January 1, 2027";
        // The month ends of the Date mode: Jan 31 + 1 month is Feb 28.
        QTest::newRow("month end") << "2026-01-31 + 1 month" << "Saturday, February 28, 2026";
        QTest::newRow("month end back") << "2026-03-31 - 1 month" << "Saturday, February 28, 2026";
        QTest::newRow("a date alone") << "1/2/2026" << "Sunday, February 1, 2026";
    }
    void typedDateIsAskedFirst() {
        QFETCH(QString, text);
        QFETCH(QString, result);
        Notepad pad(settings());
        pad.setText(text);
        QCOMPARE(state(pad), QString("question"));
        QCOMPARE(at(pad, 0).value("questions").toList().value(0).toMap().value("key").toString(), QString("date"));
        pad.answer(0, "date", "date", false);
        QCOMPARE(state(pad), QString("ok"));
        QCOMPARE(NotepadDateTests::result(pad), result);
    }

    // The same rules as the Date mode, checked against DateCalc itself.
    void sameRulesAsTheDateMode() {
        Notepad pad(settings());
        pad.setText("2024-02-29 + 1 year 1 month 3 days\n2024-03-10 - 1 month 10 days");
        pad.answer(0, "date", "date", true);
        DateCalc dates;
        QCOMPARE(result(pad, 0), dates.formatDate(*DateCalc::addDuration(QDate(2024, 2, 29), 1, 1, 3)));
        QCOMPARE(result(pad, 1), dates.formatDate(*DateCalc::subtractDuration(QDate(2024, 3, 10), 0, 1, 10)));
        QCOMPARE(result(pad, 1), QString("Monday, January 29, 2024"));
    }

    // 0.13.0 (the user's choice, 02.12.2026): the German way of writing a
    // date, day.month.year, is a date without a question: a grouped number
    // has groups of three digits after its dots, a month at most two.
    void dottedDateIsADate_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("result");
        QTest::newRow("minus days") << "24.12.2026 - 10 Tage" << "Monday, December 14, 2026";
        QTest::newRow("minus today") << "24.12.2026 - heute" << "41 days";
        QTest::newRow("today minus") << "today - 24.12.2026" << "-41 days";
        QTest::newRow("one digit") << "1.2.2026 + 1 day" << "Monday, February 2, 2026";
        QTest::newRow("alone") << "24.12.2026" << "Thursday, December 24, 2026";
        QTest::newRow("two dates") << "24.12.2026 - 1.12.2026" << "23 days";
        QTest::newRow("label") << "Abgabe: 24.12.2026 + 2 Wochen" << "Thursday, January 7, 2027";
        // Review calc-2026-12-02-wip F-001: no spaces around + and -.
        QTest::newRow("tight minus") << "24.12.2026-heute" << "41 days";
        QTest::newRow("tight plus") << "24.12.2026+2 Wochen" << "Thursday, January 7, 2027";
        QTest::newRow("tight after") << "heute-24.12.2026" << "-41 days";
        QTest::newRow("tight minus sign") << "24.12.2026−10 Tage" << "Monday, December 14, 2026";
    }
    void dottedDateIsADate() {
        QFETCH(QString, text);
        QFETCH(QString, result);
        Notepad pad(settings());
        pad.setText(text);
        QCOMPARE(state(pad), QString("ok"));
        QCOMPARE(NotepadDateTests::result(pad), result);
    }
    void dottedDateThatIsNoDate() {
        Notepad pad(settings());
        pad.setText("31.02.2026 - heute\n1.000.000 + 1\n24.13.2026 + 1 Tag\n1.000.000-1");
        QCOMPARE(state(pad, 0), QString("error"));
        QCOMPARE(message(pad, 0), QString("“31.02.2026” is not a date"));
        QCOMPARE(state(pad, 1), QString("ok"));
        QCOMPARE(result(pad, 1), QString("1,000,001"));
        QVERIFY(state(pad, 2) != QLatin1String("ok"));
        QCOMPARE(result(pad, 3), QString("999,999"));
    }

    // Internal review 0.13.0 (I-02): a day that does not exist in its month,
    // answered "a date", is refused, never "0 days" or "Date out of Bound".
    void impossibleTypedDateIsRefused_data() {
        QTest::addColumn<QString>("text");
        QTest::newRow("difference") << "2026-02-31 - 2026-01-01";
        QTest::newRow("today minus") << "today - 31/04/2026";
        QTest::newRow("plus days") << "2026-02-31 + 1 day";
        QTest::newRow("29 February") << "2025-02-29 - today";
    }
    void impossibleTypedDateIsRefused() {
        QFETCH(QString, text);
        Notepad pad(settings());
        pad.setText(text);
        if (state(pad) == QLatin1String("question"))
            pad.answer(0, "date", "date", false);
        QCOMPARE(state(pad), QString("error"));
        QVERIFY2(message(pad).contains("is not a date"), qPrintable(message(pad)));
    }

    // Review calc-2026-12-02-wip F-012: a typed day outside the Date mode's
    // range (1601 to 9999) is refused as there, also in a difference.
    void typedDateOutsideTheRange() {
        Notepad pad(settings());
        pad.setText("01.01.1601 - 31.12.1600\n01.01.1601 - 01.01.1601\n31.12.9999 - 01.01.1601");
        QCOMPARE(state(pad, 0), QString("error"));
        QCOMPARE(message(pad, 0), QString("Date out of Bound"));
        QCOMPARE(result(pad, 1), QString("0 days"));
        QCOMPARE(state(pad, 2), QString("ok"));
    }

    // Review calc-2026-12-02-wip F-003: a date from the history goes into a
    // line as day.month.year, which the notepad reads back as that date.
    void dateFromTheHistoryReadsBack() {
        CalcEngine calc;
        Notepad pad(settings());
        pad.setCalculator(&calc);
        QSignalSpy inserted(&pad, &Notepad::insertRequested);
        pad.setText("today + 6 weeks");
        const QString shown = result(pad);
        calc.addNotepadEntry("today + 6 weeks", shown, QString());
        QVERIFY(pad.insertHistory(0));
        const QString text = inserted.constFirst().constFirst().toString();
        QCOMPARE(text, QString("25.12.2026"));
        pad.setText(text + "\n" + text + " + 1 day");
        QCOMPARE(result(pad, 0), shown);
        QCOMPARE(result(pad, 1), QString("Saturday, December 26, 2026"));
    }

    // Review calc-2026-12-02-wip F-010: after midnight every line counts from
    // the new day, also one above the line that is changed.
    void aNewDayCountsForEveryLine() {
        const QDate before = RateTable::today();
        Notepad pad(settings());
        const QString text = "deadline = today + 3 days\ndeadline - today";
        pad.setText(text);
        QCOMPARE(result(pad, 1), QString("3 days"));
        RateTable::setToday(before.addDays(1));
        pad.edit(text + " =", int(text.size()) + 2);
        const QString after = result(pad, 1);
        // The line above the change shows the new day (pull request 5,
        // cubic: "3 days" alone holds on both days).
        const QString deadline = result(pad, 0);
        RateTable::setToday(before);
        QCOMPARE(after, QString("3 days"));
        QCOMPARE(deadline, QString("Tuesday, November 17, 2026"));
    }

    // Pull request 5 (cubic): parentheses around a date alone change
    // nothing: the line asked about "(2026-12-24)" and answered "a date"
    // calculates with it.
    void aDateInParentheses_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("result");
        QTest::newRow("typed") << "(2026-12-24) + 1 day" << "Friday, December 25, 2026";
        QTest::newRow("dotted") << "(24.12.2026) + 1 Tag" << "Friday, December 25, 2026";
        QTest::newRow("word") << "(heute) + 3 Tage" << "Monday, November 16, 2026";
        QTest::newRow("both") << "(24.12.2026) - (heute)" << "41 days";
        QTest::newRow("second") << "today - (24.12.2026)" << "-41 days";
    }
    void aDateInParentheses() {
        QFETCH(QString, text);
        QFETCH(QString, result);
        Notepad pad(settings());
        pad.setText(text);
        if (state(pad) == QLatin1String("question"))
            pad.answer(0, "date", "date", false);
        QCOMPARE(state(pad), QString("ok"));
        QCOMPARE(NotepadDateTests::result(pad), result);
    }
    // A word for a day in parentheses beside other words stays what it was.
    void aWordInParenthesesIsNoDate() {
        Notepad pad(settings());
        pad.setText("Einkauf (heute)\n(heute)");
        QCOMPARE(state(pad, 0), QString("note"));
        QCOMPARE(state(pad, 1), QString("note"));
    }

    // Internal review 0.13.0 (I-03): leading zeros do not make an amount large.
    void leadingZerosInAnAmount() {
        Notepad pad(settings());
        pad.setText("today + 0000001 day\ntoday + 1 day");
        QCOMPARE(state(pad, 0), QString("ok"));
        QCOMPARE(result(pad, 0), result(pad, 1));
    }

    // Answered as a calculation, the line is what it was before.
    void typedDateAnsweredAsACalculation() {
        Notepad pad(settings());
        pad.setText("2026-12-24 - 10");
        pad.answer(0, "date", "calculation", false);
        QCOMPARE(state(pad), QString("ok"));
        QCOMPARE(result(pad), QString("1,980"));
    }

    // ---- what is not a date calculation ----

    void notADateCalculation_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("state");
        // A word alone stays a note: "Heute" as a heading.
        QTest::newRow("heute") << "heute" << "note";
        QTest::newRow("Morgen") << "Morgen" << "note";
        QTest::newRow("a sentence") << "heute einkaufen" << "note";
    }
    void notADateCalculation() {
        QFETCH(QString, text);
        QFETCH(QString, state);
        Notepad pad(settings());
        pad.setText(text);
        QCOMPARE(NotepadDateTests::state(pad), state);
    }

    // A date with a plain number, times or divided: no guess, a message.
    void dateWithoutAUnit() {
        Notepad pad(settings());
        pad.setText("today + 5\n2026-02-01 + 5");
        QCOMPARE(state(pad, 0), QString("error"));
        QCOMPARE(message(pad, 0), QString("“today” is a date: add or subtract days, weeks, months or years"));
        pad.answer(1, "date", "date", false);
        QCOMPARE(state(pad, 1), QString("error"));
        QCOMPARE(message(pad, 1), QString("“2026-02-01” is a date: add or subtract days, weeks, months or years"));
        QVERIFY(!at(pad, 1).contains("aiHint"));
    }

    void outOfBound() {
        Notepad pad(settings());
        pad.setText("today + 9000 years");
        QCOMPARE(state(pad), QString("error"));
        QCOMPARE(message(pad), QString("Date out of Bound"));
    }

    // ---- names ----

    void namedDate() {
        Notepad pad(settings());
        pad.setText("deadline = today + 6 weeks\ndeadline - today\ndeadline + 2 days\ndeadline - 1 month\ntoday - deadline");
        QCOMPARE(result(pad, 0), QString("Friday, December 25, 2026"));
        QCOMPARE(result(pad, 1), QString("42 days"));
        QCOMPARE(result(pad, 2), QString("Sunday, December 27, 2026"));
        QCOMPARE(result(pad, 3), QString("Wednesday, November 25, 2026"));
        QCOMPARE(result(pad, 4), QString("-42 days"));
        QCOMPARE(at(pad, 1).value("readAs").toString(), QString("deadline − 2026-11-13"));
    }

    // A name for a typed date, and two names.
    void namedTypedDates() {
        Notepad pad(settings());
        pad.setText("Start = 2026-12-01\nEnde = Start + 3 Wochen\nEnde - Start");
        pad.answer(0, "date", "date", false);
        QCOMPARE(result(pad, 0), QString("Tuesday, December 1, 2026"));
        QCOMPARE(result(pad, 1), QString("Tuesday, December 22, 2026"));
        QCOMPARE(result(pad, 2), QString("21 days"));
    }

    // A difference is a number of days: a name for it calculates on ("Dauer * 8 h").
    void namedDifference() {
        Notepad pad(settings());
        pad.setText("Dauer = morgen - gestern\nDauer * 8 h");
        QCOMPARE(result(pad, 0), QString("2 days"));
        QCOMPARE(state(pad, 1), QString("ok"));
        QCOMPARE(result(pad, 1), QString("16 h"));
    }

    // A date used where a number is wanted says so, never a stale value.
    void namedDateAsANumber() {
        Notepad pad(settings());
        pad.setText("deadline = today + 6 weeks\ndeadline * 2");
        QCOMPARE(state(pad, 1), QString("error"));
        QCOMPARE(message(pad, 1), QString("“deadline” is a date: add or subtract days, weeks, months or years"));
    }

    // A changed date reaches the lines below.
    void changedDateReachesBelow() {
        Notepad pad(settings());
        pad.setText("deadline = today + 6 weeks\ndeadline - today");
        QCOMPARE(result(pad, 1), QString("42 days"));
        pad.setText("deadline = today + 7 weeks\ndeadline - today");
        QCOMPARE(result(pad, 1), QString("49 days"));
    }

    // "+ 3 days" carries on from a date above.
    void carriesOnFromADateAbove() {
        Notepad pad(settings());
        pad.setText("today + 1 week\n+ 3 days");
        QCOMPARE(result(pad, 0), QString("Friday, November 20, 2026"));
        QCOMPARE(state(pad, 1), QString("ok"));
        QCOMPARE(result(pad, 1), QString("Monday, November 23, 2026"));
    }

    // ---- G248 (0.14.0): weekdays, the day after tomorrow ----
    // Today in the tests is Friday, November 13, 2026.

    void weekdays_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("result");
        // "next": after today, so next Friday on a Friday is in a week.
        QTest::newRow("nächster Freitag") << "nächster Freitag" << "Friday, November 20, 2026";
        QTest::newRow("next friday") << "next friday" << "Friday, November 20, 2026";
        QTest::newRow("nächsten Montag") << "nächsten Montag" << "Monday, November 16, 2026";
        QTest::newRow("Next Monday") << "Next Monday" << "Monday, November 16, 2026";
        QTest::newRow("kommenden Mittwoch") << "kommenden Mittwoch" << "Wednesday, November 18, 2026";
        QTest::newRow("coming sunday") << "coming sunday" << "Sunday, November 15, 2026";
        // "last": before today.
        QTest::newRow("letzter Freitag") << "letzter Freitag" << "Friday, November 6, 2026";
        QTest::newRow("last monday") << "last monday" << "Monday, November 9, 2026";
        QTest::newRow("vorigen Donnerstag") << "vorigen Donnerstag" << "Thursday, November 12, 2026";
        QTest::newRow("letzten Samstag") << "letzten Samstag" << "Saturday, November 7, 2026";
        // "this" and the weekday alone: today, or else the next one.
        QTest::newRow("diesen Freitag") << "diesen Freitag" << "Friday, November 13, 2026";
        QTest::newRow("this tuesday") << "this tuesday" << "Tuesday, November 17, 2026";
        QTest::newRow("Freitag + 1 Woche") << "Freitag + 1 Woche" << "Friday, November 20, 2026";
        QTest::newRow("monday + 1 day") << "monday + 1 day" << "Tuesday, November 17, 2026";
        QTest::newRow("Sonnabend") << "Sonnabend + 0 Tage" << "Saturday, November 14, 2026";
        QTest::newRow("short Mo") << "nächster Mo" << "Monday, November 16, 2026";
        QTest::newRow("short fri") << "next fri" << "Friday, November 20, 2026";
        QTest::newRow("with a duration") << "nächster Freitag + 2 Wochen" << "Friday, December 4, 2026";
        QTest::newRow("label") << "Treffen: nächster Dienstag" << "Tuesday, November 17, 2026";
        // The day after tomorrow, the day before yesterday.
        QTest::newRow("übermorgen") << "übermorgen + 1 Tag" << "Monday, November 16, 2026";
        QTest::newRow("vorgestern") << "vorgestern + 1 Tag" << "Thursday, November 12, 2026";
    }
    void weekdays() {
        QFETCH(QString, text);
        QFETCH(QString, result);
        Notepad pad(settings());
        pad.setText(text);
        QCOMPARE(state(pad), QString("ok"));
        QCOMPARE(NotepadDateTests::result(pad), result);
        QVERIFY(!at(pad, 0).contains("aiHint"));
    }

    // A weekday minus today is a number of days.
    void weekdayDifference() {
        Notepad pad(settings());
        pad.setText("nächster Montag - heute");
        QCOMPARE(result(pad), QString("3 days"));
    }

    void weekdayReadAs() {
        Notepad pad(settings());
        pad.setText("nächster Freitag + 1 Tag\nin 3 Tagen\n3 days ago");
        QCOMPARE(at(pad, 0).value("readAs").toString(), QString("2026-11-20 + 1 day"));
        QCOMPARE(at(pad, 1).value("readAs").toString(), QString("2026-11-13 + 3 days"));
        QCOMPARE(at(pad, 2).value("readAs").toString(), QString("2026-11-13 − 3 days"));
    }

    // A weekday or a word for a day alone stays a note, as "heute" does
    // (a heading in a diary); "Freitag einkaufen" too.
    void weekdayNotes_data() {
        QTest::addColumn<QString>("text");
        QTest::newRow("Freitag") << "Freitag";
        QTest::newRow("monday") << "monday";
        QTest::newRow("übermorgen") << "übermorgen";
        QTest::newRow("a sentence") << "Freitag einkaufen";
        QTest::newRow("next alone") << "nächster";
        QTest::newRow("in a sentence") << "nächster Freitag Zahnarzt";
    }
    void weekdayNotes() {
        QFETCH(QString, text);
        Notepad pad(settings());
        pad.setText(text);
        QCOMPARE(state(pad), QString("note"));
    }

    // A name holding a weekday date counts below.
    void namedWeekday() {
        Notepad pad(settings());
        pad.setText("Termin = nächster Freitag\nTermin - heute");
        QCOMPARE(result(pad, 0), QString("Friday, November 20, 2026"));
        QCOMPARE(result(pad, 1), QString("7 days"));
    }

    // ---- G249 (0.14.0): "in 3 Tagen", "vor 3 Tagen", "3 days ago" ----

    void fromToday_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("result");
        QTest::newRow("in 3 Tagen") << "in 3 Tagen" << "Monday, November 16, 2026";
        QTest::newRow("in 2 Wochen") << "in 2 Wochen" << "Friday, November 27, 2026";
        QTest::newRow("in 1 Jahr 2 Monaten") << "in 1 Jahr 2 Monaten" << "Thursday, January 13, 2028";
        QTest::newRow("in 3 days") << "in 3 days" << "Monday, November 16, 2026";
        QTest::newRow("In 1 week") << "In 1 week" << "Friday, November 20, 2026";
        QTest::newRow("in a month") << "in 1 month" << "Sunday, December 13, 2026";
        QTest::newRow("vor 3 Tagen") << "vor 3 Tagen" << "Tuesday, November 10, 2026";
        QTest::newRow("vor 2 Jahren") << "vor 2 Jahren" << "Wednesday, November 13, 2024";
        QTest::newRow("3 days ago") << "3 days ago" << "Tuesday, November 10, 2026";
        QTest::newRow("1 week ago") << "1 week ago" << "Friday, November 6, 2026";
        QTest::newRow("carries on") << "in 3 Tagen + 1 Woche" << "Monday, November 23, 2026";
        QTest::newRow("label") << "Frist: in 2 Wochen" << "Friday, November 27, 2026";
    }
    void fromToday() {
        QFETCH(QString, text);
        QFETCH(QString, result);
        Notepad pad(settings());
        pad.setText(text);
        QCOMPARE(state(pad), QString("ok"));
        QCOMPARE(NotepadDateTests::result(pad), result);
        QVERIFY(!at(pad, 0).contains("aiHint"));
    }

    // "in 2 Wochen" minus today is a number of days.
    void fromTodayDifference() {
        Notepad pad(settings());
        pad.setText("in 2 Wochen - heute");
        QCOMPARE(result(pad), QString("14 days"));
    }

    // "in" as a conversion stays one.
    void conversionsStay() {
        Notepad pad(settings());
        pad.setText("5 km in m\n1 Tag in h\n2 days in hours");
        QCOMPARE(state(pad, 0), QString("ok"));
        QCOMPARE(result(pad, 0), QString("5,000 m"));
        QCOMPARE(state(pad, 1), QString("ok"));
        QVERIFY2(!at(pad, 1).contains("dateLine"), qPrintable(result(pad, 1)));
        QCOMPARE(state(pad, 2), QString("ok"));
        QVERIFY2(!at(pad, 2).contains("dateLine"), qPrintable(result(pad, 2)));
    }

    // The new words follow midnight like "today".
    void weekdaysFollowANewDay() {
        const QDate before = RateTable::today();
        Notepad pad(settings());
        const QString text = "nächster Freitag\nin 3 Tagen";
        pad.setText(text);
        RateTable::setToday(before.addDays(1)); // Saturday, November 14
        pad.edit(text + " ", int(text.size()) + 1);
        const QString friday = result(pad, 0), inThree = result(pad, 1);
        RateTable::setToday(before);
        QCOMPARE(friday, QString("Friday, November 20, 2026"));
        QCOMPARE(inThree, QString("Tuesday, November 17, 2026"));
    }

    // Review calc-2026-12-05-wip-2 F-002: "in 3 Tagen", "vor 3 Tagen" and
    // "3 days ago" are one date wherever they stand, also right of a minus
    // and after a duration.
    void fromTodayIsOneDate_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("result");
        QTest::newRow("date - in") << "24.12.2026 - in 3 Tagen" << "38 days";
        QTest::newRow("heute - vor") << "heute - vor 3 Tagen" << "3 days";
        QTest::newRow("today - ago") << "today - 3 days ago" << "3 days";
        QTest::newRow("in - in") << "in 2 Wochen - in 3 Tagen" << "11 days";
        // A month on from tomorrow, not tomorrow from a month on.
        QTest::newRow("duration + in") << "1 Monat + in 1 Tag" << "Monday, December 14, 2026";
    }
    void fromTodayIsOneDate() {
        QFETCH(QString, text);
        QFETCH(QString, result);
        Notepad pad(settings());
        pad.setText(text);
        QCOMPARE(state(pad), QString("ok"));
        QCOMPARE(NotepadDateTests::result(pad), result);
    }

    // F-003: a word after the duration makes the line a note, as after
    // "nächster Freitag".
    void fromTodayInASentence_data() {
        QTest::addColumn<QString>("text");
        QTest::newRow("in") << "in 3 Tagen Zahnarzt";
        QTest::newRow("vor") << "vor 2 Wochen angerufen";
    }
    void fromTodayInASentence() {
        QFETCH(QString, text);
        Notepad pad(settings());
        pad.setText(text);
        QVERIFY2(state(pad) != QString("error") || !message(pad).contains("is a date"), qPrintable(message(pad)));
        QVERIFY(!at(pad, 0).contains("dateLine"));
    }

    // F-004: parentheses around the new phrases change nothing.
    void newPhrasesInParentheses_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("result");
        QTest::newRow("weekday") << "(nächster Freitag) + 1 Tag" << "Saturday, November 21, 2026";
        QTest::newRow("in") << "(in 3 Tagen) + 1 Woche" << "Monday, November 23, 2026";
        QTest::newRow("ago") << "(3 days ago) + 1 week" << "Tuesday, November 17, 2026";
    }
    void newPhrasesInParentheses() {
        QFETCH(QString, text);
        QFETCH(QString, result);
        Notepad pad(settings());
        pad.setText(text);
        QCOMPARE(state(pad), QString("ok"));
        QCOMPARE(NotepadDateTests::result(pad), result);
    }
};

CALC_TEST(NotepadDateTests)
#include "test_notepaddates.moc"
