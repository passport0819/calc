#include <QSignalSpy>
#include <QtTest>

#include "datecalc.h"
#include "testregistry.h"

// Pins the date calculation to the Windows Calculator. The engine cases come
// from microsoft/calculator src/Calculator.Tests/DateCalculatorTests.cs; the
// text cases follow DateCalculatorViewModel (singular/plural, "Same dates",
// one line when the difference is in days only).
class DateCalcTests : public QObject {
    Q_OBJECT

private:
    static QDate d(int year, int month, int day) { return QDate(year, month, day); }

    // DateCalc reads the clock itself, so a test that reads it again may
    // land on the next day at midnight: the date before and the date after
    // are both right.
    static bool isToday(QDate date, QDate before, QDate after) { return date == before || date == after; }

private slots:
    // ---- Engine: DateCalculationEngine.TryGetDateDifference ----

    void engineDifference_data() {
        QTest::addColumn<QDate>("first");
        QTest::addColumn<QDate>("second");
        QTest::addColumn<int>("units");
        QTest::addColumn<int>("years");
        QTest::addColumn<int>("months");
        QTest::addColumn<int>("weeks");
        QTest::addColumn<int>("days");
        const int Y = DateCalc::Year, M = DateCalc::Month, W = DateCalc::Week, D = DateCalc::Day;
        // Windows TestDateDiff, cases 0..8 (units = those the expectation uses).
        QTest::newRow("win0 full range y/m/d") << d(9999, 12, 31) << d(1601, 1, 1) << (Y | M | D) << 8398 << 11 << 0 << 30;
        QTest::newRow("win1 days only") << d(9999, 12, 31) << d(9998, 12, 31) << D << 0 << 0 << 0 << 365;
        QTest::newRow("win2 years only") << d(9999, 12, 31) << d(9998, 12, 31) << Y << 1 << 0 << 0 << 0;
        QTest::newRow("win3 weeks and days") << d(9999, 12, 31) << d(9998, 12, 31) << (W | D) << 0 << 0 << 52 << 1;
        QTest::newRow("win4 month end") << d(2008, 3, 31) << d(2008, 2, 29) << (M | D) << 0 << 1 << 0 << 2;
        QTest::newRow("win5 days only") << d(2008, 3, 31) << d(2008, 2, 29) << D << 0 << 0 << 0 << 31;
        QTest::newRow("win6 eleven months") << d(2008, 1, 29) << d(2007, 2, 28) << (M | D) << 0 << 11 << 0 << 1;
        QTest::newRow("win7 to maximum") << d(2008, 1, 31) << d(9999, 12, 31) << (Y | M) << 7991 << 11 << 0 << 0;
        QTest::newRow("win8 weeks to maximum") << d(2008, 1, 31) << d(9999, 12, 31) << (W | D) << 0 << 0 << 416998 << 1;
        // Windows OneYearDifferenceEndingAtTheTopOfRangeIsCalculated.
        QTest::newRow("one year at top") << d(9998, 12, 31) << d(9999, 12, 31) << Y << 1 << 0 << 0 << 0;
        // Windows RangeEndingInYear9998ReturnsYearMonthDayDifference.
        QTest::newRow("range to 9998") << d(1601, 1, 1) << d(9998, 12, 31) << (Y | M | D) << 8397 << 11 << 0 << 30;
        // All units, as the view model asks for them.
        QTest::newRow("all units full range") << d(1601, 1, 1) << d(9999, 12, 31) << int(DateCalc::AllUnits) << 8398 << 11 << 4 << 2;
        QTest::newRow("all units same") << d(2026, 11, 12) << d(2026, 11, 12) << int(DateCalc::AllUnits) << 0 << 0 << 0 << 0;
    }

    void engineDifference() {
        QFETCH(QDate, first);
        QFETCH(QDate, second);
        QFETCH(int, units);
        QFETCH(int, years);
        QFETCH(int, months);
        QFETCH(int, weeks);
        QFETCH(int, days);
        DateCalc::Duration expected;
        expected.years = years;
        expected.months = months;
        expected.weeks = weeks;
        expected.days = days;

        const auto forward = DateCalc::dateDifference(first, second, units);
        QVERIFY(forward.has_value());
        QCOMPARE(forward->years, years);
        QCOMPARE(forward->months, months);
        QCOMPARE(forward->weeks, weeks);
        QCOMPARE(forward->days, days);

        // The engine orders the dates itself.
        const auto backward = DateCalc::dateDifference(second, first, units);
        QVERIFY(backward.has_value());
        QVERIFY(*backward == expected);
    }

