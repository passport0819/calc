#include "programmer.h"

#include <QJsonArray>
#include <QRegularExpression>
#include <QtGlobal>

// Most of this file is a port of the Windows Calculator's integer-mode engine
// (microsoft/calculator, MIT licence). The command numbers below are the
// Windows opcodes, because the state machine compares and range-checks them
// exactly the way CCalcEngine does (for example "is the last command a binary
// operator" is a range test), and keeping the numbers keeps those tests true.
namespace {

enum OpCode : int {
    IDC_SIGN = 80,
    IDC_CLEAR = 81,
    IDC_CENTR = 82,
    IDC_BACK = 83,
    IDC_PNT = 84,
    IDC_AND = 86, // binary operators run from IDC_AND to IDC_PWR
    IDC_OR = 87,
    IDC_XOR = 88,
    IDC_LSHF = 89,
    IDC_RSHF = 90,
    IDC_DIV = 91,
    IDC_MUL = 92,
    IDC_ADD = 93,
    IDC_SUB = 94,
    IDC_MOD = 95,
    IDC_PWR = 97,
    IDC_UNARYFIRST = 98, // unary operators run from 98 to 118
    IDC_ROL = 99,
    IDC_ROR = 100,
    IDC_COM = 101,
    IDC_UNARYLAST = 118,
    IDC_FE = 119,
    IDC_EQU = 121,
    IDC_MCLEAR = 122,
    IDC_RECALL = 123,
    IDC_STORE = 124,
    IDC_MPLUS = 125,
    IDC_MMINUS = 126,
    IDC_EXP = 127,
    IDC_OPENP = 128,
    IDC_CLOSEP = 129,
    IDC_0 = 130, // digits 0..F are 130..145
    IDC_F = 145,
    IDC_INV = 146,
    IDM_HEX = 313,
    IDM_DEC = 314,
    IDM_OCT = 315,
    IDM_BIN = 316,
    IDM_QWORD = 317,
    IDM_DWORD = 318,
    IDM_WORD = 319,
    IDM_BYTE = 320,
    IDM_DEG = 321,
    IDM_GRAD = 323,
    IDC_UNARYEXTENDEDFIRST = 400,
    IDC_ROLC = 416, // rotate through carry
    IDC_RORC = 417,
    IDC_UNARYEXTENDEDLAST = 417,
    IDC_BINARYEXTENDEDFIRST = 500,
    IDC_NAND = 501,
    IDC_NOR = 502,
    IDC_RSHFL = 505, // logical right shift
    IDC_BINARYEXTENDEDLAST = 505,
    IDC_BINEDITSTART = 700, // the bit-toggling keys, one per bit
    IDC_BINEDITEND = 763,
};

enum ErrorCode : int {
    ErrDivideByZero = 1,
    ErrIndefinite,
    ErrNoResult,
};

bool inRange(int op, int low, int high) { return op >= low && op <= high; }

bool isBinOpCode(int op)
{
    return inRange(op, IDC_AND, IDC_PWR) || inRange(op, IDC_BINARYEXTENDEDFIRST, IDC_BINARYEXTENDEDLAST);
}

// Like Windows, IDC_SIGN is deliberately not a unary op here; callers treat
// it separately.
bool isUnaryOpCode(int op)
{
    return inRange(op, IDC_UNARYFIRST, IDC_UNARYLAST) || inRange(op, IDC_UNARYEXTENDEDFIRST, IDC_UNARYEXTENDEDLAST);
}

bool isDigitOpCode(int op) { return inRange(op, IDC_0, IDC_F); }

// Whether a "(" after this key follows a number, so that "5(" means "5 × (";
// ±, MR and the bit keys leave one too (see CalcEngine's endsANumber).
bool endsANumber(int op)
{
    return isDigitOpCode(op) || isUnaryOpCode(op) || op == IDC_PNT || op == IDC_CLOSEP || op == IDC_SIGN
        || op == IDC_RECALL || inRange(op, IDC_BINEDITSTART, IDC_BINEDITEND);
}

// Commands that change a setting rather than the calculation; they do not
// count as "the last command" for the state machine.
bool isGuiSettingOpCode(int op)
{
    if (inRange(op, IDM_HEX, IDM_BIN) || inRange(op, IDM_QWORD, IDM_BYTE) || inRange(op, IDM_DEG, IDM_GRAD))
        return true;
    switch (op) {
    case IDC_INV:
    case IDC_FE:
    case IDC_MCLEAR:
    case IDC_BACK:
    case IDC_EXP:
    case IDC_STORE:
    case IDC_MPLUS:
    case IDC_MMINUS:
        return true;
    default:
        return false;
    }
}

// Higher binds tighter; this is Windows's NPrecedenceOfOp.
int precedenceOf(int op)
{
    switch (op) {
    case IDC_AND:
    case IDC_NAND:
    case IDC_NOR:
        return 1;
    case IDC_ADD:
    case IDC_SUB:
        return 2;
    case IDC_LSHF:
    case IDC_RSHF:
    case IDC_RSHFL:
    case IDC_MOD:
    case IDC_DIV:
    case IDC_MUL:
        return 3;
    case IDC_PWR:
        return 4;
    default: // IDC_OR, IDC_XOR and anything that is not a binary operator
        return 0;
    }
}

const QString kMinus = QStringLiteral("−");

} // namespace

ProgrammerEngine::ProgrammerEngine(QObject *parent)
    : QObject(parent)
{
    // Windows starts its programmer engine in decimal QWORD and then sends
    // Clear (CalculatorManager::SetProgrammerMode). Clear puts the engine in
    // typing mode, which matters: "negate" on the fresh 0 then just keeps the
    // typed 0 positive instead of writing "negate(0)" to the expression line.
    setRadixAndWidth(10, 64);
    processCommand(IDC_CLEAR);
    publish();
}

// ---------------------------------------------------------------------------
// Public API

QString ProgrammerEngine::wordSizeName() const
{
    switch (m_wordBits) {
    case 32:
        return QStringLiteral("DWORD");
    case 16:
        return QStringLiteral("WORD");
    case 8:
        return QStringLiteral("BYTE");
    default:
        return QStringLiteral("QWORD");
    }
}

void ProgrammerEngine::setRadix(int radix)
{
    int op = 0;
    switch (radix) {
    case 16:
        op = IDM_HEX;
        break;
    case 10:
        op = IDM_DEC;
        break;
    case 8:
        op = IDM_OCT;
        break;
    case 2:
        op = IDM_BIN;
        break;
    default:
        return;
    }
    if (radix == m_radix && !m_bError)
        return;
    // The Windows view model clears an error before it switches the base;
    // the engine itself would ignore the switch while in error.
    if (m_bError)
        processCommand(IDC_CLEAR);
    processCommand(op);
    publish();
}

void ProgrammerEngine::setWordSize(int bits)
{
    int op = 0;
    switch (bits) {
    case 64:
        op = IDM_QWORD;
        break;
    case 32:
        op = IDM_DWORD;
        break;
    case 16:
        op = IDM_WORD;
        break;
    case 8:
        op = IDM_BYTE;
        break;
    default:
        return;
    }
    // Windows disables the word size button while an error is shown.
    if (bits == m_wordBits || m_bError)
        return;
    processCommand(op);
    publish();
}

void ProgrammerEngine::cycleWordSize()
{
    switch (m_wordBits) {
    case 64:
        setWordSize(32);
        break;
    case 32:
        setWordSize(16);
        break;
    case 16:
        setWordSize(8);
        break;
    default:
        setWordSize(64);
        break;
    }
}

void ProgrammerEngine::setShiftMode(const QString &mode)
{
    const QString m = mode.toLower();
    if (m != QLatin1String("arithmetic") && m != QLatin1String("logical") && m != QLatin1String("rotate")
        && m != QLatin1String("rotatecarry"))
        return;
    if (m == m_shiftMode)
        return;
    m_shiftMode = m;
    emit shiftModeChanged();
}

