#pragma once

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVector>
#include <array>

// The Programmer mode engine: 64-bit two's-complement integers shown in four
// radixes at once, with a word size (QWORD/DWORD/WORD/BYTE), bitwise
// operators, shifts and rotations.
//
// The state machine is a close port of the Windows Calculator's CCalcEngine
// (microsoft/calculator, MIT: scicomm.cpp, scioper.cpp, scidisp.cpp,
// sciset.cpp, CalcInput.cpp, History.cpp) restricted to integer mode, so key
// sequences behave exactly like Windows: operator precedence, implicit
// multiplication after ")", repeated "=", the expression line, input digit
// limits per radix and word size, and error recovery. Values are kept as
// quint64 bit patterns already truncated to the word size; whether a pattern
// is negative is decided by its top bit, as in Windows.
class ProgrammerEngine : public QObject {
    Q_OBJECT
    // The main number line: grouped, in the current radix, or an error text.
    Q_PROPERTY(QString display READ display NOTIFY displayChanged)
    // The small line above it, e.g. "5 Lsh 2 =" or "NOT(5)".
    Q_PROPERTY(QString expression READ expression NOTIFY expressionChanged)
    Q_PROPERTY(bool error READ error NOTIFY errorChanged)
    // Commands whose keys the UI greys out (same names as press()).
    Q_PROPERTY(QStringList disabledCommands READ disabledCommands NOTIFY disabledCommandsChanged)
    Q_PROPERTY(int openParens READ openParens NOTIFY openParensChanged)
    // True when nothing has been typed: Windows then shows "C" instead of "CE".
    Q_PROPERTY(bool inputEmpty READ inputEmpty NOTIFY inputEmptyChanged)
    // The current value in all four radixes, grouped (empty while in error).
    Q_PROPERTY(QString hex READ hex NOTIFY hexChanged)
    Q_PROPERTY(QString dec READ dec NOTIFY decChanged)
    Q_PROPERTY(QString oct READ oct NOTIFY octChanged)
    Q_PROPERTY(QString bin READ bin NOTIFY binChanged)
    // 16, 10, 8 or 2.
    Q_PROPERTY(int radix READ radix WRITE setRadix NOTIFY radixChanged)
    // 64, 32, 16 or 8.
    Q_PROPERTY(int wordSize READ wordSize WRITE setWordSize NOTIFY wordSizeChanged)
    // "QWORD", "DWORD", "WORD" or "BYTE", for the word size button.
    Q_PROPERTY(QString wordSizeName READ wordSizeName NOTIFY wordSizeChanged)
    // "arithmetic", "logical", "rotate" or "rotatecarry".
    Q_PROPERTY(QString shiftMode READ shiftMode WRITE setShiftMode NOTIFY shiftModeChanged)
    // wordSize booleans, index 0 = least significant bit.
    Q_PROPERTY(QVariantList bits READ bits NOTIFY bitsChanged)
    // Memory values as display strings in the current radix, newest first.
    Q_PROPERTY(QVariantList memory READ memory NOTIFY memoryChanged)

public:
    explicit ProgrammerEngine(QObject *parent = nullptr);

    QString display() const { return m_display; }
    QString expression() const { return m_expression; }
    bool error() const { return m_error; }
    QStringList disabledCommands() const { return m_disabledCommands; }
    int openParens() const { return m_publishedOpenParens; }
    bool inputEmpty() const { return m_inputEmpty; }
    QString hex() const { return m_hex; }
    QString dec() const { return m_dec; }
    QString oct() const { return m_oct; }
    QString bin() const { return m_bin; }
    int radix() const { return m_radix; }
    int wordSize() const { return m_wordBits; }
    QString wordSizeName() const;
    QString shiftMode() const { return m_shiftMode; }
    QVariantList bits() const { return m_bits; }
    QVariantList memory() const { return m_memoryStrings; }

    void setRadix(int radix);
    void setWordSize(int bits);
    void setShiftMode(const QString &mode);