    void engineRejectsDatesOutsideRange() {
        QVERIFY(!DateCalc::dateDifference(d(1600, 12, 31), d(2000, 1, 1), DateCalc::AllUnits).has_value());
        QVERIFY(!DateCalc::dateDifference(d(2000, 1, 1), QDate(10000, 1, 1), DateCalc::AllUnits).has_value());
        QVERIFY(!DateCalc::dateDifference(QDate(), d(2000, 1, 1), DateCalc::Day).has_value());
    }

    // ---- Engine: AddDuration / SubtractDuration ----

    void engineAddAndSubtract_data() {
        QTest::addColumn<QDate>("start");
        QTest::addColumn<bool>("subtract");
        QTest::addColumn<int>("years");
        QTest::addColumn<int>("months");
        QTest::addColumn<int>("days");
        QTest::addColumn<QDate>("expected"); // invalid = out of bound

        // Windows TestAddition.
        QTest::newRow("win add0 jan31 +1m") << d(2008, 1, 31) << false << 0 << 1 << 0 << d(2008, 2, 29);
        QTest::newRow("win add1 mar31 +1m10d") << d(2008, 3, 31) << false << 0 << 1 << 10 << d(2008, 5, 10);
        QTest::newRow("win add2 jan31 +1m10d") << d(2008, 1, 31) << false << 0 << 1 << 10 << d(2008, 3, 10);
        // Windows TestSubtraction: days first, then months, then years.
        QTest::newRow("win sub0 mar31 -1m") << d(2008, 3, 31) << true << 0 << 1 << 0 << d(2008, 2, 29);
        QTest::newRow("win sub1 mar10 -1m10d leap") << d(2008, 3, 10) << true << 0 << 1 << 10 << d(2008, 1, 29);
        QTest::newRow("win sub2 mar10 -1m10d") << d(2007, 3, 10) << true << 0 << 1 << 10 << d(2007, 1, 28);
        // Windows TestAddOob / TestSubtractOob.
        QTest::newRow("win add oob days") << d(9999, 12, 30) << false << 0 << 0 << 2 << QDate();
        QTest::newRow("win add oob years") << d(9998, 12, 31) << false << 2008 << 0 << 0 << QDate();
        QTest::newRow("win sub oob days") << d(1601, 1, 1) << true << 0 << 0 << 2 << QDate();
        QTest::newRow("win sub oob years") << d(2008, 3, 31) << true << 2008 << 0 << 0 << QDate();
        // Leap years and month ends.
        QTest::newRow("feb29 +1y") << d(2024, 2, 29) << false << 1 << 0 << 0 << d(2025, 2, 28);
        QTest::newRow("feb29 +4y") << d(2024, 2, 29) << false << 4 << 0 << 0 << d(2028, 2, 29);
        QTest::newRow("feb29 -1y") << d(2024, 2, 29) << true << 1 << 0 << 0 << d(2023, 2, 28);
        QTest::newRow("jan31 +1m leap") << d(2024, 1, 31) << false << 0 << 1 << 0 << d(2024, 2, 29);
        QTest::newRow("jan31 +1m common") << d(2025, 1, 31) << false << 0 << 1 << 0 << d(2025, 2, 28);
        QTest::newRow("dec31 +2m") << d(2026, 12, 31) << false << 0 << 2 << 0 << d(2027, 2, 28);
        QTest::newRow("mar31 -1m common") << d(2026, 3, 31) << true << 0 << 1 << 0 << d(2026, 2, 28);
        QTest::newRow("may31 -1m") << d(2026, 5, 31) << true << 0 << 1 << 0 << d(2026, 4, 30);
        QTest::newRow("years first when adding") << d(2023, 2, 28) << false << 1 << 0 << 1 << d(2024, 2, 29);
        QTest::newRow("days first when subtracting") << d(2024, 3, 1) << true << 1 << 0 << 1 << d(2023, 2, 28);
        // Everyday cases and the drop-down maximum.
        QTest::newRow("nothing") << d(2026, 11, 12) << false << 0 << 0 << 0 << d(2026, 11, 12);
        QTest::newRow("nothing subtract") << d(2026, 11, 12) << true << 0 << 0 << 0 << d(2026, 11, 12);
        QTest::newRow("+999 days") << d(2026, 11, 12) << false << 0 << 0 << 999 << d(2029, 8, 7);
        QTest::newRow("-1y") << d(2026, 11, 12) << true << 1 << 0 << 0 << d(2025, 11, 12);
        QTest::newRow("+1y2m3d") << d(2026, 11, 12) << false << 1 << 2 << 3 << d(2028, 1, 15);
        QTest::newRow("-999y999m999d") << d(2026, 11, 12) << true << 999 << 999 << 999 << QDate();
        QTest::newRow("to minimum exactly") << d(1601, 1, 3) << true << 0 << 0 << 2 << d(1601, 1, 1);
        QTest::newRow("to maximum exactly") << d(9999, 12, 29) << false << 0 << 0 << 2 << d(9999, 12, 31);
    }

