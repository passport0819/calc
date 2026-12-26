#include <QtTest>

#include <QJsonArray>
#include <QJsonObject>
#include <QSignalSpy>

#include "calcengine.h"
#include "programmer.h"
#include "real.h"
#include "testregistry.h"

// Mistakes of the two engines behind Simple, Scientific and Programmer found
// in the review of 0.16.0 (Dec 2026). Every row that says "stays" passed
// before too and must go on passing: the neighbours of what was put right.
class FixEngineTests : public QObject {
    Q_OBJECT

private:
    // Keys separated by spaces; several digits (with a point) type one by
    // one. "@MS", "@MR", "@M+", "@M-", "@MC" are the memory keys,
    // "@paste:<number>" pastes, "@bit:<n>" flips a bit, "24x(" is 24 keys "(".
    template <typename Engine>
    static void keys(Engine &engine, const QString &sequence) {
        const QStringList tokens = sequence.split(' ', Qt::SkipEmptyParts);
        for (const QString &token : tokens) {
            if (token.startsWith("@paste:")) {
                QVERIFY2(engine.paste(token.mid(7)), qPrintable(token));
            } else if (token.startsWith("@bit:")) {
                if constexpr (std::is_same_v<Engine, ProgrammerEngine>)
                    engine.toggleBit(token.mid(5).toInt());
            } else if (token.startsWith('@')) {
                engine.memoryAction(token.mid(1), -1);
            } else if (token.contains("x(")) {
                for (int i = token.section('x', 0, 0).toInt(); i > 0; --i)
                    engine.press("(");
            } else if (token.size() > 1 && (token.at(0).isDigit() || token.at(0) == '.')) {
                for (const QChar ch : token)
                    engine.press(ch);
            } else {
                engine.press(token);
            }
        }
    }

    static void columns() {
        QTest::addColumn<QString>("sequence");
        QTest::addColumn<QString>("display");
        QTest::addColumn<QString>("expression"); // null: not checked
    }

    // The history as "expression -> result", newest first.
    static QStringList history(const CalcEngine &calc) {
        QStringList entries;
        for (const QVariant &item : calc.history())
            entries << item.toMap().value("expression").toString() + " -> " + item.toMap().value("result").toString();
        return entries;
    }

private slots:
    // ---- A digit or point right after ")" (engine-1, modes-1) ----

    void digitAfterBracketKeepsWhatWaits_data() {
        columns();
        QTest::newRow("sum") << "1 + ( 2 ) 3 =" << "7" << "1 + (2) × 3 =";
        QTest::newRow("product") << "2 * ( 3 ) 4 =" << "24" << "2 × (3) × 4 =";
        QTest::newRow("point") << "10 - ( 2 ) .5 =" << "9" << "10 − (2) × 0.5 =";
        QTest::newRow("power") << "2 pow ( 3 ) 2 =" << "16" << "2 ^ (3) × 2 =";
        QTest::newRow("inside a bracket") << "( 1 + 2 ( 3 ) 4 ) * 2 =" << "50" << "(1 + 2 × (3) × 4) × 2 =";
        QTest::newRow("sum in the bracket") << "1 + ( 2 + 3 ) 4 =" << "21" << "1 + (2 + 3) × 4 =";
        QTest::newRow("two waiting") << "10 - 4 * ( 2 ) 3 =" << "-14" << "10 − 4 × (2) × 3 =";
        QTest::newRow("backspace between") << "1 + ( 2 ) back 3 =" << "7" << "1 + (2) × 3 =";
        QTest::newRow("open bracket stays open") << "2 * ( 1 + ( 2 ) 3 ) =" << "14" << "2 × (1 + (2) × 3) =";
        // The calculation before the bracket ends in an error, as with ×.
        QTest::newRow("error before the product") << "1 / ( 0 ) 3" << "Cannot divide by zero" << QString();
        QTest::newRow("stays: nothing waiting") << "( 8 ) 2 =" << "16" << "(8) × 2 =";
        QTest::newRow("stays: point, nothing waiting") << "( 8 ) .5 =" << "4" << "(8) × 0.5 =";
        QTest::newRow("stays: several digits") << "( 2 ) 34 =" << "68" << "(2) × 34 =";
        QTest::newRow("stays: after equals") << "2 + 3 = ( 4 ) 5 =" << "20" << "(4) × 5 =";
        QTest::newRow("stays: times typed") << "1 + ( 2 ) * 3 =" << "7" << "1 + (2) × 3 =";
        QTest::newRow("stays: bracket after bracket") << "1 + ( 2 ) ( 3 ) =" << "7" << "1 + (2) × (3) =";
        QTest::newRow("stays: number before bracket") << "1 + 2 ( 3 ) =" << "7" << "1 + 2 × (3) =";
        QTest::newRow("stays: repeated equals") << "( 3 ) 2 = =" << "12" << "6 × 2 =";
    }

