#include <QSignalSpy>
#include <QtTest>

#include "programmer.h"
#include "testregistry.h"

// Pins the Programmer mode to the Windows Calculator. Many expected values
// come straight from microsoft/calculator
// src/CalculatorUITests/ProgrammerModeFunctionalTests.cs (there the result
// text is read character by character, "F F F F  F F F 3" means "FFFF FFF3")
// and src/Calculator.Tests/StandardCalculatorViewModelTests.cs; the rest
// follow the engine source (scicomm.cpp, scioper.cpp, CalcInput.cpp).
class ProgrammerTests : public QObject {
    Q_OBJECT

private:
    // Runs a space-separated key sequence. A token of several decimal digits
    // types them one by one; 'ABC' types hex digits; mode:<name> sets the
    // shift mode; anything else is passed to press().
    static void run(ProgrammerEngine &e, const QString &sequence)
    {
        const QStringList tokens = sequence.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        for (const QString &token : tokens) {
            if (token.startsWith(QLatin1String("mode:"))) {
                e.setShiftMode(token.mid(5));
                continue;
            }
            if (token.size() >= 2 && token.startsWith(QLatin1Char('\'')) && token.endsWith(QLatin1Char('\''))) {
                for (const QChar c : token.mid(1, token.size() - 2))
                    e.press(c.isDigit() ? QString(c) : QStringLiteral("hex") + c.toUpper());
                continue;
            }
            bool allDigits = token.size() > 1;
            for (const QChar c : token)
                allDigits = allDigits && c.isDigit();
            if (allDigits) {
                for (const QChar c : token)
                    e.press(QString(c));
                continue;
            }
            e.press(token);
        }
    }

    static QString ones(int n, const QString &tail)
    {
        // n groups of "1111" followed by tail, separated by spaces.
        QStringList groups;
        for (int i = 0; i < n; ++i)
            groups << QStringLiteral("1111");
        groups << tail;
        return groups.join(QLatin1Char(' '));
    }

private slots:
    // ---- Key sequences: display and expression line ----