    void engineAddAndSubtract() {
        QFETCH(QDate, start);
        QFETCH(bool, subtract);
        QFETCH(int, years);
        QFETCH(int, months);
        QFETCH(int, days);
        QFETCH(QDate, expected);

        DateCalc calc;
        QCOMPARE(calc.add(start, subtract, years, months, days), expected);
        const auto engine = subtract ? DateCalc::subtractDuration(start, years, months, days)
                                     : DateCalc::addDuration(start, years, months, days);
        QCOMPARE(engine.has_value(), expected.isValid());
        if (expected.isValid()) {
            QCOMPARE(*engine, expected);
            QCOMPARE(calc.addText(start, subtract, years, months, days), calc.formatDate(expected));
        } else {
            QCOMPARE(calc.addText(start, subtract, years, months, days), QString("Date out of Bound"));
        }
    }

    // ---- Texts: DateCalculatorViewModel ----

    void differenceTexts_data() {
        QTest::addColumn<QDate>("from");
        QTest::addColumn<QDate>("to");
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("days");
        QTest::addColumn<bool>("same");

        QTest::newRow("same date") << d(2026, 11, 12) << d(2026, 11, 12) << "Same dates" << "" << true;
        // Windows estimates months from the start month (31 days), so this is
        // not "1 month" but "1 month, 1 day" (Jan 31 + 1 month = Feb 28).
        QTest::newRow("jan31 to mar1") << d(2026, 1, 31) << d(2026, 3, 1) << "1 month, 1 day" << "29 days" << false;
        QTest::newRow("jan31 to feb28") << d(2026, 1, 31) << d(2026, 2, 28) << "1 month" << "28 days" << false;
        // Windows DateCalcViewModelDateDiffDaylightSavingTimeTest.
        QTest::newRow("win mar31 to feb29") << d(2008, 3, 31) << d(2008, 2, 29) << "1 month, 2 days" << "31 days" << false;
        QTest::newRow("win one day") << d(2019, 3, 10) << d(2019, 3, 11) << "1 day" << "" << false;
        QTest::newRow("win one week") << d(2019, 3, 10) << d(2019, 3, 17) << "1 week" << "7 days" << false;
        QTest::newRow("win one day nov") << d(2019, 11, 3) << d(2019, 11, 4) << "1 day" << "" << false;
        // Windows DateCalcViewModelDateDiffIgnoreSignTest.
        QTest::newRow("win ten months") << d(2007, 5, 10) << d(2008, 3, 10) << "10 months" << "305 days" << false;
        QTest::newRow("win ten months reversed") << d(2008, 3, 10) << d(2007, 5, 10) << "10 months" << "305 days" << false;
        // Windows DateCalcViewModelRangeEndingAtMaximumShowsYearsMonthsAndTotalDays:
        // no thousands separator in the day count.
        QTest::newRow("win to maximum") << d(2008, 1, 31) << d(9999, 12, 31) << "7991 years, 11 months" << "2918987 days" << false;
        // Windows DateCalcViewModelDateDiffResultInPositiveDaysTest / FromDateHigherThanToDate.
        QTest::newRow("win last day") << d(9999, 12, 30) << d(9999, 12, 31) << "1 day" << "" << false;
        QTest::newRow("win last day reversed") << d(9999, 12, 31) << d(9999, 12, 30) << "1 day" << "" << false;
        // Windows DateCalcViewModelPreservesCalendarDateForOffsetPickerValues.
        QTest::newRow("win one month") << d(2024, 3, 1) << d(2024, 4, 1) << "1 month" << "31 days" << false;
        // Weeks and days, singular and plural.
        QTest::newRow("two days") << d(2019, 3, 10) << d(2019, 3, 12) << "2 days" << "" << false;
        QTest::newRow("six days") << d(2019, 3, 10) << d(2019, 3, 16) << "6 days" << "" << false;
        QTest::newRow("two weeks") << d(2019, 3, 10) << d(2019, 3, 24) << "2 weeks" << "14 days" << false;
        QTest::newRow("one week one day") << d(2019, 3, 10) << d(2019, 3, 18) << "1 week, 1 day" << "8 days" << false;
        QTest::newRow("all four units") << d(2025, 1, 1) << d(2026, 3, 11) << "1 year, 2 months, 1 week, 3 days" << "434 days" << false;
        QTest::newRow("plural mix") << d(2020, 1, 1) << d(2022, 2, 16) << "2 years, 1 month, 2 weeks, 1 day" << "777 days" << false;
        // Year lengths.
        QTest::newRow("common year 365") << d(2025, 1, 1) << d(2026, 1, 1) << "1 year" << "365 days" << false;
        QTest::newRow("leap year 366") << d(2024, 1, 1) << d(2025, 1, 1) << "1 year" << "366 days" << false;
        QTest::newRow("across leap day 366") << d(2023, 3, 1) << d(2024, 3, 1) << "1 year" << "366 days" << false;
        QTest::newRow("feb29 to feb28") << d(2024, 2, 29) << d(2025, 2, 28) << "1 year" << "365 days" << false;
        QTest::newRow("almost a year") << d(2025, 1, 1) << d(2025, 12, 31) << "11 months, 4 weeks, 2 days" << "364 days" << false;
        QTest::newRow("whole range") << d(1601, 1, 1) << d(9999, 12, 31) << "8398 years, 11 months, 4 weeks, 2 days" << "3067670 days" << false;
        // Outside the picker range Windows's engine gives up.
        QTest::newRow("before 1601") << d(1600, 12, 31) << d(2026, 1, 1) << "Calculation failed" << "" << false;
        QTest::newRow("invalid date") << QDate() << d(2026, 1, 1) << "Calculation failed" << "" << false;
    }