    void digitAfterBracketKeepsWhatWaits() {
        QFETCH(QString, sequence);
        QFETCH(QString, display);
        QFETCH(QString, expression);
        CalcEngine calc;
        calc.setScientific(true);
        keys(calc, sequence);
        QCOMPARE(calc.display(), display);
        if (!expression.isNull())
            QCOMPARE(calc.expression(), expression);
        // Programmer has the same rule; it has no point and no power.
        if (sequence.contains('.') || sequence.contains("pow"))
            return;
        ProgrammerEngine prog;
        keys(prog, sequence);
        QCOMPARE(prog.display(), display);
        if (!expression.isNull())
            QCOMPARE(prog.expression(), expression);
    }

    void digitAfterBracketShowsWhileTyping() {
        CalcEngine calc;
        calc.setScientific(true);
        keys(calc, "1 + ( 2 ) 3");
        QCOMPARE(calc.display(), QString("3"));
        QCOMPARE(calc.expression(), QString("1 + (2) ×"));
        QCOMPARE(calc.openParens(), 0);
        keys(calc, "=");
        QCOMPARE(history(calc), QStringList({"1 + (2) × 3 = -> 7"}));
    }

    // ---- The deepest nesting (modes-4) ----

    void deepNestingEnds_data() {
        columns();
        QTest::newRow("24 brackets") << "24x( 1 + 2 * 3 =" << "7" << QString();
        QTest::newRow("24 brackets, closed by hand") << "24x( 1 + 2 * 3 )" << "7" << QString();
        QString nested;
        for (int i = 0; i < 12; ++i)
            nested += "1 + 2 * ( ";
        QTest::newRow("12 brackets with a sum each") << nested + "1 + 2 * 3 =" << "32,767" << QString();
        // × and the bracket would need two places where one is left: the
        // bracket is refused as at the full depth, so the 3 is a new number.
        QTest::newRow("bracket after a number, one place left") << "24x( 1 + 2 ( 3 =" << "4" << QString();
        // Refused after ")" too; the 3 then multiplies as any digit there.
        QTest::newRow("bracket after a bracket, one place left") << "24x( 1 + ( 2 ) ( 3 ) =" << "7" << QString();
        QTest::newRow("stays: bracket after a bracket") << "23x( 1 + ( 2 ) ( 3 ) =" << "7" << QString();
        QTest::newRow("stays: two places left") << "23x( 1 + 2 ( 3 ) =" << "7" << QString();
        QTest::newRow("stays: 30 brackets") << "30x( 5 =" << "5" << QString();
    }

    void deepNestingEnds() {
        QFETCH(QString, sequence);
        QFETCH(QString, display);
        CalcEngine calc;
        calc.setScientific(true);
        keys(calc, sequence);
        QCOMPARE(calc.display(), display);
        ProgrammerEngine prog;
        // "=" used to run for ever here; a refused ")" is seen first.
        if (sequence.endsWith('=')) {
            keys(prog, sequence.chopped(1));
            const int open = prog.openParens();
            prog.press(")");
            QCOMPARE(prog.openParens(), open - 1);
            prog.press("C");
        }
        keys(prog, sequence);
        QCOMPARE(prog.display(), display);
    }

    void operatorOnAFullStackIsRefused() {
        // OR below + below ×: the third one would need a 26th place.
        ProgrammerEngine prog;
        keys(prog, "24x( 1 or 2 + 3");
        const QString before = prog.expression();
        keys(prog, "*");
        QCOMPARE(prog.expression(), before);
        keys(prog, "=");
        QCOMPARE(prog.display(), QString("5"));
        QCOMPARE(prog.openParens(), 0);
        keys(prog, "C 2 + 3 =");
        QCOMPARE(prog.display(), QString("5"));
    }

    // ---- "(" after a number that was not typed digit by digit (engine-6) ----