void ProgrammerEngine::press(const QString &rawCommand)
{
    const QString command = canonicalCommand(rawCommand);
    if (command.isEmpty())
        return;

    if (command == QLatin1String("MC") || command == QLatin1String("MR") || command == QLatin1String("M+")
        || command == QLatin1String("M-") || command == QLatin1String("MS")) {
        memoryAction(command, -1);
        return;
    }
    if (command == QLatin1String("HEX")) {
        setRadix(16);
        return;
    }
    if (command == QLatin1String("DEC")) {
        setRadix(10);
        return;
    }
    if (command == QLatin1String("OCT")) {
        setRadix(8);
        return;
    }
    if (command == QLatin1String("BIN")) {
        setRadix(2);
        return;
    }
    if (command == QLatin1String("QWORD") || command == QLatin1String("DWORD") || command == QLatin1String("WORD")
        || command == QLatin1String("BYTE")) {
        if (computeDisabledCommands().contains(command))
            return;
        setWordSize(command == QLatin1String("QWORD") ? 64
                    : command == QLatin1String("DWORD") ? 32
                    : command == QLatin1String("WORD")  ? 16
                                                        : 8);
        return;
    }

    const int op = commandToOpCode(command);
    if (op == 0)
        return;
    // A disabled key cannot be clicked in Windows, and its keyboard shortcut
    // is skipped too, so it does nothing at all.
    if (computeDisabledCommands().contains(command))
        return;

    if (m_bError) {
        // Windows's view model: any key in error first clears; only digits
        // (and bit toggles) then go on to start a fresh number.
        processCommand(IDC_CLEAR);
        if (!isDigitOpCode(op)) {
            publish();
            return;
        }
    }
    processCommand(op);
    publish();
}

// One spelling per command, so that press() and disabledCommands agree.
// "C" is Clear (as in the other modes); the hex digits are "hexA".."hexF",
// with "A", "B", "D", "E", "F" and lower-case "a".."f" accepted as aliases.
QString ProgrammerEngine::canonicalCommand(const QString &rawCommand)
{
    const QString command = rawCommand.trimmed();
    if (command.isEmpty())
        return command;
    if (command.size() == 1) {
        const QChar c = command.at(0);
        if (c == QLatin1Char('C'))
            return QStringLiteral("C");
        if ((c >= QLatin1Char('a') && c <= QLatin1Char('f')) || (c >= QLatin1Char('A') && c <= QLatin1Char('F')))
            return QStringLiteral("hex") + c.toUpper();
        if (c == QChar(0x2212))
            return QStringLiteral("-");
        if (c == QChar(0x00d7))
            return QStringLiteral("*");
        if (c == QChar(0x00f7))
            return QStringLiteral("/");
        if (c == QLatin1Char('%'))
            return QStringLiteral("mod");
        return command;
    }
    const QString lower = command.toLower();
    if (lower.size() == 4 && lower.startsWith(QLatin1String("hex")) && lower.at(3) >= QLatin1Char('a')
        && lower.at(3) <= QLatin1Char('f'))
        return QStringLiteral("hex") + lower.at(3).toUpper();
    if (lower == QLatin1String("ce"))
        return QStringLiteral("CE");
    if (lower == QLatin1String("hex") || lower == QLatin1String("dec") || lower == QLatin1String("oct")
        || lower == QLatin1String("bin") || lower == QLatin1String("qword") || lower == QLatin1String("dword")
        || lower == QLatin1String("word") || lower == QLatin1String("byte") || lower == QLatin1String("mc")
        || lower == QLatin1String("mr") || lower == QLatin1String("ms") || lower == QLatin1String("m+")
        || lower == QLatin1String("m-"))
        return command.toUpper();
    if (lower == QStringLiteral("m\u2212"))
        return QStringLiteral("M-");
    return lower;
}

void ProgrammerEngine::toggleBit(int bit)
{
    if (bit < 0 || bit >= m_wordBits)
        return; // Windows disables the bits above the word size.
    if (m_bError)
        processCommand(IDC_CLEAR); // bit toggles are recoverable commands
    processCommand(IDC_BINEDITSTART + bit);
    publish();
}

void ProgrammerEngine::memoryAction(const QString &rawCommand, int index)
{
    QString command = rawCommand.trimmed().toUpper();
    if (command == QLatin1String("M−"))
        command = QStringLiteral("M-");
    // The memory keys are disabled while an error is shown, and the
    // calculator manager refuses them too.
    if (m_bError)
        return;
    runMemory(command, index);
    publish();
}

QString ProgrammerEngine::copyText() const
{
    // Windows copies the error text itself when one is shown.
    if (m_bError)
        return m_display;
    QString text = m_display;
    text.remove(QLatin1Char(','));
    text.remove(QLatin1Char(' '));
    return text;
}

bool ProgrammerEngine::paste(const QString &text)
{
    // The rules of Windows's CopyPasteManager for one programmer operand:
    // optional C-style prefixes and suffixes, '_' ''' '`' digit separators,
    // a sign only in decimal, and a length and value limit from the word size.
    if (text.size() > 512)
        return false;
    QString s = text;
    static const QRegularExpression unwanted(QStringLiteral("[\\s,\" ]"));
    s.remove(unwanted);
    if (s.endsWith(QLatin1Char('=')))
        s.chop(1);
    if (s.isEmpty())
        return false;

    QStringList patterns;
    const QString open = QStringLiteral("\\(*");
    const QString close = QStringLiteral("\\)*");
    const QString uintSuffix = QStringLiteral("[uU]?[lL]{0,2}");
    switch (m_radix) {
    case 16: {
        const QString digits = QStringLiteral("([a-fA-F0-9]+(?:[_'`][a-fA-F0-9]+)*)");
        patterns << open + QStringLiteral("()(?:0[xX])?") + digits + uintSuffix + close
                 << open + QStringLiteral("()") + digits + QStringLiteral("[hH]?") + close;
        break;
    }
    case 10: {
        const QString digits = QStringLiteral("(\\d+(?:[_'`]\\d+)*)");
        patterns << open + QStringLiteral("([-+]?)") + digits + QStringLiteral("[lL]{0,2}") + close
                 << open + QStringLiteral("()(?:0[nN])?") + digits + uintSuffix + close;
        break;
    }
    case 8: {
        const QString digits = QStringLiteral("([0-7]+(?:[_'`][0-7]+)*)");
        patterns << open + QStringLiteral("()(?:0[otOT])?") + digits + uintSuffix + close;
        break;
    }
    default: {
        const QString digits = QStringLiteral("([01]+(?:[_'`][01]+)*)");
        patterns << open + QStringLiteral("()(?:0[byBY])?") + digits + uintSuffix + close
                 << open + QStringLiteral("()") + digits + QStringLiteral("[bB]?") + close;
        break;
    }
    }

    QString digits;
    bool negative = false;
    bool matched = false;
    for (const QString &pattern : std::as_const(patterns)) {
        const QRegularExpression re(QRegularExpression::anchoredPattern(pattern));
        const QRegularExpressionMatch m = re.match(s);
        if (m.hasMatch()) {
            negative = m.captured(1) == QLatin1String("-");
            digits = m.captured(2);
            matched = true;
            break;
        }
    }
    if (!matched)
        return false;
    static const QRegularExpression separators(QStringLiteral("[_'`]"));
    digits.remove(separators);

    // Windows: maxLength = ceil((bits - signBit) / log2(radix)), maxValue =
    // the largest value of (bits - signBit) bits; one more is allowed for a
    // negative decimal (the most negative value).
    const int signBit = m_radix == 10 ? 1 : 0;
    const int valueBits = m_wordBits - signBit;
    int maxLength = 0;
    switch (m_radix) {
    case 16:
        maxLength = (valueBits + 3) / 4;
        break;
    case 8:
        maxLength = (valueBits + 2) / 3;
        break;
    case 2:
        maxLength = valueBits;
        break;
    default: {
        // ceil(valueBits / log2(10)) computed exactly: the number of decimal
        // digits needed for 2^valueBits - 1.
        maxLength = QString::number(valueBits == 64 ? ~quint64(0) : (quint64(1) << valueBits) - 1).size();
        break;
    }
    }
    if (digits.size() > maxLength)
        return false;
    bool ok = false;
    const quint64 value = digits.toULongLong(&ok, m_radix);
    if (!ok)
        return false;
    const quint64 maxValue = valueBits >= 64 ? ~quint64(0) : (quint64(1) << valueBits) - 1;
    if (value > maxValue && !(negative && value - 1 == maxValue))
        return false;

    // Windows sends CE and then types the number. The sign is set first so
    // that the most negative value, one more than the positive limit, is
    // accepted by the digit limit check.
    processCommand(IDC_CENTR);
    m_input.clear();
    m_input.negative = negative && m_radix == 10;
    QString clean = digits;
    while (clean.size() > 1 && clean.startsWith(QLatin1Char('0')))
        clean.remove(0, 1);
    for (const QChar c : std::as_const(clean)) {
        const int d = c.isDigit() ? c.digitValue() : c.toUpper().unicode() - 'A' + 10;
        processCommand(IDC_0 + d);
    }
    if (m_input.isEmpty())
        m_input.negative = false;
    displayNum();
    publish();
    return true;
}