    void differenceTexts() {
        QFETCH(QDate, from);
        QFETCH(QDate, to);
        QFETCH(QString, text);
        QFETCH(QString, days);
        QFETCH(bool, same);

        DateCalc calc;
        const QVariantMap forward = calc.difference(from, to);
        QCOMPARE(forward.value("text").toString(), text);
        QCOMPARE(forward.value("days").toString(), days);
        QCOMPARE(forward.value("same").toBool(), same);

        // Swapping the two dates gives exactly the same answer.
        const QVariantMap backward = calc.difference(to, from);
        QCOMPARE(backward, forward);
    }

    void differenceNumbers() {
        DateCalc calc;
        const QVariantMap map = calc.difference(d(2025, 1, 1), d(2026, 3, 11));
        QCOMPARE(map.value("years").toInt(), 1);
        QCOMPARE(map.value("months").toInt(), 2);
        QCOMPARE(map.value("weeks").toInt(), 1);
        QCOMPARE(map.value("dayCount").toInt(), 3);
        QCOMPARE(map.value("totalDays").toInt(), 434);
        QCOMPARE(map.value("inDays").toBool(), false);
        QCOMPARE(map.value("failed").toBool(), false);

        const QVariantMap short_ = calc.difference(d(2025, 1, 1), d(2025, 1, 4));
        QCOMPARE(short_.value("inDays").toBool(), true);
        QCOMPARE(short_.value("totalDays").toInt(), 3);

        const QVariantMap failed = calc.difference(d(1500, 1, 1), d(2025, 1, 4));
        QCOMPARE(failed.value("failed").toBool(), true);
    }