    // Performs one key. Commands: "0"-"9", "hexA"-"hexF" (the hex digits;
    // "A", "B", "D", "E", "F" and "a"-"f" are accepted too, but "C" is
    // Clear), "+", "-", "*", "/",
    // "mod", "and", "or", "xor", "not", "nand", "nor", "lsh", "rsh" (both
    // follow shiftMode: in the rotate modes they rotate by one bit, unary),
    // "rol", "ror", "rolc", "rorc", "rshl" (explicit forms), "negate", "(",
    // ")", "CE", "C", "back", "=", "HEX", "DEC", "OCT", "BIN", "QWORD",
    // "DWORD", "WORD", "BYTE", and the memory keys "MC", "MR", "M+", "M-",
    // "MS". Unknown or disabled commands are ignored.
    Q_INVOKABLE void press(const QString &command);
    // Flips one bit of the current value (the bit-toggling keypad).
    Q_INVOKABLE void toggleBit(int bit);
    // QWORD -> DWORD -> WORD -> BYTE -> QWORD, like the Windows button.
    Q_INVOKABLE void cycleWordSize();
    // "MC", "MR", "M+", "M-", "MS"; index -1 means the whole memory (MC) or
    // the newest item, index >= 0 one item of the memory list.
    Q_INVOKABLE void memoryAction(const QString &command, int index = -1);
    // The display without grouping, for the clipboard.
    Q_INVOKABLE QString copyText() const;
    // Enters a number written in the current radix ("0xFF", "1010b",
    // "-12"); returns false and changes nothing when it is not one or does
    // not fit the word size.
    Q_INVOKABLE bool paste(const QString &text);
    // Maps a key press to a command (Windows programmer shortcuts). `key` is
    // a Qt::Key, `modifiers` Qt::KeyboardModifiers as int. Returns true when
    // the key was used.
    Q_INVOKABLE bool handleKey(int key, const QString &text, int modifiers);

    // The part of the state that survives a restart: the memory list.
    // restoreState() replaces it and skips any item it cannot read.
    QJsonObject saveState() const;
    void restoreState(const QJsonObject &state);

signals:
    void displayChanged();
    void expressionChanged();
    void errorChanged();
    void disabledCommandsChanged();
    void openParensChanged();
    void inputEmptyChanged();
    void hexChanged();
    void decChanged();
    void octChanged();
    void binChanged();
    void radixChanged();
    void wordSizeChanged();
    void shiftModeChanged();
    void bitsChanged();
    void memoryChanged();
    // The memory changed, so saveState() may differ.
    void stateChanged();
    // A calculation was finished ("5 + 3 =", "8" in the radix shown);
    // it goes into the tab shown (0.12.0).
    void calculationDone(const QString &expression, const QString &result);

private:
    // The digits typed so far (Windows's CalcInput in integer mode).
    struct Input {
        QString digits;   // upper-case digits in the current radix, no leading zeros
        bool negative = false;
        void clear() { digits.clear(); negative = false; }
        bool isEmpty() const { return digits.isEmpty(); }
    };

    // One piece of the expression line (Windows's history tokens). Operand
    // tokens remember their value so a radix change can re-render them.
    struct Token {
        QString text;
        bool operand = false;
        quint64 value = 0;
    };

    static constexpr int MaxPrecedenceDepth = 25;
    static constexpr int MaxMemoryItems = 100;

    void processCommand(int op);
    void processCommandWorker(int op);
    void handleErrorCommand(int op);
    void clearTemporaryValues();
    void resolveHighestPrecedenceOperation();
    void checkAndAddLastBinOpToHistory(bool addToHistory = true);
    void displayNum();
    void displayError(int errorCode);
    void setRadixAndWidth(int radix, int bits);
    quint64 doOperation(int op, quint64 lhs, quint64 rhs);
    quint64 unaryFunction(int op, quint64 value);
    bool tryAddDigit(int value);
    bool tryToggleSign();
    void inputBackspace();
    quint64 inputValue() const;
    int maxIntDigits() const;
    QString maxDecimalString() const;

