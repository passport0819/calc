#include <QSignalSpy>
#include <QtTest>

#include "finance.h"
#include "testregistry.h"

// Pins the Finance mode (gate G159). The reference values were worked out
// independently with Python's decimal module at 80 digits:
//   loan 200000 at 3.5 % over 20 years: 1159.91943596618674415703…
//   compound 10000 at 5 % for 10 years, yearly: 16288.9462677744140625
//   savings 100 a month at 6 % for 10 years: 16387.93468064626463137…
//   depreciation 12000 down to 2000 over 5 years: 2000 a year
class FinanceTests : public QObject {
    Q_OBJECT

private:
    using Map = QVariantMap;

    static Finance::Outcome run(int calculation, const Map &inputs) { return Finance::evaluate(calculation, inputs); }

    static QString row(const Finance::Outcome &outcome, const QString &label) {
        for (const Finance::Row &r : outcome.rows)
            if (r.label == label)
                return r.value;
        return QStringLiteral("<no row %1>").arg(label);
    }

    // A refusal: no number anywhere, the dash, and this reason.
    static void refused(const Finance::Outcome &outcome, const QString &reason) {
        QVERIFY2(!outcome.ok, qPrintable("expected a refusal, got " + outcome.mainValue));
        QCOMPARE(outcome.mainValue, QString("—"));
        QVERIFY(outcome.rows.isEmpty());
        QCOMPARE(outcome.reason, reason);
    }

    static Map loan(const QString &amount, const QString &rate, const QString &years) {
        return {{"loan.amount", amount}, {"loan.rate", rate}, {"loan.years", years}};
    }
    static Map compound(const QString &principal, const QString &rate, const QString &years, int perYear = 1) {
        return {{"compound.principal", principal}, {"compound.rate", rate}, {"compound.years", years},
                {"compound.perYear", perYear}};
    }
    static Map savings(const QString &deposit, const QString &rate, const QString &years, const QString &start = {}) {
        return {{"savings.deposit", deposit}, {"savings.rate", rate}, {"savings.years", years}, {"savings.start", start}};
    }
    static Map depreciation(const QString &cost, const QString &residual, const QString &life,
                            const QString &after = {}) {
        return {{"depreciation.cost", cost}, {"depreciation.residual", residual}, {"depreciation.life", life},
                {"depreciation.after", after}};
    }

private slots:
    // ---- Formulas ----

    void loanReference() {
        const Real payment = Finance::loanPayment(Real(200000), Real::parse("3.5"), 240);
        QVERIFY((payment - Real::parse("1159.919435966186744157034718526552")).abs() < Real::parse("1e-30"));
        const Finance::Outcome outcome = run(Finance::Loan, loan("200000", "3.5", "20"));
        QVERIFY(outcome.ok);
        QCOMPARE(outcome.mainLabel, QString("Monthly payment"));
        QCOMPARE(outcome.mainValue, QString("1,159.92"));
        // Totals from the payment before rounding: 1159.9194… × 240.
        QCOMPARE(row(outcome, "Total paid"), QString("278,380.66"));
        QCOMPARE(row(outcome, "Total interest"), QString("78,380.66"));
    }

    void compoundReference() {
        const Real amount = Finance::compoundAmount(Real(10000), Real(5), 1, 10);
        QVERIFY((amount - Real::parse("16288.9462677744140625")).abs() < Real::parse("1e-40"));
        const Finance::Outcome outcome = run(Finance::Compound, compound("10000", "5", "10"));
        QVERIFY(outcome.ok);
        QCOMPARE(outcome.mainLabel, QString("Final amount"));
        QCOMPARE(outcome.mainValue, QString("16,288.95"));
        QCOMPARE(row(outcome, "Interest earned"), QString("6,288.95"));
    }

    void compoundingPeriods() {
        // 10000 at 5 % for 10 years: half-yearly 1.025^20, quarterly
        // 1.0125^40, monthly (1 + 0.05/12)^120 (decimal module, 80 digits).
        QCOMPARE(run(Finance::Compound, compound("10000", "5", "10", 2)).mainValue, QString("16,386.16"));
        QCOMPARE(run(Finance::Compound, compound("10000", "5", "10", 4)).mainValue, QString("16,436.19"));
        QCOMPARE(run(Finance::Compound, compound("10000", "5", "10", 12)).mainValue, QString("16,470.09"));
        QCOMPARE(Finance::periodsPerYear(0), 1);
        QCOMPARE(Finance::periodsPerYear(1), 2);
        QCOMPARE(Finance::periodsPerYear(2), 4);
        QCOMPARE(Finance::periodsPerYear(3), 12);
    }