    void bracketAfterANumberMultiplies_data() {
        columns();
        QTest::newRow("typed negative") << "5 negate ( 2 + 3 ) =" << "-25" << "-5 × (2 + 3) =";
        QTest::newRow("pasted negative") << "@paste:-5 ( 2 + 3 ) =" << "-25" << "-5 × (2 + 3) =";
        QTest::newRow("negated bracket") << "( 2 ) negate ( 3 ) =" << "-6" << "negate(2) × (3) =";
        QTest::newRow("negative operand") << "5 + 3 negate ( 2 ) =" << "-1" << "5 + -3 × (2) =";
        QTest::newRow("memory") << "7 @MS C @MR ( 2 ) =" << "14" << "7 × (2) =";
        QTest::newRow("memory operand") << "7 @MS C 1 + @MR ( 2 ) =" << "15" << "1 + 7 × (2) =";
        QTest::newRow("stays: typed positive") << "5 ( 2 + 3 ) =" << "25" << "5 × (2 + 3) =";
        QTest::newRow("stays: operator before") << "5 negate * ( 2 + 3 ) =" << "-25" << "-5 × (2 + 3) =";
        QTest::newRow("stays: finished calculation") << "5 + 3 = ( 2 ) =" << "2" << "(2) =";
        // Nothing was typed, so ± did nothing and there is no factor 0.
        QTest::newRow("stays: sign without a number") << "negate ( 2 + 3 ) =" << "5" << "(2 + 3) =";
        QTest::newRow("stays: sign after CE") << "7 CE negate ( 2 + 3 ) =" << "5" << "(2 + 3) =";
        QTest::newRow("stays: typed zero") << "0 ( 2 + 3 ) =" << "0" << "0 × (2 + 3) =";
        QTest::newRow("typed zero with sign") << "0 negate ( 2 + 3 ) =" << "0" << "0 × (2 + 3) =";
    }

    void bracketAfterANumberMultiplies() {
        QFETCH(QString, sequence);
        QFETCH(QString, display);
        QFETCH(QString, expression);
        CalcEngine calc;
        calc.setScientific(true);
        keys(calc, sequence);
        QCOMPARE(calc.display(), display);
        QCOMPARE(calc.expression(), expression);
        ProgrammerEngine prog;
        keys(prog, sequence);
        QCOMPARE(prog.display(), display);
        QCOMPARE(prog.expression(), expression);
    }

    void bracketAfterAConstantMultiplies() {
        for (const char *constant : {"pi", "e"}) {
            CalcEngine calc, times;
            calc.setScientific(true);
            times.setScientific(true);
            keys(calc, QString("%1 ( 2 ) =").arg(constant));
            keys(times, QString("%1 * 2 =").arg(constant));
            QCOMPARE(calc.display(), times.display());
        }
        CalcEngine calc;
        calc.setScientific(true);
        keys(calc, "rand ( 0 ) =");
        QCOMPARE(calc.display(), QString("0"));
        // →deg is a function like →dms.
        keys(calc, "C 1.3 degrees ( 2 ) =");
        QCOMPARE(calc.display(), QString("3"));
        QCOMPARE(calc.expression(), QString("degrees(1.3) × (2) ="));
        ProgrammerEngine prog;
        keys(prog, "@bit:2 ( 3 ) =");
        QCOMPARE(prog.display(), QString("12"));
        keys(prog, "C HEX 5 negate ( 2 ) = DEC");
        QCOMPARE(prog.display(), QString("-10"));
    }

    // ---- Whole numbers out of a calculation in →dms and →deg (engine-2) ----

    void degreesOfComputedWholeNumbers_data() {
        columns();
        QTest::newRow("0.9/0.3") << ".9 / .3 = dms" << "3" << "dms(3)";
        QTest::newRow("1.8/0.6 back") << "1.8 / .6 = degrees" << "3" << "degrees(3)";
        QTest::newRow("3.3/0.3") << "3.3 / .3 = dms" << "11" << "dms(11)";
        QTest::newRow("negative") << "3.3 / .3 = negate dms" << "-11" << QString();
        QTest::newRow("tan 45") << "45 tan dms" << "1" << QString();
        QTest::newRow("sqrt 2 squared") << "2 sqrt square dms" << "2" << QString();
        QTest::newRow("stays: 1.5") << "1.5 dms" << "1.3" << "dms(1.5)";
        QTest::newRow("stays: 2.9999999") << "2.9999999 dms" << "2.595999964" << QString();
        QTest::newRow("stays: a third") << "1 / 3 = dms" << "0.2" << QString();
        QTest::newRow("stays: seconds back") << "1.303 degrees" << "1.5083333333333333333333333333333" << QString();
    }

    void degreesOfComputedWholeNumbers() { compareScientific(); }

    // ---- Functions with an edge at 1 (engine-3) ----

