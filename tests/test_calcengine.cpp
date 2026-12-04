#include <QElapsedTimer>
#include <QSignalSpy>
#include <QtTest>

#include "calcengine.h"
#include "testregistry.h"

namespace {

// Presses a space-separated key sequence. A token made only of digits and
// points ("123.45") is typed one character at a time; anything else is one
// command ("sqrt", "+", "EE").
void keys(CalcEngine &calc, const QString &sequence) {
    static const QRegularExpression number(QStringLiteral("^[0-9.]{2,}$"));
    for (const QString &token : sequence.split(' ', Qt::SkipEmptyParts)) {
        if (number.match(token).hasMatch()) {
            for (const QChar ch : token)
                calc.press(QString(ch));
        } else {
            calc.press(token);
        }
    }
}

QString historyExpression(const CalcEngine &calc, int index) {
    return calc.history().at(index).toMap().value("expression").toString();
}

QString historyResult(const CalcEngine &calc, int index) {
    return calc.history().at(index).toMap().value("result").toString();
}

} // namespace

class CalcEngineTests : public QObject {
    Q_OBJECT

private slots:
    // Key sequences with the display and expression line Windows shows.
    // Most rows are the cases of Windows's own CalculatorManagerTest.cpp
    // (microsoft/calculator), written in calc's notation: "−" for minus and
    // a space before "=".
    void sequences_data() {
        QTest::addColumn<bool>("scientific");
        QTest::addColumn<QString>("sequence");
        QTest::addColumn<QString>("display");
        QTest::addColumn<QString>("expression");

        auto both = [](const char *name, const QString &seq, const QString &display, const QString &expr) {
            QTest::newRow(qPrintable(QStringLiteral("std ") + name)) << false << seq << display << expr;
            QTest::newRow(qPrintable(QStringLiteral("sci ") + name)) << true << seq << display << expr;
        };
        auto std_ = [](const char *name, const QString &seq, const QString &display, const QString &expr) {
            QTest::newRow(qPrintable(QStringLiteral("std ") + name)) << false << seq << display << expr;
        };
        auto sci = [](const char *name, const QString &seq, const QString &display, const QString &expr) {
            QTest::newRow(qPrintable(QStringLiteral("sci ") + name)) << true << seq << display << expr;
        };

        // Windows CalculatorManagerTestStandard / Scientific.
        both("typing", "123.456", "123.456", "");
        both("operator on zero", "+", "0", "0 +");
        both("sqrt of zero", "sqrt", "0", "√(0)");
        both("new number after equals", "2 + 3 = 4 =", "7", "4 + 3 =");
        both("equals alone", "4 =", "4", "4 =");
        both("nested sqrt", "256 sqrt sqrt sqrt", "2", "√(√(√(256)))");
        std_("result reused", "3 - 6 = * 3 =", "-9", "-3 × 3 =");
        std_("CE keeps the operator", "9 * 6 - CE 8 =", "46", "54 − 8 =");
        std_("percent with times", "6 * 6 % =", "0.36", "6 × 0.06 =");
        both("percent with plus", "50 + 20 % =", "60", "50 + 10 =");
        both("operator then equals", "4 + =", "8", "4 + 4 =");
        both("operator replacement", "5 + * 3", "3", "5 ×");
        both("zero by zero", "0 / 0 =", "Result is undefined", "0 ÷");
        both("divide by zero", "1 / 0 =", "Cannot divide by zero", "1 ÷");
        std_("CE then new operand", "12 + 5 CE 2 +", "14", "14 +");
        both("negated entry inverted", "100 negate inverse", "-0.01", "1/(-100)");
        both("backspace twice", "123 back back", "1", "");
        both("backspace to zero", "123 back back back", "0", "");
        std_("sqrt then minus", "4 sqrt - 2 +", "0", "0 +");
        std_("sqrt 1024", "1024 sqrt - 32 +", "0", "0 +");
        both("sqrt of decimal", "2.25 sqrt - 1.5 =", "0", "√(2.25) − 1.5 =");

        sci("precedence", "1 + 0 * 2 =", "1", "1 + 0 × 2 =");
        sci("result reused", "3 - 6 = * 3 +", "-9", "-3 × 3 +");
        sci("CE in precedence", "9 * 6 - CE 8 * 2 +", "38", "9 × 6 − 8 × 2 +");
        sci("sqrt of negative", "6 * 6 negate sqrt", "Invalid input", "6 × √(-6)");
        sci("reciprocal in sum", "50 + 20 inverse -", "50.05", "50 + 1/(20) −");
        sci("tiny exponent overflows", "1 EE negate 9999 / 10 =", "Overflow", "1.e-9999 ÷");
        sci("CE in sum", "12 + 5 CE 2 +", "14", "12 + 2 +");
        sci("sqrt then minus", "4 sqrt - 2 +", "0", "√(4) − 2 +");
        sci("sqrt 1024", "1024 sqrt - 32 +", "0", "√(1024) − 32 +");
        sci("32 digits", "257 sqrt sqrt sqrt", "2.0009748976330773374220277351385",
            "√(√(√(257)))");
        sci("log of bracket", "( 2.25 sqrt / 1.5 ) log", "0", "log(√(2.25) ÷ 1.5)");

        // Windows CalculatorManagerTestScientific2.
        sci("square", "12 square", "144", "sqr(12)");
        sci("factorial", "5 fact", "120", "fact(5)");
        sci("power", "5 pow 2 +", "25", "5 ^ 2 +");
        sci("y root", "8 root 3 *", "2", "8 yroot 3 ×");
        sci("cube", "8 cube", "512", "cube(8)");
        sci("cube root of cube", "8 cube cuberoot", "8", "cuberoot(cube(8))");
        sci("log", "10 log", "1", "log(10)");
        sci("ten to the x", "5 pow10", "100,000", "10^(5)");
        sci("ln", "10 ln", "2.3025850929940456840179914546844", "ln(10)");
        sci("sin degrees", "1 sin", "0.01745240643728351281941897851632", "sin₀(1)");
        sci("cos degrees", "1 cos", "0.99984769515639123915701155881391", "cos₀(1)");
        sci("tan degrees", "1 tan", "0.01745506492821758576512889521973", "tan₀(1)");
        sci("asin", "1 asin", "90", "sin₀⁻¹(1)");
        sci("acos", "1 acos", "0", "cos₀⁻¹(1)");
        sci("atan", "1 atan", "45", "tan₀⁻¹(1)");
        sci("e to the x", "2 exp", "7.389056098930650227230427460575", "e^(2)");
        sci("power zero", "5 pow 0 +", "1", "5 ^ 0 +");
        sci("zero to zero", "0 pow 0 +", "1", "0 ^ 0 +");
        sci("odd root of negative", "27 negate root 3 +", "-3", "-27 yroot 3 +");
        sci("power of bracket", "8 pow ( 2 / 3 ) - 4 +", "0", "8 ^ (2 ÷ 3) − 4 +");
        sci("power of bracket 2", "4 pow ( 3 / 2 ) - 8 +", "0", "4 ^ (3 ÷ 2) − 8 +");
        sci("decimal power", "10 pow 1.23456 +", "17.161687912241792074207286679393", "10 ^ 1.23456 +");
        sci("sec", "1 sec", "1.0001523280439076654284264342126", "sec₀(1)");
        sci("csc", "1 csc", "57.298688498550183476612683735174", "csc₀(1)");
        sci("cot", "1 cot", "57.289961630759424687278147537113", "cot₀(1)");
        sci("asec", "1 asec", "0", "sec₀⁻¹(1)");
        sci("acsc", "1 acsc", "90", "csc₀⁻¹(1)");
        sci("acot", "1 acot", "45", "cot₀⁻¹(1)");
        sci("sech", "1 sech", "0.64805427366388539957497735322615", "sech(1)");
        sci("csch", "1 csch", "0.85091812823932154513384276328718", "csch(1)");
        sci("coth", "1 coth", "1.3130352854993313036361612469308", "coth(1)");
        sci("asech", "1 asech", "0", "sech⁻¹(1)");
        sci("acsch", "1 acsch", "0.88137358701954302523260932497979", "csch⁻¹(1)");
        sci("acoth", "2 acoth", "0.54930614433405484569762261846126", "coth⁻¹(2)");
        sci("two to the x", "8 pow2", "256", "2^(8)");
        sci("floor", "3.8 floor", "3", "floor(3.8)");
        sci("ceil", "3.8 ceil", "4", "ceil(3.8)");
        sci("log base", "5 logy 3 +", "1.4649735207179271671970404076786", "5 log base 3 +");

        // Windows CalculatorManagerTestScientificParenthesis.
        sci("operator inside bracket", "1 + ( + 3 )", "3", "1 + (0 + 3)");
        sci("double open", "( ( 12 )", "12", "((12)");
        sci("unmatched close", "12 ) ) (", "12", "12 × (");
        sci("implicit times", "2 ( 2 ) +", "4", "2 × (2) +");
        sci("implicit times equals", "2 ( 2 ) + =", "8", "2 × (2) + 4 =");
        sci("number after close", "( 8 ) 2 =", "16", "(8) × 2 =");
        sci("bracket times", "( 7 * 2 ) 2 =", "28", "(7 × 2) × 2 =");
        sci("bracket again", "( 7 * 2 ) 2 = ( 14 ) 2 =", "28", "(14) × 2 =");
        sci("decimal after close", "( 8 ) 0.5 =", "4", "(8) × 0.5 =");
        sci("point after close", "( 8 ) .5 =", "4", "(8) × 0.5 =");

        // Windows CalculatorManagerTestScientificError and ModeChange.
        sci("log of negative", "2 negate log", "Invalid input", "log(-2)");
        sci("radians sin pi", "RAD pi sin", "0", "sinᵣ(3.1415926535897932384626433832795)");
        sci("radians cos pi", "RAD pi cos", "-1", "cosᵣ(3.1415926535897932384626433832795)");
        sci("radians tan pi", "RAD pi tan", "0", "tanᵣ(3.1415926535897932384626433832795)");
        sci("grads sin 400", "GRAD 400 sin", "0", "sin₉(400)");
        sci("grads cos 400", "GRAD 400 cos", "1", "cos₉(400)");
        sci("grads tan 400", "GRAD 400 tan", "0", "tan₉(400)");

        // The cases the calc task list asks for.
        std_("no precedence", "2 + 3 * 4 =", "20", "5 × 4 =");
        sci("precedence 14", "2 + 3 * 4 =", "14", "2 + 3 × 4 =");
        both("repeated equals", "2 + 3 = = =", "11", "8 + 3 =");
        std_("percent of total", "200 + 10 % =", "220", "200 + 20 =");
        // With × or ÷ pending, x% is x / 100 (scifunc.cpp IDC_PERCENT).
        std_("percent with times 50", "50 * 10 %", "0.1", "50 × 0.1");
        std_("percent with times 50 equals", "50 * 10 % =", "5", "50 × 0.1 =");
        std_("percent with divide", "50 / 10 % =", "500", "50 ÷ 0.1 =");
        std_("percent alone is zero", "50 %", "0", "0");
        both("decimal sum", "0.1 + 0.2 =", "0.3", "0.1 + 0.2 =");
        both("third times three", "1 / 3 * 3 =", "1", QString());
        both("square of square", "3 square square", "81", "sqr(sqr(3))");
        both("sqrt then plus", "9 sqrt + 1 =", "4", "√(9) + 1 =");
        both("replace operator", "5 + * 3 =", "15", "5 × 3 =");
        both("negate a result", "5 + 3 = negate", "-8", "negate(8)");
        both("negate a typed entry", "5 negate + 3 =", "-2", "-5 + 3 =");
        // √5 = 2.23606797749978969640917366873127…, rounded to 16 or 32 digits.
        std_("negate twice in expression", "5 sqrt negate", "-2.23606797749979", "negate(√(5))");
        sci("negate twice in expression", "5 sqrt negate", "-2.2360679774997896964091736687313", "negate(√(5))");
        both("grouping", "1234567", "1,234,567", "");
        both("negative grouping", "1234567 negate", "-1,234,567", "");
        both("grouped decimals stay", "1234.5678", "1,234.5678", "");
        both("typed zeros stay", "0.000", "0.000", "");
        both("leading zeros ignored", "000", "0", "");
        both("point first", ".5", "0.5", "");
        both("reciprocal of zero", "0 inverse", "Cannot divide by zero", "1/(0)");
        std_("sixteen nines plus one", "9999999999999999 + 1 =", "1.e+16", "9999999999999999 + 1 =");
        sci("sin 30", "30 sin", "0.5", "sin₀(30)");
        sci("sin 180", "180 sin", "0", "sin₀(180)");
        sci("cos 90", "90 cos", "0", "cos₀(90)");
        sci("tan 45", "45 tan", "1", "tan₀(45)");
        sci("tan 90", "90 tan", "Invalid input", "tan₀(90)");
        sci("tan minus 270", "270 negate tan", "Invalid input", "tan₀(-270)");
        sci("sin 30 minus half", "30 sin - 0.5 =", "0", "sin₀(30) − 0.5 =");
        sci("brackets first", "( 2 + 3 ) * 4 =", "20", "(2 + 3) × 4 =");
        sci("two to the ten", "2 pow 10 =", "1,024", "2 ^ 10 =");
        sci("pow before times", "2 * 3 pow 2 =", "18", "2 × 3 ^ 2 =");
        sci("mod", "7 mod 3 =", "1", "7 Mod 3 =");
        sci("mod negative", "7 negate mod 3 =", "2", "-7 Mod 3 =");
        sci("mod binds like times", "1 + 7 mod 4 =", "4", "1 + 7 Mod 4 =");
        sci("e-notation typing", "1 EE 3", "1.e+3", "");
        sci("e-notation result", "1 EE 3 =", "1,000", "1000 =");
        sci("e-notation negative", "2.5 EE 3 negate", "2.5e-3", "");
        sci("F-E", "5 F-E", "5.e+0", "");
        sci("F-E off again", "1500 F-E F-E", "1,500", "");
        sci("F-E big", "1500 F-E", "1.5e+3", "");
        sci("pi", "pi", "3.1415926535897932384626433832795", "");
        sci("euler", "e", "2.7182818284590452353602874713527", "");
        sci("abs", "5 negate abs", "5", "abs(-5)");
        sci("dms", "1.5 dms", "1.3", "dms(1.5)");
        sci("degrees", "1.3 degrees", "1.5", "degrees(1.3)");
        sci("degrees with seconds", "1.303 degrees", "1.5083333333333333333333333333333", "degrees(1.303)");
        sci("factorial of negative whole", "3 negate fact", "Invalid input", "fact(-3)");
        sci("factorial of half", "0.5 fact", "0.88622692545275801364908374167057", "fact(0.5)");
        sci("factorial too big", "3250 fact", "Overflow", "fact(3250)");
        sci("cube root of negative", "8 negate cuberoot", "-2", "cuberoot(-8)");
        // The second operand reaches the token list without a redraw, and an
        // error leaves the line as it was (History.cpp), as in "1 ÷".
        sci("even root of negative", "16 negate root 4 =", "Invalid input", "-16 yroot");
        sci("negative to a fraction", "8 negate pow ( 1 / 3 ) =", "-2", "-8 ^ (1 ÷ 3) =");
        sci("negative to half", "8 negate pow 0.5 =", "Invalid input", "-8 ^");
        sci("zero to negative", "0 pow 1 negate =", "Invalid input", "0 ^");
        sci("log base one", "5 logy 1 =", "Cannot divide by zero", "5 log base");
        sci("cot 0", "0 cot", "Cannot divide by zero", "cot₀(0)");
        sci("acosh below one", "0.5 acosh", "Invalid input", "cosh⁻¹(0.5)");
        sci("atanh of one", "1 atanh", "Cannot divide by zero", "tanh⁻¹(1)");
        sci("asin above one", "2 asin", "Invalid input", "sin₀⁻¹(2)");
        sci("tiny e power stays", "200 negate exp", "1.3838965267367375306486814569791e-87", "e^(-200)");
        sci("radians", "RAD 2 sin", "0.90929742682568169539601986591174", "sinᵣ(2)");
        sci("gradians 100", "GRAD 100 sin", "1", "sin₉(100)");
        sci("open bracket starts at zero", "1 + ( =", "1", "1 + (0) =");
        sci("equals closes brackets", "( ( 2 + 3 =", "5", "((2 + 3)) =");
        sci("precedence inversion", "1 * 2 + pow 3 =", "8", "(1 × 2) ^ 3 =");
        sci("big result", "10 pow 9999 =", "1.e+9999", "10 ^ 9999 =");

        // Ratpak's NumberToString keeps plain notation while the leading
        // zeros and the significant digits fit behind the point.
        std_("ten thousandth stays plain", "1 / 10000 =", "0.0001", "1 ÷ 10000 =");
        std_("typed small number stays plain", "0.00012345 =", "0.00012345", "0.00012345 =");
        std_("small negative stays plain", "0.00012345 = negate", "-0.00012345", "negate(0.00012345)");
        std_("third of a thousandth goes scientific", "1 / 3000 =", "3.333333333333333e-4", "1 ÷ 3000 =");
        std_("one zero shortens the digits", "1 / 30 =", "0.0" + QString(15, '3'), "1 ÷ 30 =");
        std_("sixteen places stay plain", "1 / 1000000000000000 / 10 =", "0.0000000000000001", "0.000000000000001 ÷ 10 =");
        std_("seventeen places go scientific", "1 / 1000000000000000 / 100 =", "1.e-17", "0.000000000000001 ÷ 100 =");
        // Scientific mode has 32 places behind the point.
        sci("small typed exponent stays plain", "1 EE 20 negate =", "0.00000000000000000001", "0.00000000000000000001 =");
        sci("tiny typed exponent", "1 EE 40 negate =", "1.e-40", "1.e-40 =");
        sci("third of a thousandth", "1 / 3000 =", "3.3333333333333333333333333333333e-4", "1 ÷ 3000 =");

        // More Windows behaviour.
        std_("function right after operator", "5 + sqrt", "2.23606797749979", "5 + √(5)");
        sci("function right after operator", "5 + sqrt", "2.2360679774997896964091736687313", "5 + √(5)");
        std_("chained operators", "3 + 4 + 5 =", "12", "7 + 5 =");
        sci("chained operators", "3 + 4 + 5 =", "12", "3 + 4 + 5 =");
        both("function on a result", "2 + 3 = square", "25", "sqr(5)");
        sci("bracket after times", "2 * ( 3 + 4 ) =", "14", "2 × (3 + 4) =");
        sci("precedence resolves on minus", "1 + 2 * 3 -", "7", "1 + 2 × 3 −");
        sci("pi as operand", "1 + pi", "3.1415926535897932384626433832795", "1 +");
        // Windows CalculatorManagerTestScientific2, commands 36 to 39.
        sci("rand ceil", "rand ceil", "1", QString());
        sci("rand floor", "rand floor", "0", QString());
        sci("negative rand ceil", "rand negate ceil", "0", QString());
        sci("negative rand floor", "rand negate floor", "-1", QString());
        sci("overflow", "10 pow 9999 * 10 =", "Overflow", "10 ^ 9999 ×");

        // With F-E on, ratpak rounds a number below one at the 32nd place
        // after the point (NumberToString, Scientific format with exponent
        // <= 0: length = precision + exponent), so leading zeros cost digits.
        sci("F-E one eleventh", "1 / 11 = F-E", "9.090909090909090909090909090909e-2", "");
        sci("F-E third of a thousandth", "1 / 3000 = F-E", "3.3333333333333333333333333333e-4", "");
        sci("F-E negative", "1 / 3000 = negate F-E", "-3.3333333333333333333333333333e-4", "");
        sci("F-E third keeps 32", "1 / 3 = F-E", "3.3333333333333333333333333333333e-1", "");
        sci("F-E above one unchanged", "10 / 3 = F-E", "3.3333333333333333333333333333333e+0", "");
        sci("F-E short value keeps its digits", "1 / 8 = F-E", "1.25e-1", "");
        sci("F-E one digit left", "1 / 3 = / 1 EE 31 = F-E", "3.e-32", "");
        sci("F-E carry to a tenth", "0.1 - 1 EE 40 negate = F-E", "1.e-1", "");
        sci("F-E carry to one", "1 - 1 EE 40 negate = F-E", "1.e+0", "");

        // Ratpak's exprat refuses e^x above 100000, and sinhrat and coshrat
        // use it for |x| >= 1, so all six hyperbolic functions are invalid
        // there (Ratpack/transh.cpp). Below −10000 only sinh and tanh refuse
        // (IsValidForHypFunc); coshrat drops the sign first.
        sci("sinh far above", "200000 sinh", "Invalid input", "sinh(200000)");
        sci("cosh far above", "200000 cosh", "Invalid input", "cosh(200000)");
        sci("tanh far above", "200000 tanh", "Invalid input", "tanh(200000)");
        sci("sech far above", "200000 sech", "Invalid input", "sech(200000)");
        sci("csch far above", "200000 csch", "Invalid input", "csch(200000)");
        sci("coth far above", "200000 coth", "Invalid input", "coth(200000)");
        sci("cosh far below", "200000 negate cosh", "Invalid input", "cosh(-200000)");
        sci("sinh below limit", "20000 negate sinh", "Invalid input", "sinh(-20000)");
        sci("tanh below limit", "20000 negate tanh", "Invalid input", "tanh(-20000)");
        sci("cosh below limit is a number", "20000 negate cosh", "3.8780023629934305229160203396318e+8685",
            "cosh(-20000)");
        sci("tanh large", "100000 tanh", "1", "tanh(100000)");

        // Ratpak sets a sine or cosine at or below 10^-precision to zero
        // (_sinrat and _cosrat, rat_smallest).
        sci("tiny sine is zero", "RAD 1 EE 35 negate sin", "0", "sinᵣ(1.e-35)");
        sci("sine of typed pi is zero", "RAD 3.1415926535897932384626433832795 sin", "0",
            "sinᵣ(3.1415926535897932384626433832795)");
        sci("sine above the limit stays", "RAD 1 EE 31 negate sin", "0.0000000000000000000000000000001",
            "sinᵣ(0.0000000000000000000000000000001)");
        sci("tangent of typed pi is zero", "RAD 3.1415926535897932384626433832795 tan", "0",
            "tanᵣ(3.1415926535897932384626433832795)");

        // A negative base to a fraction with an odd denominator gives the real
        // odd root. Windows's powratNumeratorDenominator keeps a typed 0.2 as
        // 2/10 and returns +2 for (−32)^0.2, which contradicts its own
        // powratcomp ("2/6 is allowed", reduced by two first); calc keeps the
        // mathematically right sign.
        sci("negative to a typed fifth", "32 negate pow 0.2 =", "-2", "-32 ^ 0.2 =");
    }