bool ProgrammerEngine::handleKey(int key, const QString &text, int modifiers)
{
    const QString command = commandForKey(key, text, modifiers);
    if (command.isEmpty())
        return false;
    if (command == QLatin1String("HEX") || command == QLatin1String("DEC") || command == QLatin1String("OCT")
        || command == QLatin1String("BIN")) {
        press(command);
        return true;
    }
    if (computeDisabledCommands().contains(canonicalCommand(command)))
        return false;
    press(command);
    return true;
}

QString ProgrammerEngine::commandForKey(int key, const QString &text, int modifiers) const
{
    const bool ctrl = modifiers & Qt::ControlModifier;
    const bool alt = modifiers & Qt::AltModifier;
    const bool shift = modifiers & Qt::ShiftModifier;

    // Alt+digit switches modes and is the window's business; AltGr arrives
    // as Ctrl+Alt and is a character, so let the text decide then.
    if (alt && !ctrl)
        return QString();
    if (ctrl && !alt) {
        if (shift)
            return QString();
        switch (key) {
        case Qt::Key_M:
            return QStringLiteral("MS");
        case Qt::Key_P:
            return QStringLiteral("M+");
        case Qt::Key_Q:
            return QStringLiteral("M-");
        case Qt::Key_R:
            return QStringLiteral("MR");
        case Qt::Key_L:
            return QStringLiteral("MC");
        default:
            return QString(); // Ctrl+C / Ctrl+V and the rest belong to the window
        }
    }

    switch (key) {
    case Qt::Key_Return:
    case Qt::Key_Enter:
        return QStringLiteral("=");
    case Qt::Key_Escape:
        return QStringLiteral("C");
    case Qt::Key_Delete:
        return QStringLiteral("CE");
    case Qt::Key_Backspace:
        return QStringLiteral("back");
    case Qt::Key_F9:
        return QStringLiteral("negate");
    case Qt::Key_F5:
        return QStringLiteral("HEX");
    case Qt::Key_F6:
        return QStringLiteral("DEC");
    case Qt::Key_F7:
        return QStringLiteral("OCT");
    case Qt::Key_F8:
        return QStringLiteral("BIN");
    // In Windows each word size button carries the key of the size it
    // switches to: F2 DWORD, F3 WORD, F4 BYTE, F12 QWORD.
    case Qt::Key_F2:
        return QStringLiteral("DWORD");
    case Qt::Key_F3:
        return QStringLiteral("WORD");
    case Qt::Key_F4:
        return QStringLiteral("BYTE");
    case Qt::Key_F12:
        return QStringLiteral("QWORD");
    default:
        break;
    }

    // Letters A-F are virtual keys in Windows (with or without Shift).
    if (key >= Qt::Key_A && key <= Qt::Key_F)
        return QStringLiteral("hex") + QChar('A' + (key - Qt::Key_A));

    QChar c;
    if (text.size() == 1)
        c = text.at(0);
    else if (key >= 0x20 && key < 0x7f)
        c = QChar(key);
    else
        return QString();

    if (c >= QLatin1Char('0') && c <= QLatin1Char('9'))
        return QString(c);
    if ((c >= QLatin1Char('a') && c <= QLatin1Char('f')) || (c >= QLatin1Char('A') && c <= QLatin1Char('F')))
        return QStringLiteral("hex") + c.toUpper();
    switch (c.unicode()) {
    case '+':
        return QStringLiteral("+");
    case '-':
        return QStringLiteral("-");
    case '*':
        return QStringLiteral("*");
    case '/':
        return QStringLiteral("/");
    case '%':
        return QStringLiteral("mod");
    case '&':
        return QStringLiteral("and");
    case '|':
        return QStringLiteral("or");
    case '^':
        return QStringLiteral("xor");
    case '~':
        return QStringLiteral("not");
    // '<' and '>' are the shortcuts of whichever shift buttons the current
    // shift mode shows; press() resolves "lsh"/"rsh" by mode.
    case '<':
        return QStringLiteral("lsh");
    case '>':
        return QStringLiteral("rsh");
    case '.':
        return QStringLiteral("nand");
    case '\\':
        return QStringLiteral("nor");
    case '(':
        return QStringLiteral("(");
    case ')':
        return QStringLiteral(")");
    case '=':
        return QStringLiteral("=");
    default:
        return QString();
    }
}

int ProgrammerEngine::commandToOpCode(const QString &command) const
{
    if (command.size() == 1) {
        const QChar c = command.at(0);
        if (c >= QLatin1Char('0') && c <= QLatin1Char('9'))
            return IDC_0 + c.digitValue();
        switch (c.unicode()) {
        case '+':
            return IDC_ADD;
        case '-':
            return IDC_SUB;
        case '*':
            return IDC_MUL;
        case '/':
            return IDC_DIV;
        case '(':
            return IDC_OPENP;
        case ')':
            return IDC_CLOSEP;
        case '=':
            return IDC_EQU;
        case 'C':
            return IDC_CLEAR;
        default:
            return 0;
        }
    }
    if (command.size() == 4 && command.startsWith(QLatin1String("hex")))
        return IDC_0 + 10 + (command.at(3).unicode() - 'A');
    const QString c = command.toLower();
    if (c == QLatin1String("mod") || c == QLatin1String("%"))
        return IDC_MOD;
    if (c == QLatin1String("and"))
        return IDC_AND;
    if (c == QLatin1String("or"))
        return IDC_OR;
    if (c == QLatin1String("xor"))
        return IDC_XOR;
    if (c == QLatin1String("not"))
        return IDC_COM;
    if (c == QLatin1String("nand"))
        return IDC_NAND;
    if (c == QLatin1String("nor"))
        return IDC_NOR;
    if (c == QLatin1String("lsh")) {
        if (m_shiftMode == QLatin1String("rotate"))
            return IDC_ROL;
        if (m_shiftMode == QLatin1String("rotatecarry"))
            return IDC_ROLC;
        return IDC_LSHF;
    }
    if (c == QLatin1String("rsh")) {
        if (m_shiftMode == QLatin1String("rotate"))
            return IDC_ROR;
        if (m_shiftMode == QLatin1String("rotatecarry"))
            return IDC_RORC;
        if (m_shiftMode == QLatin1String("logical"))
            return IDC_RSHFL;
        return IDC_RSHF;
    }
    if (c == QLatin1String("rshl"))
        return IDC_RSHFL;
    if (c == QLatin1String("rol"))
        return IDC_ROL;
    if (c == QLatin1String("ror"))
        return IDC_ROR;
    if (c == QLatin1String("rolc"))
        return IDC_ROLC;
    if (c == QLatin1String("rorc"))
        return IDC_RORC;
    if (c == QLatin1String("negate"))
        return IDC_SIGN;
    if (command == QLatin1String("CE"))
        return IDC_CENTR;
    if (c == QLatin1String("back"))
        return IDC_BACK;
    return 0;
}