    void sequences_data()
    {
        QTest::addColumn<QString>("sequence");
        QTest::addColumn<QString>("display");
        QTest::addColumn<QString>("expression"); // "?" = not checked

        // Shifts (task list and Windows Arithmetic_Operator_*_LeftShift/RightShift).
        QTest::newRow("5 lsh 2") << "5 lsh 2 =" << "20" << "5 Lsh 2 =";
        QTest::newRow("win dec lsh") << "5 lsh 1 =" << "10" << "5 Lsh 1 =";
        QTest::newRow("win dec rsh negative") << "25 negate rsh 1 =" << "-13" << "-25 Rsh 1 =";
        QTest::newRow("arith rsh -16") << "16 negate rsh 1 =" << "-8" << "?";
        QTest::newRow("logical rsh -16") << "mode:logical 16 negate rsh 1 =" << "9,223,372,036,854,775,800" << "-16 Rsh 1 =";
        QTest::newRow("logical lsh") << "mode:logical 7 lsh 1 =" << "14" << "?";
        QTest::newRow("win oct lsh") << "OCT 7 lsh 1 =" << "16" << "?";
        QTest::newRow("win oct rsh negative") << "OCT 25 negate rsh 1 =" << "1 777 777 777 777 777 777 765" << "?";
        QTest::newRow("win oct logical rsh") << "mode:logical OCT 16 negate rsh 1 =" << "777 777 777 777 777 777 771" << "?";
        QTest::newRow("win bin lsh") << "BIN 1010 lsh 1 =" << "0001 0100" << "?";
        QTest::newRow("win bin rsh") << "BIN 1010 rsh 1 =" << "0101" << "?";
        QTest::newRow("win bin logical rsh") << "mode:logical BIN 1010 negate rsh 1 ="
                                             << "0111 " + ones(14, QStringLiteral("1011")) << "?";
        QTest::newRow("win hex lsh") << "HEX 'A' lsh 'B' =" << "5000" << "A Lsh B =";
        QTest::newRow("win hex rsh") << "HEX 'F' rsh 2 =" << "3" << "?";
        QTest::newRow("win hex logical rsh") << "mode:logical HEX 'F' negate rsh 1 =" << "7FFF FFFF FFFF FFF8" << "?";
        QTest::newRow("shift by word size") << "1 lsh 64 =" << "Result not defined" << "?";
        QTest::newRow("rsh by word size") << "1 rsh 64 =" << "Result not defined" << "?";
        QTest::newRow("byte shift by 8") << "BYTE 1 lsh 8 =" << "Result not defined" << "?";
        QTest::newRow("byte shift by 7") << "BYTE 1 lsh 7 =" << "-128" << "?";
        QTest::newRow("byte arith rsh") << "BYTE HEX 'F0' rsh 2 =" << "FC" << "?";
        QTest::newRow("byte logical rsh") << "mode:logical BYTE HEX 'F0' rsh 2 =" << "3C" << "?";

        // Rotations (unary in Windows: they act at once, no second operand).
        QTest::newRow("rol byte 81") << "HEX BYTE '81' rol" << "3" << "RoL(81)";
        QTest::newRow("rol mode key") << "mode:rotate HEX BYTE '81' lsh" << "3" << "RoL(81)";
        QTest::newRow("ror byte 81") << "HEX BYTE '81' ror" << "C0" << "RoR(81)";
        QTest::newRow("win dec rol") << "7 rol =" << "14" << "RoL(7) =";
        QTest::newRow("win dec ror") << "16 negate ror =" << "9,223,372,036,854,775,800" << "?";
        QTest::newRow("win oct rol") << "OCT 25 rol =" << "52" << "?";
        QTest::newRow("win oct ror") << "OCT 25 ror =" << "1 000 000 000 000 000 000 012" << "?";
        QTest::newRow("win bin rol") << "BIN 1011 rol =" << "0001 0110" << "?";
        QTest::newRow("win bin ror") << "BIN 1011 ror ="
                                     << "1000 0000 0000 0000 0000 0000 0000 0000 0000 0000 0000 0000 0000 0000 0000 0101"
                                     << "?";
        QTest::newRow("win hex rol") << "HEX 'A' rol =" << "14" << "?";
        QTest::newRow("win hex ror") << "HEX 'F' ror =" << "8000 0000 0000 0007" << "?";
        QTest::newRow("win carry dec rol") << "7 negate rolc =" << "-14" << "?";
        QTest::newRow("win carry dec ror") << "17 rorc =" << "8" << "?";
        QTest::newRow("win carry oct rol") << "OCT 111 rolc =" << "222" << "?";
        QTest::newRow("win carry oct ror") << "OCT 111 rorc =" << "44" << "?";
        QTest::newRow("win carry bin rol") << "BIN 1010 rolc =" << "0001 0100" << "?";
        QTest::newRow("win carry bin ror") << "BIN 1011 rorc =" << "0101" << "?";
        QTest::newRow("win carry hex rol") << "HEX 1010 rolc =" << "2020" << "?";
        QTest::newRow("win carry hex ror") << "HEX 1010 rorc =" << "808" << "?";
        QTest::newRow("carry comes back") << "1 rorc rolc" << "1" << "?";
        QTest::newRow("carry mode keys") << "mode:rotatecarry 1 rsh lsh" << "1" << "RoL(RoR(1))";
        QTest::newRow("C clears carry") << "1 rorc C 0 rolc" << "0" << "?";

        // Bitwise operators (Windows Arithmetic_Operator_*_And/Nand/Or/Nor/Not/Xor).
        QTest::newRow("win dec and") << "25 and 7 =" << "1" << "25 AND 7 =";
        QTest::newRow("win dec nand") << "25 nand 7 =" << "-2" << "25 NAND 7 =";
        QTest::newRow("win dec or") << "25 or 7 =" << "31" << "25 OR 7 =";
        QTest::newRow("win dec nor") << "25 nor 7 =" << "-32" << "25 NOR 7 =";
        QTest::newRow("win dec not") << "25 not =" << "-26" << "NOT(25) =";
        QTest::newRow("win dec xor") << "25 xor 7 =" << "30" << "25 XOR 7 =";
        QTest::newRow("win oct and") << "OCT 16 and 7 =" << "6" << "?";
        QTest::newRow("win oct nand") << "OCT 16 nand 7 =" << "1 777 777 777 777 777 777 771" << "?";
        QTest::newRow("win oct or") << "OCT 16 or 7 =" << "17" << "?";
        QTest::newRow("win oct nor") << "OCT 16 nor 7 =" << "1 777 777 777 777 777 777 760" << "?";
        QTest::newRow("win oct not") << "OCT 16 not =" << "1 777 777 777 777 777 777 761" << "?";
        QTest::newRow("win oct xor") << "OCT 16 xor 7 =" << "11" << "?";
        QTest::newRow("win bin and") << "BIN 1010 and 1000 =" << "1000" << "?";
        QTest::newRow("win bin nand") << "BIN 1010 nand 1000 =" << ones(15, QStringLiteral("0111")) << "?";
        QTest::newRow("win bin or") << "BIN 1010 or 1100 =" << "1110" << "?";
        QTest::newRow("win bin nor") << "BIN 1010 nor 1100 =" << ones(15, QStringLiteral("0001")) << "?";
        QTest::newRow("win bin not") << "BIN 1010 not =" << ones(15, QStringLiteral("0101")) << "?";
        QTest::newRow("win bin xor") << "BIN 1010 xor 1100 =" << "0110" << "?";
        QTest::newRow("win hex and") << "HEX 'ABC' and 'F' =" << "C" << "ABC AND F =";
        QTest::newRow("win hex nand") << "HEX 'ABC' nand 'F' =" << "FFFF FFFF FFFF FFF3" << "?";
        QTest::newRow("win hex or") << "HEX 'ABC' or 'F' =" << "ABF" << "?";
        QTest::newRow("win hex nor") << "HEX 'ABC' nor 'F' =" << "FFFF FFFF FFFF F540" << "?";
        QTest::newRow("win hex not") << "HEX 'ABC' not =" << "FFFF FFFF FFFF F543" << "?";
        QTest::newRow("win hex xor") << "HEX 'ABC' xor 'F' =" << "AB3" << "?";
        QTest::newRow("not shows at once") << "5 not" << "-6" << "NOT(5)";
        QTest::newRow("not nested") << "5 not not" << "5" << "NOT(NOT(5))";
        QTest::newRow("not of parenthesis") << "( 5 + 3 ) not" << "-9" << "NOT(5 + 3)";
        QTest::newRow("not of right operand") << "5 + 3 not" << "-4" << "5 + NOT(3)";
        QTest::newRow("not of right operand then equals") << "5 + 3 not =" << "1" << "5 + NOT(3) =";
        QTest::newRow("not after operator uses left") << "5 + not =" << "-1" << "5 + NOT(5) =";
        QTest::newRow("byte not") << "BYTE 5 not" << "-6" << "?";
        QTest::newRow("byte hex not") << "BYTE HEX 5 not" << "FA" << "?";

        // Integer division and remainder (scioper.cpp: truncate toward zero,
        // remainder takes the dividend's sign; Mod is shown as "%").
        QTest::newRow("7 / 2") << "7 / 2 =" << "3" << "7 ÷ 2 =";
        QTest::newRow("-7 / 2") << "7 negate / 2 =" << "-3" << "-7 ÷ 2 =";
        QTest::newRow("7 / -2") << "7 / 2 negate =" << "-3" << "?";
        QTest::newRow("-7 / -2") << "7 negate / 2 negate =" << "3" << "?";
        QTest::newRow("7 mod 3") << "7 mod 3 =" << "1" << "7 % 3 =";
        QTest::newRow("-7 mod 3") << "7 negate mod 3 =" << "-1" << "?";
        QTest::newRow("7 mod -3") << "7 mod 3 negate =" << "1" << "?";
        QTest::newRow("divide by zero") << "7 / 0 =" << "Cannot divide by zero" << "7 ÷";
        QTest::newRow("zero by zero") << "0 / 0 =" << "Result is undefined" << "?";
        QTest::newRow("mod by zero") << "5 mod 0 =" << "Result is undefined" << "?";
        QTest::newRow("byte -128 / -1") << "BYTE 12 negate 8 / 1 negate =" << "-128" << "?";
        QTest::newRow("qword min / -1") << "922337203685477580 negate 8 / 1 negate =" << "-9,223,372,036,854,775,808" << "?";
        QTest::newRow("5 / 2 * 2") << "5 / 2 * 2 =" << "4" << "5 ÷ 2 × 2 =";
        QTest::newRow("minus") << "3 - 5 =" << "-2" << "3 − 5 =";
        QTest::newRow("overflow wraps") << "9223372036854775807 + 1 =" << "-9,223,372,036,854,775,808" << "?";
        QTest::newRow("byte overflow wraps") << "BYTE 127 + 1 =" << "-128" << "?";
        QTest::newRow("multiply wraps") << "HEX 'FFFFFFFF' * 'FFFFFFFF' =" << "FFFF FFFE 0000 0001" << "?";

        // Precedence (NPrecedenceOfOp): OR XOR < AND NAND NOR < + - < × ÷ % Lsh Rsh.
        QTest::newRow("2+3*4") << "2 + 3 * 4 =" << "14" << "2 + 3 × 4 =";
        QTest::newRow("2*3+4") << "2 * 3 + 4 =" << "10" << "2 × 3 + 4 =";
        QTest::newRow("or below and") << "1 or 2 and 3 =" << "3" << "1 OR 2 AND 3 =";
        QTest::newRow("and below plus") << "6 and 3 + 1 =" << "4" << "?";
        QTest::newRow("shift above plus") << "1 + 1 lsh 2 =" << "5" << "?";
        QTest::newRow("or below plus") << "1 or 2 + 3 =" << "5" << "1 OR 2 + 3 =";
        QTest::newRow("running result") << "2 * 3 +" << "6" << "2 × 3 +";
        QTest::newRow("parked operand") << "2 + 3 *" << "3" << "2 + 3 ×";
        QTest::newRow("precedence inversion") << "1 + 2 or * 4 =" << "12" << "(1 + 2) × 4 =";
        QTest::newRow("operator replaced") << "5 + * 3 =" << "15" << "5 × 3 =";

        // Parentheses.
        QTest::newRow("parentheses") << "( 2 + 3 ) * 4 =" << "20" << "(2 + 3) × 4 =";
        QTest::newRow("nested parentheses") << "( ( 1 + 2 ) * ( 3 + 4 ) ) lsh 1 =" << "42" << "?";
        QTest::newRow("equals closes parens") << "2 * ( 3 + 4 =" << "14" << "?";
        QTest::newRow("implicit multiply after )") << "( 2 + 3 ) 4 =" << "20" << "(2 + 3) × 4 =";
        QTest::newRow("implicit multiply before (") << "5 ( 2 ) =" << "10" << "?";
        QTest::newRow("open paren after operator") << "1 + ( =" << "1" << "?";
        QTest::newRow("close without open ignored") << "5 ) + 1 =" << "6" << "?";

        // Equals.
        QTest::newRow("repeat equals") << "5 lsh 2 = =" << "80" << "20 Lsh 2 =";
        QTest::newRow("operand repeated") << "2 + =" << "4" << "2 + 2 =";
        QTest::newRow("new op after equals") << "5 + 3 = +" << "8" << "8 +";
        QTest::newRow("digit after equals clears line") << "5 + 3 = 2" << "2" << "";

        // Typing, backspace, clear entry.
        QTest::newRow("leading zeros") << "0 0 5" << "5" << "";
        QTest::newRow("grouping dec") << "1234567" << "1,234,567" << "";
        QTest::newRow("backspace") << "123 back" << "12" << "";
        QTest::newRow("backspace on result") << "5 + 3 = back" << "8" << "";
        QTest::newRow("backspace negative") << "1 negate back" << "0" << "";
        QTest::newRow("clear entry") << "5 + 3 CE 4 =" << "9" << "5 + 4 =";
        QTest::newRow("clear entry keeps line") << "5 + 3 CE" << "0" << "5 +";
        QTest::newRow("clear") << "5 + 3 C" << "0" << "";
        QTest::newRow("negate typing dec") << "5 negate" << "-5" << "";
        QTest::newRow("negate zero") << "negate" << "0" << "";
        QTest::newRow("negate result") << "5 + 3 = negate" << "-8" << "negate(8)";
        // After an operator, ± works on the left operand like the other unary keys.
        QTest::newRow("negate after operator") << "5 + negate" << "-5" << "5 + negate(5)";
        // While typing in decimal, ± only flips the sign of the typed number.
        QTest::newRow("negate typed right operand") << "5 + 3 negate" << "-3" << "5 +";
        QTest::newRow("negate typed right operand equals") << "5 + 3 negate =" << "2" << "5 + -3 =";
        QTest::newRow("negate hex is unary") << "HEX 5 negate" << "FFFF FFFF FFFF FFFB" << "negate(5)";
        QTest::newRow("radix switch ends entry") << "12 HEX 3" << "3" << "";
        QTest::newRow("expression follows radix") << "10 + HEX" << "A" << "A +";
        QTest::newRow("bin display padded") << "BIN 101" << "0101" << "";
        QTest::newRow("hex typing") << "HEX 'ABC'" << "ABC" << "";
        QTest::newRow("hex grouping") << "HEX '123456789'" << "1 2345 6789" << "";
        QTest::newRow("oct grouping") << "OCT 1234567" << "1 234 567" << "";
    }

