#include <QTemporaryDir>
#include <QtTest>

#include "calcengine.h"
#include "freetext.h"
#include "notepad.h"
#include "qalc.h"
#include "testregistry.h"

// Findings R07, R08, R09, R14, R16, R17 and R18 of the cloud audit of
// 4ce0abf (calculation core): each row failed before its fix.
class AuditBTests : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;

    static void keys(CalcEngine &calc, const QString &sequence) {
        for (const QString &token : sequence.split(' ', Qt::SkipEmptyParts))
            calc.press(token);
    }

    QVariantMap lineOf(const QString &text, int index = 0) {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText(text);
        return pad.lines().at(index).toMap();
    }

    static QString describe(const QString &input, const QVariantMap &map) {
        return QString("%1: state %2, result %3, message %4, english %5")
            .arg(input, map.value("state").toString(), map.value("result").toString(),
                 map.value("message").toString(), FreeText::translate(input).english);
    }

    void refused(const QString &input, int index = 0) {
        const QVariantMap map = lineOf(input, index);
        QVERIFY2(map.value("state").toString() == "error", qPrintable(describe(input, map)));
        QVERIFY(map.value("result").toString().isEmpty());
    }

    void okWith(const QString &input, const QString &result, int index = 0) {
        const QVariantMap map = lineOf(input, index);
        QVERIFY2(map.value("state").toString() == "ok", qPrintable(describe(input, map)));
        QCOMPARE(map.value("result").toString(), result);
    }