QStringList ProgrammerEngine::computeDisabledCommands() const
{
    QStringList list;
    // Digits that do not exist in the current radix.
    for (int d = m_radix; d < 16; ++d)
        list << (d < 10 ? QString::number(d) : QStringLiteral("hex") + QChar('A' + d - 10));
    if (m_bError) {
        // Windows's ErrorLayout states for the programmer keypad, the word
        // size button and the memory row.
        list << QStringLiteral("+") << QStringLiteral("-") << QStringLiteral("*") << QStringLiteral("/")
             << QStringLiteral("mod") << QStringLiteral("and") << QStringLiteral("or") << QStringLiteral("xor")
             << QStringLiteral("not") << QStringLiteral("nand") << QStringLiteral("nor") << QStringLiteral("lsh")
             << QStringLiteral("rsh") << QStringLiteral("rol") << QStringLiteral("ror") << QStringLiteral("rolc")
             << QStringLiteral("rorc") << QStringLiteral("rshl") << QStringLiteral("negate") << QStringLiteral("(")
             << QStringLiteral(")") << QStringLiteral("QWORD") << QStringLiteral("DWORD") << QStringLiteral("WORD")
             << QStringLiteral("BYTE") << QStringLiteral("MC") << QStringLiteral("MR") << QStringLiteral("M+")
             << QStringLiteral("M-") << QStringLiteral("MS");
    } else if (m_memoryItems.isEmpty()) {
        // With nothing stored, Windows greys out MC and MR.
        list << QStringLiteral("MC") << QStringLiteral("MR");
    }
    return list;
}

// ---------------------------------------------------------------------------
// The state machine (CCalcEngine::ProcessCommandWorker, integer mode only)

void ProgrammerEngine::processCommand(int op)
{
    processCommandWorker(op);
}

void ProgrammerEngine::handleErrorCommand(int op)
{
    // The command is treated as if it never happened.
    if (!isGuiSettingOpCode(op))
        m_nTempCom = m_nLastCom;
}

void ProgrammerEngine::processCommandWorker(int op)
{
    if (!isGuiSettingOpCode(op)) {
        m_nLastCom = m_nTempCom;
        m_nTempCom = op;
    }

    // Any key after "=" removes the finished expression from the small line.
    if (!m_bNoPrevEqu)
        clearExpressionDisplay();

    if (m_bError) {
        if (op == IDC_CLEAR) {
            // handled normally below
        } else if (op == IDC_CENTR) {
            op = IDC_CLEAR; // CE acts as C in error
        } else {
            handleErrorCommand(op);
            return;
        }
    }

    // Leave typing mode on anything that uses the typed number.
    if (m_bRecord) {
        if (isBinOpCode(op) || isUnaryOpCode(op) || inRange(op, IDC_FE, IDC_MMINUS) || inRange(op, IDC_OPENP, IDC_CLOSEP)
            || inRange(op, IDM_HEX, IDM_BIN) || inRange(op, IDM_QWORD, IDM_BYTE) || inRange(op, IDM_DEG, IDM_GRAD)
            || inRange(op, IDC_BINEDITSTART, IDC_BINEDITEND) || op == IDC_INV || (op == IDC_SIGN && m_radix != 10)) {
            m_bRecord = false;
            m_currentVal = inputValue();
            displayNum();
        }
    } else if (isDigitOpCode(op) || op == IDC_PNT) {
        // A digit the radix does not have changes nothing.
        if (isDigitOpCode(op) && op - IDC_0 >= m_radix) {
            handleErrorCommand(op);
            return;
        }
        if (m_nLastCom == IDC_CLOSEP) {
            // "(8)2" means "(8) × 2". It is the × key, as for "2(", so what
            // waits before the bracket keeps its place: 1 + (2) 3 = is 7. The
            // ")" has just given back a place on the precedence stack, so ×
            // always finds one.
            processCommand(IDC_MUL);
            if (m_bError)
                return;
            m_nLastCom = IDC_MUL;
            m_nTempCom = op;
        }
        m_bRecord = true;
        m_input.clear();
        checkAndAddLastBinOpToHistory();
    }

    if (isDigitOpCode(op)) {
        const int value = op - IDC_0;
        if (value >= m_radix) {
            handleErrorCommand(op);
            return;
        }
        if (!tryAddDigit(value)) {
            handleErrorCommand(op);
            return;
        }
        displayNum();
        return;
    }

    // An operator that has to park the one waiting takes a place on the
    // precedence stack.
    const auto needsPlace = [this](int next) { return m_bChangeOp && precedenceOf(next) > precedenceOf(m_nOpCode); };

    if (isBinOpCode(op)) {
        // Pressing another operator right after one replaces it.
        if (isBinOpCode(m_nLastCom)) {
            bool precedenceInversionToHigher = false;
            m_nOpCode = op;
            if (m_nPrevOpCode != 0) {
                const int prev = precedenceOf(m_nPrevOpCode);
                const int last = precedenceOf(m_nLastCom);
                const int now = precedenceOf(m_nOpCode);
                if (last <= prev && now > prev) {
                    precedenceInversionToHigher = true;
                    m_nPrevOpCode = 0;
                }
            }
            changeLastBinaryOp(m_nOpCode, precedenceInversionToHigher);
            return;
        }

        // An operator that would need one more place on a full precedence
        // stack is refused as a whole, as in CalcEngine.
        if (needsPlace(op) && m_precedenceOpCount >= MaxPrecedenceDepth) {
            handleErrorCommand(op);
            return;
        }

        if (!operandAddedToHistory())
            addOperandToHistory(m_numberString, m_currentVal);

        if (m_bChangeOp) {
            for (;;) {
                const int nx = precedenceOf(op);
                const int ni = precedenceOf(m_nOpCode);
                if (nx > ni) {
                    // The new operator binds tighter: park the pending one.
                    if (m_precedenceOpCount < MaxPrecedenceDepth) {
                        m_precedenceVals[m_precedenceOpCount] = m_lastVal;
                        m_nPrecOp[m_precedenceOpCount] = m_nOpCode;
                        pushLastOperandStart();
                    } else {
                        m_precedenceOpCount = MaxPrecedenceDepth - 1;
                        handleErrorCommand(op);
                    }
                    ++m_precedenceOpCount;
                    break;
                }
                m_currentVal = doOperation(m_nOpCode, m_currentVal, m_lastVal);
                m_nPrevOpCode = m_nOpCode;
                if (!m_bError)
                    displayNum();
                if (m_precedenceOpCount != 0 && m_nPrecOp[m_precedenceOpCount - 1]) {
                    --m_precedenceOpCount;
                    m_nOpCode = m_nPrecOp[m_precedenceOpCount];
                    m_lastVal = m_precedenceVals[m_precedenceOpCount];
                    if (ni <= precedenceOf(m_nOpCode))
                        enclosePrecedenceInversionBrackets();
                    popLastOperandStart();
                    continue;
                }
                break;
            }
        }

        m_lastVal = m_currentVal;
        m_nOpCode = op;
        addBinaryOpToHistory(m_nOpCode);
        m_bNoPrevEqu = m_bChangeOp = true;
        return;
    }

    if (isUnaryOpCode(op)) {
        // "5 + NOT" works on the 5, as "5 + =" does.
        if (isBinOpCode(m_nLastCom))
            m_currentVal = m_lastVal;
        if (!operandAddedToHistory())
            addOperandToHistory(m_numberString, m_currentVal);
        addUnaryOpToHistory(op);
        m_currentVal = unaryFunction(op, m_currentVal);
        if (m_bError)
            return;
        displayNum();
        return;
    }

    if (inRange(op, IDC_BINEDITSTART, IDC_BINEDITEND)) {
        if (isBinOpCode(m_nLastCom))
            m_currentVal = m_lastVal;
        checkAndAddLastBinOpToHistory();
        const int bit = op - IDC_BINEDITSTART;
        if (bit < m_wordBits) {
            m_currentVal = (m_currentVal & mask()) ^ (quint64(1) << bit);
            displayNum();
        }
        return;
    }

    switch (op) {
    case IDC_CLEAR:
        if (!m_bChangeOp)
            checkAndAddLastBinOpToHistory(false);
        m_lastVal = 0;
        m_bChangeOp = false;
        m_openParenCount = 0;
        m_precedenceOpCount = m_nTempCom = m_nLastCom = m_nOpCode = 0;
        m_nPrevOpCode = 0;
        m_bNoPrevEqu = true;
        m_carryBit = 0;
        clearExpressionDisplay();
        reinitHistory();
        clearTemporaryValues();
        break;

    case IDC_CENTR:
        clearTemporaryValues();
        break;

    case IDC_BACK:
        // Only a number being typed can lose its last digit.
        if (m_bRecord) {
            inputBackspace();
            displayNum();
        } else {
            handleErrorCommand(op);
        }
        break;

    case IDC_EQU:
        // "=" closes every open parenthesis first.
        while (m_openParenCount > 0) {
            if (m_bError)
                break;
            const int before = m_openParenCount;
            m_nTempCom = m_nLastCom;
            processCommand(IDC_CLOSEP);
            m_nLastCom = m_nTempCom;
            m_nTempCom = op;
            // A refused ")" must not keep "=" here forever.
            if (m_openParenCount == before)
                break;
        }
        if (!m_bNoPrevEqu)
            m_lastVal = m_currentVal;
        if (isBinOpCode(m_nLastCom))
            m_currentVal = m_lastVal; // "5 + =" is 5 + 5
        if (!operandAddedToHistory())
            addOperandToHistory(m_numberString, m_currentVal);
        resolveHighestPrecedenceOperation();
        while (m_precedenceOpCount > 0) {
            --m_precedenceOpCount;
            m_nOpCode = m_nPrecOp[m_precedenceOpCount];
            m_lastVal = m_precedenceVals[m_precedenceOpCount];
            if (precedenceOf(m_nPrevOpCode) <= precedenceOf(m_nOpCode))
                enclosePrecedenceInversionBrackets();
            popLastOperandStart();
            m_bNoPrevEqu = true;
            resolveHighestPrecedenceOperation();
        }
        if (!m_bError) {
            completeEquation();
            m_lastVal = m_currentVal;
            m_nPrevOpCode = 0;
            m_precedenceOpCount = 0;
        }
        m_bChangeOp = false;
        break;

    case IDC_OPENP:
    case IDC_CLOSEP: {
        // "5(" means "5 × (".
        const bool times = op == IDC_OPENP && endsANumber(m_nLastCom);
        // Only "(" needs a place on the precedence stack (its mark), and one
        // more when its × parks an operator; ")" only takes from it, so a
        // full stack never refuses it.
        if ((m_openParenCount >= MaxPrecedenceDepth && op == IDC_OPENP) || (!m_openParenCount && op != IDC_OPENP)
            || (op == IDC_OPENP
                && m_precedenceOpCount + (times && needsPlace(IDC_MUL) ? 1 : 0) >= MaxPrecedenceDepth)) {
            handleErrorCommand(op);
            break;
        }
        if (op == IDC_OPENP) {
            if (times)
                processCommand(IDC_MUL);
            checkAndAddLastBinOpToHistory();
            addOpenBraceToHistory();
            m_parenVals[m_openParenCount] = m_lastVal;
            m_nOp[m_openParenCount++] = m_bChangeOp ? m_nOpCode : 0;
            if (m_precedenceOpCount < MaxPrecedenceDepth)
                m_nPrecOp[m_precedenceOpCount++] = 0; // marks where this parenthesis starts
            m_lastVal = 0;
            if (isBinOpCode(m_nLastCom)) {
                // "1 + (" starts the inner expression at 0, "1 + 3 (" at 3.
                m_currentVal = 0;
            }
            m_nTempCom = 0;
            m_nOpCode = 0;
            m_bChangeOp = false;
        } else {
            if (isBinOpCode(m_nLastCom))
                m_currentVal = m_lastVal;
            if (!operandAddedToHistory())
                addOperandToHistory(m_numberString, m_currentVal);
            m_currentVal = doOperation(m_nOpCode, m_currentVal, m_lastVal);
            m_nPrevOpCode = m_nOpCode;
            // Resolve everything parked since the matching "(".
            for (m_nOpCode = m_precedenceOpCount > 0 ? m_nPrecOp[--m_precedenceOpCount] : 0; m_nOpCode;
                 m_nOpCode = m_precedenceOpCount > 0 ? m_nPrecOp[--m_precedenceOpCount] : 0) {
                if (precedenceOf(m_nPrevOpCode) <= precedenceOf(m_nOpCode))
                    enclosePrecedenceInversionBrackets();
                popLastOperandStart();
                m_lastVal = m_precedenceVals[m_precedenceOpCount];
                m_currentVal = doOperation(m_nOpCode, m_currentVal, m_lastVal);
                m_nPrevOpCode = m_nOpCode;
            }
            addCloseBraceToHistory();
            m_openParenCount -= 1;
            m_lastVal = m_parenVals[m_openParenCount];
            m_nOpCode = m_nOp[m_openParenCount];
            m_bChangeOp = m_nOpCode != 0;
        }
        if (!m_bError)
            displayNum();
        break;
    }

    case IDM_HEX:
    case IDM_DEC:
    case IDM_OCT:
    case IDM_BIN: {
        static const int radixes[] = {16, 10, 8, 2};
        setRadixAndWidth(radixes[op - IDM_HEX], -1);
        updateHistoryExpression();
        break;
    }

    case IDM_QWORD:
    case IDM_DWORD:
    case IDM_WORD:
    case IDM_BYTE: {
        if (m_bRecord) {
            m_currentVal = inputValue();
            m_bRecord = false;
        }
        static const int widths[] = {64, 32, 16, 8};
        setRadixAndWidth(-1, widths[op - IDM_QWORD]);
        // The line shows its numbers as they count now: FF of a BYTE is
        // FFFF FFFF FFFF FFFF in QWORD, 200 is −56 in BYTE. (Windows leaves
        // them, and "FF + 1 =" shows 0.)
        updateHistoryExpression();
        break;
    }

    case IDC_SIGN:
        if (m_bRecord) {
            // Typing in decimal: the sign belongs to the number being typed.
            // Without one it is as if the key had not been pressed.
            if (!m_input.isEmpty() && tryToggleSign())
                displayNum();
            else
                handleErrorCommand(op);
            break;
        }
        if (isBinOpCode(m_nLastCom))
            m_currentVal = m_lastVal;
        if (!operandAddedToHistory())
            addOperandToHistory(m_numberString, m_currentVal);
        m_currentVal = (quint64(0) - m_currentVal) & mask();
        displayNum();
        addUnaryOpToHistory(IDC_SIGN);
        break;

    case IDC_RECALL:
        // A finished NOT(5) or (2 + 3) becomes its entry with its own value
        // first, as in CalcEngine.
        checkAndAddLastBinOpToHistory();
        m_currentVal = m_memoryValue;
        displayNum();
        break;

    case IDC_MPLUS:
        m_memoryValue = signExtended(m_memoryValue + m_currentVal);
        break;

    case IDC_MMINUS:
        m_memoryValue = signExtended(m_memoryValue - m_currentVal);
        break;

    case IDC_STORE:
    case IDC_MCLEAR:
        m_memoryValue = op == IDC_STORE ? signExtended(m_currentVal) : 0;
        break;

    default:
        break;
    }
}