    void sequences()
    {
        QFETCH(QString, sequence);
        QFETCH(QString, display);
        QFETCH(QString, expression);
        ProgrammerEngine e;
        run(e, sequence);
        QCOMPARE(e.display(), display);
        if (expression != QLatin1String("?"))
            QCOMPARE(e.expression(), expression);
    }

    // ---- Fresh engine ----

    void initialState()
    {
        // Windows opens Programmer mode in DEC and QWORD showing 0 with an
        // empty expression line; letters are greyed out, and so are MC and MR
        // while nothing is stored.
        ProgrammerEngine e;
        QCOMPARE(e.display(), QString("0"));
        QCOMPARE(e.expression(), QString());
        QVERIFY(!e.error());
        QCOMPARE(e.radix(), 10);
        QCOMPARE(e.wordSize(), 64);
        QCOMPARE(e.wordSizeName(), QString("QWORD"));
        QCOMPARE(e.shiftMode(), QString("arithmetic"));
        QCOMPARE(e.hex(), QString("0"));
        QCOMPARE(e.dec(), QString("0"));
        QCOMPARE(e.oct(), QString("0"));
        QCOMPARE(e.bin(), QString("0"));
        QCOMPARE(e.bits().size(), 64);
        for (const QVariant &bit : e.bits())
            QCOMPARE(bit.toBool(), false);
        QCOMPARE(e.openParens(), 0);
        QVERIFY(e.memory().isEmpty());
        const QStringList disabled = e.disabledCommands();
        for (const char *c : {"hexA", "hexB", "hexC", "hexD", "hexE", "hexF", "MC", "MR"})
            QVERIFY2(disabled.contains(QLatin1String(c)), c);
        for (const char *c : {"0", "9", "+", "and", "lsh", "not", "negate", "(", "MS", "M+", "M-", "QWORD"})
            QVERIFY2(!disabled.contains(QLatin1String(c)), c);
    }

    // ---- Radix conversions and the four value lines ----

    void radixConversions()
    {
        ProgrammerEngine e;
        run(e, "255");
        QCOMPARE(e.display(), QString("255"));
        QCOMPARE(e.hex(), QString("FF"));
        QCOMPARE(e.dec(), QString("255"));
        QCOMPARE(e.oct(), QString("377"));
        QCOMPARE(e.bin(), QString("1111 1111"));
        e.setRadix(16);
        QCOMPARE(e.radix(), 16);
        QCOMPARE(e.display(), QString("FF"));
        e.setRadix(8);
        QCOMPARE(e.display(), QString("377"));
        e.setRadix(2);
        QCOMPARE(e.display(), QString("1111 1111"));
        e.setRadix(10);
        QCOMPARE(e.display(), QString("255"));
    }