    void sequences() {
        QFETCH(bool, scientific);
        QFETCH(QString, sequence);
        QFETCH(QString, display);
        QFETCH(QString, expression);
        CalcEngine calc;
        calc.setScientific(scientific);
        keys(calc, sequence);
        QCOMPARE(calc.display(), display);
        if (!expression.isNull())
            QCOMPARE(calc.expression(), expression);
    }

    void functionAfterOperatorExpression() {
        // 5 + √ takes the square root of the 5 before the operator.
        CalcEngine calc;
        keys(calc, "5 + sqrt");
        QCOMPARE(calc.expression(), QString("5 + √(5)"));
        keys(calc, "=");
        QCOMPARE(calc.display(), QString("7.23606797749979"));
    }

    void standardShowsRunningResult() {
        CalcEngine calc;
        keys(calc, "2 + 3");
        QCOMPARE(calc.expression(), QString("2 +"));
        QCOMPARE(calc.display(), QString("3"));
        keys(calc, "*");
        QCOMPARE(calc.display(), QString("5"));
        QCOMPARE(calc.expression(), QString("5 ×"));
        // Standard mode records each finished step in the history.
        QCOMPARE(calc.history().size(), 1);
        QCOMPARE(historyExpression(calc, 0), QString("2 + 3 ="));
        QCOMPARE(historyResult(calc, 0), QString("5"));
        keys(calc, "4 =");
        QCOMPARE(calc.display(), QString("20"));
        QCOMPARE(calc.history().size(), 2);
        QCOMPARE(historyExpression(calc, 0), QString("5 × 4 ="));
    }