    void computedOneCountsAsOne_data() {
        columns();
        QTest::newRow("asin 1.1x3/3.3") << "1.1 * 3 / 3.3 = asin" << "90" << QString();
        QTest::newRow("asin cos60 x 2") << "60 cos * 2 = asin" << "90" << QString();
        QTest::newRow("asin -1") << "60 cos * 2 = negate asin" << "-90" << QString();
        QTest::newRow("acos tan45") << "45 tan acos" << "0" << QString();
        QTest::newRow("stays: acos -1") << "45 tan negate acos" << "180" << QString();
        QTest::newRow("asec tan45") << "45 tan asec" << "0" << QString();
        QTest::newRow("asec cos60 x 2") << "60 cos * 2 = asec" << "0" << QString();
        QTest::newRow("acsc tan45") << "45 tan acsc" << "90" << QString();
        QTest::newRow("ln 3.3/3.3") << "1.1 + 2.2 = / 3.3 = ln" << "0" << QString();
        QTest::newRow("log tan45") << "45 tan log" << "0" << QString();
        QTest::newRow("logy base 1") << "5 logy 45 tan =" << "Cannot divide by zero" << QString();
        QTest::newRow("logy of 1") << "45 tan logy 5 =" << "0" << QString();
        QTest::newRow("acosh cosh2-sinh2") << "3.7 cosh square - 3.7 sinh square = acosh" << "0" << QString();
        QTest::newRow("asech tan45") << "45 tan asech" << "0" << QString();
        QTest::newRow("atanh tan45") << "45 tan atanh" << "Cannot divide by zero" << QString();
        QTest::newRow("acoth tan45") << "45 tan acoth" << "Cannot divide by zero" << QString();
        // sec⁻¹ of a half has no value, computed or typed.
        QTest::newRow("stays: asec cos60") << "60 cos asec" << "Invalid input" << QString();
        QTest::newRow("stays: asin 1.5") << "1.5 asin" << "Invalid input" << QString();
        QTest::newRow("stays: asin just above 1") << "1.0000000000000000000000000000001 asin" << "Invalid input"
                                                  << QString();
        QTest::newRow("stays: acosh just below 1") << "0.9999999999999999999999999999999 acosh" << "Invalid input"
                                                   << QString();
        QTest::newRow("stays: asin 0.5") << ".5 asin" << "30" << QString();
        QTest::newRow("stays: atanh 0.5") << ".5 atanh" << "0.54930614433405484569762261846126" << QString();
        QTest::newRow("stays: ln 10") << "10 ln" << "2.3025850929940456840179914546844" << QString();
        QTest::newRow("stays: ln of a third") << "1 / 3 = ln" << "-1.0986122886681096913952452369225" << QString();
        QTest::newRow("stays: ln just above 1") << "1 + 1 EE 40 negate = ln" << "1.e-40" << QString();
    }

    void computedOneCountsAsOne() { compareScientific(); }

    // ---- Large angles in RAD (engine-4) ----

    // The expected values come from a separate calculation with 700 digits.
    void largeRadians_data() {
        columns();
        QTest::newRow("sin 1e60") << "1 EE 60 sin" << "0.83038976521934266466406178542133" << QString();
        QTest::newRow("cos 1e60") << "1 EE 60 cos" << "-0.5571829482485667089729164205914" << QString();
        QTest::newRow("sin 1e65") << "1 EE 65 sin" << "-0.63897305250741868987255812929544" << QString();
        QTest::newRow("cos 1e65") << "1 EE 65 cos" << "0.76922911942369391683389316685458" << QString();
        QTest::newRow("tan 1e65") << "1 EE 65 tan" << "-0.83066674983148972686351799455097" << QString();
        QTest::newRow("sin -1e65") << "1 EE 65 = negate sin" << "0.63897305250741868987255812929544" << QString();
        QTest::newRow("sin 1e76") << "1 EE 76 sin" << "0.99535205720543949588052140554697" << QString();
        QTest::newRow("sin 2^255") << "2 pow 255 = sin" << "0.97512221648519236266636662247442" << QString();
        // From 2^256 on the last digits are gone, as in DEG and GRAD.
        QTest::newRow("sin 2^256") << "2 pow 256 = sin" << "Invalid input" << QString();
        QTest::newRow("cos 1e80") << "1 EE 80 cos" << "Invalid input" << QString();
        QTest::newRow("sin -1e200") << "1 negate EE 200 sin" << "Invalid input" << QString();
        QTest::newRow("stays: tan -1e200") << "1 negate EE 200 tan" << "Invalid input" << QString();
        // Not whole and so large that its rounding is no longer small next
        // to a turn: no digit of the sine would be known.
        QTest::newRow("sin 1e75/3") << "1 / 3 * 1 EE 75 = sin" << "Invalid input" << QString();
        QTest::newRow("stays: sin 1e58") << "1 EE 58 sin" << "-0.88651559642658337667626957814288" << QString();
        QTest::newRow("stays: sin pi") << "pi sin" << "0" << QString();
        QTest::newRow("stays: sin pi x 1e30") << "pi * 1 EE 30 = sin" << "0" << QString();
        QTest::newRow("stays: sin pi x 1e45") << "pi * 1 EE 45 = sin" << "0" << QString();
        QTest::newRow("stays: sin pi x 1e60") << "pi * 1 EE 60 = sin" << "0" << QString();
        QTest::newRow("cos pi x 1e60") << "pi * 1 EE 60 = cos" << "1" << QString();
        QTest::newRow("stays: tan pi x 1e50") << "pi * 1 EE 50 = tan" << "0" << QString();
        QTest::newRow("stays: tan pi/2") << "pi / 2 = tan" << "Invalid input" << QString();
        QTest::newRow("stays: atan -1e200") << "1 negate EE 200 atan" << "-1.5707963267948966192313216916398" << QString();
    }