    void windowsRadixGrouping()
    {
        // StandardCalculatorViewModelTests.ProgrammerModeRadixGrouping.
        ProgrammerEngine e;
        run(e, "123456789");
        QCOMPARE(e.display(), QString("123,456,789"));
        QCOMPARE(e.hex(), QString("75B CD15"));
        QCOMPARE(e.dec(), QString("123,456,789"));
        QCOMPARE(e.oct(), QString("726 746 425"));
        QCOMPARE(e.bin(), QString("0111 0101 1011 1100 1101 0001 0101"));
        const QVariantList bits = e.bits();
        QCOMPARE(bits.size(), 64);
        const QList<int> set = {0, 2, 4, 8, 10, 11, 14, 15, 16, 17, 19, 20, 22, 24, 25, 26};
        for (int i = 0; i < 64; ++i)
            QCOMPARE(bits.at(i).toBool(), set.contains(i));
    }

    void windowsNotPanel()
    {
        // StandardCalculatorViewModelTests.ProgrammerModeNot.
        ProgrammerEngine e;
        run(e, "1 not");
        QCOMPARE(e.display(), QString("-2"));
        QCOMPARE(e.hex(), QString("FFFF FFFF FFFF FFFE"));
        QCOMPARE(e.dec(), QString("-2"));
        QCOMPARE(e.oct(), QString("1 777 777 777 777 777 777 776"));
        QCOMPARE(e.bin(), ones(15, QStringLiteral("1110")));
        const QVariantList bits = e.bits();
        for (int i = 0; i < 64; ++i)
            QCOMPARE(bits.at(i).toBool(), i != 0);
    }

    void panelsFollowTyping()
    {
        ProgrammerEngine e;
        run(e, "5 negate");
        QCOMPARE(e.display(), QString("-5"));
        QCOMPARE(e.hex(), QString("FFFF FFFF FFFF FFFB"));
        QCOMPARE(e.dec(), QString("-5"));
        run(e, "C");
        QCOMPARE(e.hex(), QString("0"));
        QCOMPARE(e.bin(), QString("0"));
    }

    // ---- Word size ----

    void wordSizeTruncation()
    {
        ProgrammerEngine e;
        run(e, "0 - 1 =");
        QCOMPARE(e.display(), QString("-1"));
        QCOMPARE(e.hex(), QString("FFFF FFFF FFFF FFFF"));
        e.setWordSize(8);
        QCOMPARE(e.wordSize(), 8);
        QCOMPARE(e.wordSizeName(), QString("BYTE"));
        QCOMPARE(e.hex(), QString("FF"));
        QCOMPARE(e.dec(), QString("-1"));
        QCOMPARE(e.display(), QString("-1"));
        QCOMPARE(e.bits().size(), 8);
        // Typed -1 (still being typed) behaves the same.
        ProgrammerEngine typed;
        run(typed, "1 negate BYTE");
        QCOMPARE(typed.hex(), QString("FF"));
        QCOMPARE(typed.dec(), QString("-1"));
    }

    void wordSize300InByte()
    {
        ProgrammerEngine e;
        run(e, "300 BYTE");
        QCOMPARE(e.display(), QString("44"));
        QCOMPARE(e.hex(), QString("2C"));
        // Typed in BYTE, 300 does not even fit: the third digit is refused.
        ProgrammerEngine b;
        run(b, "BYTE 300");
        QCOMPARE(b.display(), QString("30"));
    }

    void wordSizeSignExtends()
    {
        ProgrammerEngine e;
        run(e, "BYTE HEX '80'");
        QCOMPARE(e.dec(), QString("-128"));
        run(e, "WORD");
        QCOMPARE(e.display(), QString("FF80"));
        run(e, "QWORD");
        QCOMPARE(e.display(), QString("FFFF FFFF FFFF FF80"));
        QCOMPARE(e.dec(), QString("-128"));
        // A positive value keeps its bits.
        ProgrammerEngine p;
        run(p, "HEX '7F' BYTE QWORD");
        QCOMPARE(p.display(), QString("7F"));
    }

    void cycleWordSize()
    {
        ProgrammerEngine e;
        QSignalSpy spy(&e, &ProgrammerEngine::wordSizeChanged);
        QCOMPARE(e.wordSizeName(), QString("QWORD"));
        e.cycleWordSize();
        QCOMPARE(e.wordSize(), 32);
        QCOMPARE(e.wordSizeName(), QString("DWORD"));
        e.cycleWordSize();
        QCOMPARE(e.wordSizeName(), QString("WORD"));
        e.cycleWordSize();
        QCOMPARE(e.wordSizeName(), QString("BYTE"));
        e.cycleWordSize();
        QCOMPARE(e.wordSizeName(), QString("QWORD"));
        QCOMPARE(spy.count(), 4);
        e.setWordSize(64); // unchanged: no signal
        e.setWordSize(12); // invalid: ignored
        QCOMPARE(spy.count(), 4);
    }

    // ---- Typed input limits (CalcInput::TryAddDigit) ----

    void inputLimits_data()
    {
        QTest::addColumn<QString>("sequence");
        QTest::addColumn<QString>("display");
        QTest::newRow("dec qword max") << "9223372036854775807" << "9,223,372,036,854,775,807";
        QTest::newRow("dec qword over") << "9223372036854775808" << "922,337,203,685,477,580";
        QTest::newRow("dec qword min") << "922337203685477580 negate 8" << "-9,223,372,036,854,775,808";
        QTest::newRow("dec qword 20 digits") << "11111111111111111111" << "1,111,111,111,111,111,111";
        QTest::newRow("dec byte 127") << "BYTE 127" << "127";
        QTest::newRow("dec byte 128") << "BYTE 128" << "12";
        QTest::newRow("dec byte -128") << "BYTE 12 negate 8" << "-128";
        QTest::newRow("dec byte -129") << "BYTE 12 negate 9" << "-12";
        QTest::newRow("dec byte 99x") << "BYTE 999" << "99";
        QTest::newRow("dec byte -128 no toggle") << "BYTE 12 negate 8 negate" << "-128";
        QTest::newRow("dec word 32767") << "WORD 32767" << "32,767";
        QTest::newRow("dec word 32768") << "WORD 32768" << "3,276";
        QTest::newRow("dec dword max") << "DWORD 2147483647" << "2,147,483,647";
        QTest::newRow("hex qword 16 digits") << "HEX 'FFFFFFFFFFFFFFFF'" << "FFFF FFFF FFFF FFFF";
        QTest::newRow("hex qword 17 digits") << "HEX 'FFFFFFFFFFFFFFFF1'" << "FFFF FFFF FFFF FFFF";
        QTest::newRow("hex byte 2 digits") << "HEX BYTE 'FFF'" << "FF";
        QTest::newRow("hex dword") << "HEX DWORD '123456789'" << "1234 5678";
        QTest::newRow("oct qword 22 digits") << "OCT 1777777777777777777777" << "1 777 777 777 777 777 777 777";
        QTest::newRow("oct qword 22 needs 1") << "OCT 2777777777777777777777" << "277 777 777 777 777 777 777";
        QTest::newRow("oct byte 377") << "OCT BYTE 3777" << "377";
        QTest::newRow("oct byte 477") << "OCT BYTE 477" << "47";
        QTest::newRow("oct word 177777") << "OCT WORD 1777777" << "177 777";
        QTest::newRow("oct dword") << "OCT DWORD 377777777777" << "37 777 777 777";
        QTest::newRow("bin byte 8 digits") << "BIN BYTE 111111111" << "1111 1111";
    }