    void scientificDefersUntilPrecedenceAllows() {
        CalcEngine calc;
        calc.setScientific(true);
        keys(calc, "2 + 3 *");
        QCOMPARE(calc.display(), QString("3"));
        QCOMPARE(calc.expression(), QString("2 + 3 ×"));
        keys(calc, "4 -");
        QCOMPARE(calc.display(), QString("14"));
        QVERIFY(calc.history().isEmpty());
    }

    void percentShowsIntermediateValue() {
        CalcEngine calc;
        keys(calc, "200 + 10 %");
        QCOMPARE(calc.display(), QString("20"));
        QCOMPARE(calc.expression(), QString("200 + 20"));
        keys(calc, "=");
        QCOMPARE(calc.display(), QString("220"));
    }

    void errorThenDigitStartsFresh() {
        CalcEngine calc;
        keys(calc, "1 / 0 =");
        QVERIFY(calc.error());
        QCOMPARE(calc.display(), QString("Cannot divide by zero"));
        // Windows greys out operators, functions, the point and memory.
        const QStringList disabled = calc.disabledCommands();
        for (const char *command : {"+", "-", "*", "/", "sqrt", "negate", "%", ".", "MS", "M+", "MR", "inverse"})
            QVERIFY2(disabled.contains(command), command);
        for (const char *command : {"0", "5", "9", "C", "CE", "back", "="})
            QVERIFY2(!disabled.contains(command), command);
        // A disabled key does nothing.
        calc.press("+");
        QVERIFY(calc.error());
        calc.memoryAction("MS");
        QVERIFY(calc.memory().isEmpty());
        // A digit starts a new number.
        calc.press("7");
        QVERIFY(!calc.error());
        QCOMPARE(calc.display(), QString("7"));
        QCOMPARE(calc.expression(), QString());
        keys(calc, "+ 1 =");
        QCOMPARE(calc.display(), QString("8"));
    }

    void errorClearedByClearKeys_data() {
        QTest::addColumn<QString>("key");
        QTest::newRow("C") << "C";
        QTest::newRow("CE") << "CE";
        QTest::newRow("back") << "back";
        QTest::newRow("equals") << "=";
    }

    void errorClearedByClearKeys() {
        QFETCH(QString, key);
        CalcEngine calc;
        keys(calc, "0 / 0 =");
        QCOMPARE(calc.display(), QString("Result is undefined"));
        calc.press(key);
        QVERIFY(!calc.error());
        QCOMPARE(calc.display(), QString("0"));
        QCOMPARE(calc.expression(), QString());
        keys(calc, "2 + 2 =");
        QCOMPARE(calc.display(), QString("4"));
    }

    void scientificErrorDisablesSettingsToo() {
        // Windows greys out the angle and F-E buttons and every function key
        // during an error (CalculatorScientificAngleButtons.xaml and
        // CalculatorScientificOperators.xaml, ErrorLayout).
        CalcEngine calc;
        calc.setScientific(true);
        keys(calc, "1 / 0 =");
        const QStringList disabled = calc.disabledCommands();
        for (const char *command : {"angle", "DEG", "RAD", "GRAD", "F-E", "(", ")", "sin", "pow", "pi", "EE", "mod",
                                    "fact", "exp", "rand", "M-"})
            QVERIFY2(disabled.contains(command), command);
        // A disabled setting does nothing.
        calc.press("angle");
        QCOMPARE(calc.angleUnit(), QString("DEG"));
        QVERIFY(calc.error());
        calc.press("F-E");
        QVERIFY(!calc.feNotation());
        QVERIFY(calc.error());
    }

    void pasteEndsAnError() {
        CalcEngine calc;
        keys(calc, "1 / 0 =");
        QVERIFY(calc.paste("42"));
        QVERIFY(!calc.error());
        QCOMPARE(calc.display(), QString("42"));
        keys(calc, "+ 1 =");
        QCOMPARE(calc.display(), QString("43"));
    }

    void sqrtOfNegativeIsInvalid() {
        CalcEngine calc;
        keys(calc, "4 negate sqrt");
        QCOMPARE(calc.display(), QString("Invalid input"));
        QCOMPARE(calc.expression(), QString("√(-4)"));
        QVERIFY(calc.error());
    }

    void clearEntryVersusClear() {
        CalcEngine calc;
        keys(calc, "12 + 7 CE");
        QCOMPARE(calc.display(), QString("0"));
        QCOMPARE(calc.expression(), QString("12 +"));
        keys(calc, "8 =");
        QCOMPARE(calc.display(), QString("20"));

        keys(calc, "C 12 + 7 C");
        QCOMPARE(calc.display(), QString("0"));
        QCOMPARE(calc.expression(), QString());
        keys(calc, "8 =");
        QCOMPARE(calc.display(), QString("8"));
        QCOMPARE(calc.expression(), QString("8 ="));
    }

    void clearKeepsMemoryAndHistory() {
        CalcEngine calc;
        keys(calc, "2 + 2 =");
        calc.memoryAction("MS");
        calc.press("C");
        QCOMPARE(calc.memory().size(), 1);
        QCOMPARE(calc.history().size(), 1);
    }

    void backspace() {
        CalcEngine calc;
        keys(calc, "1234");
        calc.press("back");
        QCOMPARE(calc.display(), QString("123"));
        // Typing goes on after the backspace: 123 → 12312.5 → 12312.
        keys(calc, "12.5 back back");
        QCOMPARE(calc.display(), QString("12,312"));
        // Backspace does nothing on a result.
        keys(calc, "C 2 + 3 = back");
        QCOMPARE(calc.display(), QString("5"));
        keys(calc, "C 9 sqrt back");
        QCOMPARE(calc.display(), QString("3"));
        // Backspacing the point brings plain digits back.
        keys(calc, "C 7. back 1");
        QCOMPARE(calc.display(), QString("71"));
    }

    void negate() {
        CalcEngine calc;
        keys(calc, "5 negate");
        QCOMPARE(calc.display(), QString("-5"));
        QCOMPARE(calc.expression(), QString());
        calc.press("negate");
        QCOMPARE(calc.display(), QString("5"));
        // Zero stays positive.
        keys(calc, "C negate");
        QCOMPARE(calc.display(), QString("0"));
        // On a result, negate is a function in the expression.
        keys(calc, "C 3 square negate");
        QCOMPARE(calc.display(), QString("-9"));
        QCOMPARE(calc.expression(), QString("negate(sqr(3))"));
        // Negate right after an operator applies to the operand before it.
        keys(calc, "C 6 + negate");
        QCOMPARE(calc.display(), QString("-6"));
        QCOMPARE(calc.expression(), QString("6 + negate(6)"));
        keys(calc, "=");
        QCOMPARE(calc.display(), QString("0"));
    }

    void inputDigitLimits() {
        CalcEngine calc;
        keys(calc, "12345678901234567890");
        QCOMPARE(calc.display(), QString("1,234,567,890,123,456"));
        // A point and a leading "0." do not count towards the limit.
        keys(calc, "C 0.12345678901234567");
        QCOMPARE(calc.display(), QString("0.1234567890123456"));
        keys(calc, "C 1.23456789012345678");
        QCOMPARE(calc.display(), QString("1.234567890123456"));

        calc.setScientific(true);
        QCOMPARE(calc.maxDigits(), 32);
        keys(calc, "C 1234567890123456789012345678901234567");
        QCOMPARE(calc.display(), QString("12,345,678,901,234,567,890,123,456,789,012"));
        // The exponent takes at most four digits.
        keys(calc, "C 1 EE 123456");
        QCOMPARE(calc.display(), QString("1.e+1234"));
    }

    void scientificSwitchKeepsValueAndDropsPending() {
        CalcEngine calc;
        QSignalSpy spy(&calc, &CalcEngine::scientificChanged);
        keys(calc, "1 / 3 =");
        QCOMPARE(calc.display(), QString("0.3333333333333333"));
        calc.setScientific(true);
        QCOMPARE(spy.count(), 1);
        QCOMPARE(calc.display(), QString("0.33333333333333333333333333333333"));
        QCOMPARE(calc.expression(), QString());
        keys(calc, "* 3 =");
        QCOMPARE(calc.display(), QString("1"));

        keys(calc, "5 + 7");
        calc.setScientific(false);
        QCOMPARE(calc.display(), QString("7"));
        QCOMPARE(calc.expression(), QString());
        keys(calc, "+ 1 =");
        QCOMPARE(calc.display(), QString("8"));
        calc.setScientific(false);
        QCOMPARE(spy.count(), 2);
    }

    // Review of 0.11.0: a switch between two modes that both run the engine
    // without precedence (Simple and the notepad, Programmer, …) starts anew
    // too. The number shown stays, a calculation waiting for its second
    // number and an error go.
    void dropPendingKeepsTheNumber() {
        CalcEngine calc;
        QSignalSpy spy(&calc, &CalcEngine::scientificChanged);
        keys(calc, "7 + 2");
        calc.dropPending();
        QCOMPARE(calc.display(), QString("2"));
        QCOMPARE(calc.expression(), QString());
        keys(calc, "=");
        QCOMPARE(calc.display(), QString("2"));
        keys(calc, "+ 1 =");
        QCOMPARE(calc.display(), QString("3"));
        keys(calc, "C 7 / 0 =");
        QVERIFY(calc.error());
        calc.dropPending();
        QVERIFY(!calc.error());
        QCOMPARE(calc.display(), QString("0"));
        QVERIFY(!calc.scientific());
        // In Scientific the same, and it stays Scientific with its 32 digits.
        calc.setScientific(true);
        keys(calc, "1 / 3 = + 5");
        calc.dropPending();
        QVERIFY(calc.scientific());
        QCOMPARE(calc.display(), QString("5"));
        QCOMPARE(calc.expression(), QString());
        QCOMPARE(calc.openParens(), 0);
        keys(calc, "C 1 / 3 =");
        calc.dropPending();
        QCOMPARE(calc.display(), QString("0.33333333333333333333333333333333"));
        QCOMPARE(spy.count(), 1);
    }

    void scientificCommandsIgnoredInStandard() {
        CalcEngine calc;
        keys(calc, "9 sin ( pow");
        QCOMPARE(calc.display(), QString("9"));
        QCOMPARE(calc.expression(), QString());
    }

    void parenthesisCount() {
        CalcEngine calc;
        calc.setScientific(true);
        QSignalSpy spy(&calc, &CalcEngine::openParensChanged);
        keys(calc, "( ( 1 +");
        QCOMPARE(calc.openParens(), 2);
        calc.press(")");
        QCOMPARE(calc.openParens(), 1);
        calc.press("=");
        QCOMPARE(calc.openParens(), 0);
        QCOMPARE(spy.count(), 4);
    }

    void angleUnitCycles() {
        CalcEngine calc;
        calc.setScientific(true);
        QSignalSpy spy(&calc, &CalcEngine::angleUnitChanged);
        QCOMPARE(calc.angleUnit(), QString("DEG"));
        calc.press("angle");
        QCOMPARE(calc.angleUnit(), QString("RAD"));
        calc.press("angle");
        QCOMPARE(calc.angleUnit(), QString("GRAD"));
        calc.press("angle");
        QCOMPARE(calc.angleUnit(), QString("DEG"));
        calc.setAngleUnit("RAD");
        QCOMPARE(calc.angleUnit(), QString("RAD"));
        QCOMPARE(spy.count(), 4);
    }

    void clearKeysLeaveScientificNotation() {
        // Windows unchecks F-E on C and CE, but not when they only end an
        // error.
        for (const char *key : {"C", "CE"}) {
            CalcEngine calc;
            calc.setScientific(true);
            keys(calc, "5 F-E");
            QVERIFY(calc.feNotation());
            calc.press(key);
            QVERIFY2(!calc.feNotation(), key);
            keys(calc, "1500");
            keys(calc, "=");
            QCOMPARE(calc.display(), QString("1,500"));
        }
        CalcEngine calc;
        calc.setScientific(true);
        keys(calc, "F-E 1 / 0 =");
        QVERIFY(calc.error());
        calc.press("C");
        QVERIFY(calc.feNotation());
        keys(calc, "1500 =");
        QCOMPARE(calc.display(), QString("1.5e+3"));
    }