void ProgrammerEngine::clearTemporaryValues()
{
    m_input.clear();
    m_bRecord = true;
    checkAndAddLastBinOpToHistory();
    displayNum();
    m_bError = false;
}

void ProgrammerEngine::resolveHighestPrecedenceOperation()
{
    if (m_nOpCode) {
        // The first "=" remembers the right operand; further "=" presses
        // repeat the operation with it ("5 Lsh 2 = =" is 80).
        if (m_bNoPrevEqu) {
            m_holdVal = m_currentVal;
        } else {
            m_currentVal = m_holdVal;
            displayNum();
            addBinaryOpToHistory(m_nOpCode, false);
            addOperandToHistory(m_numberString, m_currentVal);
        }
        m_currentVal = doOperation(m_nOpCode, m_currentVal, m_lastVal);
        m_nPrevOpCode = m_nOpCode;
        m_lastVal = m_currentVal;
        if (!m_bError)
            displayNum();
        m_bNoPrevEqu = false;
    } else if (!m_bError) {
        displayNum();
    }
}

void ProgrammerEngine::checkAndAddLastBinOpToHistory(bool addToHistory)
{
    if (m_bChangeOp) {
        // A unary result or recalled value is being replaced by a new
        // operand: drop it from the expression ("1 + NOT(4)" then "5").
        if (operandAddedToHistory())
            removeLastOperandFromHistory();
    } else if (operandAddedToHistory() && !m_bError) {
        if ((isUnaryOpCode(m_nLastCom) || m_nLastCom == IDC_SIGN || m_nLastCom == IDC_CLOSEP) && m_openParenCount == 0) {
            if (addToHistory) {
                completeHistoryLine();
                // "NOT(5)" goes with its number when a new one starts.
                clearExpressionDisplay();
            }
        } else {
            removeLastOperandFromHistory();
        }
    }
}