    void savingsReference() {
        const Real amount = Finance::savingsAmount(Real(100), Real(6), 120, Real(0));
        QVERIFY((amount - Real::parse("16387.93468064626463137124339436552")).abs() < Real::parse("1e-28"));
        const Finance::Outcome outcome = run(Finance::Savings, savings("100", "6", "10"));
        QVERIFY(outcome.ok);
        QCOMPARE(outcome.mainLabel, QString("Final amount"));
        QCOMPARE(outcome.mainValue, QString("16,387.93"));
        QCOMPARE(row(outcome, "Total deposited"), QString("12,000.00"));
        QCOMPARE(row(outcome, "Interest earned"), QString("4,387.93"));
    }

    void savingsWithStart() {
        // 1000·1.005^120 + 16387.93468… = 1819.39673403… + 16387.93468…
        const Finance::Outcome outcome = run(Finance::Savings, savings("100", "6", "10", "1000"));
        QVERIFY(outcome.ok);
        QCOMPARE(outcome.mainValue, QString("18,207.33"));
        QCOMPARE(row(outcome, "Total deposited"), QString("13,000.00"));
        QCOMPARE(row(outcome, "Interest earned"), QString("5,207.33"));
    }

    void depreciationReference() {
        QCOMPARE(Finance::depreciationPerYear(Real(12000), Real(2000), Real(5)), Real(2000));
        const Finance::Outcome outcome = run(Finance::Depreciation, depreciation("12000", "2000", "5", "3"));
        QVERIFY(outcome.ok);
        QCOMPARE(outcome.mainLabel, QString("Depreciation per year"));
        QCOMPARE(outcome.mainValue, QString("2,000.00"));
        QCOMPARE(row(outcome, "Per month"), QString("166.67"));
        QCOMPARE(row(outcome, "Book value after 3 years"), QString("6,000.00"));
        // At the end of its life it is worth the residual value, at 0 the cost.
        QCOMPARE(row(run(Finance::Depreciation, depreciation("12000", "2000", "5", "5")), "Book value after 5 years"),
                 QString("2,000.00"));
        QCOMPARE(row(run(Finance::Depreciation, depreciation("12000", "2000", "5", "0")), "Book value after 0 years"),
                 QString("12,000.00"));
        QCOMPARE(row(run(Finance::Depreciation, depreciation("12000", "2000", "5", "1")), "Book value after 1 year"),
                 QString("10,000.00"));
        QCOMPARE(row(run(Finance::Depreciation, depreciation("12000", "2000", "5", "2.5")),
                     "Book value after 2.5 years"),
                 QString("7,000.00"));
    }

    void depreciationDefaults() {
        // No residual value means 0; no "after" means no book value row.
        const Finance::Outcome outcome = run(Finance::Depreciation, depreciation("12000", "", "5"));
        QVERIFY(outcome.ok);
        QCOMPARE(outcome.mainValue, QString("2,400.00"));
        QCOMPARE(outcome.rows.size(), 1);
        QCOMPARE(row(outcome, "Per month"), QString("200.00"));
    }

    // ---- Zero per cent ----

    void zeroRate() {
        const Finance::Outcome credit = run(Finance::Loan, loan("12000", "0", "1"));
        QVERIFY(credit.ok);
        QCOMPARE(credit.mainValue, QString("1,000.00"));
        QCOMPARE(row(credit, "Total paid"), QString("12,000.00"));
        QCOMPARE(row(credit, "Total interest"), QString("0.00"));
        QCOMPARE(Finance::loanPayment(Real(1000), Real(0), 3), Real(1000) / Real(3));

        const Finance::Outcome grown = run(Finance::Compound, compound("10000", "0", "10", 12));
        QVERIFY(grown.ok);
        QCOMPARE(grown.mainValue, QString("10,000.00"));
        QCOMPARE(row(grown, "Interest earned"), QString("0.00"));

        const Finance::Outcome saved = run(Finance::Savings, savings("100", "0", "10", "500"));
        QVERIFY(saved.ok);
        QCOMPARE(saved.mainValue, QString("12,500.00"));
        QCOMPARE(row(saved, "Interest earned"), QString("0.00"));

        // Nothing to write off.
        const Finance::Outcome flat = run(Finance::Depreciation, depreciation("5000", "5000", "4", "2"));
        QVERIFY(flat.ok);
        QCOMPARE(flat.mainValue, QString("0.00"));
        QCOMPARE(row(flat, "Book value after 2 years"), QString("5,000.00"));
    }

    void zeroAmounts() {
        QCOMPARE(run(Finance::Loan, loan("0", "5", "10")).mainValue, QString("0.00"));
        QCOMPARE(run(Finance::Compound, compound("0", "5", "10")).mainValue, QString("0.00"));
        QCOMPARE(run(Finance::Savings, savings("0", "5", "10")).mainValue, QString("0.00"));
    }

    // ---- The largest allowed values ----