    void feNotationProperty() {
        CalcEngine calc;
        calc.setScientific(true);
        QSignalSpy spy(&calc, &CalcEngine::feNotationChanged);
        calc.press("F-E");
        QVERIFY(calc.feNotation());
        calc.setScientific(false);
        QVERIFY(!calc.feNotation());
        QCOMPARE(spy.count(), 2);
    }

    void memory() {
        CalcEngine calc;
        QVERIFY(calc.disabledCommands().contains("MC"));
        QVERIFY(calc.disabledCommands().contains("MR"));
        keys(calc, "5");
        calc.memoryAction("MS");
        QCOMPARE(calc.memory(), QVariantList({"5"}));
        QVERIFY(!calc.disabledCommands().contains("MR"));
        // MS ends the entry: the next digit starts a new number.
        keys(calc, "3");
        QCOMPARE(calc.display(), QString("3"));
        calc.memoryAction("M+");
        QCOMPARE(calc.memory(), QVariantList({"8"}));
        keys(calc, "C 10");
        calc.memoryAction("M-");
        QCOMPARE(calc.memory(), QVariantList({"-2"}));
        keys(calc, "1000");
        calc.memoryAction("MS");
        QCOMPARE(calc.memory(), QVariantList({"1,000", "-2"}));
        keys(calc, "C");
        calc.memoryAction("MR");
        QCOMPARE(calc.display(), QString("1,000"));
        calc.memoryAction("MR", 1);
        QCOMPARE(calc.display(), QString("-2"));
        // Recalled values work as operands.
        keys(calc, "+");
        calc.memoryAction("MR", 0);
        keys(calc, "=");
        QCOMPARE(calc.display(), QString("998"));
        // Per-item operations.
        keys(calc, "C 2");
        calc.memoryAction("M+", 1);
        QCOMPARE(calc.memory(), QVariantList({"1,000", "0"}));
        calc.memoryAction("M-", 0);
        QCOMPARE(calc.memory(), QVariantList({"998", "0"}));
        calc.memoryAction("MC", 1);
        QCOMPARE(calc.memory(), QVariantList({"998"}));
        calc.memoryAction("MC");
        QVERIFY(calc.memory().isEmpty());
        // M- on an empty memory stores the negative value (Windows).
        keys(calc, "C 4");
        calc.memoryAction("M-");
        QCOMPARE(calc.memory(), QVariantList({"-4"}));
        // M+ on an empty memory stores the value.
        calc.memoryAction("MC");
        calc.memoryAction("M+");
        QCOMPARE(calc.memory(), QVariantList({"4"}));
    }

    // Windows CalculatorManagerTestMemory.
    void memoryLikeWindowsTests() {
        CalcEngine calc;
        calc.setScientific(true);
        keys(calc, "1 negate");
        calc.memoryAction("MS");
        keys(calc, "+ 2 =");
        calc.memoryAction("MS");
        keys(calc, "* 2");
        calc.memoryAction("MS");
        QCOMPARE(calc.memory(), QVariantList({"2", "1", "-1"}));
        keys(calc, "C 2");
        calc.memoryAction("M+", 0);
        calc.memoryAction("M+", 1);
        calc.memoryAction("M+", 2);
        QCOMPARE(calc.memory(), QVariantList({"4", "3", "1"}));
        keys(calc, "C 1.5");
        calc.memoryAction("M-", 0);
        calc.memoryAction("M-", 1);
        calc.memoryAction("M-", 2);
        QCOMPARE(calc.memory(), QVariantList({"2.5", "1.5", "-0.5"}));
        // An invalid value is not stored.
        keys(calc, "2 negate sqrt");
        QVERIFY(calc.error());
        calc.memoryAction("MS");
        QCOMPARE(calc.memory().size(), 3);
    }

    void memoryKeepsAHundredItems() {
        CalcEngine calc;
        for (int i = 0; i < 101; ++i) {
            keys(calc, "1");
            calc.memoryAction("MS");
        }
        QCOMPARE(calc.memory().size(), 100);
        keys(calc, "2");
        calc.memoryAction("MS");
        QCOMPARE(calc.memory().size(), 100);
        QCOMPARE(calc.memory().at(0).toString(), QString("2"));
    }

    void memoryRecallReplacesOperand() {
        CalcEngine calc;
        keys(calc, "7");
        calc.memoryAction("MS");
        keys(calc, "C 1 + 9 sqrt");
        QCOMPARE(calc.expression(), QString("1 + √(9)"));
        calc.memoryAction("MR");
        QCOMPARE(calc.expression(), QString("1 +"));
        keys(calc, "=");
        QCOMPARE(calc.display(), QString("8"));
        QCOMPARE(calc.expression(), QString("1 + 7 ="));
    }

    void memorySignals() {
        CalcEngine calc;
        QSignalSpy spy(&calc, &CalcEngine::memoryChanged);
        keys(calc, "5");
        calc.memoryAction("MS");
        QCOMPARE(spy.count(), 1);
        calc.memoryAction("MR");
        QCOMPARE(spy.count(), 1);
        calc.memoryAction("MC");
        QCOMPARE(spy.count(), 2);
    }

    void memorySharedAcrossModes() {
        CalcEngine calc;
        keys(calc, "1 / 3 =");
        calc.memoryAction("MS");
        QCOMPARE(calc.memory(), QVariantList({"0.3333333333333333"}));
        calc.setScientific(true);
        QCOMPARE(calc.memory(), QVariantList({"0.33333333333333333333333333333333"}));
    }

    void history() {
        CalcEngine calc;
        QSignalSpy spy(&calc, &CalcEngine::historyChanged);
        keys(calc, "5 + 3 =");
        QCOMPARE(spy.count(), 1);
        QCOMPARE(calc.history().size(), 1);
        QCOMPARE(historyExpression(calc, 0), QString("5 + 3 ="));
        QCOMPARE(historyResult(calc, 0), QString("8"));
        keys(calc, "1234 * 1000 =");
        QCOMPARE(historyExpression(calc, 0), QString("1234 × 1000 ="));
        QCOMPARE(historyResult(calc, 0), QString("1,234,000"));
        QCOMPARE(historyExpression(calc, 1), QString("5 + 3 ="));
        // A finished chain of functions becomes an entry when a new number
        // starts.
        keys(calc, "9 sqrt 2");
        QCOMPARE(historyExpression(calc, 0), QString("√(9)"));
        QCOMPARE(historyResult(calc, 0), QString("3"));
        // Errors are not recorded.
        keys(calc, "C 1 / 0 =");
        QCOMPARE(calc.history().size(), 3);

        calc.deleteHistory(1);
        QCOMPARE(calc.history().size(), 2);
        QCOMPARE(historyExpression(calc, 1), QString("5 + 3 ="));
        calc.clearHistory();
        QVERIFY(calc.history().isEmpty());
    }

    void historyKeepsTwentyEntries() {
        CalcEngine calc;
        for (int i = 1; i <= 25; ++i)
            keys(calc, QString("%1 + 1 =").arg(i));
        QCOMPARE(calc.history().size(), 20);
        QCOMPARE(historyExpression(calc, 0), QString("25 + 1 ="));
        QCOMPARE(historyExpression(calc, 19), QString("6 + 1 ="));
    }

    void historySharedAcrossModes() {
        CalcEngine calc;
        keys(calc, "2 + 2 =");
        calc.setScientific(true);
        keys(calc, "3 * 3 =");
        QCOMPARE(calc.history().size(), 2);
        QCOMPARE(historyExpression(calc, 1), QString("2 + 2 ="));
    }

    void recallHistory() {
        CalcEngine calc;
        keys(calc, "5 + 3 = C 2 * 4 =");
        calc.press("C");
        calc.recallHistory(1);
        QCOMPARE(calc.display(), QString("8"));
        QCOMPARE(calc.expression(), QString("5 + 3 ="));
        // The recalled result goes on like a fresh result.
        keys(calc, "* 2 =");
        QCOMPARE(calc.display(), QString("16"));
        QCOMPARE(calc.expression(), QString("8 × 2 ="));
        calc.recallHistory(0);
        QCOMPARE(calc.display(), QString("16"));
        keys(calc, "7");
        QCOMPARE(calc.display(), QString("7"));
        QCOMPARE(calc.expression(), QString());
        // Out-of-range indexes are ignored.
        calc.recallHistory(99);
        QCOMPARE(calc.display(), QString("7"));
    }

    void recallHistoryThenEqualsRepeats() {
        // Windows replays a recalled entry, so '=' repeats its last operation.
        CalcEngine calc;
        keys(calc, "5 + 3 = C");
        calc.recallHistory(0);
        keys(calc, "=");
        QCOMPARE(calc.display(), QString("11"));
        QCOMPARE(calc.expression(), QString("8 + 3 ="));
        // An entry recorded at an operator in Standard mode works the same.
        keys(calc, "C 2 + 3 *");
        QCOMPARE(historyExpression(calc, 0), QString("2 + 3 ="));
        keys(calc, "C");
        calc.recallHistory(0);
        QCOMPARE(calc.display(), QString("5"));
        keys(calc, "=");
        QCOMPARE(calc.display(), QString("8"));
        // A recalled run of functions has no operation to repeat.
        keys(calc, "C 9 sqrt 1");
        QCOMPARE(historyExpression(calc, 0), QString("√(9)"));
        calc.recallHistory(0);
        keys(calc, "=");
        QCOMPARE(calc.display(), QString("3"));
        // Scientific precedence: the last resolved operation is "2 + 12".
        calc.setScientific(true);
        keys(calc, "C 2 + 3 * 4 =");
        QCOMPARE(calc.display(), QString("14"));
        keys(calc, "C");
        calc.recallHistory(0);
        keys(calc, "=");
        QCOMPARE(calc.display(), QString("26"));
    }

    void recallHistoryLeavesError() {
        CalcEngine calc;
        keys(calc, "4 + 4 = 1 / 0 =");
        QVERIFY(calc.error());
        calc.recallHistory(0);
        QVERIFY(!calc.error());
        QCOMPARE(calc.display(), QString("8"));
    }

    void copyAndPaste() {
        CalcEngine calc;
        keys(calc, "1234567.5");
        QCOMPARE(calc.copyText(), QString("1234567.5"));
        keys(calc, "C 1 / 0 =");
        QCOMPARE(calc.copyText(), QString("Cannot divide by zero"));

        calc.press("C");
        QVERIFY(calc.paste("  -1,234.5 "));
        QCOMPARE(calc.display(), QString("-1,234.5"));
        keys(calc, "+ 1 =");
        QCOMPARE(calc.display(), QString("-1,233.5"));
        QVERIFY(calc.paste("2.5e3"));
        QCOMPARE(calc.display(), QString("2.5e+3"));
        // '=' after a new number repeats the last operation ("+ 1"), as on
        // Windows.
        keys(calc, "=");
        QCOMPARE(calc.display(), QString("2,501"));
        // A paste while typing replaces the typed number.
        keys(calc, "C 99");
        QVERIFY(calc.paste("7"));
        QCOMPARE(calc.display(), QString("7"));
        // Invalid pastes change nothing.
        QVERIFY(!calc.paste("abc"));
        QVERIFY(!calc.paste("1+2"));
        QVERIFY(!calc.paste(""));
        QVERIFY(!calc.paste("12345678901234567"));
        QCOMPARE(calc.display(), QString("7"));
        calc.setScientific(true);
        QVERIFY(calc.paste("12345678901234567"));
        QCOMPARE(calc.display(), QString("12,345,678,901,234,567"));
    }

    // Review calc-2026-12-02-wip F-014 (the user's choice: allow it): a
    // fraction copied from the fraction view pastes back in Scientific as
    // its value, also into a calculation already begun.
    void pasteAFractionInScientific() {
        CalcEngine calc;
        calc.setScientific(true);
        keys(calc, "7 / 12 =");
        const QString decimal = calc.display();
        calc.press("frac");
        QCOMPARE(calc.copyText(), QString("7/12"));
        keys(calc, "C");
        QVERIFY(calc.paste("7/12"));
        QCOMPARE(calc.display(), decimal);
        keys(calc, "C 5 +");
        QVERIFY(calc.paste(" -7/12 "));
        keys(calc, "=");
        QVERIFY2(calc.display().startsWith("4.41666666666666666666666666666"), qPrintable(calc.display()));
        QVERIFY(!calc.paste("7/0"));
        QVERIFY(!calc.paste("7/12/3"));
        // Simple and Standard keep refusing it.
        calc.setScientific(false);
        QVERIFY(!calc.paste("7/12"));
    }

