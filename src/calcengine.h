#pragma once

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVector>
#include <array>

#include "real.h"

// The Standard and Scientific calculator. It is a close port of the state
// machine in the Windows calculator's CalcManager (CEngine/scicomm.cpp,
// scifunc.cpp, scioper.cpp, scidisp.cpp, History.cpp, CalcInput.cpp and the
// memory part of CalculatorManager.cpp), so that key sequences behave exactly
// like on Windows: immediate execution in Standard mode, precedence and
// parentheses in Scientific mode, repeated '=', the percent rules, operator
// replacement, the nested expression line ("sqr(sqr(3))"), error states and
// the input digit limits. Arithmetic uses Real (MPFR) instead of Windows's
// rational numbers.
//
// QML drives it with press(command) for keys, memoryAction() for the memory
// keys and the memory list, and handleKey() for the keyboard.
class CalcEngine : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool scientific READ scientific WRITE setScientific NOTIFY scientificChanged)
    Q_PROPERTY(QString display READ display NOTIFY displayChanged)
    Q_PROPERTY(QString expression READ expression NOTIFY expressionChanged)
    Q_PROPERTY(bool error READ error NOTIFY errorChanged)
    Q_PROPERTY(QStringList disabledCommands READ disabledCommands NOTIFY disabledCommandsChanged)
    Q_PROPERTY(int openParens READ openParens NOTIFY openParensChanged)
    Q_PROPERTY(QString angleUnit READ angleUnit WRITE setAngleUnit NOTIFY angleUnitChanged)
    Q_PROPERTY(bool feNotation READ feNotation NOTIFY feNotationChanged)
    Q_PROPERTY(QVariantList memory READ memory NOTIFY memoryChanged)
    Q_PROPERTY(QVariantList history READ history NOTIFY historyChanged)
    Q_PROPERTY(int maxDigits READ maxDigits NOTIFY maxDigitsChanged)
    // True unless a number is on its way in: Windows's IsInputEmpty, which
    // turns Scientific's clear key from C into CE while there is an entry
    // to clear (a number being typed, or one other than 0 on the display).
    Q_PROPERTY(bool inputEmpty READ inputEmpty NOTIFY inputEmptyChanged)
    // A short note about the last key, shown until the next one: "No simple
    // fraction" from "frac", what "primes" works for (FEAT-007).
    Q_PROPERTY(QString note READ note NOTIFY noteChanged)