// Re-renders the main number (CCalcEngine::DisplayNum).
void ProgrammerEngine::displayNum()
{
    if (m_bRecord) {
        m_numberString = (m_input.negative ? QStringLiteral("-") : QString())
            + (m_input.isEmpty() ? QStringLiteral("0") : m_input.digits);
    } else {
        // Integer mode truncates every result to the word size here, so
        // 5 ÷ 2 × 2 gives 4. The value is held sign-extended to 64 bits, and
        // so is every number taken from it (the first operand, the operand
        // "=" repeats, what waits before a bracket, the memory): the −100 of
        // "−100 +" is still −100 after a switch to a larger word.
        m_currentVal = signExtended(m_currentVal);
        m_numberString = valueString(m_currentVal, m_radix);
    }
    m_primaryText = groupDigits(m_numberString, m_radix);
}

void ProgrammerEngine::displayError(int errorCode)
{
    m_primaryText = errorText(errorCode);
    m_bError = true;
}

QString ProgrammerEngine::errorText(int code) const
{
    switch (code) {
    case ErrDivideByZero:
        return tr("Cannot divide by zero");
    case ErrIndefinite:
        return tr("Result is undefined");
    default:
        return tr("Result not defined");
    }
}

// CCalcEngine::SetRadixTypeAndNumWidth: -1 keeps the current radix or width.
void ProgrammerEngine::setRadixAndWidth(int radix, int bits)
{
    // A negative value keeps its sign across a word size change: -1 in BYTE
    // (FF) becomes -1 in QWORD (FFFF FFFF FFFF FFFF), so the old top bit is
    // extended before the new width truncates.
    m_currentVal = signExtended(m_currentVal);
    if (radix > 0)
        m_radix = radix;
    if (bits > 0)
        m_wordBits = bits;
    displayNum();
}

quint64 ProgrammerEngine::doOperation(int op, quint64 lhs, quint64 rhs)
{
    // As in Windows, `rhs` is the left operand (the value before the
    // operator) and `lhs` the right one (the value typed after it).
    const quint64 chop = mask();
    lhs &= chop;
    rhs &= chop;
    quint64 result = lhs;
    switch (op) {
    case IDC_AND:
        result = lhs & rhs;
        break;
    case IDC_OR:
        result = lhs | rhs;
        break;
    case IDC_XOR:
        result = lhs ^ rhs;
        break;
    case IDC_NAND:
        result = (lhs & rhs) ^ chop;
        break;
    case IDC_NOR:
        result = (lhs | rhs) ^ chop;
        break;
    case IDC_LSHF:
        // Shifting by the word size or more has no defined result.
        if (lhs >= quint64(m_wordBits)) {
            displayError(ErrNoResult);
            return lhs;
        }
        result = rhs << lhs;
        break;
    case IDC_RSHF: {
        if (lhs >= quint64(m_wordBits)) {
            displayError(ErrNoResult);
            return lhs;
        }
        // Arithmetic shift: the sign bit fills in from the left.
        result = rhs >> lhs;
        if (isNegative(rhs))
            result |= (chop >> lhs) ^ chop;
        break;
    }
    case IDC_RSHFL:
        if (lhs >= quint64(m_wordBits)) {
            displayError(ErrNoResult);
            return lhs;
        }
        result = rhs >> lhs;
        break;
    case IDC_ADD:
        result = rhs + lhs;
        break;
    case IDC_SUB:
        result = rhs - lhs;
        break;
    case IDC_MUL:
        result = rhs * lhs;
        break;
    case IDC_DIV:
    case IDC_MOD: {
        // Divide the magnitudes and put the sign back, so the quotient
        // truncates toward zero (-7 ÷ 2 = -3) and the remainder takes the
        // sign of the dividend (-7 mod 3 = -1).
        quint64 numerator = rhs;
        quint64 denominator = lhs;
        int numeratorSign = 1;
        int denominatorSign = 1;
        if (isNegative(numerator)) {
            numerator = (numerator ^ chop) + 1; // at most 2^(bits-1), always fits
            numeratorSign = -1;
        }
        if (isNegative(denominator)) {
            denominator = (denominator ^ chop) + 1;
            denominatorSign = -1;
        }
        if (denominator == 0) {
            // Windows: 0 ÷ 0 and anything mod 0 are "undefined".
            displayError(op == IDC_DIV && numerator != 0 ? ErrDivideByZero : ErrIndefinite);
            return lhs;
        }
        if (op == IDC_DIV) {
            result = numerator / denominator;
            if (numeratorSign * denominatorSign == -1)
                result = quint64(0) - result;
        } else {
            result = numerator % denominator;
            if (numeratorSign == -1)
                result = quint64(0) - result;
        }
        break;
    }
    default:
        break;
    }
    return result & chop;
}

quint64 ProgrammerEngine::unaryFunction(int op, quint64 value)
{
    const quint64 chop = mask();
    value &= chop;
    switch (op) {
    case IDC_COM:
        return value ^ chop;
    case IDC_ROL:
    case IDC_ROLC: {
        const quint64 msb = (value >> (m_wordBits - 1)) & 1;
        quint64 bits = value << 1;
        if (op == IDC_ROL) {
            bits |= msb;
        } else {
            bits |= m_carryBit;
            m_carryBit = msb;
        }
        return bits & chop;
    }
    case IDC_ROR:
    case IDC_RORC: {
        const quint64 lsb = value & 1;
        quint64 bits = value >> 1;
        if (op == IDC_ROR) {
            bits |= lsb << (m_wordBits - 1);
        } else {
            bits |= m_carryBit << (m_wordBits - 1);
            m_carryBit = lsb;
        }
        return bits & chop;
    }
    default:
        return value;
    }
}

// ---------------------------------------------------------------------------
// Typed input (CalcInput in integer mode)

QString ProgrammerEngine::maxDecimalString() const
{
    switch (m_wordBits) {
    case 32:
        return QStringLiteral("2147483647");
    case 16:
        return QStringLiteral("32767");
    case 8:
        return QStringLiteral("127");
    default:
        return QStringLiteral("9223372036854775807");
    }
}

// How many digits always fit (CCalcEngine::UpdateMaxIntDigits); one more is
// sometimes allowed, see tryAddDigit().
int ProgrammerEngine::maxIntDigits() const
{
    switch (m_radix) {
    case 10:
        return maxDecimalString().size() - 1;
    case 16:
        return m_wordBits / 4;
    case 8:
        return m_wordBits / 3;
    default:
        return m_wordBits;
    }
}

bool ProgrammerEngine::tryAddDigit(int value)
{
    const QChar digit = value < 10 ? QChar('0' + value) : QChar('A' + value - 10);
    const int maxCount = maxIntDigits();
    if (m_input.isEmpty() && value == 0)
        return true; // leading zeros are ignored
    if (m_input.digits.size() < maxCount) {
        m_input.digits += digit;
        return true;
    }
    if (m_input.digits.size() == maxCount) {
        bool allowExtraDigit = false;
        if (m_radix == 8) {
            switch (m_wordBits % 3) {
            case 1: // 16 and 64 bits: 6 or 22 digits when the first is 1
                allowExtraDigit = m_input.digits.front() == QLatin1Char('1');
                break;
            case 2: // 8 and 32 bits: 3 or 11 digits when the first is 3 or less
                allowExtraDigit = m_input.digits.front() <= QLatin1Char('3');
                break;
            }
        } else if (m_radix == 10) {
            // The last digit may be added while the number stays within the
            // signed range (one more for a negative number).
            const QString maxStr = maxDecimalString();
            if (m_input.digits.size() < maxStr.size()) {
                const int cmp = QString::compare(m_input.digits, maxStr.left(m_input.digits.size()));
                if (cmp < 0) {
                    allowExtraDigit = true;
                } else if (cmp == 0) {
                    const QChar lastChar = maxStr.at(m_input.digits.size());
                    if (digit <= lastChar)
                        allowExtraDigit = true;
                    else if (m_input.negative && digit.unicode() <= lastChar.unicode() + 1)
                        allowExtraDigit = true;
                }
            }
        }
        if (allowExtraDigit) {
            m_input.digits += digit;
            return true;
        }
    }
    return false;
}