    void largestValues() {
        // 1e15 at 100 % for 100 years, monthly: 1e15·(13/12)^1200 =
        // 518235919421725302907233151330847236431577863213687580927.7657…
        const Finance::Outcome grown = run(Finance::Compound, compound("1e15", "100", "100", 12));
        QVERIFY(grown.ok);
        QCOMPARE(grown.mainValue,
                 QString("518,235,919,421,725,302,907,233,151,330,847,236,431,577,863,213,687,580,927.77"));
        // The same with 1e15 a month on top:
        // 6737066952482428937794030967301014073610500221777938552060.9546…
        const Finance::Outcome saved = run(Finance::Savings, savings("1000000000000000", "100", "100", "1e15"));
        QVERIFY(saved.ok);
        QCOMPARE(saved.mainValue,
                 QString("6,737,066,952,482,428,937,794,030,967,301,014,073,610,500,221,777,938,552,060.95"));
        QCOMPARE(row(saved, "Total deposited"), QString("1,201,000,000,000,000,000.00"));
        // A loan of 1e15 at 100 % over 100 years pays almost only interest:
        // 1e15·(1/12)/(1 − (13/12)^−1200) = 83333333333333.33333…
        const Finance::Outcome credit = run(Finance::Loan, loan("1e15", "100", "100"));
        QVERIFY(credit.ok);
        QCOMPARE(credit.mainValue, QString("83,333,333,333,333.33"));
        // Exactly at the limits is allowed.
        QVERIFY(run(Finance::Depreciation, depreciation("1e15", "1e15", "100", "100")).ok);
        // A month is the shortest term.
        const Finance::Outcome month = run(Finance::Loan, loan("1200", "12", "0.08333333333333333333333333"));
        QVERIFY(!month.ok);
        const Finance::Outcome oneMonth = run(Finance::Loan, loan("1000", "12", "0.25"));
        QVERIFY(oneMonth.ok);
        // 1000·0.01/(1 − 1.01^−3) = 340.0221…
        QCOMPARE(oneMonth.mainValue, QString("340.02"));
    }

    // ---- Refusals ----

    void refusals_data() {
        QTest::addColumn<int>("calculation");
        QTest::addColumn<Map>("inputs");
        QTest::addColumn<QString>("reason");
        const int C = Finance::Compound, L = Finance::Loan, S = Finance::Savings, D = Finance::Depreciation;
        QTest::newRow("loan empty amount") << L << loan("", "3.5", "20") << "Enter the loan amount";
        QTest::newRow("loan blank amount") << L << loan("   ", "3.5", "20") << "Enter the loan amount";
        QTest::newRow("loan text") << L << loan("abc", "3.5", "20") << "The loan amount is not a number";
        QTest::newRow("loan two numbers") << L << loan("10 20", "3.5", "20") << "The loan amount is not a number";
        QTest::newRow("loan negative") << L << loan("-5", "3.5", "20") << "The loan amount cannot be negative";
        QTest::newRow("loan too large") << L << loan("1000000000000001", "3.5", "20")
                                        << "The loan amount can be at most 1,000,000,000,000,000";
        QTest::newRow("loan empty rate") << L << loan("200000", "", "20") << "Enter the annual rate";
        QTest::newRow("loan negative rate") << L << loan("200000", "-1", "20") << "The annual rate cannot be negative";
        QTest::newRow("loan rate over 100") << L << loan("200000", "100.5", "20")
                                            << "The annual rate can be at most 100 %";
        QTest::newRow("loan empty term") << L << loan("200000", "3.5", "") << "Enter the term";
        QTest::newRow("loan term 0") << L << loan("200000", "3.5", "0") << "The term must be more than 0 years";
        QTest::newRow("loan term negative") << L << loan("200000", "3.5", "-2") << "The term must be more than 0 years";
        QTest::newRow("loan term over 100") << L << loan("200000", "3.5", "101") << "The term can be at most 100 years";
        QTest::newRow("loan fractional months") << L << loan("200000", "3.5", "7.3")
                                                << "The term must be a whole number of months (7.3 years are 87.6 months)";
        QTest::newRow("loan unclear") << L << loan("200.000", "3.5", "20")
                                      << "“200.000” is unclear: type 200000 or 200";
        QTest::newRow("loan unclear comma") << L << loan("1,250", "3.5", "20")
                                            << "“1,250” is unclear: type 1250 or 1.25";

        QTest::newRow("compound empty") << C << compound("", "5", "10") << "Enter the starting amount";
        QTest::newRow("compound years 0") << C << compound("10000", "5", "0") << "The years must be more than 0";
        QTest::newRow("compound years over 100") << C << compound("10000", "5", "100.25", 4)
                                                 << "The years can be at most 100";
        QTest::newRow("compound text years") << C << compound("10000", "5", "ten") << "The years are not a number";
        QTest::newRow("compound half year yearly") << C << compound("10000", "5", "2.5", 1)
                                                   << "With yearly compounding the years must be whole";
        QTest::newRow("compound quarters") << C << compound("10000", "5", "2.1", 4)
                                           << "The years must come out in whole quarters (2.1 years are 8.4 quarters)";
        QTest::newRow("compound rate text") << C << compound("10000", "five", "10") << "The annual rate is not a number";

        QTest::newRow("savings empty deposit") << S << savings("", "6", "10") << "Enter the monthly deposit";
        QTest::newRow("savings empty years") << S << savings("100", "6", "") << "Enter the years";
        QTest::newRow("savings fractional months") << S << savings("100", "6", "1.01")
                                                   << "The years must be a whole number of months (1.01 years are 12.12 months)";
        QTest::newRow("savings negative start") << S << savings("100", "6", "10", "-1")
                                                << "The starting amount cannot be negative";
        QTest::newRow("savings start text") << S << savings("100", "6", "10", "x")
                                            << "The starting amount is not a number";

        QTest::newRow("depreciation empty cost") << D << depreciation("", "0", "5") << "Enter the purchase cost";
        QTest::newRow("depreciation empty life") << D << depreciation("12000", "0", "") << "Enter the useful life";
        QTest::newRow("depreciation life 0") << D << depreciation("12000", "0", "0")
                                             << "The useful life must be more than 0 years";
        QTest::newRow("depreciation residual over cost") << D << depreciation("12000", "12000.01", "5")
                                                         << "The residual value cannot exceed the purchase cost";
        QTest::newRow("depreciation after over life") << D << depreciation("12000", "2000", "5", "5.5")
                                                      << "The years for the book value cannot exceed the useful life";
        QTest::newRow("depreciation after negative") << D << depreciation("12000", "2000", "5", "-1")
                                                     << "The years for the book value cannot be negative";
        QTest::newRow("depreciation after text") << D << depreciation("12000", "2000", "5", "soon")
                                                 << "The years for the book value are not a number";
        QTest::newRow("depreciation life months") << D << depreciation("12000", "2000", "4.3")
                                                  << "The useful life must be a whole number of months (4.3 years are 51.6 months)";
    }