    void inputLimits()
    {
        QFETCH(QString, sequence);
        QFETCH(QString, display);
        ProgrammerEngine e;
        run(e, sequence);
        QCOMPARE(e.display(), display);
    }

    void binary64Digits()
    {
        ProgrammerEngine e;
        e.setRadix(2);
        for (int i = 0; i < 65; ++i)
            e.press(QStringLiteral("1"));
        QCOMPARE(e.display(), ones(15, QStringLiteral("1111")));
        QCOMPARE(e.dec(), QString("-1"));
    }

    void minimumDecimalHexPanel()
    {
        ProgrammerEngine e;
        run(e, "922337203685477580 negate 8");
        QCOMPARE(e.hex(), QString("8000 0000 0000 0000"));
    }

    // ---- Bits ----

    void toggleBit()
    {
        // Windows SmokeTest_BitFlipKeypad: bit 63 alone is the smallest QWORD.
        ProgrammerEngine e;
        e.toggleBit(63);
        QCOMPARE(e.display(), QString("-9,223,372,036,854,775,808"));
        QCOMPARE(e.bits().at(63).toBool(), true);
        e.toggleBit(63);
        QCOMPARE(e.display(), QString("0"));
        e.toggleBit(1);
        QCOMPARE(e.display(), QString("2"));
        QCOMPARE(e.bits().at(1).toBool(), true);
        QCOMPARE(e.bits().at(0).toBool(), false);
        e.toggleBit(0);
        QCOMPARE(e.display(), QString("3"));
    }

    void toggleBitDetails()
    {
        ProgrammerEngine e;
        run(e, "BYTE");
        e.toggleBit(8); // above the word size: ignored
        QCOMPARE(e.display(), QString("0"));
        e.toggleBit(7);
        QCOMPARE(e.display(), QString("-128"));
        // Toggling ends typing; the next digit starts a new number.
        ProgrammerEngine t;
        run(t, "4");
        t.toggleBit(0);
        QCOMPARE(t.display(), QString("5"));
        run(t, "7");
        QCOMPARE(t.display(), QString("7"));
        // After an operator the toggle works on the left operand's value.
        ProgrammerEngine o;
        run(o, "5 +");
        o.toggleBit(0);
        QCOMPARE(o.display(), QString("4"));
        run(o, "=");
        QCOMPARE(o.display(), QString("9"));
    }

    // ---- Disabled keys ----

    void disabledDigits()
    {
        ProgrammerEngine e;
        const QStringList hexDigits = {"hexA", "hexB", "hexC", "hexD", "hexE", "hexF"};
        for (const QString &d : hexDigits)
            QVERIFY2(e.disabledCommands().contains(d), qPrintable(d));
        QVERIFY(!e.disabledCommands().contains("9"));
        e.setRadix(8);
        QVERIFY(e.disabledCommands().contains("8"));
        QVERIFY(e.disabledCommands().contains("9"));
        QVERIFY(!e.disabledCommands().contains("7"));
        e.setRadix(2);
        for (int d = 2; d <= 9; ++d)
            QVERIFY(e.disabledCommands().contains(QString::number(d)));
        QVERIFY(!e.disabledCommands().contains("1"));
        e.setRadix(16);
        for (const QString &d : hexDigits)
            QVERIFY(!e.disabledCommands().contains(d));
        // Disabled digits do nothing.
        e.setRadix(2);
        run(e, "1 2 1");
        QCOMPARE(e.display(), QString("0011"));
        // Switching to decimal keeps the value; letters are refused there.
        e.setRadix(10);
        QCOMPARE(e.display(), QString("3"));
        e.press("hexA");
        e.press("A");
        QCOMPARE(e.display(), QString("3"));
    }

    void hexDigitAliases()
    {
        ProgrammerEngine e;
        e.setRadix(16);
        run(e, "A b hexC d E f");
        QCOMPARE(e.display(), QString("AB CDEF"));
        // "C" is Clear, never the digit.
        e.press("C");
        QCOMPARE(e.display(), QString("0"));
    }

    // ---- Errors ----

    void errorState()
    {
        ProgrammerEngine e;
        run(e, "7 / 0 =");
        QVERIFY(e.error());
        QCOMPARE(e.display(), QString("Cannot divide by zero"));
        QCOMPARE(e.hex(), QString());
        QCOMPARE(e.bin(), QString());
        const QStringList disabled = e.disabledCommands();
        for (const char *c : {"+", "-", "*", "/", "mod", "and", "or", "xor", "not", "nand", "nor", "lsh", "rsh",
                                 "negate", "(", ")", "MS", "M+", "M-", "MR", "MC", "QWORD", "BYTE"})
            QVERIFY2(disabled.contains(QLatin1String(c)), c);
        for (const char *c : {"5", "=", "C", "CE", "back"})
            QVERIFY2(!disabled.contains(QLatin1String(c)), c);
        // Disabled keys do nothing.
        run(e, "+ not");
        QVERIFY(e.error());
        e.setWordSize(8);
        QCOMPARE(e.wordSize(), 64);
        e.memoryAction("MS");
        QVERIFY(e.memory().isEmpty());
        // A digit starts afresh.
        run(e, "5");
        QVERIFY(!e.error());
        QCOMPARE(e.display(), QString("5"));
        QCOMPARE(e.expression(), QString());
        run(e, "+ 1 =");
        QCOMPARE(e.display(), QString("6"));
    }

    void errorRecovery_data()
    {
        QTest::addColumn<QString>("after");
        QTest::addColumn<QString>("display");
        QTest::newRow("equals clears") << "=" << "0";
        QTest::newRow("CE clears") << "CE" << "0";
        QTest::newRow("C clears") << "C" << "0";
        QTest::newRow("back clears") << "back" << "0";
        QTest::newRow("digit starts") << "7" << "7";
        QTest::newRow("radix clears") << "HEX" << "0";
    }

    void errorRecovery()
    {
        QFETCH(QString, after);
        QFETCH(QString, display);
        ProgrammerEngine e;
        run(e, "1 lsh 64 =");
        QVERIFY(e.error());
        QCOMPARE(e.display(), QString("Result not defined"));
        run(e, after);
        QVERIFY(!e.error());
        QCOMPARE(e.display(), display);
    }

    void errorRecoveryByBit()
    {
        ProgrammerEngine e;
        run(e, "5 mod 0 =");
        QVERIFY(e.error());
        e.toggleBit(0);
        QVERIFY(!e.error());
        QCOMPARE(e.display(), QString("1"));
    }