bool ProgrammerEngine::tryToggleSign()
{
    if (m_input.isEmpty()) {
        m_input.negative = false; // zero is always positive
        return true;
    }
    // -128 fits a BYTE but 128 does not.
    if (m_input.negative) {
        const QString maxStr = maxDecimalString();
        if (m_input.digits.size() >= maxStr.size() && m_input.digits.back() > maxStr.back())
            return false;
    }
    m_input.negative = !m_input.negative;
    return true;
}

void ProgrammerEngine::inputBackspace()
{
    if (!m_input.digits.isEmpty()) {
        m_input.digits.chop(1);
        if (m_input.digits == QLatin1String("0"))
            m_input.digits.chop(1);
    }
    if (m_input.digits.isEmpty())
        m_input.clear();
}

quint64 ProgrammerEngine::inputValue() const
{
    quint64 value = 0;
    for (const QChar c : m_input.digits) {
        const int d = c.isDigit() ? c.digitValue() : c.unicode() - 'A' + 10;
        value = value * quint64(m_radix) + quint64(d);
    }
    if (m_input.negative)
        value = quint64(0) - value;
    return value & mask();
}

// ---------------------------------------------------------------------------
// Expression line (CHistoryCollector). Positions are token indices, exactly
// as in Windows, including its habit of not shifting stored indices when a
// token is inserted in front of them.

void ProgrammerEngine::reinitHistory()
{
    m_lastOpStartIndex = -1;
    m_lastBinOpStartIndex = -1;
    m_curOperandIndex = 0;
    m_bLastOpndBrace = false;
    m_tokens.clear();
}

int ProgrammerEngine::addToken(const QString &text, bool operand, quint64 value)
{
    m_tokens.append(Token{text, operand, value});
    return m_tokens.size() - 1;
}

void ProgrammerEngine::insertToken(const QString &text, int index)
{
    m_tokens.insert(qBound(0, index, int(m_tokens.size())), Token{text, false, 0});
}

void ProgrammerEngine::truncateTokens(int index)
{
    if (index >= 0 && index < m_tokens.size())
        m_tokens.resize(index);
}

void ProgrammerEngine::addOperandToHistory(const QString &numberString, quint64 value, bool repetition)
{
    m_lastOpStartIndex = addToken(numberString, true, value);
    if (repetition)
        setExpressionDisplay();
    m_bLastOpndBrace = false;
    m_lastBinOpStartIndex = -1;
}

void ProgrammerEngine::removeLastOperandFromHistory()
{
    truncateTokens(m_lastOpStartIndex);
    setExpressionDisplay();
    m_lastOpStartIndex = -1;
}

void ProgrammerEngine::addBinaryOpToHistory(int op, bool noRepetition)
{
    m_lastBinOpStartIndex = addToken(QStringLiteral(" "));
    addToken(binaryOperatorText(op));
    addToken(QStringLiteral(" "));
    if (noRepetition)
        setExpressionDisplay();
    m_lastOpStartIndex = -1;
}

void ProgrammerEngine::changeLastBinaryOp(int op, bool precedenceInversionToHigher)
{
    truncateTokens(m_lastBinOpStartIndex);
    if (precedenceInversionToHigher)
        enclosePrecedenceInversionBrackets();
    addBinaryOpToHistory(op);
}

void ProgrammerEngine::pushLastOperandStart(int index)
{
    const int start = index == -1 ? m_lastOpStartIndex : index;
    if (m_curOperandIndex < MaxPrecedenceDepth)
        m_operandIndices[m_curOperandIndex++] = start;
}

void ProgrammerEngine::popLastOperandStart()
{
    if (m_curOperandIndex > 0)
        m_lastOpStartIndex = m_operandIndices[--m_curOperandIndex];
}

void ProgrammerEngine::addOpenBraceToHistory()
{
    const int start = addToken(QStringLiteral("("));
    pushLastOperandStart(start);
    setExpressionDisplay();
    m_lastBinOpStartIndex = -1;
}

void ProgrammerEngine::addCloseBraceToHistory()
{
    addToken(QStringLiteral(")"));
    setExpressionDisplay();
    popLastOperandStart();
    m_lastBinOpStartIndex = -1;
    m_bLastOpndBrace = true;
}

void ProgrammerEngine::enclosePrecedenceInversionBrackets()
{
    const int start = m_curOperandIndex > 0 ? m_operandIndices[m_curOperandIndex - 1] : 0;
    insertToken(QStringLiteral("("), start);
    addToken(QStringLiteral(")"));
}

void ProgrammerEngine::addUnaryOpToHistory(int op)
{
    // Turns the last operand x into "NOT(x)"; an operand that already ends
    // in a parenthesis gets no second pair: "NOT(5 + 3)".
    QString text = unaryOperatorText(op);
    if (!m_bLastOpndBrace)
        text += QLatin1Char('(');
    insertToken(text, m_lastOpStartIndex);
    if (!m_bLastOpndBrace)
        addToken(QStringLiteral(")"));
    setExpressionDisplay();
    m_bLastOpndBrace = false;
    m_lastBinOpStartIndex = -1;
}

void ProgrammerEngine::completeHistoryLine()
{
    // Programmer mode keeps no history list; Windows only starts a new
    // expression here and leaves the shown line alone. Since 0.12.0 the
    // finished calculation goes into the tab shown (ModeSheets).
    const QString expression = expressionText();
    if (!m_bError && !expression.isEmpty()) {
        // As the display shows it: binary padded to whole groups of four.
        const QString result = groupDigits(valueString(m_currentVal, m_radix), m_radix);
        emit calculationDone(expression, m_radix == 2 ? padBinary(result) : result);
    }
    reinitHistory();
}

void ProgrammerEngine::completeEquation()
{
    addToken(QStringLiteral("="));
    setExpressionDisplay();
    completeHistoryLine();
}

void ProgrammerEngine::updateHistoryExpression()
{
    if (m_tokens.isEmpty())
        return;
    for (Token &token : m_tokens) {
        if (token.operand)
            token.text = valueString(token.value, m_radix);
    }
    setExpressionDisplay();
}

void ProgrammerEngine::setExpressionDisplay()
{
    m_shownExpression = expressionText();
}

QString ProgrammerEngine::expressionText() const
{
    QString text;
    for (const Token &token : std::as_const(m_tokens)) {
        if (token.text == QLatin1String("=") && !token.operand)
            text += QLatin1Char(' ');
        text += token.text;
    }
    // Windows writes "5 + " while the right operand is missing; the line is
    // shown trimmed ("5 +").
    while (text.endsWith(QLatin1Char(' ')))
        text.chop(1);
    return text;
}

void ProgrammerEngine::clearExpressionDisplay()
{
    m_shownExpression.clear();
}

QString ProgrammerEngine::binaryOperatorText(int op) const
{
    // Windows's engine strings; in programmer mode Mod is written "%".
    switch (op) {
    case IDC_AND:
        return QStringLiteral("AND");
    case IDC_OR:
        return QStringLiteral("OR");
    case IDC_XOR:
        return QStringLiteral("XOR");
    case IDC_NAND:
        return QStringLiteral("NAND");
    case IDC_NOR:
        return QStringLiteral("NOR");
    case IDC_LSHF:
        return QStringLiteral("Lsh");
    case IDC_RSHF:
    case IDC_RSHFL:
        return QStringLiteral("Rsh");
    case IDC_DIV:
        return QStringLiteral("÷");
    case IDC_MUL:
        return QStringLiteral("×");
    case IDC_ADD:
        return QStringLiteral("+");
    case IDC_SUB:
        return kMinus;
    case IDC_MOD:
        return QStringLiteral("%");
    default:
        return QString();
    }
}

QString ProgrammerEngine::unaryOperatorText(int op) const
{
    switch (op) {
    case IDC_COM:
        return QStringLiteral("NOT");
    case IDC_ROL:
    case IDC_ROLC:
        return QStringLiteral("RoL");
    case IDC_ROR:
    case IDC_RORC:
        return QStringLiteral("RoR");
    case IDC_SIGN:
        return QStringLiteral("negate");
    default:
        return QString();
    }
}

// ---------------------------------------------------------------------------
// Number formatting

quint64 ProgrammerEngine::mask() const
{
    return m_wordBits >= 64 ? ~quint64(0) : (quint64(1) << m_wordBits) - 1;
}