    void refusals() {
        QFETCH(int, calculation);
        QFETCH(Map, inputs);
        QFETCH(QString, reason);
        refused(run(calculation, inputs), reason);
    }

    // The first field that is wrong is the one named.
    void firstProblemIsNamed() {
        refused(run(Finance::Loan, loan("", "", "")), "Enter the loan amount");
        refused(run(Finance::Loan, loan("1", "", "")), "Enter the annual rate");
        refused(run(Finance::Loan, {}), "Enter the loan amount");
    }

    // ---- Typed and pasted text ----

    void decimalCommaInput() {
        QCOMPARE(run(Finance::Loan, loan("200000", "3,5", "20")).mainValue, QString("1,159.92"));
        QCOMPARE(run(Finance::Loan, loan("200.000,00", "3,5", "20")).mainValue, QString("1,159.92"));
        QCOMPARE(run(Finance::Loan, loan("200,000.00", "3.5", "20")).mainValue, QString("1,159.92"));
        QCOMPARE(run(Finance::Loan, loan("200 000", "3.5 %", "20")).mainValue, QString("1,159.92"));
        QCOMPARE(run(Finance::Loan, loan("€200,000.00", "3.5%", "20")).mainValue, QString("1,159.92"));
        QCOMPARE(run(Finance::Loan, loan(" 200000 ", " 3.5 ", " 20,0 ")).mainValue, QString("1,159.92"));
        // 7.5 years are 90 months.
        QVERIFY(run(Finance::Loan, loan("200000", "3,5", "7,5")).ok);
        QVERIFY(run(Finance::Loan, loan("200000", "3.5", "7.25")).ok);
        // A per cent sign only where a rate is typed.
        refused(run(Finance::Loan, loan("200000 %", "3.5", "20")), "The loan amount is not a number");
    }

    // A rate or a number of years is at most 100, so one separator before
    // three digits can only be a decimal there: "3.125 %" is a rate people
    // have, and 3125 % is none the field takes.
    void threeDecimalsWhereNoThousandFits() {
        // 200000 at 3.125 % over 20 years (decimal module): 1121.75 a month.
        const Finance::Outcome dot = run(Finance::Loan, loan("200000", "3.125", "20"));
        QVERIFY2(dot.ok, qPrintable(dot.reason));
        QCOMPARE(dot.mainValue, QString("1,121.75"));
        QCOMPARE(row(dot, "Total paid"), QString("269,220.43"));
        QCOMPARE(run(Finance::Loan, loan("200000", "3,125 %", "20")).mainValue, QString("1,121.75"));
        // 7.250 years are 87 months: 2606.17 a month at 3.5 %.
        QCOMPARE(run(Finance::Loan, loan("200000", "3.5", "7.250")).mainValue, QString("2,606.17"));
        QCOMPARE(run(Finance::Loan, loan("200000", "3.5", "7,250")).mainValue, QString("2,606.17"));
        QCOMPARE(row(run(Finance::Depreciation, depreciation("12000", "2000", "5", "2.500")),
                     "Book value after 2.5 years"),
                 QString("7,000.00"));
        // Still out of range rather than read as something else.
        refused(run(Finance::Loan, loan("200000", "3125", "20")), "The annual rate can be at most 100 %");
        // An amount stays unclear: there both readings are in range.
        refused(run(Finance::Loan, loan("3.125", "3.5", "20")), "“3.125” is unclear: type 3125 or 3.1250");
        QCOMPARE(Finance::read("3.125", true, false).value, Real::parse("3.125"));
        QCOMPARE(Finance::read("3,125", false, false).value, Real::parse("3.125"));
        QCOMPARE(Finance::read("3.125", true).state, Finance::Unclear);
    }