    void errorRadixSwitch()
    {
        ProgrammerEngine e;
        run(e, "7 / 0 =");
        e.setRadix(16);
        QVERIFY(!e.error());
        QCOMPARE(e.radix(), 16);
        QCOMPARE(e.display(), QString("0"));
    }

    // ---- Parentheses count and "C"/"CE" state ----

    void openParens()
    {
        ProgrammerEngine e;
        QSignalSpy spy(&e, &ProgrammerEngine::openParensChanged);
        run(e, "( (");
        QCOMPARE(e.openParens(), 2);
        run(e, "1 )");
        QCOMPARE(e.openParens(), 1);
        run(e, "=");
        QCOMPARE(e.openParens(), 0);
        QCOMPARE(spy.count(), 4);
        run(e, "( C");
        QCOMPARE(e.openParens(), 0);
    }

    void inputEmpty()
    {
        ProgrammerEngine e;
        QVERIFY(e.inputEmpty());
        run(e, "5");
        QVERIFY(!e.inputEmpty());
        run(e, "C");
        QVERIFY(e.inputEmpty());
    }

    // ---- Memory ----

    void memory()
    {
        ProgrammerEngine e;
        QVERIFY(e.disabledCommands().contains("MC"));
        QVERIFY(e.disabledCommands().contains("MR"));
        run(e, "5 MS");
        QCOMPARE(e.memory(), QVariantList({"5"}));
        QVERIFY(!e.disabledCommands().contains("MR"));
        run(e, "3"); // MS ended the entry: 3 is a new number
        QCOMPARE(e.display(), QString("3"));
        run(e, "M+");
        QCOMPARE(e.memory(), QVariantList({"8"}));
        run(e, "M-");
        QCOMPARE(e.memory(), QVariantList({"5"}));
        run(e, "MS");
        QCOMPARE(e.memory(), QVariantList({"3", "5"}));
        e.memoryAction("MR", 1);
        QCOMPARE(e.display(), QString("5"));
        e.memoryAction("M+", 1);
        QCOMPARE(e.memory(), QVariantList({"3", "10"}));
        e.memoryAction("MC", 0);
        QCOMPARE(e.memory(), QVariantList({"10"}));
        e.setRadix(16);
        QCOMPARE(e.memory(), QVariantList({"A"}));
        run(e, "MC");
        QVERIFY(e.memory().isEmpty());
    }

    void memoryDetails()
    {
        ProgrammerEngine e;
        run(e, "4 M-"); // empty memory: Windows stores -x
        QCOMPARE(e.memory(), QVariantList({"-4"}));
        run(e, "C MC 7 M+"); // empty memory: M+ stores x
        QCOMPARE(e.memory(), QVariantList({"7"}));
        run(e, "C 1 + MR =");
        QCOMPARE(e.display(), QString("8"));
        // Memory follows the word size like the display.
        run(e, "C MC 255 MS BYTE");
        QCOMPARE(e.memory(), QVariantList({"-1"}));
        // At most 100 items.
        ProgrammerEngine m;
        for (int i = 0; i < 101; ++i)
            m.memoryAction("MS");
        QCOMPARE(m.memory().size(), 100);
    }

    // ---- Clipboard ----

    void copyText()
    {
        ProgrammerEngine e;
        run(e, "1234567");
        QCOMPARE(e.copyText(), QString("1234567"));
        run(e, "C BIN 10100");
        QCOMPARE(e.display(), QString("0001 0100"));
        QCOMPARE(e.copyText(), QString("00010100"));
        run(e, "C HEX 'FFFFF'");
        QCOMPARE(e.copyText(), QString("FFFFF"));
        run(e, "C DEC 7 / 0 =");
        QCOMPARE(e.copyText(), QString("Cannot divide by zero"));
    }

    void paste_data()
    {
        QTest::addColumn<int>("radix");
        QTest::addColumn<int>("wordSize");
        QTest::addColumn<QString>("text");
        QTest::addColumn<bool>("accepted");
        QTest::addColumn<QString>("display");
        QTest::newRow("dec") << 10 << 64 << "1234" << true << "1,234";
        QTest::newRow("dec grouped") << 10 << 64 << "1,234,567" << true << "1,234,567";
        QTest::newRow("dec negative") << 10 << 64 << "-5" << true << "-5";
        QTest::newRow("dec plus") << 10 << 64 << "+5" << true << "5";
        QTest::newRow("dec separators") << 10 << 64 << "12_34" << true << "1,234";
        QTest::newRow("dec 0n prefix") << 10 << 64 << "0n42" << true << "42";
        QTest::newRow("dec suffix") << 10 << 64 << "42ull" << true << "42";
        QTest::newRow("dec trailing equals") << 10 << 64 << "42=" << true << "42";
        QTest::newRow("dec spaces") << 10 << 64 << " 1 2 3 " << true << "123";
        QTest::newRow("dec letters") << 10 << 64 << "FF" << false << "0";
        QTest::newRow("dec decimal point") << 10 << 64 << "1.5" << false << "0";
        QTest::newRow("dec empty") << 10 << 64 << "" << false << "0";
        QTest::newRow("dec qword min") << 10 << 64 << "-9223372036854775808" << true << "-9,223,372,036,854,775,808";
        QTest::newRow("dec qword too big") << 10 << 64 << "9223372036854775808" << false << "0";
        QTest::newRow("win invalid dword") << 10 << 32 << "-9223372036854775808" << false << "0";
        QTest::newRow("dec byte 127") << 10 << 8 << "127" << true << "127";
        QTest::newRow("dec byte 128") << 10 << 8 << "128" << false << "0";
        QTest::newRow("dec byte -128") << 10 << 8 << "-128" << true << "-128";
        QTest::newRow("dec byte 256") << 10 << 8 << "256" << false << "0";
        QTest::newRow("hex 0x") << 16 << 64 << "0xFF" << true << "FF";
        QTest::newRow("hex lower") << 16 << 64 << "deadbeef" << true << "DEAD BEEF";
        QTest::newRow("hex h suffix") << 16 << 64 << "1Fh" << true << "1F";
        QTest::newRow("hex negative") << 16 << 64 << "-5" << false << "0";
        QTest::newRow("hex qword full") << 16 << 64 << "FFFFFFFFFFFFFFFF" << true << "FFFF FFFF FFFF FFFF";
        QTest::newRow("hex qword too long") << 16 << 64 << "1FFFFFFFFFFFFFFFF" << false << "0";
        QTest::newRow("hex byte too long") << 16 << 8 << "0x100" << false << "0";
        QTest::newRow("oct prefix") << 8 << 64 << "0o17" << true << "17";
        QTest::newRow("oct bad digit") << 8 << 64 << "18" << false << "0";
        QTest::newRow("bin suffix") << 2 << 64 << "1010b" << true << "1010";
        QTest::newRow("bin prefix") << 2 << 64 << "0b101" << true << "0101";
        QTest::newRow("bin bad digit") << 2 << 64 << "102" << false << "0";
    }