bool ProgrammerEngine::isNegative(quint64 value) const
{
    return (value >> (m_wordBits - 1)) & 1;
}

quint64 ProgrammerEngine::signExtended(quint64 value) const
{
    return isNegative(value) ? value | ~mask() : value & mask();
}

// CCalcEngine::GetStringForDisplay: signed in decimal, the bare two's
// complement bit pattern in the other radixes, upper-case, no grouping.
QString ProgrammerEngine::valueString(quint64 value, int radix) const
{
    value &= mask();
    if (radix == 10 && isNegative(value)) {
        // At most 2^(bits-1), which fits even for the most negative QWORD.
        const quint64 magnitude = (value ^ mask()) + 1;
        return QStringLiteral("-") + QString::number(magnitude);
    }
    return QString::number(value, radix).toUpper();
}

// CCalcEngine::GroupDigitsPerRadix: "," every three in decimal, a space every
// three in octal and every four in hexadecimal and binary.
QString ProgrammerEngine::groupDigits(const QString &number, int radix)
{
    if (number.isEmpty())
        return number;
    QString sign;
    QString digits = number;
    if (digits.startsWith(QLatin1Char('-'))) {
        sign = QStringLiteral("-");
        digits.remove(0, 1);
    }
    const QChar separator = radix == 10 ? QLatin1Char(',') : QLatin1Char(' ');
    const int group = (radix == 10 || radix == 8) ? 3 : 4;
    QString result;
    int count = 0;
    for (int i = digits.size() - 1; i >= 0; --i) {
        result.prepend(digits.at(i));
        if (++count % group == 0 && i > 0)
            result.prepend(separator);
    }
    return sign + result;
}

// The Windows view model pads binary with leading zeros to whole nibbles:
// 10100 is shown as "0001 0100".
QString ProgrammerEngine::padBinary(const QString &grouped)
{
    if (grouped.isEmpty() || grouped == QLatin1String("0"))
        return grouped;
    int length = 0;
    for (const QChar c : grouped) {
        if (c != QLatin1Char(' '))
            ++length;
    }
    const int pad = (4 - length % 4) % 4;
    return QString(pad, QLatin1Char('0')) + grouped;
}

// ---------------------------------------------------------------------------
// Memory (CalculatorManager's memory list driving the engine's memory slot)

void ProgrammerEngine::runMemory(const QString &command, int index)
{
    if (command != QLatin1String("MR"))
        ++m_stateRevision;
    if (command == QLatin1String("MS")) {
        processCommand(IDC_STORE);
        m_memoryItems.prepend(m_memoryValue);
        if (m_memoryItems.size() > MaxMemoryItems)
            m_memoryItems.resize(MaxMemoryItems);
        return;
    }
    if (command == QLatin1String("MC")) {
        if (index < 0) {
            m_memoryItems.clear();
            processCommand(IDC_MCLEAR);
        } else {
            memoryClearItem(index);
        }
        return;
    }
    const int slot = index < 0 ? 0 : index;
    if (command == QLatin1String("MR")) {
        if (slot >= m_memoryItems.size())
            return;
        m_memoryValue = m_memoryItems.at(slot);
        processCommand(IDC_RECALL);
        return;
    }
    if (command == QLatin1String("M+")) {
        if (m_memoryItems.isEmpty()) {
            runMemory(QStringLiteral("MS"), -1);
            return;
        }
        if (slot >= m_memoryItems.size())
            return;
        m_memoryValue = m_memoryItems.at(slot);
        processCommand(IDC_MPLUS);
        m_memoryItems[slot] = m_memoryValue;
        return;
    }
    if (command == QLatin1String("M-")) {
        if (m_memoryItems.isEmpty()) {
            // Windows stores x and subtracts it twice to get -x.
            runMemory(QStringLiteral("MS"), -1);
            runMemory(QStringLiteral("M-"), 0);
            runMemory(QStringLiteral("M-"), 0);
            return;
        }
        if (slot >= m_memoryItems.size())
            return;
        m_memoryValue = m_memoryItems.at(slot);
        processCommand(IDC_MMINUS);
        m_memoryItems[slot] = m_memoryValue;
        return;
    }
}

QJsonObject ProgrammerEngine::saveState() const
{
    // Bit patterns in hexadecimal, so no word size or sign is needed to read
    // them back.
    QJsonArray memory;
    for (const quint64 item : std::as_const(m_memoryItems))
        memory.append(QString::number(item, 16));
    return {{QStringLiteral("memory"), memory}};
}

void ProgrammerEngine::restoreState(const QJsonObject &state)
{
    m_memoryItems.clear();
    const QJsonArray memory = state.value(QStringLiteral("memory")).toArray();
    for (const QJsonValue &item : memory) {
        if (m_memoryItems.size() >= MaxMemoryItems)
            break;
        bool ok = false;
        const quint64 value = item.toString().toULongLong(&ok, 16);
        // Kept whole: valueString() cuts it to the word size shown.
        if (ok)
            m_memoryItems.append(value);
    }
    // Taking the saved state back is no change worth saving again.
    ++m_stateRevision;
    m_publishedStateRevision = m_stateRevision;
    publish();
}

void ProgrammerEngine::memoryClearItem(int index)
{
    if (index >= 0 && index < m_memoryItems.size())
        m_memoryItems.removeAt(index);
}

// ---------------------------------------------------------------------------

void ProgrammerEngine::publish()
{
    const QString display = (m_radix == 2 && !m_bError) ? padBinary(m_primaryText) : m_primaryText;
    if (display != m_display) {
        m_display = display;
        emit displayChanged();
    }
    if (m_shownExpression != m_expression) {
        m_expression = m_shownExpression;
        emit expressionChanged();
    }
    if (m_bError != m_error) {
        m_error = m_bError;
        emit errorChanged();
    }

    // The four radix lines show the number being typed or the result; while
    // an error is shown they are empty, as in Windows.
    const quint64 value = m_bRecord ? inputValue() : (m_currentVal & mask());
    const QString hex = m_bError ? QString() : groupDigits(valueString(value, 16), 16);
    const QString dec = m_bError ? QString() : groupDigits(valueString(value, 10), 10);
    const QString oct = m_bError ? QString() : groupDigits(valueString(value, 8), 8);
    const QString bin = m_bError ? QString() : padBinary(groupDigits(valueString(value, 2), 2));
    if (hex != m_hex) {
        m_hex = hex;
        emit hexChanged();
    }
    if (dec != m_dec) {
        m_dec = dec;
        emit decChanged();
    }
    if (oct != m_oct) {
        m_oct = oct;
        emit octChanged();
    }
    if (bin != m_bin) {
        m_bin = bin;
        emit binChanged();
    }

    QVariantList bits;
    bits.reserve(m_wordBits);
    for (int i = 0; i < m_wordBits; ++i)
        bits.append(bool((value >> i) & 1));
    if (bits != m_bits) {
        m_bits = bits;
        emit bitsChanged();
    }

    const bool inputEmpty = m_input.isEmpty() && (m_numberString.isEmpty() || m_numberString == QLatin1String("0"));
    if (inputEmpty != m_inputEmpty) {
        m_inputEmpty = inputEmpty;
        emit inputEmptyChanged();
    }

    if (m_openParenCount != m_publishedOpenParens) {
        m_publishedOpenParens = m_openParenCount;
        emit openParensChanged();
    }
    if (m_radix != m_publishedRadix) {
        m_publishedRadix = m_radix;
        emit radixChanged();
    }
    if (m_wordBits != m_publishedWordBits) {
        m_publishedWordBits = m_wordBits;
        emit wordSizeChanged();
    }

    // Memory is listed in the current radix and word size, grouped but not
    // padded, like Windows's memory pane.
    QVariantList memory;
    for (const quint64 item : std::as_const(m_memoryItems))
        memory.append(groupDigits(valueString(item, m_radix), m_radix));
    if (memory != m_memoryStrings) {
        m_memoryStrings = memory;
        emit memoryChanged();
    }

    const QStringList disabled = computeDisabledCommands();
    if (disabled != m_disabledCommands) {
        m_disabledCommands = disabled;
        emit disabledCommandsChanged();
    }
    if (m_stateRevision != m_publishedStateRevision) {
        m_publishedStateRevision = m_stateRevision;
        emit stateChanged();
    }
}