    // The way out a refusal names must be one: what it says to type is read.
    void theHintIsReadable_data() {
        QTest::addColumn<QString>("typed");
        QTest::addColumn<QString>("whole");
        QTest::addColumn<QString>("decimal");
        QTest::newRow("200.000") << "200.000" << "200000" << "200";
        QTest::newRow("1,250") << "1,250" << "1250" << "1.25";
        QTest::newRow("1.234") << "1.234" << "1234" << "1.2340";
        QTest::newRow("12,345") << "12,345" << "12345" << "12.3450";
        QTest::newRow("-1.500") << "-1.500" << "-1500" << "-1.5";
        QTest::newRow("€ 999,999") << "€ 999,999" << "999999" << "999.9990";
    }
    void theHintIsReadable() {
        QFETCH(QString, typed);
        QFETCH(QString, whole);
        QFETCH(QString, decimal);
        const Finance::Outcome outcome = run(Finance::Savings, savings("100", "6", "10", typed));
        QVERIFY(!outcome.ok);
        QCOMPARE(outcome.reason, QString("“%1” is unclear: type %2 or %3").arg(typed, whole, decimal));
        QCOMPARE(Finance::read(whole).state, Finance::Number);
        QCOMPARE(Finance::read(decimal).state, Finance::Number);
        QVERIFY((Finance::read(whole).value - Finance::read(decimal).value * Real(1000)).abs() < Real::parse("1e-60"));
    }

    // A rate so small that 1 + rate is 1 in calc's 256 bits is still a
    // rate: the payment is the amount over the months and a hair, never a
    // dash without a reason and never noise.
    void tinyRates() {
        const Finance::Outcome credit = run(Finance::Loan, loan("1200", "1e-80", "1"));
        QVERIFY2(credit.ok, qPrintable(credit.reason));
        QCOMPARE(credit.mainValue, QString("100.00"));
        QCOMPARE(row(credit, "Total interest"), QString("0.00"));
        const Finance::Outcome saved = run(Finance::Savings, savings("100", "1e-80", "10", "500"));
        QVERIFY2(saved.ok, qPrintable(saved.reason));
        QCOMPARE(saved.mainValue, QString("12,500.00"));
        QCOMPARE(run(Finance::Compound, compound("10000", "1e-80", "10", 12)).mainValue, QString("10,000.00"));
        // 1200·i/(1 − (1 + i)^−12) = 100·(1 + 6.5·i + …) with i = 1e-60/1200:
        // 100 + 5.41666…e-61, to every digit calc holds.
        const Real payment = Finance::loanPayment(Real(1200), Real::parse("1e-60"), 12);
        const Real over = payment - Real(100);
        QVERIFY2((over - Real::parse("5.4166666666666666666666666666666666e-61")).abs() < Real::parse("1e-71"),
                 qPrintable(over.toString(40)));
        // 100·((1 + i)^12 − 1)/i = 100·(12 + 66·i + …): 1200 + 5.5e-60.
        const Real plan = Finance::savingsAmount(Real(100), Real::parse("1e-60"), 12, Real(0));
        QVERIFY2((plan - Real(1200) - Real::parse("5.5e-60")).abs() < Real::parse("1e-70"),
                 qPrintable((plan - Real(1200)).toString(40)));
    }

    void reading() {
        QCOMPARE(Finance::read("").state, Finance::Empty);
        QCOMPARE(Finance::read(" \t").state, Finance::Empty);
        QCOMPARE(Finance::read("1,5").state, Finance::Number);
        QCOMPARE(Finance::read("1,5").value, Real::parse("1.5"));
        QCOMPARE(Finance::read("0,125").value, Real::parse("0.125"));
        QCOMPARE(Finance::read("1.234,56").value, Real::parse("1234.56"));
        QCOMPARE(Finance::read("1,500").state, Finance::Unclear);
        QCOMPARE(Finance::read("-1.500").state, Finance::Unclear);
        QCOMPARE(Finance::read("1,5000").value, Real::parse("1.5"));
        QCOMPARE(Finance::read("1.2.3").state, Finance::Unreadable);
        QCOMPARE(Finance::read("5%").state, Finance::Unreadable);
        QCOMPARE(Finance::read("5%", true).value, Real(5));
        QCOMPARE(Finance::read("5 %", true).value, Real(5));
        QCOMPARE(Finance::read("1e3").value, Real(1000));
        QCOMPARE(Finance::read("nan").state, Finance::Unreadable);
        QCOMPARE(Finance::read("inf").state, Finance::Unreadable);
    }