    void paste()
    {
        QFETCH(int, radix);
        QFETCH(int, wordSize);
        QFETCH(QString, text);
        QFETCH(bool, accepted);
        QFETCH(QString, display);
        ProgrammerEngine e;
        e.setWordSize(wordSize);
        e.setRadix(radix);
        QCOMPARE(e.paste(text), accepted);
        QCOMPARE(e.display(), display);
    }

    void pasteIsAnOperand()
    {
        // Windows sends CE and types the number, so a pending operation
        // stays: "5 +" paste 3 "=" gives 8.
        ProgrammerEngine e;
        run(e, "5 +");
        QVERIFY(e.paste("3"));
        run(e, "=");
        QCOMPARE(e.display(), QString("8"));
        // Pasting replaces a half-typed number and clears an error.
        run(e, "C 99");
        QVERIFY(e.paste("12"));
        QCOMPARE(e.display(), QString("12"));
        run(e, "C 1 / 0 =");
        QVERIFY(e.paste("4"));
        QVERIFY(!e.error());
        QCOMPARE(e.display(), QString("4"));
        // Windows Copy_And_Paste_Simple_Number: copy bit 1, paste it back.
        ProgrammerEngine c;
        c.toggleBit(1);
        const QString copied = c.copyText();
        run(c, "CE");
        QVERIFY(c.paste(copied));
        QCOMPARE(c.display(), QString("2"));
    }

    // ---- Keyboard ----

    void handleKey_data()
    {
        QTest::addColumn<QString>("before");
        QTest::addColumn<int>("key");
        QTest::addColumn<QString>("text");
        QTest::addColumn<int>("modifiers");
        QTest::addColumn<bool>("handled");
        QTest::addColumn<QString>("after");
        QTest::addColumn<QString>("display");
        const int none = Qt::NoModifier;
        const int keypad = Qt::KeypadModifier;
        const int shift = Qt::ShiftModifier;
        const int ctrl = Qt::ControlModifier;
        const int alt = Qt::AltModifier;

        QTest::newRow("digit") << "" << int(Qt::Key_5) << "5" << none << true << "" << "5";
        QTest::newRow("keypad digit") << "" << int(Qt::Key_7) << "7" << keypad << true << "" << "7";
        QTest::newRow("digit without text") << "" << int(Qt::Key_3) << "" << none << true << "" << "3";
        QTest::newRow("8 in octal") << "OCT" << int(Qt::Key_8) << "8" << none << false << "" << "0";
        QTest::newRow("a in hex") << "HEX" << int(Qt::Key_A) << "a" << none << true << "" << "A";
        QTest::newRow("shift F in hex") << "HEX" << int(Qt::Key_F) << "F" << shift << true << "" << "F";
        QTest::newRow("e in hex") << "HEX" << int(Qt::Key_E) << "e" << none << true << "" << "E";
        QTest::newRow("a in dec") << "" << int(Qt::Key_A) << "a" << none << false << "" << "0";
        QTest::newRow("c in hex is a digit") << "HEX 1" << int(Qt::Key_C) << "c" << none << true << "" << "1C";
        QTest::newRow("plus") << "2" << int(Qt::Key_Plus) << "+" << none << true << "3 =" << "5";
        QTest::newRow("keypad plus") << "2" << int(Qt::Key_Plus) << "+" << keypad << true << "3 =" << "5";
        QTest::newRow("minus") << "2" << int(Qt::Key_Minus) << "-" << none << true << "3 =" << "-1";
        QTest::newRow("times") << "2" << int(Qt::Key_Asterisk) << "*" << none << true << "3 =" << "6";
        QTest::newRow("divide") << "7" << int(Qt::Key_Slash) << "/" << none << true << "2 =" << "3";
        QTest::newRow("percent is mod") << "7" << int(Qt::Key_Percent) << "%" << shift << true << "3 =" << "1";
        QTest::newRow("percent without text") << "7" << int(Qt::Key_Percent) << "" << none << true << "3 =" << "1";
        QTest::newRow("ampersand and") << "25" << int(Qt::Key_Ampersand) << "&" << shift << true << "7 =" << "1";
        QTest::newRow("bar or") << "25" << int(Qt::Key_Bar) << "|" << shift << true << "7 =" << "31";
        QTest::newRow("caret xor") << "25" << int(Qt::Key_AsciiCircum) << "^" << shift << true << "7 =" << "30";
        QTest::newRow("tilde not") << "25" << int(Qt::Key_AsciiTilde) << "~" << shift << true << "" << "-26";
        QTest::newRow("period nand") << "25" << int(Qt::Key_Period) << "." << none << true << "7 =" << "-2";
        QTest::newRow("backslash nor") << "25" << int(Qt::Key_Backslash) << "\\" << none << true << "7 =" << "-32";
        QTest::newRow("less lsh") << "5" << int(Qt::Key_Less) << "<" << none << true << "2 =" << "20";
        QTest::newRow("greater rsh") << "16 negate" << int(Qt::Key_Greater) << ">" << shift << true << "1 =" << "-8";
        QTest::newRow("greater logical") << "mode:logical 16 negate" << int(Qt::Key_Greater) << ">" << shift << true << "1 ="
                                         << "9,223,372,036,854,775,800";
        QTest::newRow("less rotate") << "mode:rotate HEX BYTE '81'" << int(Qt::Key_Less) << "<" << none << true << "" << "3";
        QTest::newRow("greater rotate carry") << "mode:rotatecarry 17" << int(Qt::Key_Greater) << ">" << shift << true << ""
                                              << "8";
        QTest::newRow("parens") << "2 *" << int(Qt::Key_ParenLeft) << "(" << shift << true << "1 + 2 ) =" << "6";
        QTest::newRow("close paren") << "2 * ( 1 + 2" << int(Qt::Key_ParenRight) << ")" << shift << true << "=" << "6";
        QTest::newRow("equals key") << "2 + 3" << int(Qt::Key_Equal) << "=" << none << true << "" << "5";
        QTest::newRow("return") << "2 + 3" << int(Qt::Key_Return) << "\r" << none << true << "" << "5";
        QTest::newRow("keypad enter") << "2 + 3" << int(Qt::Key_Enter) << "\r" << keypad << true << "" << "5";
        QTest::newRow("escape clears") << "2 + 3" << int(Qt::Key_Escape) << "" << none << true << "=" << "0";
        QTest::newRow("delete clears entry") << "2 + 3" << int(Qt::Key_Delete) << "" << none << true << "4 =" << "6";
        QTest::newRow("backspace") << "123" << int(Qt::Key_Backspace) << "\b" << none << true << "" << "12";
        QTest::newRow("F9 negate") << "5" << int(Qt::Key_F9) << "" << none << true << "" << "-5";
        QTest::newRow("F5 hex") << "255" << int(Qt::Key_F5) << "" << none << true << "" << "FF";
        QTest::newRow("F6 dec") << "HEX 'FF'" << int(Qt::Key_F6) << "" << none << true << "" << "255";
        QTest::newRow("F7 oct") << "255" << int(Qt::Key_F7) << "" << none << true << "" << "377";
        QTest::newRow("F8 bin") << "5" << int(Qt::Key_F8) << "" << none << true << "" << "0101";
        QTest::newRow("F4 byte") << "300" << int(Qt::Key_F4) << "" << none << true << "" << "44";
        QTest::newRow("F3 word") << "70000" << int(Qt::Key_F3) << "" << none << true << "" << "4,464";
        QTest::newRow("F2 dword") << "4294967297" << int(Qt::Key_F2) << "" << none << true << "" << "1";
        QTest::newRow("F12 qword") << "BYTE 1 negate" << int(Qt::Key_F12) << "" << none << true << "HEX" << "FFFF FFFF FFFF FFFF";
        QTest::newRow("ctrl+M stores") << "5" << int(Qt::Key_M) << "\r" << ctrl << true << "C MR" << "5";
        QTest::newRow("ctrl+P adds") << "5 MS C 2" << int(Qt::Key_P) << "" << ctrl << true << "C MR" << "7";
        QTest::newRow("ctrl+Q subtracts") << "5 MS C 2" << int(Qt::Key_Q) << "" << ctrl << true << "C MR" << "3";
        QTest::newRow("ctrl+R recalls") << "5 MS C" << int(Qt::Key_R) << "" << ctrl << true << "" << "5";
        QTest::newRow("ctrl+L clears memory") << "5 MS C" << int(Qt::Key_L) << "" << ctrl << true << "MR" << "0";
        QTest::newRow("ctrl+C is the window's") << "5" << int(Qt::Key_C) << "" << ctrl << false << "" << "5";
        QTest::newRow("ctrl+V is the window's") << "5" << int(Qt::Key_V) << "" << ctrl << false << "" << "5";
        QTest::newRow("alt+1 is the window's") << "5" << int(Qt::Key_1) << "1" << alt << false << "" << "5";
        QTest::newRow("F1 is the window's") << "5" << int(Qt::Key_F1) << "" << none << false << "" << "5";
        QTest::newRow("comma unused") << "5" << int(Qt::Key_Comma) << "," << keypad << false << "" << "5";
        QTest::newRow("disabled op in error") << "1 / 0 =" << int(Qt::Key_Plus) << "+" << none << false << ""
                                              << "Cannot divide by zero";
        QTest::newRow("word size in error") << "1 / 0 =" << int(Qt::Key_F4) << "" << none << false << ""
                                            << "Cannot divide by zero";
    }