private slots:
    void initTestCase() {
        QVERIFY(m_dir.isValid());
        Qalc::instance().loadRates(m_dir.filePath("qalculate"), {});
    }

    // R07: with the precedence stack full, ')' and '=' still close the
    // parentheses; before, ')' was ignored and '=' never returned.
    void fullPrecedenceStackStillCloses() {
        CalcEngine calc;
        calc.setScientific(true);
        for (int i = 0; i < 12; ++i)
            keys(calc, "( 1 + 2 *");
        keys(calc, "3 pow 4");
        QCOMPARE(calc.openParens(), 12);
        keys(calc, ")");
        QCOMPARE(calc.openParens(), 11);
        QCOMPARE(calc.display(), QString("163"));
        keys(calc, "=");
        QCOMPARE(calc.openParens(), 0);
        // 1 + 2 × (…) eleven more times around 163.
        QCOMPARE(calc.display(), QString("335,871"));
    }

    void equalsClosesAFullPrecedenceStack() {
        CalcEngine calc;
        calc.setScientific(true);
        for (int i = 0; i < 12; ++i)
            keys(calc, "( 1 + 2 *");
        keys(calc, "3 pow 4 =");
        QCOMPARE(calc.openParens(), 0);
        QCOMPARE(calc.display(), QString("335,871"));
    }

    // R07: an operator that would need one more place on the full stack is
    // refused as a whole; before, the pending "1 +" was dropped silently
    // and the result was off.
    void operatorOnAFullStackIsRefused() {
        CalcEngine calc;
        calc.setScientific(true);
        for (int i = 0; i < 12; ++i)
            keys(calc, "( 1 + 2 *");
        keys(calc, "( 1 + 2");
        const QString before = calc.expression();
        keys(calc, "*");
        QCOMPARE(calc.expression(), before);
        // The refused × still ends the typing of 2, so 3 replaces it, as
        // the display and the expression line show: the innermost
        // parenthesis is 1 + 3, and each of the twelve around it 1 + 2 × x.
        keys(calc, "3");
        QCOMPARE(calc.display(), QString("3"));
        keys(calc, "=");
        QCOMPARE(calc.openParens(), 0);
        QVERIFY2(calc.expression().endsWith(QString("(1 + 3") + QString(13, ')') + " ="), qPrintable(calc.expression()));
        QCOMPARE(calc.display(), QString("20,479"));
    }

    // R08: a first group of thousands with a leading zero is no number.
    void leadingZeroGroupsRefused_data() {
        QTest::addColumn<QString>("input");
        QTest::newRow("0.000.001") << "0.000.001";
        QTest::newRow("0.123.456") << "0.123.456";
        QTest::newRow("0,123,456 * 2") << "0,123,456 * 2";
        QTest::newRow("0.123,45") << "0.123,45";
        QTest::newRow("0,123.45") << "0,123.45";
    }
    void leadingZeroGroupsRefused() {
        QFETCH(QString, input);
        refused(input);
    }

    void groupsStillRead() {
        okWith("1.000.000", "1,000,000");
        okWith("1.234,5", "1,234.5");
        okWith("0,5", "0.5");
    }

    // R09: '%' or '‰' with no value before it inside a line is refused.
    void percentWithoutValueRefused_data() {
        QTest::addColumn<QString>("input");
        QTest::newRow("5 + %") << "5 + %";
        QTest::newRow("(%) * 3") << "(%) * 3";
        QTest::newRow("deleted share") << "200 € - % von 200 €";
        QTest::newRow("deleted share, no unit") << "1000 - % von 200";
        QTest::newRow("per mille after minus") << "5 - ‰";
        // At the start of a line (the user's choice, 08.12.2026).
        QTest::newRow("line start %") << "% von 340";
        QTest::newRow("line start Prozent") << "Prozent von 50";
        QTest::newRow("line start per mille") << "‰ von 1000";
        QTest::newRow("line start % of") << "% of 50";
    }
    void percentWithoutValueRefused() {
        QFETCH(QString, input);
        refused(input);
    }

    void percentWithValueStillRead() {
        okWith("200 € - 15 % von 200 €", "170 €");
        okWith("5 + 10 %", "5.5");
    }

    // R14: thousands grouped with spaces before "Grad Celsius".
    void spaceGroupedTemperature() {
        const QString expected = lineOf("1000 Grad Celsius in Fahrenheit").value("result").toString();
        QCOMPARE(expected, QString("1,832 °F"));
        okWith("1 000 Grad Celsius in Fahrenheit", expected);
        okWith("10 000 degrees Fahrenheit in Celsius", lineOf("10000 degrees Fahrenheit in Celsius").value("result").toString());
        okWith("100 Grad Celsius in Fahrenheit", "212 °F");
    }

    // R16: any number of parentheses around a date word.
    void doubleParenthesesAroundADate() {
        okWith("(heute) + 1 Tag", "Saturday, November 14, 2026");
        okWith("((heute)) + 1 Tag", "Saturday, November 14, 2026");
        okWith("((today)) + 1 day", "Saturday, November 14, 2026");
        okWith("(((heute))) + 3 Tage", "Monday, November 16, 2026");
    }

    // R17: a negated temperature, or one times numbers, below 0 K.
    void belowAbsoluteZero_data() {
        QTest::addColumn<QString>("input");
        QTest::addColumn<int>("index");
        QTest::newRow("negated") << "-(300 °C) in K" << 0;
        QTest::newRow("negated to °F") << "-(300 °C) in °F" << 0;
        QTest::newRow("times 2") << "-150 °C * 2 in K" << 0;
        QTest::newRow("2 times") << "2 * -150 °C in K" << 0;
        QTest::newRow("negated name") << "T = 300 °C\n-T in K" << 1;
        QTest::newRow("name times 1") << "U = -300 °C\nU * 1 in K" << 1;
    }
    void belowAbsoluteZero() {
        QFETCH(QString, input);
        QFETCH(int, index);
        const QVariantMap map = lineOf(input, index);
        QVERIFY2(map.value("state").toString() == "error", qPrintable(describe(input, map)));
        QCOMPARE(map.value("message").toString(), QString("Below absolute zero"));
    }

    void aboveAbsoluteZeroStillConverted() {
        okWith("-(100 °C) in K", "173.15 K");
        okWith("-5 K in K", "−5 K");
        okWith("2 * 150 °C in K", "573.15 K");
    }

    // R18: the exponent of a unit is never grouped, negative ones too.
    void negativeUnitExponentUngrouped() {
        okWith("5 m^-1234", "5 m^−1234");
        okWith("1 / m^1234", "1 m^−1234");
        okWith("2 km^1000", "2 km^1000");
    }
};

CALC_TEST(AuditBTests)

#include "test_audit_b.moc"