    // ---- Money ----

    void moneyFormat() {
        QCOMPARE(Finance::money(Real(0)), QString("0.00"));
        QCOMPARE(Finance::money(Real::parse("0.004")), QString("0.00"));
        QCOMPARE(Finance::money(Real::parse("0.005")), QString("0.01"));
        QCOMPARE(Finance::money(Real::parse("1.005")), QString("1.01"));
        QCOMPARE(Finance::money(Real::parse("0.125")), QString("0.13"));
        QCOMPARE(Finance::money(Real::parse("999.995")), QString("1,000.00"));
        QCOMPARE(Finance::money(Real::parse("1234567.891")), QString("1,234,567.89"));
        QCOMPARE(Finance::money(Real::parse("-1234.5")), QString("-1,234.50"));
        QCOMPARE(Finance::money(Real::parse("-0.001")), QString("0.00"));
        QCOMPARE(Finance::money(Real(100)), QString("100.00"));
        QCOMPARE(Finance::plainMoney(Real::parse("1234567.891")), QString("1234567.89"));
    }

    // ---- The model ----

    void modelFollowsFields() {
        Finance finance;
        QCOMPARE(finance.calculation(), int(Finance::Compound));
        QCOMPARE(finance.calculations(),
                 QStringList({"Compound interest", "Loan payment", "Savings plan", "Straight-line depreciation"}));
        QVERIFY(!finance.ok());
        QCOMPARE(finance.mainValue(), QString("—"));
        QCOMPARE(finance.reason(), QString("Enter the starting amount"));
        QCOMPARE(finance.copyText(), QString());

        QSignalSpy result(&finance, &Finance::resultChanged);
        QSignalSpy calculation(&finance, &Finance::calculationChanged);
        finance.setCalculation(Finance::Loan);
        QCOMPARE(calculation.size(), 1);
        QCOMPARE(finance.reason(), QString("Enter the loan amount"));
        finance.setInput("loan.amount", "200000");
        finance.setInput("loan.rate", "3,5");
        finance.setInput("loan.years", "20");
        QVERIFY(finance.ok());
        QCOMPARE(finance.mainLabel(), QString("Monthly payment"));
        QCOMPARE(finance.mainValue(), QString("1,159.92"));
        QCOMPARE(finance.copyText(), QString("1159.92"));
        QCOMPARE(finance.rows().size(), 2);
        QCOMPARE(finance.rows().at(0).toMap().value("label").toString(), QString("Total paid"));
        QCOMPARE(finance.rows().at(0).toMap().value("value").toString(), QString("278,380.66"));
        QCOMPARE(finance.inputs().value("loan.rate").toString(), QString("3,5"));
        QVERIFY(result.size() >= 3);

        // A field made wrong takes the number away at once.
        finance.setInput("loan.years", "7.3");
        QVERIFY(!finance.ok());
        QCOMPARE(finance.mainValue(), QString("—"));
        QVERIFY(finance.rows().isEmpty());
        QCOMPARE(finance.copyText(), QString());

        // Each calculation keeps its own fields.
        finance.setCalculation(Finance::Compound);
        QCOMPARE(finance.reason(), QString("Enter the starting amount"));
        finance.setInput("compound.principal", "10000");
        finance.setInput("compound.rate", "5");
        finance.setInput("compound.years", "10");
        QCOMPARE(finance.mainValue(), QString("16,288.95"));
        finance.setCompounding(3);
        QCOMPARE(finance.compounding(), 3);
        QCOMPARE(finance.mainValue(), QString("16,470.09"));
        finance.setCompounding(9);
        QCOMPARE(finance.compounding(), 3);
        finance.setCalculation(Finance::Loan);
        QCOMPARE(finance.inputs().value("loan.years").toString(), QString("7.3"));
        finance.setCalculation(17);
        QCOMPARE(finance.calculation(), int(Finance::Loan));

        finance.clear();
        QCOMPARE(finance.inputs().value("loan.amount").toString(), QString());
        QCOMPARE(finance.compounding(), 0);
        QVERIFY(!finance.ok());
    }

