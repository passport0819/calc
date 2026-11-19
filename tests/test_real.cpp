#include <QtTest>

#include "real.h"
#include "testregistry.h"

class RealTests : public QObject {
    Q_OBJECT

private slots:
    void decimalSumsAreExact() {
        QCOMPARE((Real::parse("0.1") + Real::parse("0.2")).format(16), QString("0.3"));
        QCOMPARE((Real(1) / Real(3) * Real(3)).format(16), QString("1"));
    }

    void formatsLikeWindows_data() {
        QTest::addColumn<QString>("input");
        QTest::addColumn<int>("digits");
        QTest::addColumn<QString>("expected");
        QTest::newRow("third") << "0.33333333333333333333333" << 16 << "0.3333333333333333";
        QTest::newRow("two zeros stay plain") << "0.001" << 16 << "0.001";
        QTest::newRow("three zeros go scientific") << "0.0001" << 16 << "1e-4";
        QTest::newRow("sixteen nines") << "9999999999999999" << 16 << "9999999999999999";
        QTest::newRow("seventeen digits") << "99999999999999999" << 16 << "1e+17";
        QTest::newRow("thousands") << "1200" << 16 << "1200";
        QTest::newRow("negative small") << "-0.00012345" << 16 << "-1.2345e-4";
        QTest::newRow("carry to one") << "0.0999999999999999999" << 16 << "0.1";
    }

    void formatsLikeWindows() {
        QFETCH(QString, input);
        QFETCH(int, digits);
        QFETCH(QString, expected);
        bool ok = false;
        const Real value = Real::parse(input, &ok);
        QVERIFY(ok);
        QCOMPARE(value.format(digits), expected);
    }

    void scientificNotationKey() {
        QCOMPARE(Real(5).format(16, true), QString("5.e+0"));
        QCOMPARE(Real(1500).format(16, true), QString("1.5e+3"));
    }

    // Ratpak rounds the exact value by adding half a unit one place below the
    // last shown digit, so an exact tie always goes away from zero. MPFR's
    // round-to-nearest-even on the binary value would send some ties down.
    void halfWayRoundsAwayFromZero_data() {
        QTest::addColumn<QString>("lhs");
        QTest::addColumn<QString>("op");
        QTest::addColumn<QString>("rhs");
        QTest::addColumn<int>("digits");
        QTest::addColumn<QString>("expected");
        QTest::newRow("decimal tie below one") << "0.2222222222222223" << "/" << "2" << 16 << "0.1111111111111112";
        QTest::newRow("binary exact tie") << "2.000000000000001" << "/" << "4" << 16 << "0.5000000000000003";
        QTest::newRow("whole tie") << "4503599627370497" << "/" << "2" << 16 << "2251799813685249";
        QTest::newRow("plus a half") << "1234567890123456" << "+" << "0.5" << 16 << "1234567890123457";
        QTest::newRow("third tie") << "0.3333333333333335" << "/" << "2" << 16 << "0.1666666666666668";
        QTest::newRow("negative tie") << "-0.2222222222222223" << "/" << "2" << 16 << "-0.1111111111111112";
        QTest::newRow("scientific tie") << "-990638933150587715094826421617755" << "/" << "300000000" << 32
                                        << "-3302129777168625716982754.7387259";
        QTest::newRow("tie that is even in binary") << "0.2222222222222221" << "/" << "2" << 16 << "0.1111111111111111";
        QTest::newRow("below half stays") << "0.22222222222222228" << "/" << "2" << 16 << "0.1111111111111111";
        QTest::newRow("carry into new digit") << "1999999999999999" << "+" << "0.5" << 16 << "2000000000000000";
    }

    void halfWayRoundsAwayFromZero() {
        QFETCH(QString, lhs);
        QFETCH(QString, op);
        QFETCH(QString, rhs);
        QFETCH(int, digits);
        QFETCH(QString, expected);
        const Real a = Real::parse(lhs);
        const Real b = Real::parse(rhs);
        const Real value = op == "/" ? a / b : a + b;
        QCOMPARE(value.format(digits), expected);
        // roundedToSignificant uses the same rule.
        QCOMPARE(value.roundedToSignificant(digits).format(digits + 10), expected);
    }

    // format(n, true) always gives n significant digits, also below one; the
    // converter relies on that. The calculator's F-E rule for numbers below
    // one lives in CalcEngine.
    void scientificKeepsSignificantDigits() {
        QCOMPARE((Real(1) / Real(11)).format(32, true), QString("9.0909090909090909090909090909091e-2"));
        QCOMPARE((Real(1) / Real(3000)).format(16, true), QString("3.333333333333333e-4"));
    }

    void roundingNoiseSnapsToZero() {
        const Real two(2);
        QVERIFY((two.sqrt() * two.sqrt() - two).snapped(two).isZero());
        QVERIFY(Real::pi().sin().snapped(Real::pi()).isZero());
    }

    // A value stands for the short decimal its noise hides; 1 ÷ 3 and √2
    // stand only for themselves.
    void shortDecimals() {
        const Real third = Real(1) / Real(3);
        const Real eleven = Real::parse("3.3") / Real::parse("0.3");
        QVERIFY(!eleven.isInteger()); // the noise this is about
        QVERIFY(eleven.isShortDecimal());
        QVERIFY(eleven.denoised() == Real(11));
        QVERIFY((Real::parse("0.1") * Real(3)).denoised() == Real::parse("0.3"));
        QVERIFY(Real::parse("2.9999999").isShortDecimal());
        QVERIFY(Real::parse("2.9999999").denoised() == Real::parse("2.9999999"));
        QVERIFY(Real::parse("-12345678901234567890123456789012e80").isShortDecimal());
        QVERIFY(Real().isShortDecimal());
        QVERIFY(!third.isShortDecimal());
        QVERIFY(third.denoised() == third);
        QVERIFY(!Real(2).sqrt().isShortDecimal());
        QVERIFY(!Real::pi().isShortDecimal());
        QVERIFY(!Real::nan().isShortDecimal());
    }