    void handleKey()
    {
        QFETCH(QString, before);
        QFETCH(int, key);
        QFETCH(QString, text);
        QFETCH(int, modifiers);
        QFETCH(bool, handled);
        QFETCH(QString, after);
        QFETCH(QString, display);
        ProgrammerEngine e;
        run(e, before);
        QCOMPARE(e.handleKey(key, text, modifiers), handled);
        run(e, after);
        QCOMPARE(e.display(), display);
    }

    void handleKeyRadixAndWordSize()
    {
        ProgrammerEngine e;
        QVERIFY(e.handleKey(Qt::Key_F5, QString(), Qt::NoModifier));
        QCOMPARE(e.radix(), 16);
        QVERIFY(e.handleKey(Qt::Key_F8, QString(), Qt::NoModifier));
        QCOMPARE(e.radix(), 2);
        QVERIFY(e.handleKey(Qt::Key_F7, QString(), Qt::NoModifier));
        QCOMPARE(e.radix(), 8);
        QVERIFY(e.handleKey(Qt::Key_F6, QString(), Qt::NoModifier));
        QCOMPARE(e.radix(), 10);
        QVERIFY(e.handleKey(Qt::Key_F2, QString(), Qt::NoModifier));
        QCOMPARE(e.wordSize(), 32);
        QVERIFY(e.handleKey(Qt::Key_F3, QString(), Qt::NoModifier));
        QCOMPARE(e.wordSize(), 16);
        QVERIFY(e.handleKey(Qt::Key_F4, QString(), Qt::NoModifier));
        QCOMPARE(e.wordSize(), 8);
        QVERIFY(e.handleKey(Qt::Key_F12, QString(), Qt::NoModifier));
        QCOMPARE(e.wordSize(), 64);
    }

    // ---- Shift mode property ----

    void shiftMode()
    {
        ProgrammerEngine e;
        QSignalSpy spy(&e, &ProgrammerEngine::shiftModeChanged);
        QCOMPARE(e.shiftMode(), QString("arithmetic"));
        e.setShiftMode("logical");
        e.setShiftMode("logical");
        e.setShiftMode("sideways"); // invalid: ignored
        QCOMPARE(e.shiftMode(), QString("logical"));
        e.setShiftMode("rotate");
        e.setShiftMode("rotatecarry");
        e.setShiftMode("arithmetic");
        QCOMPARE(spy.count(), 4);
    }

    // ---- Change signals fire only on real changes ----

    void signalsOnlyOnChange()
    {
        ProgrammerEngine e;
        QSignalSpy display(&e, &ProgrammerEngine::displayChanged);
        QSignalSpy expression(&e, &ProgrammerEngine::expressionChanged);
        QSignalSpy hex(&e, &ProgrammerEngine::hexChanged);
        QSignalSpy radix(&e, &ProgrammerEngine::radixChanged);
        QSignalSpy error(&e, &ProgrammerEngine::errorChanged);
        QSignalSpy bits(&e, &ProgrammerEngine::bitsChanged);
        QSignalSpy disabled(&e, &ProgrammerEngine::disabledCommandsChanged);
        run(e, "0 0 back CE");
        QCOMPARE(display.count(), 0);
        QCOMPARE(expression.count(), 0);
        QCOMPARE(hex.count(), 0);
        QCOMPARE(bits.count(), 0);
        QCOMPARE(disabled.count(), 0);
        run(e, "5");
        QCOMPARE(display.count(), 1);
        QCOMPARE(hex.count(), 1);
        QCOMPARE(bits.count(), 1);
        run(e, "+");
        QCOMPARE(display.count(), 1); // still "5"
        QCOMPARE(expression.count(), 1);
        e.setRadix(16);
        e.setRadix(16);
        QCOMPARE(radix.count(), 1);
        QCOMPARE(disabled.count(), 1);
        run(e, "0 / 0 =");
        QCOMPARE(error.count(), 1);
        run(e, "C");
        QCOMPARE(error.count(), 2);
    }
};

CALC_TEST(ProgrammerTests)
#include "test_programmer.moc"