    // A fraction pasted over an error message ends the error, as a pasted
    // number does (it used to say "pasted" and leave the message standing).
    void pasteAFractionOverAnError() {
        CalcEngine calc;
        calc.setScientific(true);
        keys(calc, "7 / 12 =");
        const QString decimal = calc.display();
        keys(calc, "1 / 0 =");
        QVERIFY(calc.error());
        QVERIFY(calc.paste("7/12"));
        QVERIFY(!calc.error());
        QCOMPARE(calc.display(), decimal);
    }

    // Whatever the fraction view copies comes back: Scientific shows 32
    // digits, so the number above the bar may have more than 16, and the
    // copy drops the grouping the view shows ("1,001/3" is copied "1001/3").
    void pasteWhatTheFractionViewCopies() {
        CalcEngine calc;
        calc.setScientific(true);
        keys(calc, "12345678901234567.5 =");
        const QString decimal = calc.display();
        calc.press("frac");
        QCOMPARE(calc.display(), QString("24,691,357,802,469,135/2"));
        const QString copied = calc.copyText();
        QCOMPARE(copied, QString("24691357802469135/2"));
        keys(calc, "C");
        QVERIFY(calc.paste(copied));
        QCOMPARE(calc.display(), decimal);
        keys(calc, "C 1001 / 3 =");
        const QString third = calc.display();
        calc.press("frac");
        QCOMPARE(calc.display(), QString("1,001/3"));
        QCOMPARE(calc.copyText(), QString("1001/3"));
        keys(calc, "C");
        QVERIFY(calc.paste("1001/3"));
        QCOMPARE(calc.display(), third);
        // More digits than the view can show are not a fraction of calc's.
        QVERIFY(!calc.paste("123456789012345678901234567890123/2"));
        QVERIFY(!calc.paste("1/12345678"));
        // PR #5 review: the view's own limit below the bar, 1,000,000.
        QVERIFY(calc.paste("1/1000000"));
        QCOMPARE(calc.display(), QString("0.000001"));
        QVERIFY(!calc.paste("1/1000001"));
        QVERIFY(!calc.paste("1/9999999"));
    }

    // PR #5 review: a run of functions such as √(9) becomes its own history
    // entry when a fraction is pasted (or MR pressed) after it; the entry
    // keeps its own value, not the one recalled.
    void recallAfterAFunctionKeepsItsHistoryValue() {
        CalcEngine calc;
        calc.setScientific(true);
        keys(calc, "9 sqrt");
        QVERIFY(calc.paste("1/2"));
        QCOMPARE(calc.display(), QString("0.5"));
        QCOMPARE(calc.history().size(), 1);
        QCOMPARE(historyExpression(calc, 0), QString("√(9)"));
        QCOMPARE(historyResult(calc, 0), QString("3"));
        calc.recallHistory(0);
        QCOMPARE(calc.display(), QString("3"));
        // The same through the memory key.
        keys(calc, "C 2");
        calc.memoryAction("MS");
        keys(calc, "16 sqrt");
        calc.memoryAction("MR");
        QCOMPARE(calc.display(), QString("2"));
        QCOMPARE(historyExpression(calc, 0), QString("√(16)"));
        calc.recallHistory(0);
        QCOMPARE(calc.display(), QString("4"));
        // A calculation already begun stays: 5 + ½ = 5.5.
        keys(calc, "C 5 +");
        QVERIFY(calc.paste("1/2"));
        keys(calc, "=");
        QCOMPARE(calc.display(), QString("5.5"));
    }

    // Windows counts every digit of a pasted number except a leading "0."
    // (CopyPasteManager.StandardScientificOperandLength), so zeros after the
    // point count, and a paste that could not be typed is refused instead of
    // losing digits.
    void pasteCountsZerosAfterThePoint() {
        CalcEngine calc;
        QVERIFY(!calc.paste("0.0000000000000001234"));
        QCOMPARE(calc.display(), QString("0"));
        QVERIFY(calc.paste("0.0000000000000001"));
        QCOMPARE(calc.display(), QString("0.0000000000000001"));
        QVERIFY(!calc.paste("00000000000000001"));
        QVERIFY(calc.paste("-1234567890123456"));
        QVERIFY(calc.paste("1.234567890123456e-5"));
        QVERIFY(!calc.paste("1.2345678901234567"));
        calc.setScientific(true);
        QVERIFY(calc.paste("0.0000000000000001234"));
        QCOMPARE(calc.display(), QString("0.0000000000000001234"));
        QVERIFY(!calc.paste("0.000000000000000000000000000000001"));
    }

    // Windows starts every mode with C (CalculatorManager::SetStandardMode),
    // so a number is being typed right away: ± only toggles the empty input
    // and EE starts an exponent.
    void freshStartIsTyping() {
        CalcEngine calc;
        calc.press("negate");
        QCOMPARE(calc.display(), QString("0"));
        QCOMPARE(calc.expression(), QString());
        calc.press("5");
        QCOMPARE(calc.display(), QString("5"));

        CalcEngine sci;
        sci.setScientific(true);
        sci.press("EE");
        QCOMPARE(sci.display(), QString("0.e+0"));
        QCOMPARE(sci.expression(), QString());
    }

    void pasteAfterOperator() {
        CalcEngine calc;
        keys(calc, "10 +");
        QVERIFY(calc.paste("5"));
        keys(calc, "=");
        QCOMPARE(calc.display(), QString("15"));
    }

    // floor, ceil, n! and Mod act on the number a value stands for. A
    // computed whole number (3.3 ÷ 0.3 = 11, tan 45° = 1) is a hair off
    // inside the 256-bit value; Windows holds it as an exact rational, and
    // calc must cut it as the whole number it shows. Honest non-integers
    // right beside them stay what they are.
    void computedWholeNumbersCountAsShown_data() {
        QTest::addColumn<QString>("sequence");
        QTest::addColumn<QString>("display");

        QTest::newRow("floor 3.3/0.3") << "3.3 / 0.3 = floor" << "11";
        QTest::newRow("ceil 3.3/0.3") << "3.3 / 0.3 = ceil" << "11";
        QTest::newRow("floor sin30 x 2") << "30 sin * 2 = floor" << "1";
        QTest::newRow("floor tan45") << "45 tan floor" << "1";
        QTest::newRow("ceil tan45") << "45 tan ceil" << "1";
        QTest::newRow("ceil cos60 x 2") << "60 cos * 2 = ceil" << "1";
        QTest::newRow("ceil asin 0.5") << "0.5 asin ceil" << "30";
        QTest::newRow("floor asin 0.5") << "0.5 asin floor" << "30";
        QTest::newRow("ceil acos 0.5") << "0.5 acos ceil" << "60";
        QTest::newRow("ceil csc30") << "30 csc ceil" << "2";
        QTest::newRow("ceil cot45") << "45 cot ceil" << "1";
        QTest::newRow("ceil acsc 2") << "2 acsc ceil" << "30";
        QTest::newRow("ceil tan50 grad") << "GRAD 50 tan ceil" << "1";
        QTest::newRow("floor tan pi/4 rad") << "RAD pi / 4 = tan floor" << "1";
        QTest::newRow("floor 0.1x3x10") << "0.1 * 3 * 10 = floor" << "3";
        QTest::newRow("ceil 0.1x3x10") << "0.1 * 3 * 10 = ceil" << "3";
        QTest::newRow("floor -(3.3/0.3)") << "3.3 / 0.3 = negate floor" << "-11";
        QTest::newRow("ceil -(3.3/0.3)") << "3.3 / 0.3 = negate ceil" << "-11";
        QTest::newRow("floor 1/3x3") << "1 / 3 * 3 = floor" << "1";

        QTest::newRow("fact -(sin30 x 2)") << "30 sin * 2 = negate fact" << "Invalid input";
        QTest::newRow("fact -(3.3/0.3)") << "3.3 / 0.3 = negate fact" << "Invalid input";
        QTest::newRow("fact -tan45") << "45 tan negate fact" << "Invalid input";
        QTest::newRow("fact 3.3/0.3") << "3.3 / 0.3 = fact" << "39,916,800";
        QTest::newRow("fact 0.1x3x10") << "0.1 * 3 * 10 = fact" << "6";

        QTest::newRow("mod 1 by 0.1") << "1 mod 0.1 =" << "0";
        QTest::newRow("mod 0.3 by 0.1") << "0.3 mod 0.1 =" << "0";
        QTest::newRow("mod 5.5 by 1.1") << "5.5 mod 1.1 =" << "0";
        QTest::newRow("mod tan45 by 1") << "45 tan mod 1 =" << "0";
        QTest::newRow("mod -1 by 0.1") << "1 negate mod 0.1 =" << "0";
        QTest::newRow("mod 1 by -0.1") << "1 mod 0.1 negate =" << "0";
        QTest::newRow("mod 3.3/0.3 by 11") << "3.3 / 0.3 = mod 11 =" << "0";
        QTest::newRow("mod 0.7 by 0.07") << "0.7 mod 0.07 =" << "0";
        QTest::newRow("mod 10^70 by 0.1") << "1 EE 70 mod 0.1 =" << "0";

        // Controls: honest values keep Windows's results.
        QTest::newRow("typed 2.9999999 floor") << "2.9999999 floor" << "2";
        QTest::newRow("typed 2.9999999 ceil") << "2.9999999 ceil" << "3";
        QTest::newRow("typed 3.0000001 floor") << "3.0000001 floor" << "3";
        QTest::newRow("typed 3.0000001 ceil") << "3.0000001 ceil" << "4";
        QTest::newRow("31 digits floor") << "2.999999999999999999999999999999 floor" << "2";
        QTest::newRow("31 digits ceil") << "2.000000000000000000000000000001 ceil" << "3";
        QTest::newRow("1/3 floor") << "1 / 3 = floor" << "0";
        QTest::newRow("1/3 ceil") << "1 / 3 = ceil" << "1";
        QTest::newRow("sqrt 2 floor") << "2 sqrt floor" << "1";
        QTest::newRow("sqrt 2 ceil") << "2 sqrt ceil" << "2";
        QTest::newRow("asin 0.4 ceil") << "0.4 asin ceil" << "24";
        QTest::newRow("typed -1 fact") << "1 negate fact" << "Invalid input";
        QTest::newRow("typed half fact") << "0.5 fact" << "0.88622692545275801364908374167057";
        QTest::newRow("typed -0.5 fact") << "0.5 negate fact" << "1.7724538509055160272981674833411";
        QTest::newRow("mod 1 by 0.3") << "1 mod 0.3 =" << "0.1";
        QTest::newRow("mod -1 by 0.3") << "1 negate mod 0.3 =" << "0.2";
        QTest::newRow("mod 5.5 by 1.2") << "5.5 mod 1.2 =" << "0.7";
        QTest::newRow("mod 0.3 by 0.7") << "0.3 mod 0.7 =" << "0.3";
        QTest::newRow("mod tiny by 7") << "1 EE 90 negate mod 7 =" << "1.e-90";
        QTest::newRow("mod 10^70 by 0.3") << "1 EE 70 mod 0.3 =" << "0.1";
        // 10^99 is beyond 2^256, where the last digits are gone.
        QTest::newRow("mod 10^99 by 7") << "1 EE 99 mod 7 =" << "Invalid input";
        QTest::newRow("mod sqrt 2 by 1") << "2 sqrt mod 1 =" << "0.4142135623730950488016887242097";
        QTest::newRow("mod 1/3 by 1") << "1 / 3 = mod 1 =" << "0.33333333333333333333333333333333";
        // A dividend that is neither whole nor a clean decimal is divided as
        // it is stored, as 0.6.4 did.
        QTest::newRow("mod (1/3)e40 by 7") << "1 / 3 = * 1 EE 40 = mod 7 =" << "1.3333333333333333333333333333333";

        // A subtraction magnifies the noise of its operands (2^-233 of the
        // result here), still far inside the 60 digits that decide.
        QTest::newRow("floor (100000.3-100000)x10") << "100000.3 - 100000 = * 10 = floor" << "3";
        QTest::newRow("ceil (100000.3-100000)x10") << "100000.3 - 100000 = * 10 = ceil" << "3";
        QTest::newRow("mod (100000.3-100000)x10 by 3") << "100000.3 - 100000 = * 10 = mod 3 =" << "0";
        QTest::newRow("ceil (1234567.89-1234567)x100") << "1234567.89 - 1234567 = * 100 = ceil" << "89";
        QTest::newRow("ceil (2.0000003-2)x1e7") << "2.0000003 - 2 = * 10000000 = ceil" << "3";
        QTest::newRow("ceil (65536.03-65536)x100") << "65536.03 - 65536 = * 100 = ceil" << "3";
        QTest::newRow("floor (1.0000001-1)x1e7") << "1.0000001 - 1 = * 1 EE 7 = floor" << "1";
        QTest::newRow("mod (1.0000001-1)x1e7 by 1") << "1.0000001 - 1 = * 1 EE 7 = mod 1 =" << "0";
    }