    void largeRadians() {
        QFETCH(QString, sequence);
        QFETCH(QString, display);
        CalcEngine calc;
        calc.setScientific(true);
        calc.setAngleUnit("RAD");
        keys(calc, sequence);
        QCOMPARE(calc.display(), display);
    }

    // ---- Sums of decimals beside a large number (engine-8) ----

    void sumsOfDecimalsAreExact_data() {
        columns();
        QTest::newRow("typed 18 digits") << "200000000000000000.1 - 200000000000000000 - .1 =" << "0" << QString();
        QTest::newRow("1e20") << "1 EE 20 + .1 - 1 EE 20 - .1 =" << "0" << QString();
        QTest::newRow("stays: 1e38") << "1 EE 38 + .1 - 1 EE 38 =" << "0.1" << QString();
        QTest::newRow("1e60 + 1") << "1 EE 60 + 1 - 1 EE 60 =" << "1" << QString();
        QTest::newRow("1e69 + 1") << "1 EE 69 + 1 - 1 EE 69 =" << "1" << QString();
        QTest::newRow("stays: sqrt 2 squared") << "2 sqrt square - 2 =" << "0" << QString();
        QTest::newRow("stays: a third three times") << "1 / 3 * 3 - 1 =" << "0" << QString();
        QTest::newRow("stays: thirds") << "1 - 1 / 3 - 1 / 3 - 1 / 3 =" << "0" << QString();
        QTest::newRow("stays: roots") << "2 sqrt + 3 sqrt - 2 sqrt - 3 sqrt =" << "0" << QString();
        QTest::newRow("stays: tenths") << ".1 + .2 - .3 =" << "0" << QString();
        QTest::newRow("stays: beyond 60 digits") << "1 + 1 EE 65 negate - 1 =" << "0" << QString();
        QTest::newRow("stays: 1e-40 beside 1") << "1 + 1 EE 40 negate - 1 =" << "1.e-40" << QString();
        // Near 2^256 a product is whole only because it was rounded.
        QTest::newRow("stays: rounded product") << "8.9 * 1 EE 76 = - 8.9 EE 76 =" << "0" << QString();
        QTest::newRow("stays: tiny operands") << "5 EE 200 negate + 5 EE 200 negate =" << "1.e-199" << QString();
        QTest::newRow("stays: overflow") << "9 EE 9999 + 9 EE 9999 =" << "Overflow" << QString();
    }

    void sumsOfDecimalsAreExact() { compareScientific(); }

    void decimalSum() {
        const auto real = [](const char *text) { return Real::parse(text); };
        QCOMPARE(real("0.1").decimalSum(real("0.2")).toExact(), real("0.3").toExact());
        QVERIFY(real("0.3").decimalSum(-real("0.1")).decimalSum(-real("0.2")).isZero());
        QCOMPARE(Real().decimalSum(real("1.5")).toExact(), real("1.5").toExact());
        QVERIFY(Real(2).sqrt().decimalSum(-Real(2).sqrt()).isZero());
        QVERIFY((Real(1) / Real()).decimalSum(Real(1)).toExact() == (Real(1) / Real()).toExact());
        QVERIFY(Real::nan().decimalSum(Real(1)).isNaN());
    }