    // ---- Long date ----

    void formatDate_data() {
        QTest::addColumn<QDate>("date");
        QTest::addColumn<QString>("expected");
        QTest::newRow("today in spec") << d(2026, 11, 12) << "Thursday, November 12, 2026";
        QTest::newRow("leap day") << d(2024, 2, 29) << "Thursday, February 29, 2024";
        QTest::newRow("minimum") << d(1601, 1, 1) << "Monday, January 1, 1601";
        QTest::newRow("maximum") << d(9999, 12, 31) << "Friday, December 31, 9999";
        QTest::newRow("invalid") << QDate() << "Date out of Bound";
        QTest::newRow("before minimum") << d(1600, 12, 31) << "Date out of Bound";
    }

    void formatDate() {
        QFETCH(QDate, date);
        QFETCH(QString, expected);
        // A German system locale must not turn this into "Donnerstag, 12. November 2026".
        const QLocale previous;
        QLocale::setDefault(QLocale(QLocale::German, QLocale::Germany));
        DateCalc calc;
        const QString text = calc.formatDate(date);
        QLocale::setDefault(previous);
        QCOMPARE(text, expected);
    }

    void todayIsTheLocalDate() {
        DateCalc calc;
        const QDate before = QDate::currentDate();
        const QDate today = calc.today();
        QVERIFY2(isToday(today, before, QDate::currentDate()), qPrintable(today.toString(Qt::ISODate)));
        QVERIFY(calc.inRange(calc.today()));
        QVERIFY(!calc.inRange(d(1600, 12, 31)));
        QVERIFY(calc.inRange(d(1601, 1, 1)));
        QVERIFY(calc.inRange(d(9999, 12, 31)));
        QVERIFY(!calc.inRange(QDate()));
    }

    // ---- Stateful model (what the QML page binds to) ----

    void modelStartsOnToday() {
        const QDate before = QDate::currentDate();
        DateCalc calc;
        const QDate now = calc.fromDate();
        QVERIFY2(isToday(now, before, QDate::currentDate()), qPrintable(now.toString(Qt::ISODate)));
        QVERIFY(calc.differenceMode());
        QCOMPARE(calc.toDate(), now);
        QCOMPARE(calc.startDate(), now);
        QCOMPARE(calc.differenceText(), QString("Same dates"));
        QCOMPARE(calc.differenceDays(), QString());
        QVERIFY(calc.sameDates());
        QVERIFY(!calc.subtract());
        QCOMPARE(calc.years(), 0);
        QCOMPARE(calc.months(), 0);
        QCOMPARE(calc.days(), 0);
        QCOMPARE(calc.resultDate(), now);
        QCOMPARE(calc.resultText(), calc.formatDate(now));
        QVERIFY(!calc.outOfBound());
        QCOMPARE(calc.minimumDate(), d(1601, 1, 1));
        QCOMPARE(calc.maximumDate(), d(9999, 12, 31));
        QCOMPARE(calc.maxOffset(), 999);
    }

    void modelDifference() {
        DateCalc calc;
        QSignalSpy changed(&calc, &DateCalc::differenceChanged);
        QSignalSpy fromChanged(&calc, &DateCalc::fromDateChanged);
        calc.setFromDate(d(2026, 1, 31));
        calc.setToDate(d(2026, 3, 1));
        QCOMPARE(calc.differenceText(), QString("1 month, 1 day"));
        QCOMPARE(calc.differenceDays(), QString("29 days"));
        QVERIFY(!calc.sameDates());
        QCOMPARE(fromChanged.count(), 1);
        const int afterInput = changed.count();
        QVERIFY(afterInput >= 1);

        // Setting the same value again emits nothing.
        calc.setFromDate(d(2026, 1, 31));
        calc.setToDate(d(2026, 3, 1));
        QCOMPARE(fromChanged.count(), 1);
        QCOMPARE(changed.count(), afterInput);

        // Swapping the dates passes through "Same dates" (from = to =
        // March 1), so each step emits once: one differenceChanged per
        // changed result, none more.
        calc.setFromDate(d(2026, 3, 1));
        QCOMPARE(calc.differenceText(), QString("Same dates"));
        QCOMPARE(changed.count(), afterInput + 1);
        calc.setToDate(d(2026, 1, 31));
        QCOMPARE(calc.differenceText(), QString("1 month, 1 day"));
        QCOMPARE(changed.count(), afterInput + 2);

        // Out-of-range dates are ignored.
        calc.setFromDate(d(1500, 1, 1));
        calc.setFromDate(QDate());
        QCOMPARE(calc.fromDate(), d(2026, 3, 1));

        calc.setToDate(d(2026, 3, 1));
        QCOMPARE(calc.differenceText(), QString("Same dates"));
        QVERIFY(calc.sameDates());
        QCOMPARE(calc.copyText(), QString("Same dates"));
    }