public:
    explicit CalcEngine(QObject *parent = nullptr);

    bool scientific() const { return m_fPrecedence; }
    void setScientific(bool on);
    // What a switch of the window's mode does when `scientific` stays as it
    // is: the number shown stays, a calculation waiting for its second
    // number is dropped and an error is cleared.
    Q_INVOKABLE void dropPending();
    // The fraction view ("frac") and the prime factors ("primes") show in
    // place of the number and the expression line until the next key; the
    // engine's own state stays as it was, so calculating goes on with the
    // full value (FEAT-007).
    QString display() const { return m_fractionText.isEmpty() ? m_primaryText : m_fractionText; }
    QString expression() const { return m_factorText.isEmpty() ? m_expressionText : m_factorText; }
    QString note() const { return m_note; }
    bool error() const { return m_bError; }
    QStringList disabledCommands() const;
    int openParens() const { return m_openParenCount; }
    QString angleUnit() const;
    void setAngleUnit(const QString &unit);
    bool feNotation() const { return m_nFE; }
    QVariantList memory() const;
    QVariantList history() const;
    int maxDigits() const { return m_precision; }
    bool inputEmpty() const;

    // Every command press() understands, in no particular order.
    static QStringList allCommands();

    // Performs one key, e.g. "7", ".", "+", "-", "*", "/", "=", "%", "CE",
    // "C", "back", "negate", "inverse", "square", "sqrt", and in Scientific
    // mode "(", ")", "pow", "root", "sin", "asin", "sinh", "F-E", "EE", ...
    // (see allCommands()). Unknown commands are ignored. Scientific mode
    // also takes "frac" (the number as a fraction, pressed again: as a
    // decimal) and "primes" (its prime factors in the expression line).
    Q_INVOKABLE void press(const QString &command);
    // "MC", "MR", "M+", "M-", "MS". index -1 means the whole memory (MC) or
    // the newest item; index >= 0 targets one item of the memory list.
    Q_INVOKABLE void memoryAction(const QString &command, int index = -1);
    // The memory keys with a number from the Standard notepad instead of the
    // display: "MS", "M+" or "M-" on item index (-1: the newest). Returns
    // false, changing nothing, when number is not a plain decimal number.
    Q_INVOKABLE bool memoryWithNumber(const QString &command, int index, const QString &number);
    // A memory item as plain text without digit grouping, for the notepad.
    Q_INVOKABLE QString memoryText(int index) const;
    // Puts a history entry's expression and result back on screen.
    Q_INVOKABLE void recallHistory(int index);
    // A finished notepad line ("Miete * 12", "10,200"). number is the exact
    // plain value, or empty for a result with a unit ("18.5 L"): such an
    // entry goes back into the notepad only, never onto the Scientific
    // display. The same entry as the newest one is not added twice.
    void addNotepadEntry(const QString &expression, const QString &result, const QString &number);
    Q_INVOKABLE void clearHistory();
    Q_INVOKABLE void deleteHistory(int index);
    // The display value without digit grouping, for the clipboard.
    Q_INVOKABLE QString copyText() const;
    // Enters a pasted number as if it had been typed. Returns false (and
    // changes nothing) when the text is not a number this mode accepts.
    Q_INVOKABLE bool paste(const QString &text);
    // Maps a key press (Qt::Key, its text, Qt::KeyboardModifiers as int) to a
    // command the way the Windows calculator's shortcuts do. Returns true when
    // the key belongs to the calculator. Ctrl+C, Ctrl+V, Ctrl+H and Alt+digit
    // are left to the window and return false.
    Q_INVOKABLE bool handleKey(int key, const QString &text, int modifiers);

    // The part of the state that survives a restart: the history and the
    // memory, every number exact to the last bit. restoreState() replaces
    // both and skips any entry it cannot read.
    QJsonObject saveState() const;
    void restoreState(const QJsonObject &state);

signals:
    void scientificChanged();
    void displayChanged();
    void expressionChanged();
    void errorChanged();
    void disabledCommandsChanged();
    void openParensChanged();
    void angleUnitChanged();
    void feNotationChanged();
    void memoryChanged();
    void historyChanged();
    void maxDigitsChanged();
    void inputEmptyChanged();
    void noteChanged();
    // The history or the memory changed, so saveState() may differ.
    void stateChanged();
    // A calculation of the keypad was finished and went into the history
    // ("5 + 3 =", "8"); notepad lines do not come here (0.12.0).
    void calculationDone(const QString &expression, const QString &result);