    void memorySumsAreExact() {
        CalcEngine calc;
        keys(calc, ".3 @MS .1 @M- .2 @M-");
        QCOMPARE(calc.memory(), QVariantList({"0"}));
        calc.setScientific(true);
        keys(calc, "C @MC 1 EE 60 @MS 1 @M+ 1 EE 60 @M-");
        QCOMPARE(calc.memory(), QVariantList({"1"}));
        // The same from a line of the notepad.
        keys(calc, "@MC");
        QVERIFY(calc.memoryWithNumber("MS", -1, "0.3"));
        QVERIFY(calc.memoryWithNumber("M-", 0, "0.1"));
        QVERIFY(calc.memoryWithNumber("M-", 0, "0.2"));
        QCOMPARE(calc.memory(), QVariantList({"0"}));
        QVERIFY(calc.memoryWithNumber("M+", 0, "2.5"));
        QCOMPARE(calc.memory(), QVariantList({"2.5"}));
    }

    // ---- % after a function in Simple (engine-5) ----

    void percentAfterAFunction_data() {
        QTest::addColumn<QString>("sequence");
        QTest::addColumn<QString>("display");
        QTest::addColumn<QString>("expression");
        QTest::addColumn<QStringList>("entries");
        QTest::newRow("after a product") << "200 * 5 = 16 sqrt %" << "0.04" << "0.04"
                                         << QStringList({"√(16) -> 4", "200 × 5 = -> 1,000"});
        QTest::newRow("alone") << "9 sqrt %" << "0" << "0" << QStringList({"√(9) -> 3"});
        QTest::newRow("negated") << "9 sqrt negate %" << "0" << "0" << QStringList({"negate(√(9)) -> -3"});
        QTest::newRow("percent twice") << "200 + 50 = 10 % %" << "62.5" << "62.5"
                                       << QStringList({"200 + 50 = -> 250"});
        QTest::newRow("function of a percentage") << "200 + 50 = 10 % square %" << "1,562.5" << "1562.5"
                                                  << QStringList({"sqr(25) -> 625", "200 + 50 = -> 250"});
        QTest::newRow("stays: second operand") << "200 + 9 sqrt %" << "6" << "200 + 6" << QStringList();
        QTest::newRow("stays: percent of a sum") << "200 + 10 % =" << "220" << "200 + 20 ="
                                                 << QStringList({"200 + 20 = -> 220"});
        QTest::newRow("stays: percent twice in a sum") << "200 + 10 % % =" << "240" << "200 + 40 ="
                                                       << QStringList({"200 + 40 = -> 240"});
        QTest::newRow("stays: percent of a product") << "50 * 10 % =" << "5" << "50 × 0.1 ="
                                                     << QStringList({"50 × 0.1 = -> 5"});
    }

    void percentAfterAFunction() {
        QFETCH(QString, sequence);
        QFETCH(QString, display);
        QFETCH(QString, expression);
        QFETCH(QStringList, entries);
        CalcEngine calc;
        QSignalSpy done(&calc, &CalcEngine::calculationDone);
        keys(calc, sequence);
        QCOMPARE(calc.display(), display);
        QCOMPARE(calc.expression(), expression);
        QCOMPARE(history(calc), entries);
        QCOMPARE(done.count(), entries.size());
    }

    // ---- MC with an empty memory (engine-7) ----

    void clearingAnEmptyMemoryDoesNothing() {
        for (const bool scientific : {false, true}) {
            CalcEngine calc;
            calc.setScientific(scientific);
            QSignalSpy state(&calc, &CalcEngine::stateChanged);
            keys(calc, "12");
            QVERIFY(calc.handleKey(Qt::Key_L, QString(), Qt::ControlModifier));
            keys(calc, "3");
            QCOMPARE(calc.display(), QString("123"));
            QCOMPARE(state.count(), 0);
            keys(calc, "C 5 + 3 @MC 4 =");
            QCOMPARE(calc.display(), QString("39"));
            // The line of a finished calculation stays too.
            keys(calc, "@MC");
            QCOMPARE(calc.expression(), QString("5 + 34 ="));
            // With something stored MC works as before and ends the entry.
            keys(calc, "C 12 @MS 34 @MC 5");
            QVERIFY(calc.memory().isEmpty());
            QCOMPARE(calc.display(), QString("5"));
        }
        // Stays: Programmer refuses the key, as it does every greyed-out one.
        ProgrammerEngine prog;
        keys(prog, "12");
        QVERIFY(!prog.handleKey(Qt::Key_L, QString(), Qt::ControlModifier));
        keys(prog, "3");
        QCOMPARE(prog.display(), QString("123"));
    }