    void modelAddSubtract() {
        DateCalc calc;
        calc.setDifferenceMode(false);
        calc.setStartDate(d(2024, 1, 31));
        QSignalSpy result(&calc, &DateCalc::resultChanged);
        calc.setMonths(1);
        QCOMPARE(calc.resultDate(), d(2024, 2, 29));
        QCOMPARE(calc.resultText(), QString("Thursday, February 29, 2024"));
        QCOMPARE(result.count(), 1);
        QCOMPARE(calc.copyText(), QString("Thursday, February 29, 2024"));

        calc.setSubtract(true);
        QCOMPARE(calc.resultDate(), d(2023, 12, 31));
        QCOMPARE(calc.resultText(), QString("Sunday, December 31, 2023"));

        calc.setMonths(0);
        calc.setYears(1);
        calc.setDays(10);
        QCOMPARE(calc.resultDate(), d(2023, 1, 21));

        // Offsets are limited to Windows's 0..999 drop-downs.
        calc.setDays(5000);
        QCOMPARE(calc.days(), 999);
        calc.setDays(-3);
        QCOMPARE(calc.days(), 0);

        // Subtracting past 1601 is out of bound.
        calc.setStartDate(d(1601, 6, 1));
        calc.setYears(1);
        QVERIFY(calc.outOfBound());
        QVERIFY(!calc.resultDate().isValid());
        QCOMPARE(calc.resultText(), QString("Date out of Bound"));
        calc.setYears(0);
        QVERIFY(!calc.outOfBound());
        QCOMPARE(calc.resultDate(), d(1601, 6, 1));
    }

    void modeSwitchCarriesTheFromDate() {
        DateCalc calc;
        calc.setFromDate(d(2020, 5, 5));
        QSignalSpy mode(&calc, &DateCalc::differenceModeChanged);
        calc.setDifferenceMode(false);
        QCOMPARE(calc.startDate(), d(2020, 5, 5));
        calc.setStartDate(d(2021, 6, 6));
        calc.setDifferenceMode(true);
        QCOMPARE(calc.fromDate(), d(2021, 6, 6));
        calc.setDifferenceMode(true);
        QCOMPARE(mode.count(), 2);
    }

    void resetGoesBackToToday() {
        DateCalc calc;
        calc.setFromDate(d(2020, 5, 5));
        calc.setStartDate(d(2020, 5, 5));
        calc.setYears(3);
        const QDate before = QDate::currentDate();
        calc.reset();
        const QDate after = QDate::currentDate();
        QVERIFY2(isToday(calc.fromDate(), before, after), qPrintable(calc.fromDate().toString(Qt::ISODate)));
        QCOMPARE(calc.startDate(), calc.fromDate());
        QCOMPARE(calc.years(), 0);
        QCOMPARE(calc.differenceText(), QString("Same dates"));
    }

    void keysAreNotConsumed() {
        // Windows has no calculator keys in date calculation; the window
        // handles Alt+1..4 and copy itself.
        DateCalc calc;
        QVERIFY(!calc.handleKey(Qt::Key_5, "5", 0));
        QVERIFY(!calc.handleKey(Qt::Key_Return, "\r", 0));
        QVERIFY(!calc.handleKey(Qt::Key_Escape, QString(), 0));
        QVERIFY(!calc.handleKey(Qt::Key_C, "c", int(Qt::ControlModifier)));
    }
};

CALC_TEST(DateCalcTests)
#include "test_datecalc.moc"