    // 0.10.2: "Clear fields" empties the calculation shown; what was typed
    // for the others stays.
    void clearShownKeepsTheOthers() {
        Finance finance;
        finance.setCalculation(Finance::Loan);
        finance.setInput("loan.amount", "200000");
        finance.setInput("loan.rate", "3.5");
        finance.setInput("loan.years", "20");
        finance.setCalculation(Finance::Compound);
        finance.setInput("compound.principal", "1000");
        finance.setCompounding(3);
        finance.setCalculation(Finance::Savings);
        finance.setInput("savings.deposit", "100");
        QSignalSpy inputs(&finance, &Finance::inputsChanged);
        finance.clearShown();
        QCOMPARE(inputs.size(), 1);
        QVERIFY(!finance.inputs().contains("savings.deposit"));
        QCOMPARE(finance.inputs().value("loan.amount").toString(), QString("200000"));
        QCOMPARE(finance.inputs().value("compound.principal").toString(), QString("1000"));
        QCOMPARE(finance.compounding(), 3);
        QVERIFY(!finance.ok());
        finance.setCalculation(Finance::Loan);
        QVERIFY(finance.ok());
        // Compound's own picker goes back to yearly with its fields.
        finance.setCalculation(Finance::Compound);
        finance.clearShown();
        QCOMPARE(finance.compounding(), 0);
        QVERIFY(!finance.inputs().contains("compound.principal"));
        QCOMPARE(finance.inputs().value("loan.years").toString(), QString("20"));
    }

    // F-006 (review of 0.10.2): clearing empty fields changes nothing and
    // says nothing.
    void clearShownOnEmptyFields() {
        Finance finance;
        finance.setCalculation(Finance::Loan);
        finance.setInput("savings.deposit", "100");
        QSignalSpy inputs(&finance, &Finance::inputsChanged);
        QSignalSpy result(&finance, &Finance::resultChanged);
        finance.clearShown();
        QCOMPARE(inputs.size(), 0);
        QCOMPARE(result.size(), 0);
        QCOMPARE(finance.inputs().value("savings.deposit").toString(), QString("100"));
        finance.setCalculation(Finance::Compound);
        inputs.clear();
        finance.clearShown();
        QCOMPARE(inputs.size(), 0);
        QCOMPARE(finance.compounding(), 0);
    }

    // F-006: a savings plan at 0 % over a year and a half (the last year
    // has six deposits), and the longest plans for savings and compound
    // interest, whose Total row is the main result.
    void yearlyPlanEdges() {
        Map savings{{"savings.deposit", "100"}, {"savings.rate", "0"}, {"savings.years", "1.5"}, {"savings.start", "1000"}};
        Finance::Outcome out = run(Finance::Savings, savings);
        QVERIFY(out.ok);
        QCOMPARE(out.plan, QList<QStringList>({{"1", "0.00", "2,200.00"}, {"2", "0.00", "2,800.00"},
                                               {"Total", "0.00", "2,800.00"}}));
        QCOMPARE(out.plan.last().at(2), out.mainValue);
        savings = {{"savings.deposit", "1000"}, {"savings.rate", "8"}, {"savings.years", "100"}, {"savings.start", "0"}};
        out = run(Finance::Savings, savings);
        QVERIFY(out.ok);
        QCOMPARE(out.plan.size(), 101);
        QCOMPARE(out.plan.last().at(0), QString("Total"));
        QCOMPARE(out.plan.last().at(2), out.mainValue);
        QCOMPARE(out.plan.at(99).at(2), out.mainValue);
        out = run(Finance::Compound, compound("1e12", "50", "100", 12));
        QVERIFY(out.ok);
        QCOMPARE(out.plan.size(), 101);
        QCOMPARE(out.plan.last().at(2), out.mainValue);
        QCOMPARE(out.plan.at(99).at(2), out.mainValue);
    }