    // ---- The line of a finished run of functions (engine-9) ----

    void newNumberClearsAFinishedFunction_data() {
        QTest::addColumn<QString>("next");
        QTest::addColumn<QString>("display");
        QTest::newRow("digit") << "5" << "5";
        QTest::newRow("point") << "." << "0.";
        QTest::newRow("CE") << "CE" << "0";
        QTest::newRow("paste") << "@paste:7" << "7";
        QTest::newRow("memory") << "@MR" << "2";
    }

    void newNumberClearsAFinishedFunction() {
        QFETCH(QString, next);
        QFETCH(QString, display);
        for (const bool scientific : {false, true}) {
            CalcEngine calc;
            calc.setScientific(scientific);
            keys(calc, "2 @MS C 9 sqrt");
            QCOMPARE(calc.expression(), QString("√(9)"));
            keys(calc, next);
            QCOMPARE(calc.display(), display);
            QCOMPARE(calc.expression(), QString());
            QCOMPARE(history(calc), QStringList({"√(9) -> 3"}));
        }
        if (next == ".")
            return;
        ProgrammerEngine prog;
        QSignalSpy done(&prog, &ProgrammerEngine::calculationDone);
        keys(prog, "2 @MS C 5 not");
        QCOMPARE(prog.expression(), QString("NOT(5)"));
        keys(prog, next);
        QCOMPARE(prog.display(), display);
        QCOMPARE(prog.expression(), QString());
        QCOMPARE(done.count(), 1);
        // The entry has its own value, not the one recalled (modes-5).
        QCOMPARE(done.at(0).at(0).toString(), QString("NOT(5)"));
        QCOMPARE(done.at(0).at(1).toString(), QString("-6"));
    }

    void finishedDegreesBecomeAnEntry() {
        // As →dms does; the function was dropped without an entry.
        CalcEngine calc;
        calc.setScientific(true);
        keys(calc, "1.3 degrees 5");
        QCOMPARE(calc.display(), QString("5"));
        QCOMPARE(calc.expression(), QString());
        QCOMPARE(history(calc), QStringList({"degrees(1.3) -> 1.5"}));
    }

    void functionLinesThatStay() {
        CalcEngine calc;
        calc.setScientific(true);
        keys(calc, "1 + 9 sqrt 7");
        QCOMPARE(calc.expression(), QString("1 +"));
        keys(calc, "C 9 sqrt + 1 =");
        QCOMPARE(calc.expression(), QString("√(9) + 1 ="));
        keys(calc, "C 9 sqrt @MS");
        QCOMPARE(calc.expression(), QString("√(9)"));
    }

    // ---- MR after a function in Programmer (modes-5) ----

    void recallAfterAFunctionKeepsItsValue() {
        ProgrammerEngine prog;
        QSignalSpy done(&prog, &ProgrammerEngine::calculationDone);
        keys(prog, "7 @MS C ( 2 + 3 ) @MR");
        QCOMPARE(prog.display(), QString("7"));
        QCOMPARE(done.count(), 1);
        QCOMPARE(done.at(0).at(0).toString(), QString("(2 + 3)"));
        QCOMPARE(done.at(0).at(1).toString(), QString("5"));
        // Stays: the second operand is replaced, nothing is finished.
        keys(prog, "C 1 + 5 not @MR =");
        QCOMPARE(prog.display(), QString("8"));
        QCOMPARE(prog.expression(), QString("1 + 7 ="));
        QCOMPARE(done.count(), 2);
    }

    // ---- Negative numbers across word sizes (modes-3, modes-6) ----

    void programmerMemoryKeepsTheSign() {
        ProgrammerEngine prog;
        keys(prog, "DWORD 5 negate @MS");
        QCOMPARE(prog.memory(), QVariantList({"-5"}));
        // A restart begins in QWORD.
        ProgrammerEngine next;
        next.restoreState(prog.saveState());
        QCOMPARE(next.wordSizeName(), QString("QWORD"));
        QCOMPARE(next.memory(), QVariantList({"-5"}));
        next.memoryAction("MR", 0);
        QCOMPARE(next.display(), QString("-5"));

        for (const char *word : {"BYTE", "WORD", "DWORD"}) {
            ProgrammerEngine e;
            keys(e, QString("%1 1 negate @MS QWORD").arg(word));
            QCOMPARE(e.memory(), QVariantList({"-1"}));
            keys(e, QString("C @MC %1 3 @MS 5 @M- QWORD").arg(word));
            QCOMPARE(e.memory(), QVariantList({"-2"}));
            keys(e, QString("C @MC %1 3 negate @MS 1 @M+ QWORD").arg(word));
            QCOMPARE(e.memory(), QVariantList({"-2"}));
        }
        // Stays: a value stored in the larger word is not changed by a look
        // at it in the smaller one.
        ProgrammerEngine large;
        keys(large, "255 @MS BYTE");
        QCOMPARE(large.memory(), QVariantList({"-1"}));
        ProgrammerEngine small;
        keys(small, "BYTE");
        small.restoreState(large.saveState());
        QCOMPARE(small.memory(), QVariantList({"-1"}));
        for (ProgrammerEngine *e : {&large, &small}) {
            keys(*e, "QWORD");
            QCOMPARE(e->memory(), QVariantList({"255"}));
        }
    }