    void computedWholeNumbersCountAsShown() {
        QFETCH(QString, sequence);
        QFETCH(QString, display);
        CalcEngine calc;
        calc.setScientific(true);
        keys(calc, sequence);
        QCOMPARE(calc.display(), display);
    }

    // A whole number below 2^256 is exactly itself, however long; 0.6.4 got
    // these right. A value of 2^256 or more has lost its last digits and its
    // remainder is refused, whatever its history. A value that is a clean
    // decimal in its first 60 digits is that decimal, computed or typed.
    void exactValuesKeepTheirDigits_data() {
        QTest::addColumn<QString>("sequence");
        QTest::addColumn<QString>("display");

        QTest::newRow("(10^61+7) mod 10") << "10 pow 61 = + 7 = mod 10 =" << "7";
        QTest::newRow("(10^65+3) mod 7") << "10 pow 65 = + 3 = mod 7 =" << "1";
        QTest::newRow("2^200 mod 7") << "2 pow 200 = mod 7 =" << "4";
        QTest::newRow("2^200 mod 3") << "2 pow 200 = mod 3 =" << "1";
        QTest::newRow("3^100 mod 7") << "3 pow 100 = mod 7 =" << "4";
        QTest::newRow("7^50 mod 10") << "7 pow 50 = mod 10 =" << "9";
        QTest::newRow("2^140 mod 7") << "2 pow 140 = mod 7 =" << "4";
        QTest::newRow("2^133 mod 7") << "2 pow 133 = mod 7 =" << "2";
        QTest::newRow("50! mod 7") << "50 fact mod 7 =" << "0";
        QTest::newRow("(10^40+1) mod 2") << "1 EE 40 + 1 = mod 2 =" << "1";
        QTest::newRow("(10^50+1) mod 7") << "10 pow 50 = + 1 = mod 7 =" << "3";
        QTest::newRow("(2^200+1) mod 2") << "2 pow 200 = + 1 = mod 2 =" << "1";
        QTest::newRow("2^200 mod 0.3") << "2 pow 200 = mod 0.3 =" << "0.1";
        // (10^61 + 7) mod 360 = 287, 2^140 mod 360 = 256, (10^40+1) mod 360 = 281.
        QTest::newRow("sin(10^61+7)") << "10 pow 61 = + 7 = sin" << "-0.95630475596303548133865081661842";
        QTest::newRow("sin(2^140)") << "2 pow 140 = sin" << "-0.97029572627599647230637787403399";
        QTest::newRow("sin(10^40+1)") << "1 EE 40 + 1 = sin" << "-0.98162718344766395349650489981814";
        QTest::newRow("sin(50!)") << "50 fact sin" << "0";
        // 2^140 mod 400 = 176 gradians.
        QTest::newRow("grad cos(2^140)") << "GRAD 2 pow 140 = cos" << "-0.92977648588825140366094255622199";
        // Products of typed decimals are the decimals they stand for.
        QTest::newRow("1.1 x 1e45 mod 7") << "1.1 * 1 EE 45 = mod 7 =" << "1";
        QTest::newRow("sin(1.1 x 1e45)") << "1.1 * 1 EE 45 = sin" << "-0.34202014332566873304409961468226";
        QTest::newRow("0.1 x 1e41 mod 7") << "0.1 * 1 EE 41 = mod 7 =" << "4";
        QTest::newRow("sin(0.1 x 1e42)") << "0.1 * 1 EE 42 = sin" << "-0.98480775301220805936674302458952";
        QTest::newRow("2.2 x 1e45 mod 7") << "2.2 * 1 EE 45 = mod 7 =" << "2";
        QTest::newRow("12.34 x 1e44 mod 9") << "12.34 * 1 EE 44 = mod 9 =" << "1";
        QTest::newRow("0.1 x 3 x 1e40 mod 7") << "0.1 * 3 = * 1 EE 40 = mod 7 =" << "4";
        QTest::newRow("asin 0.5 x 1e40 mod 360") << "0.5 asin * 1 EE 40 = mod 360 =" << "120";
        QTest::newRow("typed 1.1e45 mod 7") << "1.1 EE 45 mod 7 =" << "1";
        // Not whole and not short, but held exactly: divided as stored.
        QTest::newRow("(1e40+0.5) mod 7") << "1 EE 40 + 0.5 = mod 7 =" << "4.5";
        QTest::newRow("(2^200+0.5) mod 2") << "2 pow 200 = + 0.5 = mod 2 =" << "0.5";
        QTest::newRow("(2^130+0.5) mod 7") << "2 pow 130 = + 0.5 = mod 7 =" << "2.5";
        QTest::newRow("(2^120+0.5) mod 7") << "2 pow 120 = + 0.5 = mod 7 =" << "1.5";
        QTest::newRow("2^255 mod 7") << "2 pow 255 = mod 7 =" << "1";
        // The accepted limit: a value that differs from a short decimal only
        // beyond its 60th significant digit counts as that decimal.
        QTest::newRow("ceil(1+1e-61)") << "1 + 1 EE 61 negate = ceil" << "1";
        QTest::newRow("floor(1-1e-61)") << "1 - 1 EE 61 negate = floor" << "1";
        QTest::newRow("ceil(5+1e-60)") << "5 + 1 EE 60 negate = ceil" << "5";
        QTest::newRow("ceil(1+1e-73)") << "1 + 1 EE 73 negate = ceil" << "1";
        QTest::newRow("ceil(1+1e-58)") << "1 + 1 EE 58 negate = ceil" << "2";
        QTest::newRow("floor(1-1e-58)") << "1 - 1 EE 58 negate = floor" << "0";
        QTest::newRow("floor(1+1e-61)") << "1 + 1 EE 61 negate = floor" << "1";
        QTest::newRow("ceil(1-1e-61)") << "1 - 1 EE 61 negate = ceil" << "1";
        QTest::newRow("floor(1-1e-40)") << "1 - 1 EE 40 negate = floor" << "0";
        QTest::newRow("sqrt2 x 10^35 mod 7") << "2 sqrt * 1 EE 35 = mod 7 =" << "3.8569671875376948073176679737991";
        // 22.884197169399375105820974944592… degrees.
        QTest::newRow("sin(pi x 10^33)") << "pi * 1 EE 33 = sin" << "0.38886986188321536426458606432054";

        // 2^256 or more: the last digits are gone in 256 bits (0.6.4 showed
        // 5 and 0 for the first two), so the remainder is refused, even
        // where the value happens to be held exactly.
        QTest::newRow("3^200 mod 7") << "3 pow 200 = mod 7 =" << "Invalid input";
        QTest::newRow("2^256 mod 7") << "2 pow 256 = mod 7 =" << "Invalid input";
        QTest::newRow("2^256 mod 10") << "2 pow 256 = mod 10 =" << "Invalid input";
        QTest::newRow("sin(10^99) from pow") << "10 pow 99 = sin" << "Invalid input";
        QTest::newRow("floor 3^200") << "3 pow 200 = floor" << "2.6561398887587476933878132203578e+95";
        QTest::newRow("ceil 1e99") << "1 EE 99 ceil" << "1.e+99";
        QTest::newRow("(2^300+1) mod 2") << "2 pow 300 = + 1 = mod 2 =" << "Invalid input";
        // 10^99 + 90 is held as 10^99, so the angle's place in the turn is
        // unknown (it is 10 degrees, 10^99 alone is 280).
        QTest::newRow("tan(10^99+90)") << "10 pow 99 = + 90 = tan" << "Invalid input";
        QTest::newRow("tan(1e99+80)") << "1 EE 99 + 80 = tan" << "Invalid input";
        QTest::newRow("sin(10^99+80)") << "10 pow 99 = + 80 = sin" << "Invalid input";
        QTest::newRow("(1e99+90) mod 7") << "1 EE 99 + 90 = mod 7 =" << "Invalid input";
        // The accepted limit again: 1 + 10^-61 counts as 1.
        QTest::newRow("(1+1e-61) mod 1") << "1 + 1 EE 61 negate = mod 1 =" << "0";
    }

    void exactValuesKeepTheirDigits() {
        QFETCH(QString, sequence);
        QFETCH(QString, display);
        CalcEngine calc;
        calc.setScientific(true);
        keys(calc, sequence);
        QCOMPARE(calc.display(), display);
    }

    // Degrees and gradians are reduced to less than a turn exactly before
    // they become radians, as ratpak does with its rationals: 10^k degrees
    // is 280 degrees for every k ≥ 3. From 2^256 on the last digits of an
    // angle are gone, so its place in the turn is unknown.
    void largeAnglesReduceExactly_data() {
        QTest::addColumn<QString>("sequence");
        QTest::addColumn<QString>("display");

        QTest::newRow("sin 1e50") << "1 EE 50 sin" << "-0.98480775301220805936674302458952";
        QTest::newRow("cos 1e61") << "1 EE 61 cos" << "0.17364817766693034885171662676931";
        QTest::newRow("tan 1e61") << "1 EE 61 tan" << "-5.671281819617709530994418439864";
        QTest::newRow("sin 1e70") << "1 EE 70 sin" << "-0.98480775301220805936674302458952";
        QTest::newRow("sin -1e70") << "1 EE 70 = negate sin" << "0.98480775301220805936674302458952";
        // 12345678901234567890123456789012 × 10^14 mod 360 = 120.
        QTest::newRow("sin 32 digits e45") << "1.2345678901234567890123456789012 EE 45 sin"
                                           << "0.86602540378443864676372317075294";
        QTest::newRow("csc 1e61") << "1 EE 61 csc" << "-1.0154266118857449852342176849918";
        QTest::newRow("grad sin 1e61") << "GRAD 1 EE 61 sin" << "0";
        QTest::newRow("grad cos 1e61") << "GRAD 1 EE 61 cos" << "1";
        QTest::newRow("grad tan 1e61") << "GRAD 1 EE 61 tan" << "0";
        // Neither whole nor a clean decimal: reduced as stored. (10^40 / 3)
        // mod 360 = 280/3.
        QTest::newRow("sin 1e40/3") << "1 / 3 = * 1 EE 40 = sin" << "0.99830815827126820804782070878328";
        QTest::newRow("sin 1e99") << "1 EE 99 sin" << "Invalid input";
        QTest::newRow("cos 1e99") << "1 EE 99 cos" << "Invalid input";
        QTest::newRow("sin -1e99") << "1 EE 99 = negate sin" << "Invalid input";
        QTest::newRow("grad sin 1e99") << "GRAD 1 EE 99 sin" << "Invalid input";
        QTest::newRow("sin 2^256") << "2 pow 256 = sin" << "Invalid input";

        // Controls.
        QTest::newRow("sin 1e45") << "1 EE 45 sin" << "-0.98480775301220805936674302458952";
        QTest::newRow("sin 30") << "30 sin" << "0.5";
        QTest::newRow("sin -30") << "30 negate sin" << "-0.5";
        QTest::newRow("sin 390") << "390 sin" << "0.5";
        QTest::newRow("sin 1") << "1 sin" << "0.01745240643728351281941897851632";
        QTest::newRow("sin 1e20/3") << "1 / 3 = * 1 EE 20 = sin" << "-0.54950897807080603526278037405013";
        QTest::newRow("tan 90") << "90 tan" << "Invalid input";
        QTest::newRow("sin 180") << "180 sin" << "0";
    }

