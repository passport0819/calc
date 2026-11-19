#include <QtTest>

#include "numbertext.h"
#include "testregistry.h"

// The one rule for pasted numbers (src/numbertext.h).
class NumberTextTests : public QObject {
    Q_OBJECT

private slots:
    void readsPastedNumbers_data() {
        QTest::addColumn<QString>("pasted");
        QTest::addColumn<QString>("plain");

        QTest::newRow("integer") << "1234" << "1234";
        QTest::newRow("decimal point") << "1.5" << "1.5";
        QTest::newRow("decimal comma") << "1,5" << "1.5";
        QTest::newRow("German") << "1.234,56" << "1234.56";
        QTest::newRow("English") << "1,234.56" << "1234.56";
        QTest::newRow("German millions") << "1.000.000" << "1000000";
        QTest::newRow("English millions") << "1,234,567" << "1234567";
        QTest::newRow("German millions with cents") << "1.234.567,89" << "1234567.89";
        QTest::newRow("English millions with cents") << "1,234,567.89" << "1234567.89";
        // The owner's recorded choice: a lone comma is a decimal comma.
        QTest::newRow("lone comma, three digits") << "1,234" << "1.234";
        QTest::newRow("lone point, three digits") << "1.234" << "1.234";
        QTest::newRow("trailing point") << "5." << "5.";
        QTest::newRow("leading point") << ".5" << "0.5";
        QTest::newRow("leading comma") << ",5" << "0.5";
        QTest::newRow("negative") << "-12,5" << "-12.5";
        QTest::newRow("unicode minus") << QString::fromUtf8("−12.5") << "-12.5";
        QTest::newRow("plus") << "+7" << "7";
        QTest::newRow("exponent") << "1.5e-7" << "1.5e-7";
        QTest::newRow("exponent, comma") << "1,5E+3" << "1.5e+3";
        QTest::newRow("exponent, no sign") << "2e10" << "2e10";
        QTest::newRow("spaces around") << "  42  " << "42";
        QTest::newRow("space groups") << "1 234 567" << "1234567";
        QTest::newRow("no-break space groups") << QString::fromUtf8("1 234,5") << "1234.5";
        QTest::newRow("narrow no-break space groups") << QString::fromUtf8("1 234") << "1234";
        QTest::newRow("Swiss groups") << "1'234.50" << "1234.50";
        QTest::newRow("Swiss groups, typographic") << QString::fromUtf8("1’234’567") << "1234567";
        QTest::newRow("thin space groups") << QString::fromUtf8("10\u2009000") << "10000";
        QTest::newRow("space groups, ten thousand") << "10 000" << "10000";
        QTest::newRow("space groups, exponent") << "1 234e3" << "1234e3";
        QTest::newRow("space groups, negative") << "-1 234,5" << "-1234.5";
        QTest::newRow("euro behind") << QString::fromUtf8("12,50 €") << "12.50";
        QTest::newRow("dollar in front") << "$1,234.50" << "1234.50";
        QTest::newRow("minus before the currency") << QString::fromUtf8("-€5") << "-5";
        QTest::newRow("minus after the currency") << QString::fromUtf8("€-5") << "-5";
        QTest::newRow("zeros kept") << "0.000" << "0.000";
        QTest::newRow("zero") << "0" << "0";
        QTest::newRow("zero, decimal comma") << "0,5" << "0.5";
        QTest::newRow("zero, decimal point") << "0.5" << "0.5";
        QTest::newRow("zero, lone comma, three digits") << "0,123" << "0.123";

        // Refused rather than guessed.
        QTest::newRow("empty") << "" << "";
        QTest::newRow("only a sign") << "-" << "";
        QTest::newRow("only a point") << "." << "";
        QTest::newRow("word") << "abc" << "";
        QTest::newRow("number and word") << "12 kg" << "";
        QTest::newRow("two numbers") << "1.5 2.5" << "";
        // Grouping is 1-3 digits, then groups of exactly three, in the whole
        // part only, with one kind of separator throughout; never a line or
        // cell break. Anything else between digits is two numbers.
        QTest::newRow("two numbers, space") << "10 20" << "";
        QTest::newRow("two digits, space") << "1 5" << "";
        QTest::newRow("decimal and number") << "1.5 2" << "";
        QTest::newRow("year and month") << "2026 11" << "";
        QTest::newRow("feet and inches") << "5'10" << "";
        QTest::newRow("two lines") << "10\n20" << "";
        QTest::newRow("two cells") << "10\t20" << "";
        QTest::newRow("two lines, converter") << "12\n34" << "";
        QTest::newRow("line break in groups") << "1\n234" << "";
        QTest::newRow("tab in groups") << "1\t234" << "";
        QTest::newRow("Windows line break") << "1\r\n234" << "";
        QTest::newRow("short last group") << "1 234 56" << "";
        QTest::newRow("long first group") << "1234 567" << "";
        QTest::newRow("mixed separators") << "1 234'567" << "";
        QTest::newRow("space group in the fraction") << "1.234 567" << "";
        QTest::newRow("space and comma groups") << "1 234,567,890" << "";
        QTest::newRow("double space") << "1  234" << "";
        QTest::newRow("bad groups") << "1,23,4" << "";
        QTest::newRow("bad point groups") << "1.2.3" << "";
        QTest::newRow("group in the fraction") << "1.5,000,000" << "";
        QTest::newRow("two decimal signs") << "1,5.5,5" << "";
        QTest::newRow("long first group") << "1234,567,890" << "";
        QTest::newRow("expression") << "1+2" << "";
        QTest::newRow("hex") << "0x1F" << "";
        QTest::newRow("two exponents") << "1e5e5" << "";
        QTest::newRow("date") << "12.03.2026" << "";
        // No grouping style writes a first group of 0: these are two
        // numbers, a code or a version, not grouped digits.
        QTest::newRow("zero group, space") << "0 123" << "";
        QTest::newRow("zero group, space, 500") << "0 500" << "";
        QTest::newRow("zeros group, space") << "00 000" << "";
        QTest::newRow("zero group, apostrophe") << "0'123" << "";
        QTest::newRow("zero group, points") << "0.123.456" << "";
        QTest::newRow("zero group, commas") << "0,123,456" << "";
        QTest::newRow("zero group, German with cents") << "0.123,45" << "";
        QTest::newRow("zero group, English with cents") << "0,123.45" << "";
    }

    void readsPastedNumbers() {
        QFETCH(QString, pasted);
        QFETCH(QString, plain);
        QCOMPARE(NumberText::plain(pasted), plain);
    }
};

CALC_TEST(NumberTextTests)
#include "test_numbertext.moc"