    void waitingNumbersKeepTheSign_data() {
        columns();
        QTest::newRow("first operand") << "DWORD 100 negate + QWORD 50 =" << "-50" << "-100 + 50 =";
        QTest::newRow("byte") << "BYTE 1 negate + QWORD 1 =" << "0" << "-1 + 1 =";
        QTest::newRow("repeated equals") << "BYTE 5 + 1 negate = QWORD =" << "3" << "4 + -1 =";
        QTest::newRow("parked by precedence") << "BYTE 1 negate + 2 * QWORD 3 =" << "5" << "-1 + 2 × 3 =";
        QTest::newRow("result waiting") << "BYTE 1 negate - 3 + QWORD 5 =" << "1" << "-1 − 3 + 5 =";
        QTest::newRow("before a bracket") << "BYTE 1 negate + ( 2 QWORD ) =" << "1" << "-1 + (2) =";
        QTest::newRow("bracket and precedence") << "WORD 7 negate * ( 2 negate + 3 * QWORD 4 ) =" << "-70"
                                                << "-7 × (-2 + 3 × 4) =";
        QTest::newRow("operand again") << "BYTE 5 negate + QWORD =" << "-10" << "-5 + -5 =";
        QTest::newRow("line in hexadecimal") << "DWORD 100 negate + QWORD HEX" << "FFFF FFFF FFFF FF9C"
                                             << "FFFFFFFFFFFFFF9C +";
        QTest::newRow("line there and back") << "DWORD 100 negate + QWORD HEX DEC" << "-100" << "-100 +";
        // The line shows the numbers as they are in the new word size.
        QTest::newRow("wider in hexadecimal") << "HEX BYTE F F + QWORD 1 =" << "0" << "FFFFFFFFFFFFFFFF + 1 =";
        QTest::newRow("wider, not finished") << "HEX DWORD F F F F F F F F + QWORD" << "FFFF FFFF FFFF FFFF"
                                             << "FFFFFFFFFFFFFFFF +";
        QTest::newRow("smaller") << "200 + BYTE 1 =" << "-55" << "-56 + 1 =";
        QTest::newRow("smaller, bracket") << "( 200 + 1 ) BYTE * 2 =" << "-110" << "(-56 + 1) × 2 =";
        QTest::newRow("stays: smaller, fits") << "100 + BYTE 1 =" << "101" << "100 + 1 =";
        QTest::newRow("stays: smaller and back") << "300 + BYTE QWORD 5 =" << "305" << "300 + 5 =";
        QTest::newRow("stays: smaller and back, top bit") << "255 + BYTE QWORD 1 =" << "256" << "255 + 1 =";
        QTest::newRow("smaller, too large for it") << "300 + BYTE 5 =" << "49" << "44 + 5 =";
        QTest::newRow("stays: number shown") << "BYTE 1 negate QWORD + 1 =" << "0" << "-1 + 1 =";
    }

    void waitingNumbersKeepTheSign() {
        QFETCH(QString, sequence);
        QFETCH(QString, display);
        QFETCH(QString, expression);
        ProgrammerEngine prog;
        keys(prog, sequence);
        QCOMPARE(prog.display(), display);
        QCOMPARE(prog.expression(), expression);
    }

private:
    static void compareScientific() {
        QFETCH(QString, sequence);
        QFETCH(QString, display);
        QFETCH(QString, expression);
        CalcEngine calc;
        calc.setScientific(true);
        keys(calc, sequence);
        QCOMPARE(calc.display(), display);
        if (!expression.isNull())
            QCOMPARE(calc.expression(), expression);
    }
};

CALC_TEST(FixEngineTests)
#include "test_fix_engine.moc"