private:
    // The number being typed, kept as text like Windows's CalcInput so that
    // "0.000" and "1.e+3" show exactly as typed.
    struct Input {
        QString base;
        QString exponent;
        bool baseNegative = false;
        bool exponentNegative = false;
        bool hasDecimal = false;
        bool hasExponent = false;
        int decimalIndex = 0;

        void clear();
        bool isEmpty() const;
        bool tryToggleSign();
        bool tryAddDigit(int digit, int maxDigits);
        bool tryAddDecimalPoint();
        bool tryBeginExponent();
        void backspace();
        QString toString() const;
        Real toReal() const;
    };

    struct HistoryEntry {
        QString expression;
        QString result;
        Real value;
        // The last binary operation of the entry and its second operand.
        // Windows recalls an entry by replaying its keys, so a following '='
        // repeats that operation ("5 + 3 =", recall, '=' gives 11).
        int opCode = 0;
        Real operand;
        // From the notepad with a unit: not a number for the display.
        bool textOnly = false;
    };

    enum class Error { DivideByZero, Domain, Indefinite, Overflow };

    static constexpr int MaxPrecedenceDepth = 25;
    static constexpr int MaxHistoryItems = 20;
    static constexpr int MaxMemoryItems = 100;

    // The engine proper (scicomm.cpp).
    void processCommand(int op);
    void handleErrorCommand(int op);
    void clearTemporaryValues();
    void resolveHighestPrecedenceOperation();
    void checkAndAddLastBinOpToHistory(bool addToHistory = true);
    void displayNum();
    void startAnew(bool precedence);
    void displayError(Error error);
    QString stringForDisplay(const Real &value) const;
    bool isNumberInvalid(const QString &numberString) const;
    Real doOperation(int op, const Real &lhs, const Real &rhs);
    Real sciCalcFunctions(const Real &value, int op);
    Real unaryMath(int op, const Real &x);
    Real binaryMath(int op, const Real &lhs, const Real &rhs) const;
    Real trig(int op, bool inverse, const Real &x) const;
    void setPrimaryDisplay(const QString &text, bool isError);

    // The expression line and history recorder (History.cpp).
    int addToken(const QString &text);
    void insertToken(const QString &text, int index);
    void truncateTokens(int index);
    void addOperandToHistory(const QString &numberString, bool repetition = false);
    void removeLastOperandFromHistory();
    void addBinaryOperatorToHistory(int op, bool noRepetition = true);
    void changeLastBinaryOperator(int op, bool precedenceInversionToHigher);
    void pushLastOperandStart(int index = -1);
    void popLastOperandStart();
    void addOpenBraceToHistory();
    void addCloseBraceToHistory();
    void enclosePrecedenceInversionBrackets();
    bool operandAddedToHistory() const { return m_lastOpStartIndex != -1; }
    void addUnaryOperatorToHistory(int op, bool inverse);
    void completeHistoryLine(const QString &result, int opCode = 0, const Real &operand = Real());
    void completeEquation(const QString &result, int opCode, const Real &operand);
    void clearHistoryLine(const QString &errorText);
    void reinitHistoryLine();
    void setExpressionDisplay();
    void clearExpressionDisplay();
    QString binaryOperatorText(int op) const;
    QString unaryOperatorText(int op, bool inverse) const;
    static QString tokensToText(const QStringList &tokens);

    // Memory (CalculatorManager.cpp).
    void memorize();
    void memorySubtract(int index);

    QString groupDigits(const QString &numberString) const;
    bool commandIsDisabled(const QString &command) const;
    void dispatch(const QString &command);
    void publish();

    // FEAT-007: the fraction view and the prime factors.
    Real shownValue() const;
    void clearViews();
    void showFraction();
    void showPrimeFactors();

    // Engine state, named after the Windows fields they mirror.
    bool m_fPrecedence = false;
    int m_precision = 16;
    Input m_input;
    bool m_bRecord = false;
    bool m_bError = false;
    bool m_bInv = false;
    bool m_bNoPrevEqu = true;
    bool m_bChangeOp = false;
    bool m_nFE = false;
    int m_nOpCode = 0;
    int m_nPrevOpCode = 0;
    int m_nLastCom = 0;
    int m_nTempCom = 0;
    int m_angle = 0; // 0 degrees, 1 radians, 2 gradians
    Real m_currentVal;
    Real m_lastVal;
    Real m_holdVal;
    Real m_memoryValue;
    std::array<Real, MaxPrecedenceDepth> m_parenVals;
    std::array<Real, MaxPrecedenceDepth> m_precedenceVals;
    std::array<int, MaxPrecedenceDepth> m_nOp {};
    std::array<int, MaxPrecedenceDepth> m_nPrecOp {};
    int m_precedenceOpCount = 0;
    int m_openParenCount = 0;
    QString m_numberString = QStringLiteral("0");

    // History collector state.
    QStringList m_tokens;
    int m_lastOpStartIndex = -1;
    int m_lastBinOpStartIndex = -1;
    std::array<int, MaxPrecedenceDepth> m_operandIndices {};
    int m_curOperandIndex = 0;
    bool m_bLastOpndBrace = false;

    QString m_primaryText = QStringLiteral("0");
    QString m_expressionText;
    QString m_fractionText;
    QString m_factorText;
    QString m_note;
    QVector<HistoryEntry> m_history; // newest first
    QVector<Real> m_memory;          // newest first
    // Counts changes to the history and the memory; publish() turns a new
    // count into stateChanged().
    int m_stateRevision = 0;

    // What the property getters returned when the signals last fired, so
    // signals fire only on real changes.
    struct Published {
        bool scientific = false;
        QString display;
        QString expression;
        bool error = false;
        QStringList disabled;
        int openParens = 0;
        QString angle;
        bool fe = false;
        QStringList memory;
        QStringList history;
        int maxDigits = 0;
        bool inputEmpty = true;
        QString note;
        int stateRevision = 0;
    } m_published;
};