    void largeAnglesReduceExactly() {
        QFETCH(QString, sequence);
        QFETCH(QString, display);
        CalcEngine calc;
        calc.setScientific(true);
        keys(calc, sequence);
        QCOMPARE(calc.display(), display);
    }

    // Pasting reads the text by calc's one rule for pasted numbers
    // (NumberText::plain): a lone comma is the decimal comma, as typing ','
    // is; grouping and currency signs are understood; what that rule cannot
    // read for sure is refused. The length rule still applies.
    void pasteReadsGermanAndGroupedNumbers_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("display"); // empty: refused

        QTest::newRow("decimal comma") << "1,5" << "1.5";
        QTest::newRow("German") << "1.234,56" << "1,234.56";
        QTest::newRow("English") << "1,234.56" << "1,234.56";
        QTest::newRow("English millions") << "1,234,567" << "1,234,567";
        QTest::newRow("German millions") << "1.234.567" << "1,234,567";
        QTest::newRow("spaces and euro") << QString::fromUtf8("1 234,5 €") << "1,234.5";
        QTest::newRow("lone comma, three digits") << "1,234" << "1.234";
        QTest::newRow("dollar") << "$1,234.50" << "1,234.50";
        QTest::newRow("space groups") << "1 000" << "1,000";
        QTest::newRow("euro in front") << QString::fromUtf8("€12") << "12";
        QTest::newRow("negative German") << "-12,5" << "-12.5";
        QTest::newRow("exponent with comma") << "1,5e3" << "1.5e+3";
        QTest::newRow("plain") << "42" << "42";
        QTest::newRow("bad groups") << "1,23,4" << "";
        QTest::newRow("two points") << "1.2.3" << "";
        QTest::newRow("number and word") << "12 kg" << "";
        QTest::newRow("too long after reading") << "1.234.567.890.123.456.789" << "";
        // Two numbers are not one: refused, as 0.6.4 did.
        QTest::newRow("two numbers") << "10 20" << "";
        QTest::newRow("two digits") << "1 5" << "";
        QTest::newRow("decimal and number") << "1.5 2" << "";
        QTest::newRow("year and month") << "2026 11" << "";
        QTest::newRow("feet and inches") << "5'10" << "";
        QTest::newRow("two lines") << "10\n20" << "";
        QTest::newRow("two cells") << "12\t7,5" << "";
        QTest::newRow("Swiss groups") << "1'234.50" << "1,234.50";
    }

    void pasteReadsGermanAndGroupedNumbers() {
        QFETCH(QString, text);
        QFETCH(QString, display);
        CalcEngine calc;
        keys(calc, "7");
        QCOMPARE(calc.paste(text), !display.isEmpty());
        QCOMPARE(calc.display(), display.isEmpty() ? QString("7") : display);
    }

    // Windows's IsInputEmpty: true unless an entry waits to be cleared, which
    // turns Scientific's clear key into CE (as Programmer's).
    void inputEmptyFollowsTheEntry() {
        CalcEngine calc;
        calc.setScientific(true);
        QSignalSpy spy(&calc, &CalcEngine::inputEmptyChanged);
        QVERIFY(calc.inputEmpty());
        keys(calc, "5");
        QVERIFY(!calc.inputEmpty());
        QCOMPARE(spy.count(), 1);
        keys(calc, "+");
        QVERIFY(!calc.inputEmpty()); // 5 still on the display
        keys(calc, "37");
        QVERIFY(!calc.inputEmpty());
        keys(calc, "CE");
        QVERIFY(calc.inputEmpty());
        QCOMPARE(calc.expression(), QString("5 +"));
        keys(calc, "4 =");
        QCOMPARE(calc.display(), QString("9"));
        QVERIFY(!calc.inputEmpty());
        keys(calc, "C");
        QVERIFY(calc.inputEmpty());
        keys(calc, ".");
        QVERIFY(!calc.inputEmpty()); // "0." is an entry
        keys(calc, "C 0");
        QVERIFY(calc.inputEmpty());
    }

    void signalsOnlyOnChange() {
        CalcEngine calc;
        QSignalSpy display(&calc, &CalcEngine::displayChanged);
        QSignalSpy expression(&calc, &CalcEngine::expressionChanged);
        QSignalSpy error(&calc, &CalcEngine::errorChanged);
        QSignalSpy disabled(&calc, &CalcEngine::disabledCommandsChanged);
        calc.press("0"); // 0 stays 0
        QCOMPARE(display.count(), 0);
        calc.press("7");
        QCOMPARE(display.count(), 1);
        calc.press("unknown command");
        QCOMPARE(display.count(), 1);
        calc.press("/");
        QCOMPARE(display.count(), 1); // still shows 7
        QCOMPARE(expression.count(), 1);
        keys(calc, "0 =");
        QCOMPARE(error.count(), 1);
        QCOMPARE(disabled.count(), 1);
        calc.press("C");
        QCOMPARE(error.count(), 2);
        QCOMPARE(disabled.count(), 2);
    }

    void allCommandsAreKnown() {
        // Every listed command is accepted by press() without crashing, in
        // both modes, from a fresh and from a pending state.
        for (bool scientific : {false, true}) {
            for (const QString &command : CalcEngine::allCommands()) {
                CalcEngine calc;
                calc.setScientific(scientific);
                keys(calc, "( 2 + 3");
                calc.press(command);
                calc.press(command);
                calc.press("=");
                QVERIFY2(!calc.display().isEmpty(), qPrintable(command));
            }
        }
    }

    // Keyboard: Qt::Key, its text, modifiers -> the command it triggers,
    // checked through what the display shows afterwards.
    void keyboard_data() {
        QTest::addColumn<bool>("scientific");
        QTest::addColumn<QString>("before");
        QTest::addColumn<int>("key");
        QTest::addColumn<QString>("text");
        QTest::addColumn<int>("modifiers");
        QTest::addColumn<bool>("consumed");
        QTest::addColumn<QString>("after");
        QTest::addColumn<QString>("display");

        const int none = Qt::NoModifier;
        const int pad = Qt::KeypadModifier;
        const int shift = Qt::ShiftModifier;
        const int ctrl = Qt::ControlModifier;
        auto row = [](const char *name, bool sci, const QString &before, int key, const QString &text, int mods,
                      bool consumed, const QString &after, const QString &display) {
            QTest::newRow(name) << sci << before << key << text << mods << consumed << after << display;
        };

        row("digit", false, "", Qt::Key_7, "7", none, true, "", "7");
        row("numpad digit", false, "1", Qt::Key_4, "4", pad, true, "", "14");
        row("return equals", false, "2 + 3", Qt::Key_Return, "\r", none, true, "", "5");
        row("enter equals", false, "2 + 3", Qt::Key_Enter, "\r", pad, true, "", "5");
        row("equals sign", false, "2 + 3", Qt::Key_Equal, "=", none, true, "", "5");
        row("escape clears", false, "2 + 3", Qt::Key_Escape, "\x1b", none, true, "4 =", "4");
        row("delete is CE", false, "2 + 3", Qt::Key_Delete, "", none, true, "4 =", "6");
        row("backspace", false, "123", Qt::Key_Backspace, "\b", none, true, "", "12");
        row("star multiplies", false, "6", Qt::Key_Asterisk, "*", none, true, "7 =", "42");
        row("numpad star", false, "6", Qt::Key_Asterisk, "*", pad, true, "7 =", "42");
        row("slash divides", false, "8", Qt::Key_Slash, "/", none, true, "2 =", "4");
        row("plus", false, "8", Qt::Key_Plus, "+", pad, true, "2 =", "10");
        row("minus", false, "8", Qt::Key_Minus, "-", pad, true, "2 =", "6");
        row("period", false, "1", Qt::Key_Period, ".", none, true, "5", "1.5");
        row("comma is point", false, "1", Qt::Key_Comma, ",", none, true, "5", "1.5");
        row("numpad comma", false, "1", Qt::Key_Comma, ",", pad, true, "5", "1.5");
        row("percent", false, "200 + 10", Qt::Key_Percent, "%", shift, true, "", "20");
        row("q squares", false, "7", Qt::Key_Q, "q", none, true, "", "49");
        row("caps Q squares", false, "7", Qt::Key_Q, "Q", none, true, "", "49");
        row("r inverts", false, "4", Qt::Key_R, "r", none, true, "", "0.25");
        row("at is sqrt", false, "81", Qt::Key_At, "@", shift, true, "", "9");
        row("F9 negates", false, "5", Qt::Key_F9, "", none, true, "", "-5");
        row("letter in standard", false, "5", Qt::Key_S, "s", none, false, "", "5");
        row("bracket in standard", false, "5", Qt::Key_ParenLeft, "(", shift, false, "", "5");
        row("ctrl c left to window", false, "5", Qt::Key_C, "c", ctrl, false, "", "5");
        row("ctrl v left to window", false, "5", Qt::Key_V, "v", ctrl, false, "", "5");
        row("ctrl h left to window", false, "5", Qt::Key_H, "h", ctrl, false, "", "5");
        row("alt 2 left to window", false, "5", Qt::Key_2, "2", int(Qt::AltModifier), false, "", "5");
        row("text without key code", false, "8", 0, "*", none, true, "3 =", "24");

        row("sci percent is mod", true, "7", Qt::Key_Percent, "%", shift, true, "3 =", "1");
        row("sci open bracket", true, "2", Qt::Key_ParenLeft, "(", shift, true, "3 ) =", "6");
        row("sci caret power", true, "2", Qt::Key_AsciiCircum, "^", shift, true, "10 =", "1,024");
        row("sci y power", true, "2", Qt::Key_Y, "y", none, true, "10 =", "1,024");
        row("sci ctrl y root", true, "27", Qt::Key_Y, "\x19", ctrl, true, "3 =", "3");
        row("sci hash cube", true, "3", Qt::Key_NumberSign, "#", shift, true, "", "27");
        row("sci b cube root", true, "27", Qt::Key_B, "b", none, true, "", "3");
        row("sci bang factorial", true, "5", Qt::Key_Exclam, "!", shift, true, "", "120");
        row("sci s sin", true, "30", Qt::Key_S, "s", none, true, "", "0.5");
        row("sci shift s asin", true, "1", Qt::Key_S, "S", shift, true, "", "90");
        row("sci ctrl s sinh", true, "0", Qt::Key_S, "\x13", ctrl, true, "", "0");
        row("sci o cos", true, "60", Qt::Key_O, "o", none, true, "", "0.5");
        row("sci t tan", true, "45", Qt::Key_T, "t", none, true, "", "1");
        row("sci n ln", true, "1", Qt::Key_N, "n", none, true, "", "0");
        row("sci ctrl n e power", true, "0", Qt::Key_N, "\x0e", ctrl, true, "", "1");
        row("sci l log", true, "1000", Qt::Key_L, "l", none, true, "", "3");
        row("sci shift l log base", true, "8", Qt::Key_L, "L", shift, true, "2 =", "3");
        row("sci g two power", true, "10", Qt::Key_G, "g", none, true, "", "1,024");
        row("sci ctrl g ten power", true, "3", Qt::Key_G, "\x07", ctrl, true, "", "1,000");
        row("sci p pi", true, "", Qt::Key_P, "p", none, true, "", "3.1415926535897932384626433832795");
        row("sci shift e euler", true, "", Qt::Key_E, "E", shift, true, "", "2.7182818284590452353602874713527");
        row("sci plain e ignored", true, "5", Qt::Key_E, "e", none, false, "", "5");
        row("sci m dms", true, "1.5", Qt::Key_M, "m", none, true, "", "1.3");
        row("sci v F-E", true, "5", Qt::Key_V, "v", none, true, "", "5.e+0");
        row("sci x EE", true, "2", Qt::Key_X, "x", none, true, "3", "2.e+3");
        row("sci bar abs", true, "5 negate", Qt::Key_Bar, "|", shift, true, "", "5");
        row("sci bracket floor", true, "2.5", Qt::Key_BracketLeft, "[", none, true, "", "2");
        row("sci bracket ceil", true, "2.5", Qt::Key_BracketRight, "]", none, true, "", "3");
        row("sci F4 radians", true, "", Qt::Key_F4, "", none, true, "pi cos", "-1");
        row("sci F5 gradians", true, "", Qt::Key_F5, "", none, true, "200 cos", "-1");
        row("sci F3 degrees", true, "F4", Qt::Key_F3, "", none, true, "180 cos", "-1");
    }

    void keyboard() {
        QFETCH(bool, scientific);
        QFETCH(QString, before);
        QFETCH(int, key);
        QFETCH(QString, text);
        QFETCH(int, modifiers);
        QFETCH(bool, consumed);
        QFETCH(QString, after);
        QFETCH(QString, display);
        CalcEngine calc;
        calc.setScientific(scientific);
        // "F4" in "before" stands for a key press, so a test can start in RAD.
        for (const QString &token : before.split(' ', Qt::SkipEmptyParts)) {
            if (token == "F4")
                calc.handleKey(Qt::Key_F4, QString(), Qt::NoModifier);
            else
                keys(calc, token);
        }
        QCOMPARE(calc.handleKey(key, text, modifiers), consumed);
        keys(calc, after);
        QCOMPARE(calc.display(), display);
    }

    void keyboardMemoryAndHistory() {
        CalcEngine calc;
        keys(calc, "6");
        QVERIFY(calc.handleKey(Qt::Key_M, "\x0d", Qt::ControlModifier));
        QCOMPARE(calc.memory(), QVariantList({"6"}));
        QVERIFY(calc.handleKey(Qt::Key_P, "\x10", Qt::ControlModifier));
        QCOMPARE(calc.memory(), QVariantList({"12"}));
        QVERIFY(calc.handleKey(Qt::Key_Q, "\x11", Qt::ControlModifier));
        QCOMPARE(calc.memory(), QVariantList({"6"}));
        keys(calc, "C");
        QVERIFY(calc.handleKey(Qt::Key_R, "\x12", Qt::ControlModifier));
        QCOMPARE(calc.display(), QString("6"));
        QVERIFY(calc.handleKey(Qt::Key_L, "\x0c", Qt::ControlModifier));
        QVERIFY(calc.memory().isEmpty());

        keys(calc, "1 + 1 =");
        QCOMPARE(calc.history().size(), 1);
        QVERIFY(calc.handleKey(Qt::Key_D, "\x04", int(Qt::ControlModifier | Qt::ShiftModifier)));
        QVERIFY(calc.history().isEmpty());
    }

    void keyboardAltGrSymbols() {
        const int ctrlAlt = int(Qt::ControlModifier | Qt::AltModifier);
        CalcEngine calc;
        calc.setScientific(true);
        // German layout: AltGr+Q types '@' (square root).
        keys(calc, "81");
        QVERIFY(calc.handleKey(Qt::Key_At, "@", ctrlAlt));
        QCOMPARE(calc.display(), QString("9"));
        // AltGr+8 types '[' (floor), here reported as the group switch.
        keys(calc, "C 2.5");
        QVERIFY(calc.handleKey(Qt::Key_BracketLeft, "[", int(Qt::GroupSwitchModifier)));
        QCOMPARE(calc.display(), QString("2"));
        // AltGr letters and plain Alt keys are not the calculator's.
        QVERIFY(!calc.handleKey(Qt::Key_E, "€", ctrlAlt));
        QVERIFY(!calc.handleKey(Qt::Key_S, "s", int(Qt::AltModifier)));
        QCOMPARE(calc.display(), QString("2"));
    }

    void keyboardInErrorDigitStartsFresh() {
        CalcEngine calc;
        keys(calc, "1 / 0 =");
        QVERIFY(calc.handleKey(Qt::Key_Plus, "+", Qt::NoModifier));
        QVERIFY(calc.error());
        QVERIFY(calc.handleKey(Qt::Key_3, "3", Qt::KeypadModifier));
        QVERIFY(!calc.error());
        QCOMPARE(calc.display(), QString("3"));
    }

    // FEAT-007 (E13, G229): "a/b" shows the number as a fraction and back.
    // The note is read as a property, so these tests build before it exists.
    static QString note(const CalcEngine &calc) { return calc.property("note").toString(); }

    void fractionViewTogglesBack() {
        CalcEngine calc;
        calc.setScientific(true);
        keys(calc, "7 / 12 =");
        const QString decimal = calc.display();
        QVERIFY(decimal.startsWith("0.58333"));
        calc.press("frac");
        QCOMPARE(calc.display(), QString("7/12"));
        QCOMPARE(note(calc), QString());
        calc.press("frac");
        QCOMPARE(calc.display(), decimal);
    }

    void fractionOfAWholeNumberIsTheNumber() {
        CalcEngine calc;
        calc.setScientific(true);
        keys(calc, "2 / 3 * 3 =");
        calc.press("frac");
        QCOMPARE(calc.display(), QString("2"));
        QCOMPARE(note(calc), QString());
    }

    void noSimpleFractionLeavesTheNumber() {
        CalcEngine calc;
        calc.setScientific(true);
        calc.press("pi");
        const QString shown = calc.display();
        const QString expression = calc.expression();
        calc.press("frac");
        QCOMPARE(calc.display(), shown);
        QCOMPARE(calc.expression(), expression);
        QCOMPARE(note(calc), QString("No simple fraction"));
        // The note goes with the next key.
        calc.press("+");
        QCOMPARE(note(calc), QString());
    }

    void fractionOfANegativeNumber() {
        CalcEngine calc;
        calc.setScientific(true);
        keys(calc, "0 - 7 / 12 =");
        calc.press("frac");
        QCOMPARE(calc.display(), QString("-7/12"));
    }

    void fractionNeedsAllShownDigitsAndASmallDenominator() {
        CalcEngine calc;
        calc.setScientific(true);
        // A typed decimal with a large denominator: 1/1,000,000 still fits.
        keys(calc, "0.000001");
        calc.press("frac");
        QCOMPARE(calc.display(), QString("1/1,000,000"));
        keys(calc, "C 0.0000001");
        calc.press("frac");
        QCOMPARE(calc.display(), QString("0.0000001"));
        QCOMPARE(note(calc), QString("No simple fraction"));
        keys(calc, "C 2 sqrt");
        calc.press("frac");
        QCOMPARE(note(calc), QString("No simple fraction"));
        keys(calc, "C 1234.5");
        calc.press("frac");
        QCOMPARE(calc.display(), QString("2,469/2"));
    }

    void calculatingAfterAFractionUsesTheFullValue() {
        CalcEngine calc;
        calc.setScientific(true);
        keys(calc, "2 / 7 =");
        calc.press("frac");
        QCOMPARE(calc.display(), QString("2/7"));
        keys(calc, "+ 1 =");
        CalcEngine direct;
        direct.setScientific(true);
        keys(direct, "9 / 7 =");
        QCOMPARE(calc.display(), direct.display());
        // A digit after the fraction view starts a new number as usual.
        keys(calc, "C 1 / 3 =");
        calc.press("frac");
        QCOMPARE(calc.display(), QString("1/3"));
        keys(calc, "* 3 =");
        QCOMPARE(calc.display(), QString("1"));
        keys(calc, "1 / 4 =");
        calc.press("frac");
        calc.press("5");
        QCOMPARE(calc.display(), QString("5"));
    }

    void fractionViewEndsWithAModeSwitch() {
        CalcEngine calc;
        calc.setScientific(true);
        keys(calc, "1 / 4 =");
        calc.press("frac");
        QCOMPARE(calc.display(), QString("1/4"));
        calc.dropPending();
        QCOMPARE(calc.display(), QString("0.25"));
    }

    // FEAT-007 (E13, G230): the prime factors go into the expression line.
    void primeFactors_data() {
        QTest::addColumn<QString>("typed");
        QTest::addColumn<QString>("expression");
        QTest::newRow("360") << "360" << QString("360 = 2³ × 3² × 5");
        QTest::newRow("prime") << "97" << QString("97 is prime");
        QTest::newRow("two") << "2" << QString("2 is prime");
        QTest::newRow("10^18") << "1000000000000000000"
                               << QString("1,000,000,000,000,000,000 = 2¹⁸ × 5¹⁸");
        QTest::newRow("many") << "999999999999999999"
                              << QString("999,999,999,999,999,999 = 3⁴ × 7 × 11 × 13 × 19 × 37 × 52,579 × 333,667");
        QTest::newRow("semiprime") << "999999866000004473"
                                   << QString("999,999,866,000,004,473 = 999,999,929 × 999,999,937");
        QTest::newRow("big prime") << "999999999999999989" << QString("999,999,999,999,999,989 is prime");
    }

    void primeFactors() {
        QFETCH(QString, typed);
        QFETCH(QString, expression);
        CalcEngine calc;
        calc.setScientific(true);
        keys(calc, typed);
        const QString shown = calc.display();
        QElapsedTimer timer;
        timer.start();
        calc.press("primes");
        QVERIFY2(timer.elapsed() < 1000, qPrintable(QString::number(timer.elapsed())));
        QCOMPARE(calc.expression(), expression);
        QCOMPARE(calc.display(), shown);
        QCOMPARE(note(calc), QString());
    }

    void primeFactorsOfAResult() {
        CalcEngine calc;
        calc.setScientific(true);
        keys(calc, "12 * 30 =");
        calc.press("primes");
        QCOMPARE(calc.expression(), QString("360 = 2³ × 3² × 5"));
        QCOMPARE(calc.display(), QString("360"));
        // The next key takes the expression line back; the number is the same.
        calc.press("+");
        QCOMPARE(calc.expression(), QString("360 +"));
        keys(calc, "1 =");
        QCOMPARE(calc.display(), QString("361"));
        // A value with binary noise that shows as a whole number counts as one.
        keys(calc, "C 0.1 * 30 =");
        calc.press("primes");
        QCOMPARE(calc.expression(), QString("3 is prime"));
    }

    void primeFactorsNeedAWholeNumberInRange_data() {
        QTest::addColumn<QString>("sequence");
        QTest::newRow("1") << "1";
        QTest::newRow("0") << "0";
        QTest::newRow("-5") << "5 negate";
        QTest::newRow("2.5") << "2.5";
        QTest::newRow("10^19") << "10000000000000000000";
        QTest::newRow("10^18 + 1") << "1000000000000000001";
        QTest::newRow("pi") << "pi";
    }

    void primeFactorsNeedAWholeNumberInRange() {
        QFETCH(QString, sequence);
        CalcEngine calc;
        calc.setScientific(true);
        keys(calc, sequence);
        const QString shown = calc.display();
        const QString expression = calc.expression();
        calc.press("primes");
        QCOMPARE(note(calc), QString("Prime factors need a whole number from 2 to 10¹⁸"));
        QCOMPARE(calc.display(), shown);
        QCOMPARE(calc.expression(), expression);
        calc.press("C");
        QCOMPARE(note(calc), QString());
    }

    void fractionAndPrimesAreScientificOnlyCommands() {
        QVERIFY(CalcEngine::allCommands().contains("frac"));
        QVERIFY(CalcEngine::allCommands().contains("primes"));
        CalcEngine calc;
        keys(calc, "1 / 4 =");
        calc.press("frac");
        QCOMPARE(calc.display(), QString("0.25"));
        const QString standardExpression = calc.expression();
        calc.press("primes");
        QCOMPARE(calc.expression(), standardExpression);
        // In Scientific, F is the fraction view and Shift+F the prime factors.
        calc.setScientific(true);
        QVERIFY(calc.handleKey(Qt::Key_F, "f", Qt::NoModifier));
        QCOMPARE(calc.display(), QString("1/4"));
        keys(calc, "C 360");
        QVERIFY(calc.handleKey(Qt::Key_F, "F", Qt::ShiftModifier));
        QCOMPARE(calc.expression(), QString("360 = 2³ × 3² × 5"));
    }
};

CALC_TEST(CalcEngineTests)
#include "test_calcengine.moc"