    // 0.10.2: the year-by-year plan. Expected values worked out month by
    // month with Python's decimal module at 50 digits (annuity formula as
    // above, interest each month on the balance), rounded to cents.
    void yearlyPlan() {
        Finance::Outcome out = run(Finance::Loan, loan("10000", "12", "2"));
        QCOMPARE(out.planHeader, QStringList({"Year", "Interest", "Repayment", "Balance"}));
        QCOMPARE(out.plan, QList<QStringList>({{"1", "946.97", "4,701.84", "5,298.16"},
                                               {"2", "350.66", "5,298.16", "0.00"},
                                               {"Total", "1,297.63", "10,000.00", ""}}));
        QCOMPARE(out.plan.last().at(1), row(out, "Total interest"));
        QCOMPARE(out.planText, QString("Year\tInterest\tRepayment\tBalance\n1\t946.97\t4701.84\t5298.16\n"
                                       "2\t350.66\t5298.16\t0.00\nTotal\t1297.63\t10000.00\t\n"));
        // A term that ends within a year: the last year has its months only.
        out = run(Finance::Loan, loan("10000", "12", "1.5"));
        QCOMPARE(out.plan, QList<QStringList>({{"1", "852.05", "6,465.80", "3,534.20"},
                                               {"2", "124.72", "3,534.20", "0.00"},
                                               {"Total", "976.77", "10,000.00", ""}}));
        QCOMPARE(out.plan.last().at(1), row(out, "Total interest"));
        // F-005: a balance of exactly half a cent is a cent, as money() rounds it.
        out = run(Finance::Loan, loan("0.01", "0", "2"));
        QCOMPARE(out.plan.at(0), QStringList({"1", "0.00", "0.01", "0.01"}));
        out = run(Finance::Loan, loan("1200", "0", "1"));
        QCOMPARE(out.plan, QList<QStringList>({{"1", "0.00", "1,200.00", "0.00"}, {"Total", "0.00", "1,200.00", ""}}));

        Map savings{{"savings.deposit", "100"}, {"savings.rate", "6"}, {"savings.years", "2"}, {"savings.start", "1000"}};
        out = run(Finance::Savings, savings);
        QCOMPARE(out.planHeader, QStringList({"Year", "Interest", "Balance"}));
        QCOMPARE(out.plan.mid(0, 2), QList<QStringList>({{"1", "95.23", "2,295.23"}, {"2", "175.12", "3,670.36"}}));
        QCOMPARE(out.plan.last(), QStringList({"Total", row(out, "Interest earned"), out.mainValue}));

        out = run(Finance::Compound, compound("1000", "5", "3"));
        QCOMPARE(out.plan, QList<QStringList>({{"1", "50.00", "1,050.00"}, {"2", "52.50", "1,102.50"},
                                               {"3", "55.13", "1,157.63"}, {"Total", "157.63", "1,157.63"}}));
        QCOMPARE(out.plan.last().at(1), row(out, "Interest earned"));
        out = run(Finance::Compound, compound("1000", "4", "1.5", 4));
        QCOMPARE(out.plan.mid(0, 2), QList<QStringList>({{"1", "40.60", "1,040.60"}, {"2", "20.92", "1,061.52"}}));

        // No plan for depreciation, and none without a result.
        out = run(Finance::Depreciation, {{"depreciation.cost", "12000"}, {"depreciation.life", "5"}});
        QVERIFY(out.ok);
        QVERIFY(out.plan.isEmpty() && out.planHeader.isEmpty() && out.planText.isEmpty());
        out = run(Finance::Loan, loan("10000", "12", ""));
        QVERIFY(!out.ok);
        QVERIFY(out.plan.isEmpty() && out.planText.isEmpty());
        // The largest term: one row a year, the last balance paid off.
        out = run(Finance::Loan, loan("1e15", "100", "100"));
        QVERIFY(out.ok);
        QCOMPARE(out.plan.size(), 101);
        QCOMPARE(out.plan.at(99).at(3), QString("0.00"));

        // The model hands the plan to the page.
        Finance finance;
        finance.setCalculation(Finance::Loan);
        finance.setInput("loan.amount", "10000");
        finance.setInput("loan.rate", "12");
        finance.setInput("loan.years", "2");
        QCOMPARE(finance.planHeader(), QStringList({"Year", "Interest", "Repayment", "Balance"}));
        QCOMPARE(finance.plan().size(), 3);
        QCOMPARE(finance.plan().at(0).toStringList(), QStringList({"1", "946.97", "4,701.84", "5,298.16"}));
        QVERIFY(finance.planText().startsWith("Year\tInterest"));
    }

    void fieldsAndAssumptions() {
        Finance finance;
        const QStringList expected[] = {
            {"compound.principal", "compound.rate", "compound.years"},
            {"loan.amount", "loan.rate", "loan.years"},
            {"savings.deposit", "savings.rate", "savings.years", "savings.start"},
            {"depreciation.cost", "depreciation.residual", "depreciation.life", "depreciation.after"},
        };
        QStringList assumptions;
        for (int c = 0; c < Finance::CalculationCount; ++c) {
            finance.setCalculation(c);
            QStringList keys;
            for (const QVariant &field : finance.fields()) {
                keys << field.toMap().value("key").toString();
                QVERIFY(!field.toMap().value("label").toString().isEmpty());
            }
            QCOMPARE(keys, expected[c]);
            QVERIFY(!finance.assumption().isEmpty());
            assumptions << finance.assumption();
        }
        QCOMPARE(assumptions.at(Finance::Loan),
                 QString("Monthly payments, interest charged monthly at one twelfth of the annual rate; "
                         "totals use the payment before rounding to cents."));
        QCOMPARE(QSet<QString>(assumptions.begin(), assumptions.end()).size(), 4);
        QCOMPARE(finance.compoundingNames(), QStringList({"Yearly", "Half-yearly", "Quarterly", "Monthly"}));
        QVERIFY(!finance.handleKey(Qt::Key_5, "5", 0));
    }
};

CALC_TEST(FinanceTests)
#include "test_finance.moc"