    // The expression-line collector (Windows's CHistoryCollector).
    void reinitHistory();
    int addToken(const QString &text, bool operand = false, quint64 value = 0);
    void insertToken(const QString &text, int index);
    void truncateTokens(int index);
    void addOperandToHistory(const QString &numberString, quint64 value, bool repetition = false);
    void removeLastOperandFromHistory();
    void addBinaryOpToHistory(int op, bool noRepetition = true);
    void changeLastBinaryOp(int op, bool precedenceInversionToHigher);
    void pushLastOperandStart(int index = -1);
    void popLastOperandStart();
    void addOpenBraceToHistory();
    void addCloseBraceToHistory();
    void enclosePrecedenceInversionBrackets();
    bool operandAddedToHistory() const { return m_lastOpStartIndex != -1; }
    void addUnaryOpToHistory(int op);
    void completeHistoryLine();
    void completeEquation();
    void updateHistoryExpression();
    // The expression line the tokens make ("5 + 3 =").
    QString expressionText() const;
    void setExpressionDisplay();
    void clearExpressionDisplay();

    quint64 mask() const;
    bool isNegative(quint64 value) const;
    // The value cut to the word size and, when negative there, filled up
    // with ones to 64 bits, so that it is the same number in any larger word.
    quint64 signExtended(quint64 value) const;
    QString valueString(quint64 value, int radix) const;
    static QString groupDigits(const QString &number, int radix);
    static QString padBinary(const QString &grouped);
    QString binaryOperatorText(int op) const;
    QString unaryOperatorText(int op) const;
    QString errorText(int code) const;
    int commandToOpCode(const QString &command) const;
    static QString canonicalCommand(const QString &command);
    QStringList computeDisabledCommands() const;
    QString commandForKey(int key, const QString &text, int modifiers) const;

    void runMemory(const QString &command, int index);
    void memoryClearItem(int index);
    // Recomputes every derived property and emits the change signals for
    // the ones whose value actually changed.
    void publish();

    // Engine state, named after the Windows fields they port.
    int m_radix = 10;
    int m_wordBits = 64;
    QString m_shiftMode = QStringLiteral("arithmetic");
    Input m_input;
    bool m_bRecord = false;
    bool m_bError = false;
    bool m_bChangeOp = false;
    bool m_bNoPrevEqu = true;
    quint64 m_currentVal = 0;
    quint64 m_lastVal = 0;
    quint64 m_holdVal = 0;
    int m_nOpCode = 0;
    int m_nPrevOpCode = 0;
    int m_nLastCom = 0;
    int m_nTempCom = 0;
    int m_openParenCount = 0;
    std::array<quint64, MaxPrecedenceDepth> m_parenVals{};
    std::array<int, MaxPrecedenceDepth> m_nOp{};
    int m_precedenceOpCount = 0;
    std::array<quint64, MaxPrecedenceDepth> m_precedenceVals{};
    std::array<int, MaxPrecedenceDepth> m_nPrecOp{};
    quint64 m_carryBit = 0;
    QString m_numberString = QStringLiteral("0");
    QString m_primaryText = QStringLiteral("0");
    quint64 m_memoryValue = 0;
    QVector<quint64> m_memoryItems;
    // Counts changes to the memory; publish() turns a new count into
    // stateChanged().
    int m_stateRevision = 0;
    int m_publishedStateRevision = 0;

    // Expression collector state.
    QVector<Token> m_tokens;
    int m_lastOpStartIndex = -1;
    int m_lastBinOpStartIndex = -1;
    std::array<int, MaxPrecedenceDepth> m_operandIndices{};
    int m_curOperandIndex = 0;
    bool m_bLastOpndBrace = false;
    QString m_shownExpression;

    // Published (derived) values.
    QString m_display = QStringLiteral("0");
    QString m_expression;
    bool m_error = false;
    QStringList m_disabledCommands;
    bool m_inputEmpty = true;
    QString m_hex = QStringLiteral("0");
    QString m_dec = QStringLiteral("0");
    QString m_oct = QStringLiteral("0");
    QString m_bin = QStringLiteral("0");
    QVariantList m_bits;
    QVariantList m_memoryStrings;
    int m_publishedOpenParens = 0;
    int m_publishedRadix = 10;
    int m_publishedWordBits = 64;
};