    void decimalRemainders() {
        bool known = false;
        auto rem = [&](const char *a, const char *b) {
            return Real::parse(a).decimalRemainder(Real::parse(b), &known).toString(32);
        };
        QCOMPARE(rem("1", "0.1"), QString("0"));
        QVERIFY(known);
        QCOMPARE(rem("0.3", "0.1"), QString("0"));
        QCOMPARE(rem("5.5", "1.1"), QString("0"));
        QCOMPARE(rem("-5.5", "1.1"), QString("0"));
        QCOMPARE(rem("1", "0.3"), QString("0.1"));
        QCOMPARE(rem("-1", "0.3"), QString("-0.1")); // the sign of the dividend
        QCOMPARE(rem("1", "-0.3"), QString("0.1"));
        QCOMPARE(rem("0.3", "0.7"), QString("0.3"));
        QCOMPARE(rem("1e-300", "7"), QString("1e-300"));
        QCOMPARE(rem("1e99", "360"), QString("280"));
        QCOMPARE(rem("1e5000", "360"), QString("280"));
        QCOMPARE(rem("1e70", "0.3"), QString("0.1"));
        QVERIFY(known);

        const Real third = Real(1) / Real(3);
        QCOMPARE((third * Real(2)).decimalRemainder(third, &known).toString(32), QString("0"));
        QVERIFY(known);
        QCOMPARE(Real(2).sqrt().decimalRemainder(Real(1), &known).toString(32),
                 QString("0.4142135623730950488016887242097"));
        QVERIFY(known);
        (third * Real::parse("1e40")).decimalRemainder(Real(7), &known);
        QVERIFY(!known);
    }

    // Only rounding noise makes a value stand for a short decimal; real
    // digits beyond the 60th, and exact whole numbers, stay.
    void exactValuesAreNotCleaned() {
        bool known = false;
        const Real big = Real(10).pow(Real(61)) + Real(7);
        QVERIFY(!big.isRounded());
        QVERIFY(!big.isShortDecimal());
        QVERIFY(big.denoised() == big);
        QCOMPARE(big.decimalRemainder(Real(10), &known).toString(32), QString("7"));
        QVERIFY(known);
        QCOMPARE(Real(2).pow(Real(200)).decimalRemainder(Real(7), &known).toString(32), QString("4"));
        QVERIFY(known);
        QCOMPARE(Real(50).factorial().decimalRemainder(Real(7), &known).toString(32), QString("0"));
        QVERIFY(known);
        QVERIFY(!Real(50).factorial().isRounded());
        // An exact whole number is short only when it is the decimal exactly.
        QVERIFY(Real(10).pow(Real(61)).isShortDecimal());
        QVERIFY(Real(11).isShortDecimal());

        const Real above = Real(1) + Real::parse("1e-61");
        QVERIFY(!above.isShortDecimal());
        QCOMPARE(above.denoised().ceil().toString(32), QString("2"));
        const Real below = Real(1) - Real::parse("1e-61");
        QCOMPARE(below.denoised().floor().toString(32), QString("0"));
        // Within the noise allowed (2^-240, about 10^-72) it is the decimal.
        QVERIFY((Real(1) + Real::parse("1e-75")).isShortDecimal());

        // Rounding is remembered; typed numbers stand for what was typed.
        QVERIFY(!Real::parse("0.1").isRounded());
        QVERIFY((Real::parse("0.1") * Real(3)).isRounded());
        QVERIFY((Real(1) / Real(3)).isRounded());
        QVERIFY(Real::pi().isRounded());
        QVERIFY(!Real::parse("1e99").isRounded());
        QVERIFY((-(Real(1) / Real(3))).isRounded());
        Real copy;
        copy = Real(1) / Real(3);
        QVERIFY(copy.isRounded());

        // Whole numbers whose last digits the 256 bits lost.
        Real(3).pow(Real(200)).decimalRemainder(Real(7), &known);
        QVERIFY(!known);
        (Real(2).pow(Real(300)) + Real(1)).decimalRemainder(Real(2), &known);
        QVERIFY(!known);
        (Real::parse("1e99") + Real(90)).decimalRemainder(Real(360), &known);
        QVERIFY(!known);
        QCOMPARE(Real::parse("1e99").decimalRemainder(Real(360), &known).toString(32), QString("280"));
        QVERIFY(known);
    }

    void functions() {
        QCOMPARE(Real(-8).root(Real(3)).format(16), QString("-2"));
        QCOMPARE(Real(20).factorial().format(32), QString("2432902008176640000"));
        QVERIFY(Real(-1).factorial().isNaN());
        QVERIFY(Real(-1).sqrt().isNaN());
    }

    void parsing() {
        bool ok = true;
        Real::parse("abc", &ok);
        QVERIFY(!ok);
        Real::parse("", &ok);
        QVERIFY(!ok);
        QCOMPARE(Real::parse("1,5", &ok).format(16), QString("1.5"));
        QVERIFY(ok);
        QCOMPARE(Real::parse(".5", &ok).format(16), QString("0.5"));
        QCOMPARE(Real::parse("1.e+3", &ok).format(16), QString("1000"));
        QVERIFY(ok);
    }
};

CALC_TEST(RealTests)
#include "test_real.moc"
