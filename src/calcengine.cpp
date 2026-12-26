#include "calcengine.h"
#include "numbertext.h"

#include <QHash>
#include <QJsonArray>
#include <QRegularExpression>
#include <QVariantMap>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>

namespace {

// Command ids, with the same numbers as Windows's Command.h, so the range
// checks below read exactly like the original code.
constexpr int IDC_SIGN = 80;
constexpr int IDC_CLEAR = 81;
constexpr int IDC_CENTR = 82;
constexpr int IDC_BACK = 83;
constexpr int IDC_PNT = 84;
constexpr int IDC_AND = 86; // binary operators run from IDC_AND to IDC_PWR
constexpr int IDC_DIV = 91;
constexpr int IDC_MUL = 92;
constexpr int IDC_ADD = 93;
constexpr int IDC_SUB = 94;
constexpr int IDC_MOD = 95;
constexpr int IDC_ROOT = 96;
constexpr int IDC_PWR = 97;
constexpr int IDC_CHOP = 98; // unary operators run from IDC_CHOP to IDC_PERCENT
constexpr int IDC_SIN = 102;
constexpr int IDC_COS = 103;
constexpr int IDC_TAN = 104;
constexpr int IDC_SINH = 105;
constexpr int IDC_COSH = 106;
constexpr int IDC_TANH = 107;
constexpr int IDC_LN = 108;
constexpr int IDC_LOG = 109;
constexpr int IDC_SQRT = 110;
constexpr int IDC_SQR = 111;
constexpr int IDC_CUB = 112;
constexpr int IDC_FAC = 113;
constexpr int IDC_REC = 114;
constexpr int IDC_DMS = 115;
constexpr int IDC_CUBEROOT = 116;
constexpr int IDC_POW10 = 117;
constexpr int IDC_PERCENT = 118;
constexpr int IDC_FE = 119;
constexpr int IDC_PI = 120;
constexpr int IDC_EQU = 121;
constexpr int IDC_MCLEAR = 122;
constexpr int IDC_RECALL = 123;
constexpr int IDC_STORE = 124;
constexpr int IDC_MPLUS = 125;
constexpr int IDC_MMINUS = 126;
constexpr int IDC_EXP = 127;
constexpr int IDC_OPENP = 128;
constexpr int IDC_CLOSEP = 129;
constexpr int IDC_0 = 130;
constexpr int IDC_9 = 139;
constexpr int IDC_F = 145;
constexpr int IDC_INV = 146;
constexpr int IDM_DEG = 321;
constexpr int IDM_RAD = 322;
constexpr int IDM_GRAD = 323;
constexpr int IDC_DEGREES = 324;
constexpr int IDC_SEC = 400;
constexpr int IDC_CSC = 402;
constexpr int IDC_COT = 404;
constexpr int IDC_SECH = 406;
constexpr int IDC_CSCH = 408;
constexpr int IDC_COTH = 410;
constexpr int IDC_POW2 = 412;
constexpr int IDC_ABS = 413;
constexpr int IDC_FLOOR = 414;
constexpr int IDC_CEIL = 415;
constexpr int IDC_UNARYEXTENDEDLAST = 417;
constexpr int IDC_LOGBASEY = 500;
constexpr int IDC_BINARYEXTENDEDLAST = 505;
constexpr int IDC_RAND = 600;
constexpr int IDC_EULER = 601;

bool inRange(int op, int low, int high) { return op >= low && op <= high; }
bool isBinOpCode(int op) { return inRange(op, IDC_AND, IDC_PWR) || inRange(op, IDC_LOGBASEY, IDC_BINARYEXTENDEDLAST); }
// →deg lies outside Windows's range test but is a function like →dms: a
// finished "degrees(1.3)" becomes its history entry too.
bool isUnaryOpCode(int op) {
    return inRange(op, IDC_CHOP, IDC_PERCENT) || inRange(op, IDC_SEC, IDC_UNARYEXTENDEDLAST) || op == IDC_DEGREES;
}
bool isDigitOpCode(int op) { return inRange(op, IDC_0, IDC_F); }

// Whether a "(" after this key follows a number, so that "2 (" means "2 × (".
// Windows's list has only digits, the point, functions and ")"; with that
// list the number shown after ±, π, e, rand and MR was dropped without a
// trace, −5 (2 + 3) = was 5.
bool endsANumber(int op) {
    switch (op) {
    case IDC_PNT:
    case IDC_CLOSEP:
    case IDC_SIGN:
    case IDC_PI:
    case IDC_EULER:
    case IDC_RAND:
    case IDC_RECALL:
        return true;
    default:
        return isDigitOpCode(op) || isUnaryOpCode(op);
    }
}

// Commands that only change a setting; Windows does not remember them as
// "the last command", so e.g. "5 + MS" still counts as ending with "+".
bool isGuiSettingOpCode(int op) {
    if (inRange(op, IDM_DEG, IDM_GRAD))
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

// Higher binds tighter (NPrecedenceOfOp in scicomm.cpp).
int precedenceOf(int op) {
    switch (op) {
    case IDC_ADD:
    case IDC_SUB:
        return 2;
    case IDC_MOD:
    case IDC_DIV:
    case IDC_MUL:
        return 3;
    case IDC_PWR:
    case IDC_ROOT:
    case IDC_LOGBASEY:
        return 4;
    default:
        return 0;
    }
}

bool isTrigFamily(int op) {
    switch (op) {
    case IDC_SIN: case IDC_COS: case IDC_TAN: case IDC_SINH: case IDC_COSH: case IDC_TANH:
    case IDC_SEC: case IDC_CSC: case IDC_COT: case IDC_SECH: case IDC_CSCH: case IDC_COTH:
        return true;
    default:
        return false;
    }
}

// Ratpak's limits: exp() of more than this is refused as invalid input.
const Real &maxExponent() {
    static const Real value(100000);
    return value;
}

struct CommandInfo {
    int op;
    bool inverse;
    bool scientificOnly;
};

const QHash<QString, CommandInfo> &commandTable() {
    static const QHash<QString, CommandInfo> table = [] {
        QHash<QString, CommandInfo> t;
        for (int digit = 0; digit <= 9; ++digit)
            t.insert(QString::number(digit), {IDC_0 + digit, false, false});
        t.insert(".", {IDC_PNT, false, false});
        t.insert("+", {IDC_ADD, false, false});
        t.insert("-", {IDC_SUB, false, false});
        t.insert("*", {IDC_MUL, false, false});
        t.insert("/", {IDC_DIV, false, false});
        t.insert("=", {IDC_EQU, false, false});
        t.insert("%", {IDC_PERCENT, false, false});
        t.insert("CE", {IDC_CENTR, false, false});
        t.insert("C", {IDC_CLEAR, false, false});
        t.insert("back", {IDC_BACK, false, false});
        t.insert("negate", {IDC_SIGN, false, false});
        t.insert("inverse", {IDC_REC, false, false});
        t.insert("square", {IDC_SQR, false, false});
        t.insert("sqrt", {IDC_SQRT, false, false});
        t.insert("cube", {IDC_CUB, false, true});
        t.insert("cuberoot", {IDC_CUBEROOT, false, true});
        t.insert("pow", {IDC_PWR, false, true});
        t.insert("root", {IDC_ROOT, false, true});
        t.insert("pow10", {IDC_POW10, false, true});
        t.insert("pow2", {IDC_POW2, false, true});
        t.insert("log", {IDC_LOG, false, true});
        t.insert("ln", {IDC_LN, false, true});
        t.insert("exp", {IDC_LN, true, true});
        t.insert("logy", {IDC_LOGBASEY, false, true});
        t.insert("abs", {IDC_ABS, false, true});
        t.insert("fact", {IDC_FAC, false, true});
        t.insert("pi", {IDC_PI, false, true});
        t.insert("e", {IDC_EULER, false, true});
        t.insert("mod", {IDC_MOD, false, true});
        t.insert("rand", {IDC_RAND, false, true});
        t.insert("floor", {IDC_FLOOR, false, true});
        t.insert("ceil", {IDC_CEIL, false, true});
        t.insert("dms", {IDC_DMS, false, true});
        t.insert("degrees", {IDC_DEGREES, false, true});
        t.insert("F-E", {IDC_FE, false, true});
        t.insert("EE", {IDC_EXP, false, true});
        t.insert("(", {IDC_OPENP, false, true});
        t.insert(")", {IDC_CLOSEP, false, true});
        const QList<QPair<QString, int>> trig = {
            {"sin", IDC_SIN}, {"cos", IDC_COS}, {"tan", IDC_TAN}, {"sec", IDC_SEC}, {"csc", IDC_CSC},
            {"cot", IDC_COT}, {"sinh", IDC_SINH}, {"cosh", IDC_COSH}, {"tanh", IDC_TANH},
            {"sech", IDC_SECH}, {"csch", IDC_CSCH}, {"coth", IDC_COTH}};
        for (const auto &[name, op] : trig) {
            t.insert(name, {op, false, true});
            t.insert("a" + name, {op, true, true});
        }
        t.insert("DEG", {IDM_DEG, false, true});
        t.insert("RAD", {IDM_RAD, false, true});
        t.insert("GRAD", {IDM_GRAD, false, true});
        return t;
    }();
    return table;
}

// Commands Windows keeps usable while an error message is showing; every
// other key is greyed out until the next digit or clear.
const QStringList &commandsEnabledInError() {
    static const QStringList list = {"0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "C", "CE", "back", "="};
    return list;
}

Real tenToThe100() {
    static const Real value = Real::parse("1e100");
    return value;
}

} // namespace

// ---------------------------------------------------------------------------
// Input (CalcInput.cpp)

void CalcEngine::Input::clear() {
    base.clear();
    exponent.clear();
    baseNegative = exponentNegative = false;
    hasDecimal = hasExponent = false;
    decimalIndex = 0;
}

// Windows's CalcInput::IsEmpty: nothing typed, not even a point or an
// exponent mark.
bool CalcEngine::Input::isEmpty() const {
    return base.isEmpty() && exponent.isEmpty() && !hasDecimal && !hasExponent;
}

bool CalcEngine::Input::tryToggleSign() {
    // Zero is always positive.
    if (base.isEmpty()) {
        baseNegative = false;
        exponentNegative = false;
    } else if (hasExponent) {
        exponentNegative = !exponentNegative;
    } else {
        baseNegative = !baseNegative;
    }
    return true;
}

bool CalcEngine::Input::tryAddDigit(int digit, int maxDigits) {
    QString &section = hasExponent ? exponent : base;
    int maxCount = 4;
    if (!hasExponent) {
        maxCount = maxDigits;
        // The decimal point and a single leading zero ("0.") do not count
        // towards the digit limit, so 16 significant digits always fit.
        if (hasDecimal)
            ++maxCount;
        if (!section.isEmpty() && section.front() == '0')
            ++maxCount;
    }
    // Leading zeros are ignored.
    if (section.isEmpty() && digit == 0)
        return true;
    if (section.size() < maxCount) {
        section += QChar('0' + digit);
        return true;
    }
    return false;
}

bool CalcEngine::Input::tryAddDecimalPoint() {
    if (hasDecimal || hasExponent)
        return false;
    if (base.isEmpty())
        base += '0';
    decimalIndex = base.size();
    base += '.';
    hasDecimal = true;
    return true;
}

bool CalcEngine::Input::tryBeginExponent() {
    // Windows adds a trailing point first, which is why "1 EE" shows "1.e+0".
    tryAddDecimalPoint();
    if (hasExponent)
        return false;
    hasExponent = true;
    return true;
}

void CalcEngine::Input::backspace() {
    if (hasExponent) {
        if (!exponent.isEmpty()) {
            exponent.chop(1);
            if (exponent.isEmpty())
                exponentNegative = false;
        } else {
            hasExponent = false;
        }
        return;
    }
    if (!base.isEmpty()) {
        base.chop(1);
        if (base == "0")
            base.clear();
    }
    if (base.size() <= decimalIndex) {
        hasDecimal = false;
        decimalIndex = 0;
    }
    if (base.isEmpty())
        baseNegative = false;
}

QString CalcEngine::Input::toString() const {
    QString result;
    if (baseNegative)
        result += '-';
    result += base.isEmpty() ? QStringLiteral("0") : base;
    if (hasExponent) {
        if (!hasDecimal)
            result += '.';
        result += 'e';
        result += exponentNegative ? '-' : '+';
        result += exponent.isEmpty() ? QStringLiteral("0") : exponent;
    }
    return result;
}

Real CalcEngine::Input::toReal() const {
    QString text = base.isEmpty() ? QStringLiteral("0") : base;
    if (text.endsWith('.'))
        text += '0';
    if (baseNegative)
        text.prepend('-');
    if (hasExponent && !exponent.isEmpty())
        text += QStringLiteral("e") + (exponentNegative ? "-" : "+") + exponent;
    bool ok = false;
    const Real value = Real::parse(text, &ok);
    return ok ? value : Real();
}

// ---------------------------------------------------------------------------
// Construction and properties

CalcEngine::CalcEngine(QObject *parent) : QObject(parent) {
    // Windows starts every mode with C (CalculatorManager::SetStandardMode),
    // which leaves the engine typing an empty number: ± then only toggles
    // the input instead of writing negate(0), and EE starts an exponent.
    processCommand(IDC_CLEAR);
    displayNum();
    m_published.scientific = m_fPrecedence;
    m_published.display = m_primaryText;
    m_published.angle = angleUnit();
    m_published.maxDigits = m_precision;
    m_published.disabled = disabledCommands();
}

QStringList CalcEngine::allCommands() {
    return commandTable().keys() + QStringList {"angle", "frac", "primes"};
}

QString CalcEngine::angleUnit() const {
    switch (m_angle) {
    case 1:
        return QStringLiteral("RAD");
    case 2:
        return QStringLiteral("GRAD");
    default:
        return QStringLiteral("DEG");
    }
}

void CalcEngine::setAngleUnit(const QString &unit) {
    if (unit == "DEG" || unit == "RAD" || unit == "GRAD")
        press(unit);
}

void CalcEngine::setScientific(bool on) {
    if (on == m_fPrecedence)
        return;
    startAnew(on);
}

void CalcEngine::dropPending() {
    startAnew(m_fPrecedence);
}

void CalcEngine::startAnew(bool on) {
    clearViews();
    // Windows resets the display when the mode changes; calc keeps the value
    // on screen (spec), but like Windows drops pending operations.
    Real value;
    if (!m_bError)
        value = m_bRecord ? m_input.toReal() : m_currentVal;
    processCommand(IDC_CLEAR);
    m_fPrecedence = on;
    m_precision = on ? 32 : 16;
    // Standard mode has no F-E key, so it must not be stuck in it.
    if (!on)
        m_nFE = false;
    m_input.clear();
    m_currentVal = value;
    m_lastVal = Real();
    // A kept nonzero value is a result, not something typed. A zero is what
    // Windows's C on the mode switch leaves: an empty number being typed.
    m_bRecord = value.isZero();
    displayNum();
    publish();
}

QStringList CalcEngine::disabledCommands() const {
    QStringList disabled;
    if (m_bError) {
        const QStringList all = allCommands();
        for (const QString &command : all) {
            if (!commandsEnabledInError().contains(command))
                disabled << command;
        }
        disabled << QStringList {"MC", "MR", "M+", "M-", "MS"};
    } else if (m_memory.isEmpty()) {
        disabled << QStringList {"MC", "MR"};
    }
    disabled.sort();
    return disabled;
}

QVariantList CalcEngine::memory() const {
    QVariantList list;
    for (const Real &value : m_memory)
        list << groupDigits(stringForDisplay(value));
    return list;
}

QVariantList CalcEngine::history() const {
    QVariantList list;
    for (const HistoryEntry &entry : m_history) {
        QVariantMap item;
        item.insert("expression", entry.expression);
        item.insert("result", entry.result);
        item.insert("recallable", !entry.textOnly);
        list << item;
    }
    return list;
}

bool CalcEngine::commandIsDisabled(const QString &command) const {
    if (m_bError)
        return !commandsEnabledInError().contains(command);
    return false;
}

void CalcEngine::publish() {
    if (m_published.scientific != m_fPrecedence) {
        m_published.scientific = m_fPrecedence;
        emit scientificChanged();
    }
    if (m_published.display != display()) {
        m_published.display = display();
        emit displayChanged();
    }
    if (m_published.expression != expression()) {
        m_published.expression = expression();
        emit expressionChanged();
    }
    if (m_published.note != m_note) {
        m_published.note = m_note;
        emit noteChanged();
    }
    if (m_published.error != m_bError) {
        m_published.error = m_bError;
        emit errorChanged();
    }
    const QStringList disabled = disabledCommands();
    if (m_published.disabled != disabled) {
        m_published.disabled = disabled;
        emit disabledCommandsChanged();
    }
    if (m_published.openParens != m_openParenCount) {
        m_published.openParens = m_openParenCount;
        emit openParensChanged();
    }
    if (m_published.angle != angleUnit()) {
        m_published.angle = angleUnit();
        emit angleUnitChanged();
    }
    if (m_published.fe != m_nFE) {
        m_published.fe = m_nFE;
        emit feNotationChanged();
    }
    QStringList memoryTexts;
    for (const QVariant &item : memory())
        memoryTexts << item.toString();
    if (m_published.memory != memoryTexts) {
        m_published.memory = memoryTexts;
        emit memoryChanged();
    }
    QStringList historyTexts;
    for (const HistoryEntry &entry : m_history)
        historyTexts << entry.expression + QChar(0) + entry.result;
    if (m_published.history != historyTexts) {
        m_published.history = historyTexts;
        emit historyChanged();
    }
    if (m_published.maxDigits != m_precision) {
        m_published.maxDigits = m_precision;
        emit maxDigitsChanged();
    }
    if (m_published.inputEmpty != inputEmpty()) {
        m_published.inputEmpty = inputEmpty();
        emit inputEmptyChanged();
    }
    if (m_published.stateRevision != m_stateRevision) {
        m_published.stateRevision = m_stateRevision;
        emit stateChanged();
    }
}

// ---------------------------------------------------------------------------
// Public actions

void CalcEngine::press(const QString &command) {
    // Any key ends the fraction view, the prime factors and the note; "frac"
    // pressed during the fraction view only ends it, which shows the decimal.
    const bool fractionShown = !m_fractionText.isEmpty();
    clearViews();
    if (command == QLatin1String("frac")) {
        if (m_fPrecedence && !m_bError && !fractionShown)
            showFraction();
    } else if (command == QLatin1String("primes")) {
        if (m_fPrecedence && !m_bError)
            showPrimeFactors();
    } else {
        dispatch(command);
    }
    publish();
}

// ---------------------------------------------------------------------------
// FEAT-007: the number as a fraction, and its prime factors

namespace {

using u64 = std::uint64_t;
using u128 = unsigned __int128;

u64 mulMod(u64 a, u64 b, u64 m) {
    return u64(u128(a) * b % m);
}

u64 powMod(u64 base, u64 exponent, u64 m) {
    u64 result = 1;
    base %= m;
    while (exponent > 0) {
        if (exponent & 1)
            result = mulMod(result, base, m);
        base = mulMod(base, base, m);
        exponent >>= 1;
    }
    return result;
}

// Miller–Rabin with the first twelve primes as bases, which is exact for
// every number below 3.3 × 10^24.
bool isPrime(u64 n) {
    static const u64 bases[] = {2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37};
    if (n < 2)
        return false;
    for (u64 p : bases)
        if (n % p == 0)
            return n == p;
    u64 d = n - 1;
    int s = 0;
    while ((d & 1) == 0) {
        d >>= 1;
        ++s;
    }
    for (u64 a : bases) {
        u64 x = powMod(a, d, n);
        if (x == 1 || x == n - 1)
            continue;
        bool composite = true;
        for (int i = 1; i < s && composite; ++i) {
            x = mulMod(x, x, n);
            if (x == n - 1)
                composite = false;
        }
        if (composite)
            return false;
    }
    return true;
}

u64 gcd(u64 a, u64 b) {
    while (b != 0) {
        const u64 t = a % b;
        a = b;
        b = t;
    }
    return a;
}

// A factor of a composite odd n by Pollard's rho (Brent's cycle finding,
// with the differences multiplied up so that gcd runs once per batch). For
// n up to 10^18 its factors below 10^9 come out in some ten thousand steps.
u64 pollardRho(u64 n) {
    for (u64 c = 1;; ++c) {
        auto f = [n, c](u64 v) { return (mulMod(v, v, n) + c) % n; };
        u64 y = 2, x = 2, saved = 2, product = 1, d = 1;
        const u64 batch = 128;
        for (u64 length = 1; d == 1; length <<= 1) {
            x = y;
            for (u64 i = 0; i < length; ++i)
                y = f(y);
            for (u64 done = 0; done < length && d == 1; done += batch) {
                saved = y;
                const u64 steps = std::min(batch, length - done);
                for (u64 i = 0; i < steps; ++i) {
                    y = f(y);
                    product = mulMod(product, x > y ? x - y : y - x, n);
                }
                d = gcd(product, n);
            }
        }
        if (d == n) {
            // The batch overshot: step through it one difference at a time.
            do {
                saved = f(saved);
                d = gcd(x > saved ? x - saved : saved - x, n);
            } while (d == 1);
        }
        if (d != n)
            return d;
    }
}

void factorInto(u64 n, std::map<u64, int> &factors) {
    // 0 has no factors either, and Pollard's rho would divide by it
    // (showPrimeFactors() asks for 2 and more; SonarQube cpp:S3518).
    if (n < 2)
        return;
    if (isPrime(n)) {
        ++factors[n];
        return;
    }
    const u64 d = pollardRho(n);
    factorInto(d, factors);
    factorInto(n / d, factors);
}

std::map<u64, int> primeFactorsOf(u64 n) {
    std::map<u64, int> factors;
    for (u64 p = 2; p < 1000 && p * p <= n; ++p) {
        while (n % p == 0) {
            ++factors[p];
            n /= p;
        }
    }
    factorInto(n, factors);
    return factors;
}

QString superscript(int n) {
    static const QString digits = QStringLiteral("⁰¹²³⁴⁵⁶⁷⁸⁹");
    QString text;
    for (const QChar ch : QString::number(n))
        text += digits.at(ch.digitValue());
    return text;
}

} // namespace

Real CalcEngine::shownValue() const {
    return m_bRecord ? m_input.toReal() : m_currentVal;
}

void CalcEngine::clearViews() {
    m_fractionText.clear();
    m_factorText.clear();
    m_note.clear();
}

void CalcEngine::showFraction() {
    const Real value = shownValue();
    if (!value.isFinite())
        return;
    // A whole number is shown as it is.
    const QString target = stringForDisplay(value.abs());
    if (stringForDisplay(value.abs().round()) == target)
        return;
    // The convergents of the continued fraction, smallest denominator first.
    // A fraction that agrees with the number on all shown digits is within
    // 1/(2q²) of it, so it is a convergent: none can be missed.
    static const Real maxDenominator(1000000);
    const Real maxNumerator = Real::parse(QStringLiteral("1e%1").arg(m_precision));
    Real rest = value.abs();
    Real h1(1), h2(0), k1(0), k2(1);
    for (int step = 0; step < 64; ++step) {
        const Real a = rest.floor();
        const Real h = a * h1 + h2;
        const Real k = a * k1 + k2;
        if (k > maxDenominator || h >= maxNumerator)
            break;
        if (stringForDisplay(h / k) == target) {
            m_fractionText = (value.isNegative() ? QStringLiteral("-") : QString())
                             + groupDigits(h.format(m_precision)) + QLatin1Char('/')
                             + groupDigits(k.format(m_precision));
            return;
        }
        const Real fraction = rest - a;
        if (fraction.isZero())
            break;
        rest = Real(1) / fraction;
        h2 = h1;
        h1 = h;
        k2 = k1;
        k1 = k;
    }
    m_note = tr("No simple fraction");
}

void CalcEngine::showPrimeFactors() {
    static const Real limit = Real::parse(QStringLiteral("1e18"));
    const Real value = shownValue().denoised();
    if (!value.isFinite() || !value.isInteger() || value < Real(2) || value > limit) {
        m_note = tr("Prime factors need a whole number from 2 to 10¹⁸");
        return;
    }
    const u64 n = u64(value.toLongLong());
    const std::map<u64, int> factors = primeFactorsOf(n);
    const QString number = groupDigits(QString::number(n));
    if (factors.size() == 1 && factors.begin()->second == 1) {
        m_factorText = tr("%1 is prime").arg(number);
        return;
    }
    QStringList parts;
    for (const auto &[prime, power] : factors)
        parts << groupDigits(QString::number(prime)) + (power > 1 ? superscript(power) : QString());
    m_factorText = number + QStringLiteral(" = ") + parts.join(QStringLiteral(" × "));
}

void CalcEngine::dispatch(const QString &command) {
    if (command == "angle") {
        dispatch(m_angle == 0 ? "RAD" : m_angle == 1 ? "GRAD" : "DEG");
        return;
    }
    const auto it = commandTable().constFind(command);
    if (it == commandTable().constEnd())
        return;
    const CommandInfo info = it.value();
    if (info.scientificOnly && !m_fPrecedence)
        return;

    if (m_bError) {
        // Windows greys out most keys during an error. Any key that is still
        // enabled first clears the error; only digits then go on to start a
        // new number (StandardCalculatorViewModel.OnButtonPressed).
        if (commandIsDisabled(command))
            return;
        processCommand(IDC_CLEAR);
        if (!isDigitOpCode(info.op))
            return;
    } else if (m_nFE && (info.op == IDC_CLEAR || info.op == IDC_CENTR)) {
        // The Windows view model unchecks the F-E toggle on C and CE
        // (StandardCalculatorViewModel.OnButtonPressed), which sends the F-E
        // command once more and so leaves scientific notation. During an error
        // the clear happens before that point, so F-E stays on there.
        processCommand(IDC_FE);
    }

    if (info.inverse) {
        m_bInv = true;
        processCommand(info.op);
        m_bInv = false;
    } else {
        processCommand(info.op);
    }
}

void CalcEngine::memorize() {
    processCommand(IDC_STORE);
    m_memory.prepend(m_memoryValue);
    if (m_memory.size() > MaxMemoryItems)
        m_memory.resize(MaxMemoryItems);
}

void CalcEngine::memorySubtract(int index) {
    m_memoryValue = m_memory.at(index);
    processCommand(IDC_MMINUS);
    m_memory[index] = m_memoryValue;
}

void CalcEngine::memoryAction(const QString &command, int index) {
    clearViews();
    // The memory keys and the memory list are disabled during an error.
    if (m_bError) {
        publish();
        return;
    }
    // MC is greyed out while nothing is stored, and Ctrl+L then does nothing
    // either: it would cut off the number being typed.
    if (command == "MC" && m_memory.isEmpty()) {
        publish();
        return;
    }
    const int item = index < 0 ? 0 : index;
    if (command != "MR")
        ++m_stateRevision;
    if (command == "MS") {
        memorize();
    } else if (command == "M+") {
        if (m_memory.isEmpty()) {
            memorize();
        } else if (item < m_memory.size()) {
            m_memoryValue = m_memory.at(item);
            processCommand(IDC_MPLUS);
            m_memory[item] = m_memoryValue;
        }
    } else if (command == "M-") {
        if (m_memory.isEmpty()) {
            // Windows stores the value and subtracts it twice, which leaves
            // its negative in memory.
            memorize();
            memorySubtract(0);
            memorySubtract(0);
        } else if (item < m_memory.size()) {
            memorySubtract(item);
        }
    } else if (command == "MR") {
        if (item < m_memory.size()) {
            m_memoryValue = m_memory.at(item);
            processCommand(IDC_RECALL);
        }
    } else if (command == "MC") {
        if (index < 0) {
            m_memory.clear();
            processCommand(IDC_MCLEAR);
        } else if (index < m_memory.size()) {
            m_memory.removeAt(index);
        }
    }
    publish();
}

bool CalcEngine::memoryWithNumber(const QString &command, int index, const QString &number) {
    bool ok = false;
    const Real value = Real::parse(number, &ok);
    if (!ok || m_bError)
        return false;
    const int item = index < 0 ? 0 : index;
    if (command == QLatin1String("MS") || (m_memory.isEmpty() && (command == "M+" || command == "M-"))) {
        m_memory.prepend(command == QLatin1String("M-") ? -value : value);
        if (m_memory.size() > MaxMemoryItems)
            m_memory.resize(MaxMemoryItems);
    } else if (command == QLatin1String("M+") && item < m_memory.size()) {
        m_memory[item] = m_memory.at(item).decimalSum(value);
    } else if (command == QLatin1String("M-") && item < m_memory.size()) {
        m_memory[item] = m_memory.at(item).decimalSum(-value);
    } else {
        return false;
    }
    ++m_stateRevision;
    publish();
    return true;
}

QString CalcEngine::memoryText(int index) const {
    if (index < 0 || index >= m_memory.size())
        return {};
    return stringForDisplay(m_memory.at(index));
}

QJsonObject CalcEngine::saveState() const {
    QJsonArray history;
    for (const HistoryEntry &entry : m_history) {
        history.append(QJsonObject {{"expression", entry.expression},
                                    {"result", entry.result},
                                    {"value", entry.value.toExact()},
                                    {"opCode", entry.opCode},
                                    {"operand", entry.operand.toExact()},
                                    {"textOnly", entry.textOnly}});
    }
    QJsonArray memory;
    for (const Real &value : m_memory)
        memory.append(value.toExact());
    return {{"history", history}, {"memory", memory}};
}

void CalcEngine::restoreState(const QJsonObject &state) {
    m_history.clear();
    const QJsonArray history = state.value("history").toArray();
    for (const QJsonValue &item : history) {
        if (m_history.size() >= MaxHistoryItems)
            break;
        const QJsonObject object = item.toObject();
        HistoryEntry entry;
        bool valueOk = false;
        bool operandOk = false;
        entry.expression = object.value("expression").toString();
        entry.result = object.value("result").toString();
        entry.value = Real::fromExact(object.value("value").toString(), &valueOk);
        entry.operand = Real::fromExact(object.value("operand").toString(), &operandOk);
        entry.opCode = object.value("opCode").toInt(-1);
        entry.textOnly = object.value("textOnly").toBool();
        // An entry recalls by replaying its last operation, so only a known
        // binary operation (or none) and finite numbers are taken back.
        if (entry.expression.isEmpty() || entry.result.isEmpty() || !valueOk || !operandOk
            || !entry.value.isFinite() || !entry.operand.isFinite()
            || (entry.opCode != 0 && !isBinOpCode(entry.opCode)))
            continue;
        m_history.append(entry);
    }
    m_memory.clear();
    const QJsonArray memory = state.value("memory").toArray();
    for (const QJsonValue &item : memory) {
        if (m_memory.size() >= MaxMemoryItems)
            break;
        bool ok = false;
        const Real value = Real::fromExact(item.toString(), &ok);
        if (ok && value.isFinite())
            m_memory.append(value);
    }
    // Taking the saved state back is no change worth saving again.
    ++m_stateRevision;
    m_published.stateRevision = m_stateRevision;
    publish();
}

void CalcEngine::recallHistory(int index) {
    if (index < 0 || index >= m_history.size())
        return;
    const HistoryEntry entry = m_history.at(index);
    if (entry.textOnly)
        return;
    clearViews();
    // Windows recalls an entry by resetting the engine and replaying the
    // entry's keys (StandardCalculatorViewModel.Recalculate). The state that
    // replay leaves behind is restored directly: the result is the current
    // value, the expression line shows the entry, and '=' would repeat the
    // entry's last operation.
    processCommand(IDC_CLEAR);
    m_currentVal = entry.value;
    m_lastVal = entry.value;
    m_holdVal = entry.operand;
    m_bRecord = false;
    m_input.clear();
    m_nOpCode = entry.opCode;
    m_nPrevOpCode = 0;
    m_bChangeOp = false;
    m_nLastCom = m_nTempCom = IDC_EQU;
    displayNum();
    m_expressionText = entry.expression;
    m_bNoPrevEqu = false;
    publish();
}

void CalcEngine::addNotepadEntry(const QString &expression, const QString &result, const QString &number) {
    const QString shown = expression.trimmed();
    if (shown.isEmpty() || result.isEmpty())
        return;
    if (!m_history.isEmpty() && m_history.constFirst().expression == shown && m_history.constFirst().result == result)
        return;
    HistoryEntry entry;
    entry.expression = shown;
    entry.result = result;
    bool ok = false;
    const Real value = number.isEmpty() ? Real() : Real::parse(number, &ok);
    entry.textOnly = !ok || !value.isFinite();
    entry.value = entry.textOnly ? Real() : value;
    m_history.prepend(entry);
    if (m_history.size() > MaxHistoryItems)
        m_history.resize(MaxHistoryItems);
    ++m_stateRevision;
    publish();
}

void CalcEngine::clearHistory() {
    m_history.clear();
    ++m_stateRevision;
    publish();
}

void CalcEngine::deleteHistory(int index) {
    if (index >= 0 && index < m_history.size()) {
        m_history.removeAt(index);
        ++m_stateRevision;
    }
    publish();
}

// Windows's CCalcEngine::IsInputEmpty, as ProgrammerEngine has it.
bool CalcEngine::inputEmpty() const {
    return m_input.isEmpty() && (m_numberString.isEmpty() || m_numberString == QLatin1String("0"));
}

QString CalcEngine::copyText() const {
    if (m_bError)
        return m_primaryText;
    // What is shown: the fraction during the fraction view.
    QString text = display();
    text.remove(',');
    return text;
}

bool CalcEngine::paste(const QString &text) {
    // The text is read by calc's one rule for pasted numbers
    // (NumberText::plain in numbertext.h): grouping, currency signs and a
    // German decimal comma are understood, so "1,5" is 1.5 as typing it
    // is, "1.234,56" is 1234.56 and "$1,234.50" is 1234.50, and
    // a text it cannot read for sure is refused. What it returns ("-1234.5e3")
    // then follows the Windows paste rules (CopyPasteManager): optional
    // sign, decimal number, optional e-notation, and the length limit below.
    //
    // In Scientific a fraction as the fraction view copies it ("7/12",
    // "-7/12") is taken as its value, the way MR takes the memory: a
    // calculation already begun stays (review F-014, the user's choice).
    // The limits are the view's own (showFraction): as many digits above
    // the bar as Scientific shows, at most 1,000,000 below it. The copy has
    // no grouping, and none is read here: a lone comma is a decimal comma
    // in calc ("1,001" is 1.001), so "1,001/3" would be a guess.
    static const QRegularExpression fraction(QStringLiteral("^\\s*(-?)(\\d{1,32})/(\\d{1,7})\\s*$"));
    if (const QRegularExpressionMatch f = fraction.match(text); f.hasMatch()) {
        bool numeratorOk = false, denominatorOk = false;
        const Real numerator = Real::parse(f.captured(2), &numeratorOk);
        const Real denominator = Real::parse(f.captured(3), &denominatorOk);
        if (!m_fPrecedence || !numeratorOk || !denominatorOk || denominator.isZero()
            || denominator > Real(1000000))
            return false;
        Real value = numerator / denominator;
        if (f.captured(1) == QLatin1String("-"))
            value = -value;
        clearViews();
        // Over an error message the paste starts anew, as a pasted number
        // does with its CE; MR alone would be refused and the message stay.
        if (m_bError)
            processCommand(IDC_CENTR);
        const Real memory = m_memoryValue;
        m_memoryValue = value;
        processCommand(IDC_RECALL);
        m_memoryValue = memory;
        publish();
        return true;
    }
    const QString cleaned = NumberText::plain(text);
    if (cleaned.isEmpty())
        return false;
    static const QRegularExpression pattern(
        QStringLiteral("^([-+]?)([0-9]+(?:\\.[0-9]*)?|\\.[0-9]+)(?:[eE]([-+]?)([0-9]+))?$"));
    const QRegularExpressionMatch match = pattern.match(cleaned);
    if (!match.hasMatch())
        return false;
    const QString sign = match.captured(1);
    QString mantissa = match.captured(2);
    const bool hasExponent = match.capturedLength(4) > 0;
    const QString exponentSign = match.captured(3);
    const QString exponent = match.captured(4);

    // Windows rejects pastes longer than what could be typed. Its length
    // (CopyPasteManager.StandardScientificOperandLength) counts every
    // character of the number except the point, or a leading "0." as a
    // whole, so the zeros in 0.0000000000000001234 count and the paste is
    // refused rather than typed with its last digits cut off.
    int length = mantissa.size();
    if (mantissa.contains('.'))
        length -= mantissa.startsWith(QStringLiteral("0.")) ? 2 : 1;
    if (length > m_precision || exponent.size() > 4)
        return false;

    clearViews();
    // Windows starts every paste with CE (StandardCalculatorViewModel.OnPaste),
    // which also ends an error and replaces a number being typed; then it
    // types the number: digits and point, the exponent, then the signs.
    processCommand(IDC_CENTR);
    for (const QChar ch : mantissa)
        processCommand(ch == '.' ? IDC_PNT : IDC_0 + ch.digitValue());
    if (sign == "-")
        processCommand(IDC_SIGN);
    if (hasExponent) {
        processCommand(IDC_EXP);
        for (const QChar ch : exponent)
            processCommand(IDC_0 + ch.digitValue());
        if (exponentSign == "-")
            processCommand(IDC_SIGN);
    }
    publish();
    return true;
}

// ---------------------------------------------------------------------------
// Keyboard (Windows's KeyboardShortcutManager and the Resources.resw
// shortcut entries)

bool CalcEngine::handleKey(int key, const QString &text, int modifiers) {
    bool shift = modifiers & Qt::ShiftModifier;
    bool ctrl = modifiers & Qt::ControlModifier;
    const bool alt = modifiers & (Qt::AltModifier | Qt::MetaModifier);
    // AltGr types symbols on many layouts (German: AltGr+Q is '@', AltGr+8/9
    // are '[' and ']'). Depending on the platform it arrives as the group
    // switch modifier or as Ctrl+Alt, as on Windows. Such a key counts only
    // by the character it typed.
    const bool altGr = (modifiers & Qt::GroupSwitchModifier) || (ctrl && alt);
    if (alt && !altGr)
        return false; // Alt+1 … Alt+6 switch modes in the window.
    if (altGr) {
        if (text.isEmpty() || !text.front().isPrint() || text.front().isLetterOrNumber())
            return false;
        key = 0;
        shift = ctrl = false;
    }

    auto run = [this](const QString &command) {
        press(command);
        return true;
    };
    auto memoryKey = [this](const QString &command) {
        memoryAction(command, -1);
        return true;
    };

    if (ctrl) {
        switch (key) {
        case Qt::Key_M: return memoryKey("MS");
        case Qt::Key_P: return memoryKey("M+");
        case Qt::Key_Q: return memoryKey("M-");
        case Qt::Key_R: return memoryKey("MR");
        case Qt::Key_L: return memoryKey("MC");
        case Qt::Key_D:
            if (shift) {
                clearHistory();
                return true;
            }
            return false;
        default:
            break;
        }
        if (m_fPrecedence) {
            switch (key) {
            case Qt::Key_S: return run(shift ? "asinh" : "sinh");
            case Qt::Key_O: return run(shift ? "acosh" : "cosh");
            case Qt::Key_T: return run(shift ? "atanh" : "tanh");
            case Qt::Key_U: return run(shift ? "asech" : "sech");
            case Qt::Key_I: return run(shift ? "acsch" : "csch");
            case Qt::Key_J: return run(shift ? "acoth" : "coth");
            case Qt::Key_N: return shift ? false : run("exp");
            case Qt::Key_G: return shift ? false : run("pow10");
            case Qt::Key_Y: return shift ? false : run("root");
            default:
                break;
            }
        }
        // Ctrl+C, Ctrl+V, Ctrl+H and friends belong to the window.
        return false;
    }

    switch (key) {
    case Qt::Key_Return:
    case Qt::Key_Enter:
        return run("=");
    case Qt::Key_Escape:
        return run("C");
    case Qt::Key_Delete:
        return run("CE");
    case Qt::Key_Backspace:
        return run("back");
    case Qt::Key_F9:
        return run("negate");
    case Qt::Key_F3:
        return m_fPrecedence ? run("DEG") : false;
    case Qt::Key_F4:
        return m_fPrecedence ? run("RAD") : false;
    case Qt::Key_F5:
        return m_fPrecedence ? run("GRAD") : false;
    default:
        break;
    }

    if (key >= Qt::Key_0 && key <= Qt::Key_9)
        return run(QString::number(key - Qt::Key_0));

    // Letter shortcuts go by key code, so Caps Lock does not matter; Shift
    // selects the inverse function as on Windows.
    if (key >= Qt::Key_A && key <= Qt::Key_Z) {
        switch (key) {
        case Qt::Key_R:
            if (shift)
                return m_fPrecedence ? run("rand") : false;
            return run("inverse");
        case Qt::Key_Q:
            return shift ? false : run("square");
        default:
            break;
        }
        if (!m_fPrecedence)
            return false;
        switch (key) {
        case Qt::Key_S: return run(shift ? "asin" : "sin");
        case Qt::Key_O: return run(shift ? "acos" : "cos");
        case Qt::Key_T: return run(shift ? "atan" : "tan");
        case Qt::Key_U: return run(shift ? "asec" : "sec");
        case Qt::Key_I: return run(shift ? "acsc" : "csc");
        case Qt::Key_J: return run(shift ? "acot" : "cot");
        case Qt::Key_L: return run(shift ? "logy" : "log");
        case Qt::Key_E: return shift ? run("e") : false;
        case Qt::Key_N: return shift ? false : run("ln");
        case Qt::Key_G: return shift ? false : run("pow2");
        case Qt::Key_Y: return shift ? false : run("pow");
        case Qt::Key_B: return shift ? false : run("cuberoot");
        case Qt::Key_P: return shift ? false : run("pi");
        case Qt::Key_M: return shift ? false : run("dms");
        case Qt::Key_V: return shift ? false : run("F-E");
        case Qt::Key_X: return shift ? false : run("EE");
        case Qt::Key_F: return run(shift ? "primes" : "frac");
        default:
            return false;
        }
    }

    // Symbol shortcuts go by the character typed, whatever keyboard layout or
    // Shift combination produced it.
    QChar ch = text.isEmpty() ? QChar() : text.front();
    if (ch.isNull()) {
        switch (key) {
        case Qt::Key_Period: ch = '.'; break;
        case Qt::Key_Comma: ch = ','; break;
        case Qt::Key_Plus: ch = '+'; break;
        case Qt::Key_Minus: ch = '-'; break;
        case Qt::Key_Asterisk: ch = '*'; break;
        case Qt::Key_Slash: ch = '/'; break;
        case Qt::Key_Equal: ch = '='; break;
        case Qt::Key_Percent: ch = '%'; break;
        case Qt::Key_At: ch = '@'; break;
        case Qt::Key_ParenLeft: ch = '('; break;
        case Qt::Key_ParenRight: ch = ')'; break;
        case Qt::Key_AsciiCircum: ch = '^'; break;
        case Qt::Key_NumberSign: ch = '#'; break;
        case Qt::Key_Exclam: ch = '!'; break;
        case Qt::Key_Bar: ch = '|'; break;
        case Qt::Key_BracketLeft: ch = '['; break;
        case Qt::Key_BracketRight: ch = ']'; break;
        default: break;
        }
    }
    switch (ch.unicode()) {
    case '.':
    case ',':
        return run(".");
    case '+':
        return run("+");
    case '-':
        return run("-");
    case '*':
        return run("*");
    case '/':
        return run("/");
    case '=':
        return run("=");
    case '@':
        return run("sqrt");
    case '%':
        // Scientific mode has no percent key; there '%' is Mod.
        return run(m_fPrecedence ? "mod" : "%");
    default:
        break;
    }
    if (m_fPrecedence) {
        switch (ch.unicode()) {
        case '(': return run("(");
        case ')': return run(")");
        case '^': return run("pow");
        case '#': return run("cube");
        case '!': return run("fact");
        case '|': return run("abs");
        case '[': return run("floor");
        case ']': return run("ceil");
        default: break;
        }
    }
    return false;
}

// ---------------------------------------------------------------------------
// The engine (scicomm.cpp)

void CalcEngine::handleErrorCommand(int op) {
    // Forget the command, as if it had never been pressed.
    if (!isGuiSettingOpCode(op))
        m_nTempCom = m_nLastCom;
}

void CalcEngine::clearTemporaryValues() {
    m_bInv = false;
    m_input.clear();
    m_bRecord = true;
    checkAndAddLastBinOpToHistory();
    displayNum();
    m_bError = false;
}

void CalcEngine::processCommand(int op) {
    if (!isGuiSettingOpCode(op)) {
        m_nLastCom = m_nTempCom;
        m_nTempCom = op;
    }

    // The expression shown after '=' goes away with the next key.
    if (!m_bNoPrevEqu)
        clearExpressionDisplay();

    if (m_bError) {
        if (op == IDC_CLEAR) {
            // handled normally
        } else if (op == IDC_CENTR) {
            op = IDC_CLEAR;
        } else {
            handleErrorCommand(op);
            return;
        }
    }

    // Leave typing mode when an operation needs the typed number as a value.
    if (m_bRecord) {
        if (isBinOpCode(op) || isUnaryOpCode(op) || inRange(op, IDC_FE, IDC_MMINUS)
            || inRange(op, IDC_OPENP, IDC_CLOSEP) || inRange(op, IDM_DEG, IDM_GRAD) || op == IDC_INV
            || op == IDC_RAND || op == IDC_EULER) {
            m_bRecord = false;
            m_currentVal = m_input.toReal();
            displayNum(); // turns "3.000" into "3" on the first operation
        }
    } else if (isDigitOpCode(op) || op == IDC_PNT) {
        if (m_nLastCom == IDC_CLOSEP) {
            // "(8)2" means "(8) × 2". It is the × key, as for "2 (", so what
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

    // Digits.
    if (isDigitOpCode(op)) {
        const int digit = op - IDC_0;
        if (digit > 9 || !m_input.tryAddDigit(digit, m_precision)) {
            handleErrorCommand(op);
            return;
        }
        displayNum();
        return;
    }

    // An operator that has to park the one waiting takes a place on the
    // precedence stack.
    const auto needsPlace = [this](int next) {
        return m_bChangeOp && m_fPrecedence && precedenceOf(next) > precedenceOf(m_nOpCode);
    };

    // Binary operators.
    if (isBinOpCode(op)) {
        // Pressing an operator right after another one replaces it.
        if (isBinOpCode(m_nLastCom)) {
            bool precedenceInversionToHigher = false;
            m_nOpCode = op;
            // 1 × 2 + changed to 1 × 2 ^ needs brackets: (1 × 2) ^.
            if (m_fPrecedence && m_nPrevOpCode != 0) {
                const int previous = precedenceOf(m_nPrevOpCode);
                const int last = precedenceOf(m_nLastCom);
                const int current = precedenceOf(m_nOpCode);
                if (last <= previous && current > previous) {
                    precedenceInversionToHigher = true;
                    m_nPrevOpCode = 0;
                }
            }
            changeLastBinaryOperator(m_nOpCode, precedenceInversionToHigher);
            return;
        }

        // An operator that would need one more place on a full precedence
        // stack is refused as a whole; dropping the pending "1 +" instead
        // would give a wrong result.
        if (needsPlace(op) && m_precedenceOpCount >= MaxPrecedenceDepth) {
            handleErrorCommand(op);
            return;
        }

        if (!operandAddedToHistory())
            addOperandToHistory(m_numberString);

        // m_bChangeOp: an operator is pending, so 3 + 4 + shows 7 already.
        if (m_bChangeOp) {
            for (;;) {
                int newPrecedence = precedenceOf(op);
                const int pendingPrecedence = precedenceOf(m_nOpCode);
                if (newPrecedence > pendingPrecedence && m_fPrecedence) {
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
                const Real secondOperand = m_currentVal;
                m_currentVal = doOperation(m_nOpCode, m_currentVal, m_lastVal);
                m_nPrevOpCode = m_nOpCode;
                if (!m_bError) {
                    displayNum();
                    if (!m_fPrecedence && !m_bError) {
                        // Standard mode finishes an equation at every operator;
                        // Windows records each step in the history.
                        completeEquation(groupDigits(m_numberString), m_nOpCode, secondOperand);
                        addOperandToHistory(m_numberString);
                    }
                }
                if (m_precedenceOpCount != 0 && m_nPrecOp[m_precedenceOpCount - 1] != 0) {
                    --m_precedenceOpCount;
                    m_nOpCode = m_nPrecOp[m_precedenceOpCount];
                    m_lastVal = m_precedenceVals[m_precedenceOpCount];
                    newPrecedence = precedenceOf(m_nOpCode);
                    // 1 + 2 × 3 Or: the pushed "1 +" now wraps "2 × 3" in brackets.
                    if (pendingPrecedence <= newPrecedence)
                        enclosePrecedenceInversionBrackets();
                    popLastOperandStart();
                    continue;
                }
                break;
            }
        }

        m_lastVal = m_currentVal;
        m_nOpCode = op;
        addBinaryOperatorToHistory(m_nOpCode);
        m_bNoPrevEqu = m_bChangeOp = true;
        return;
    }

    // Unary operators.
    if (isUnaryOpCode(op)) {
        // Right after an operator, a function applies to the number before it,
        // so 5 + √ gives √(5) instead of √(0).
        if (isBinOpCode(m_nLastCom))
            m_currentVal = m_lastVal;

        // Percent is not written into the expression; its result is. A run of
        // functions before it, √(16) in "√(16) %", ends here and becomes its
        // entry with its own value, so before the percentage is worked out,
        // or the entry said "√(16) = 0.04". The result of another % is no
        // calculation of its own and is only replaced.
        if (op == IDC_PERCENT) {
            if (m_nLastCom != IDC_PERCENT)
                checkAndAddLastBinOpToHistory();
            else if (operandAddedToHistory())
                removeLastOperandFromHistory();
        } else {
            if (!operandAddedToHistory())
                addOperandToHistory(m_numberString);
            addUnaryOperatorToHistory(op, m_bInv);
        }

        if (isTrigFamily(op) && m_currentVal >= tenToThe100()) {
            m_currentVal = Real();
            displayError(Error::Domain);
            return;
        }

        m_currentVal = sciCalcFunctions(m_currentVal, op);
        if (m_bError)
            return;

        displayNum();
        if (op == IDC_PERCENT)
            addOperandToHistory(m_numberString, true);
        m_bInv = false;
        return;
    }

    switch (op) {
    case IDC_CLEAR:
        if (!m_bChangeOp) {
            // Keep a run of functions such as √(9) in the history.
            checkAndAddLastBinOpToHistory(false);
        }
        m_lastVal = Real();
        m_bChangeOp = false;
        m_openParenCount = 0;
        m_precedenceOpCount = m_nTempCom = m_nLastCom = m_nOpCode = 0;
        m_nPrevOpCode = 0;
        m_bNoPrevEqu = true;
        clearHistoryLine(QString());
        clearTemporaryValues();
        break;

    case IDC_CENTR:
        clearTemporaryValues();
        break;

    case IDC_BACK:
        // Only a number being typed can be edited; a result cannot.
        if (m_bRecord) {
            m_input.backspace();
            displayNum();
        } else {
            handleErrorCommand(op);
        }
        break;

    case IDC_EQU:
        // '=' closes every open parenthesis first.
        while (m_openParenCount > 0) {
            if (m_bError)
                break;
            const int before = m_openParenCount;
            m_nTempCom = m_nLastCom;
            processCommand(IDC_CLOSEP);
            m_nLastCom = m_nTempCom;
            m_nTempCom = op;
            // A refused ')' must not keep '=' here forever.
            if (m_openParenCount == before)
                break;
        }
        if (!m_bNoPrevEqu) {
            // A function may have changed the number on screen since the
            // last '='.
            m_lastVal = m_currentVal;
        }
        // "4 + =" uses 4 again as the second operand.
        if (isBinOpCode(m_nLastCom))
            m_currentVal = m_lastVal;
        if (!operandAddedToHistory())
            addOperandToHistory(m_numberString);

        resolveHighestPrecedenceOperation();
        while (m_fPrecedence && m_precedenceOpCount > 0) {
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
            completeEquation(groupDigits(m_numberString), m_nOpCode, m_holdVal);
            m_lastVal = m_currentVal;
            m_nPrevOpCode = 0;
            m_precedenceOpCount = 0;
        }
        m_bChangeOp = false;
        break;

    case IDC_OPENP:
    case IDC_CLOSEP: {
        // "2 (" means "2 × (".
        const bool times = op == IDC_OPENP && endsANumber(m_nLastCom);
        // Only '(' needs a place on the precedence stack (its mark), and one
        // more when its × parks an operator; ')' only takes from it, so a
        // full stack never refuses it.
        if ((m_openParenCount >= MaxPrecedenceDepth && op == IDC_OPENP) || (m_openParenCount == 0 && op != IDC_OPENP)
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
                m_nPrecOp[m_precedenceOpCount++] = 0; // marks the parenthesis

            m_lastVal = Real();
            // "1 + (" starts at 0, but "1 + 3 (" keeps 3.
            if (isBinOpCode(m_nLastCom))
                m_currentVal = Real();
            m_nTempCom = 0;
            m_nOpCode = 0;
            m_bChangeOp = false;
        } else {
            if (isBinOpCode(m_nLastCom))
                m_currentVal = m_lastVal;
            if (!operandAddedToHistory())
                addOperandToHistory(m_numberString);

            m_currentVal = doOperation(m_nOpCode, m_currentVal, m_lastVal);
            m_nPrevOpCode = m_nOpCode;

            // Work through the precedence stack down to the parenthesis mark.
            while (m_precedenceOpCount > 0) {
                m_nOpCode = m_nPrecOp[--m_precedenceOpCount];
                if (m_nOpCode == 0)
                    break;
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

    case IDM_DEG:
    case IDM_RAD:
    case IDM_GRAD:
        m_angle = op - IDM_DEG;
        break;

    case IDC_SIGN:
        if (m_bRecord) {
            // On a number being typed, ± only flips its sign. Without one
            // there is no sign to flip and no number for "± (" to multiply,
            // so it is as if the key had not been pressed.
            if (m_input.isEmpty()) {
                handleErrorCommand(op);
                break;
            }
            m_input.tryToggleSign();
            displayNum();
            break;
        }
        if (isBinOpCode(m_nLastCom))
            m_currentVal = m_lastVal;
        if (!operandAddedToHistory())
            addOperandToHistory(m_numberString);
        m_currentVal = -m_currentVal;
        displayNum();
        addUnaryOperatorToHistory(IDC_SIGN, m_bInv);
        break;

    case IDC_RECALL:
        // A finished run of functions such as √(9) becomes its history entry
        // with its own value first, as for π (PR #5 review).
        checkAndAddLastBinOpToHistory();
        m_currentVal = m_memoryValue;
        displayNum();
        break;

    case IDC_MPLUS:
        m_memoryValue = m_memoryValue.decimalSum(m_currentVal);
        break;

    case IDC_MMINUS:
        m_memoryValue = m_memoryValue.decimalSum(-m_currentVal);
        break;

    case IDC_STORE:
        m_memoryValue = m_currentVal;
        break;

    case IDC_MCLEAR:
        m_memoryValue = Real();
        break;

    case IDC_PI:
    case IDC_EULER:
    case IDC_RAND:
        // These enter a number, like typing it.
        checkAndAddLastBinOpToHistory();
        if (op == IDC_PI)
            m_currentVal = m_bInv ? Real::pi() * Real(2) : Real::pi();
        else if (op == IDC_EULER)
            m_currentVal = Real::e();
        else
            m_currentVal = Real::random().roundedToSignificant(m_precision);
        displayNum();
        m_bInv = false;
        break;

    case IDC_FE:
        m_nFE = !m_nFE;
        displayNum();
        break;

    case IDC_EXP:
        if (m_bRecord && m_input.tryBeginExponent()) {
            displayNum();
            break;
        }
        handleErrorCommand(op);
        break;

    case IDC_PNT:
        if (m_bRecord && m_input.tryAddDecimalPoint()) {
            displayNum();
            break;
        }
        handleErrorCommand(op);
        break;

    case IDC_INV:
        m_bInv = !m_bInv;
        break;

    default:
        break;
    }
}

void CalcEngine::resolveHighestPrecedenceOperation() {
    if (m_nOpCode) {
        // The first '=' remembers the second operand; further '=' presses
        // reuse it, so 2 + 3 = = adds 3 again.
        if (m_bNoPrevEqu) {
            m_holdVal = m_currentVal;
        } else {
            m_currentVal = m_holdVal;
            displayNum();
            addBinaryOperatorToHistory(m_nOpCode, false);
            addOperandToHistory(m_numberString);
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

void CalcEngine::checkAndAddLastBinOpToHistory(bool addToHistory) {
    if (m_bChangeOp) {
        // "1 + √(4)" followed by a new number: the √(4) is replaced.
        if (operandAddedToHistory())
            removeLastOperandFromHistory();
    } else if (operandAddedToHistory() && !m_bError) {
        // A finished run of functions such as √(4) becomes its own history
        // entry when a new number starts.
        if ((isUnaryOpCode(m_nLastCom) || m_nLastCom == IDC_SIGN || m_nLastCom == IDC_CLOSEP)
            && m_openParenCount == 0) {
            if (addToHistory) {
                completeHistoryLine(groupDigits(m_numberString));
                // The line goes with its number: "√(9)" above a new 5 would
                // read as √9 = 5.
                clearExpressionDisplay();
            }
        } else {
            removeLastOperandFromHistory();
        }
    }
}

void CalcEngine::displayNum() {
    m_numberString = m_bRecord ? m_input.toString() : stringForDisplay(m_currentVal);
    if (isNumberInvalid(m_numberString))
        displayError(Error::Overflow);
    else
        setPrimaryDisplay(groupDigits(m_numberString), false);
}

void CalcEngine::displayError(Error error) {
    QString text;
    switch (error) {
    case Error::DivideByZero:
        text = tr("Cannot divide by zero");
        break;
    case Error::Domain:
        text = tr("Invalid input");
        break;
    case Error::Indefinite:
        text = tr("Result is undefined");
        break;
    case Error::Overflow:
        text = tr("Overflow");
        break;
    }
    setPrimaryDisplay(text, true);
    m_bError = true;
    // An error leaves the expression line as it was.
    clearHistoryLine(text);
}

void CalcEngine::setPrimaryDisplay(const QString &text, bool isError) {
    // The error flag itself is m_bError, which Windows sets separately.
    Q_UNUSED(isError);
    m_primaryText = text;
}

QString CalcEngine::stringForDisplay(const Real &value) const {
    QString text = value.format(m_precision, m_nFE);
    // With F-E on, ratpak's NumberToString rounds a number below one at the
    // m_precision-th place after the point (Scientific format, exponent <= 0:
    // length = precision + exponent), so 1 ÷ 11 shows 31 digits and 1 ÷ 3000
    // shows 29. It rounds only a number with at least m_precision digits; a
    // shorter exact value such as 0.125 keeps all of its digits. Below the
    // m_precision-th place ratpak would show no digit at all, so one is kept.
    if (m_nFE && value.isFinite() && !value.isZero() && value.abs() < Real(1)) {
        const int e = text.indexOf('e');
        const int lead = text.mid(e + 1).toInt();
        QString longDigits = value.format(m_precision + 2, true);
        longDigits = longDigits.left(longDigits.indexOf('e'));
        longDigits.remove('-');
        longDigits.remove('.');
        if (lead < 0 && longDigits.size() >= m_precision)
            text = value.format(qMax(1, m_precision + lead + 1), true);
    }
    int e = text.indexOf('e');
    // Ratpak's NumberToString only switches a small number to e-notation when
    // its digits do not fit behind the point: 0.0001 and 0.00012345 stay
    // plain, 1 ÷ 3000 becomes 3.333…e-4. Real::format switches as soon as
    // there are three zeros after the point, so plain notation is restored
    // here whenever the leading zeros plus the significant digits fit.
    if (!m_nFE && e > 0 && e + 1 < text.size() && text.at(e + 1) == '-') {
        QString mantissa = text.left(e);
        const bool negative = mantissa.startsWith('-');
        if (negative)
            mantissa.remove(0, 1);
        mantissa.remove('.');
        bool ok = false;
        const int exponent = text.mid(e + 2).toInt(&ok);
        const int zeros = exponent - 1;
        if (ok && zeros >= 0 && zeros + mantissa.size() <= m_precision) {
            text = (negative ? QStringLiteral("-0.") : QStringLiteral("0.")) + QString(zeros, '0') + mantissa;
            e = -1;
        }
    }
    // Windows always puts a point after the first digit in e-notation
    // ("1.e+16", ratpak's NumberToString), even when nothing follows it.
    if (e > 0 && !text.left(e).contains('.'))
        text.insert(e, '.');
    return text;
}

bool CalcEngine::isNumberInvalid(const QString &numberString) const {
    // Windows's display limit: at most four exponent digits, so anything at or
    // beyond 1e+10000 (or below 1e-9999) is an overflow.
    static const QRegularExpression pattern(QStringLiteral("^[+-]?(\\d*)[.]?(\\d*)(?:e[+-]?(\\d*))?$"));
    const QRegularExpressionMatch match = pattern.match(numberString);
    if (!match.hasMatch())
        return true;
    if (match.capturedLength(3) > 4)
        return true;
    QString integerPart = match.captured(1);
    while (integerPart.startsWith('0'))
        integerPart.remove(0, 1);
    return integerPart.size() + match.capturedLength(2) > m_precision;
}

QString CalcEngine::groupDigits(const QString &numberString) const {
    if (numberString.isEmpty())
        return numberString;
    const bool negative = numberString.startsWith('-');
    const QString body = negative ? numberString.mid(1) : numberString;
    int end = body.indexOf('.');
    if (end < 0)
        end = body.indexOf('e');
    if (end < 0)
        end = body.size();
    const QString integerPart = body.left(end);
    QString grouped;
    for (int i = 0; i < integerPart.size(); ++i) {
        if (i > 0 && (integerPart.size() - i) % 3 == 0)
            grouped += ',';
        grouped += integerPart.at(i);
    }
    return (negative ? QStringLiteral("-") : QString()) + grouped + body.mid(end);
}

Real CalcEngine::doOperation(int op, const Real &lhs, const Real &rhs) {
    try {
        return binaryMath(op, lhs, rhs);
    } catch (Error error) {
        displayError(error);
        return lhs;
    }
}

Real CalcEngine::sciCalcFunctions(const Real &value, int op) {
    try {
        return unaryMath(op, value);
    } catch (Error error) {
        displayError(error);
        return value;
    }
}

// ---------------------------------------------------------------------------
// Arithmetic (scioper.cpp, scifunc.cpp and ratpak's error rules)

Real CalcEngine::binaryMath(int op, const Real &lhs, const Real &rhs) const {
    // DoOperation(op, lhs, rhs) computes "rhs op lhs": rhs is the number
    // before the operator, lhs the one after it.
    const Real a = rhs;
    const Real b = lhs.isZero() ? Real() : lhs;
    Real result;

    auto naturalLog = [](const Real &x) {
        if (x <= Real(0))
            throw Error::Domain;
        return x.ln();
    };
    // Ratpak's powrat rules: 0^0 = 1, 0^negative is invalid, a negative base
    // needs a whole exponent or a fraction with an odd denominator.
    auto power = [&naturalLog](const Real &base, const Real &exponent) {
        if (base.isZero()) {
            if (exponent.isNegative())
                throw Error::Domain;
            return exponent.isZero() ? Real(1) : Real();
        }
        if (base == Real(1))
            return Real(1);
        const Real magnitude = base.abs();
        if ((naturalLog(magnitude) * exponent).abs() > maxExponent())
            throw Error::Domain;
        if (exponent.isInteger())
            return base.pow(exponent);
        if (!base.isNegative())
            return base.pow(exponent);
        // Find the exponent as a fraction p/q with a small denominator.
        const double y = exponent.toDouble();
        double x = std::fabs(y);
        long long p0 = 0, q0 = 1, p1 = 1, q1 = 0;
        for (int step = 0; step < 40; ++step) {
            const double whole = std::floor(x);
            const long long p2 = static_cast<long long>(whole) * p1 + p0;
            const long long q2 = static_cast<long long>(whole) * q1 + q0;
            if (q2 > 1000000)
                break;
            p0 = p1; q0 = q1; p1 = p2; q1 = q2;
            const Real candidate = Real(y < 0 ? -p1 : p1) / Real(q1);
            if ((candidate - exponent).abs() <= exponent.abs() * Real::parse("1e-60")) {
                if (q1 % 2 == 0)
                    throw Error::Domain;
                const Real value = magnitude.pow(exponent);
                return (p1 % 2 == 1) ? -value : value;
            }
            const double fraction = x - whole;
            if (fraction < 1e-300)
                break;
            x = 1.0 / fraction;
        }
        throw Error::Domain;
    };

    switch (op) {
    // Only sums and differences can cancel down to pure rounding noise
    // (√2² − 2); a tiny product or quotient such as 1 ÷ 10^70 is real.
    case IDC_ADD:
        result = a.decimalSum(b);
        break;
    case IDC_SUB:
        result = a.decimalSum(-b);
        break;
    case IDC_MUL:
        result = a * b;
        break;
    case IDC_DIV:
        if (b.isZero())
            throw a.isZero() ? Error::Indefinite : Error::DivideByZero;
        result = a / b;
        break;
    case IDC_MOD:
        // Windows's Mod outside Programmer mode takes the sign of the divisor
        // (modrat), and x Mod 0 is x. Windows divides the exact decimals,
        // so 1 Mod 0.1 is 0; decimalRemainder does that for the numbers the
        // operands stand for (clean decimals, whole numbers below 2^256), and
        // refuses a dividend whose last digits 256 bits cannot hold.
        if (b.isZero()) {
            result = a;
        } else {
            bool known = true;
            result = a.decimalRemainder(b, &known);
            if (!known)
                throw Error::Domain;
            if (!result.isZero() && result.isNegative() != b.isNegative())
                result += b;
        }
        break;
    case IDC_PWR:
        result = power(a, b);
        break;
    case IDC_ROOT: {
        // x yroot y = x^(1/y).
        if (b.isZero())
            throw Error::DivideByZero;
        if (b.isInteger() && !a.isZero()) {
            if ((naturalLog(a.abs()) / b).abs() > maxExponent())
                throw Error::Domain;
            result = a.root(b);
        } else {
            result = power(a, Real(1) / b);
        }
        break;
    }
    case IDC_LOGBASEY: {
        // Of the numbers a and b stand for, as ln and log below.
        const Real top = naturalLog(a.denoised());
        const Real bottom = naturalLog(b.denoised());
        if (bottom.isZero())
            throw top.isZero() ? Error::Indefinite : Error::DivideByZero;
        result = top / bottom;
        break;
    }
    default:
        result = b;
        break;
    }
    if (result.isNaN())
        throw Error::Domain;
    if (!result.isFinite())
        throw Error::Overflow;
    return result;
}

Real CalcEngine::trig(int op, bool inverse, const Real &x) const {
    const Real full = m_angle == 0 ? Real(360) : Real(400);
    auto toRadians = [&](const Real &angle) {
        if (m_angle == 1)
            return angle;
        return angle * Real::pi() / (full / Real(2));
    };
    auto fromRadians = [&](const Real &radians) {
        if (m_angle == 1)
            return radians;
        return radians * (full / Real(2)) / Real::pi();
    };
    // In degrees and gradians the angle is first reduced to less than a
    // turn, exactly, the way ratpak scales a rational: the number the angle
    // stands for (Real::denoised) is divided by the turn, so 10^50 degrees
    // is 280 degrees and 2^140 is 256, while 10^50 converted to radians
    // carries more rounding than a whole turn. An angle of 2^256 or more has
    // lost its last digits (10^99 + 90 is held as 10^99), so its place in
    // the turn is unknown and it is refused rather than given digits that
    // would be guesses.
    auto reduce = [&](const Real &angle) {
        if (m_angle == 1)
            return angle;
        bool known = true;
        const Real reduced = angle.decimalRemainder(full, &known);
        if (!known)
            throw Error::Domain;
        return reduced;
    };
    // In degrees and gradians, whole quarter turns give exact values, so
    // sin 180° is 0 and tan 90° is an error rather than a huge number.
    auto quarterTurn = [&](const Real &angle, int *quarter) {
        if (m_angle == 1)
            return false;
        Real reduced = angle.fmod(full);
        if (reduced.isNegative())
            reduced += full;
        const Real turns = reduced / (full / Real(4));
        if (!turns.isInteger())
            return false;
        *quarter = static_cast<int>(turns.toLongLong() % 4);
        return true;
    };
    // Ratpak's _sinrat and _cosrat set any result at or below rat_smallest,
    // 10^-precision, to zero, so sin 1e-35 and the sine of π typed to 32
    // digits show 0.
    Real smallest;
    mpfr_ui_pow_ui(smallest.raw(), 10, static_cast<unsigned long>(m_precision), MPFR_RNDN);
    smallest = Real(1) / smallest;
    // In radians a huge multiple of π carries more rounding than that: some
    // |x| × 10^-77, taken as |x| × 10^-75 for a few steps of calculating.
    // Where this is no longer small next to a turn no digit of the sine is
    // known, and the angle is refused. A whole number below 2^256 is held
    // exactly and has no rounding (Real::denoised), and from there on its
    // last digits are gone, as for degrees above.
    if (m_angle == 1 && !inverse) {
        static const Real unit = Real(2).pow(Real(256));
        static const Real rounding = Real::parse(QStringLiteral("1e-75"));
        static const Real tooMuch = Real::parse(QStringLiteral("0.01"));
        const Real blur = x.isInteger() ? Real() : x.abs() * rounding;
        if (x.abs() >= unit || blur >= tooMuch)
            throw Error::Domain;
        smallest = qMax(smallest, blur);
    }
    auto ratpakSnap = [&](const Real &value) { return value.abs() <= smallest ? Real() : value; };
    auto sinA = [&](const Real &angle) {
        const Real turn = reduce(angle);
        int q = 0;
        if (quarterTurn(turn, &q))
            return Real(q == 1 ? 1 : q == 3 ? -1 : 0);
        const Real radians = toRadians(turn);
        return ratpakSnap(radians.sin());
    };
    auto cosA = [&](const Real &angle) {
        const Real turn = reduce(angle);
        int q = 0;
        if (quarterTurn(turn, &q))
            return Real(q == 0 ? 1 : q == 2 ? -1 : 0);
        const Real radians = toRadians(turn);
        return ratpakSnap(radians.cos());
    };
    // Ratpak's _tanrat divides the snapped sine by the snapped cosine and
    // refuses a zero cosine.
    auto tanA = [&](const Real &angle) {
        const Real turn = reduce(angle);
        int q = 0;
        if (quarterTurn(turn, &q)) {
            if (q % 2 == 1)
                throw Error::Domain;
            return Real();
        }
        const Real radians = toRadians(turn);
        if (ratpakSnap(radians.cos()).isZero())
            throw Error::Domain;
        if (ratpakSnap(radians.sin()).isZero())
            return Real();
        return radians.tan();
    };
    auto inv = [](const Real &v) {
        if (v.isZero())
            throw Error::DivideByZero;
        return Real(1) / v;
    };
    // Functions with an edge at 1 take the number their argument stands for
    // (Real::denoised): a 1 out of a calculation, cos 60° × 2, may be a hair
    // above or below 1 inside, which is no reason to refuse it or to show
    // 10^-37 for 0.
    auto asinA = [&](const Real &argument) {
        const Real v = argument.denoised();
        if (v.abs() > Real(1))
            throw Error::Domain;
        return fromRadians(v.asin());
    };
    auto acosA = [&](const Real &argument) {
        const Real v = argument.denoised();
        if (v.abs() > Real(1))
            throw Error::Domain;
        return fromRadians(v.acos());
    };
    auto atanA = [&](const Real &v) { return fromRadians(v.atan()); };
    // Ratpak's limits for the hyperbolic functions (Ratpack/transh.cpp):
    // sinhrat and coshrat compute e^x and e^-x through exprat for |x| >= 1,
    // and exprat refuses an exponent beyond ±100000 (rat_max_exp). For
    // x < 1, _sinhrat refuses x below −10000 (IsValidForHypFunc). coshrat
    // drops the sign first, so cosh only has the outer limit; tanhrat calls
    // both, and sech, csch and coth are their reciprocals.
    auto sinhArgument = [](const Real &v) {
        if (v > maxExponent() || v < Real(-10000))
            throw Error::Domain;
        return v;
    };
    auto coshArgument = [](const Real &v) {
        if (v.abs() > maxExponent())
            throw Error::Domain;
        return v;
    };
    auto acoshR = [](const Real &argument) {
        const Real v = argument.denoised();
        if (v < Real(1))
            throw Error::Domain;
        return v.acosh();
    };
    // atanh(x) = ln((1 + x) / (1 − x)) / 2, with ratpak's errors.
    auto atanhR = [](const Real &argument) {
        const Real v = argument.denoised();
        if (v == Real(1))
            throw Error::DivideByZero;
        if (v.abs() >= Real(1))
            throw Error::Domain;
        return v.atanh();
    };

    switch (op) {
    case IDC_SIN: return inverse ? asinA(x) : sinA(x);
    case IDC_COS: return inverse ? acosA(x) : cosA(x);
    case IDC_TAN: return inverse ? atanA(x) : tanA(x);
    case IDC_SEC: return inverse ? acosA(inv(x)) : inv(cosA(x));
    case IDC_CSC: return inverse ? asinA(inv(x)) : inv(sinA(x));
    case IDC_COT: return inverse ? atanA(inv(x)) : inv(tanA(x));
    case IDC_SINH: return inverse ? x.asinh() : sinhArgument(x).sinh();
    case IDC_COSH: return inverse ? acoshR(x) : coshArgument(x).cosh();
    case IDC_TANH: return inverse ? atanhR(x) : sinhArgument(x).tanh();
    case IDC_SECH: return inverse ? acoshR(inv(x)) : inv(coshArgument(x).cosh());
    case IDC_CSCH: return inverse ? inv(x).asinh() : inv(sinhArgument(x).sinh());
    case IDC_COTH: return inverse ? atanhR(inv(x)) : inv(sinhArgument(x).tanh());
    default: return x;
    }
}

Real CalcEngine::unaryMath(int op, const Real &x) {
    Real result;
    auto naturalLog = [](const Real &v) {
        if (v <= Real(0))
            throw Error::Domain;
        return v.ln();
    };
    auto powerOf = [&](const Real &base) {
        // 10^x and 2^x with ratpak's exponent limit.
        if ((base.ln() * x).abs() > maxExponent())
            throw Error::Domain;
        return base.pow(x);
    };

    switch (op) {
    case IDC_PERCENT:
        // With × or ÷ pending, x% is x / 100; otherwise it is a percentage of
        // the number before the operator (200 + 10% → 20).
        if (m_nOpCode == IDC_MUL || m_nOpCode == IDC_DIV)
            result = x / Real(100);
        else
            result = x * (m_lastVal / Real(100));
        break;
    case IDC_SIN: case IDC_COS: case IDC_TAN: case IDC_SEC: case IDC_CSC: case IDC_COT:
    case IDC_SINH: case IDC_COSH: case IDC_TANH: case IDC_SECH: case IDC_CSCH: case IDC_COTH:
        result = trig(op, m_bInv, x);
        break;
    case IDC_REC:
        if (x.isZero())
            throw Error::DivideByZero;
        result = Real(1) / x;
        break;
    case IDC_SQR:
        result = x * x;
        break;
    case IDC_SQRT:
        if (x.isNegative())
            throw Error::Domain;
        result = x.sqrt();
        break;
    case IDC_CUB:
        result = x * x * x;
        break;
    case IDC_CUBEROOT:
        result = x.cbrt();
        break;
    case IDC_LOG:
        if (x <= Real(0))
            throw Error::Domain;
        // As ln: of the number x stands for, so the 1 of tan 45° gives 0.
        result = x.denoised().log10();
        break;
    case IDC_POW10:
        result = powerOf(Real(10));
        break;
    case IDC_POW2:
        result = powerOf(Real(2));
        break;
    case IDC_LN:
        if (m_bInv) {
            if (x.abs() > maxExponent())
                throw Error::Domain;
            result = x.exp();
        } else {
            result = naturalLog(x.denoised());
        }
        break;
    case IDC_FAC:
        // Ratpak's limits: beyond 3249 the result overflows, below −1000 it
        // takes too long; negative whole numbers have no factorial.
        // The operand is the number it stands for: −1 computed as
        // −(sin 30° × 2) is −0.999…9 inside and must not slip past the pole.
        {
            const Real n = x.denoised();
            if (n > Real(3249) || n < Real(-1000))
                throw Error::Overflow;
            if (n.isNegative() && n.isInteger())
                throw Error::Domain;
            result = n.factorial();
        }
        break;
    case IDC_DEGREES:
    case IDC_DMS: {
        // dms turns 1.5 (degrees) into 1.30 (1°30'); degrees goes back.
        // IDC_DEGREES is "inverse dms" in Windows.
        const bool toDegrees = op == IDC_DEGREES ? !m_bInv : m_bInv;
        const Real first(toDegrees ? 100 : 60);
        const Real second(toDegrees ? 60 : 100);
        // Binary rounding can turn 0.3 × 100 into 29.999…; Windows works
        // with exact fractions, so whole numbers within noise are made whole
        // before they are cut.
        auto whole = [](const Real &v) {
            const Real nearest = v.round();
            return (v - nearest).abs() < Real::parse("1e-50") * qMax(v.abs(), Real(1)) ? nearest : v;
        };
        // Cut as floor cuts (below): the 3 of 0.9 ÷ 0.3 is 3°, not 2°59'60".
        const Real angle = x.denoised();
        const Real degrees = angle.trunc();
        Real minutes = whole((angle - degrees) * first);
        Real seconds = minutes;
        minutes = minutes.trunc();
        seconds = (seconds - minutes) * first;
        seconds = seconds / second;
        minutes = (minutes + seconds) / second;
        result = degrees + minutes;
        break;
    }
    // Cutting at whole numbers acts on the number the operand stands for
    // (Real::denoised), so the 11 that 3.3 ÷ 0.3 leaves (10.999…9 inside)
    // floors to 11, as on Windows, whose rationals hold it exactly, while a
    // typed 2.9999999 floors to 2.
    case IDC_CEIL:
        result = x.denoised().ceil();
        break;
    case IDC_FLOOR:
        result = x.denoised().floor();
        break;
    case IDC_ABS:
        result = x.abs();
        break;
    default:
        result = x;
        break;
    }
    if (result.isNaN())
        throw Error::Domain;
    if (!result.isFinite())
        throw Error::Overflow;
    // No snapping here: e^-200 is a real result, not rounding noise. The
    // trigonometric functions snap their own results.
    return result;
}

// ---------------------------------------------------------------------------
// Expression line and history (History.cpp)

int CalcEngine::addToken(const QString &text) {
    m_tokens << text;
    return m_tokens.size() - 1;
}

void CalcEngine::insertToken(const QString &text, int index) {
    m_tokens.insert(qBound(0, index, static_cast<int>(m_tokens.size())), text);
}

void CalcEngine::truncateTokens(int index) {
    if (index >= 0 && index < m_tokens.size())
        m_tokens.erase(m_tokens.begin() + index, m_tokens.end());
}

void CalcEngine::addOperandToHistory(const QString &numberString, bool repetition) {
    m_lastOpStartIndex = addToken(numberString);
    if (repetition)
        setExpressionDisplay();
    m_bLastOpndBrace = false;
    m_lastBinOpStartIndex = -1;
}

void CalcEngine::removeLastOperandFromHistory() {
    truncateTokens(m_lastOpStartIndex);
    setExpressionDisplay();
    m_lastOpStartIndex = -1;
}

void CalcEngine::addBinaryOperatorToHistory(int op, bool noRepetition) {
    m_lastBinOpStartIndex = addToken(QStringLiteral(" "));
    addToken(binaryOperatorText(op));
    addToken(QStringLiteral(" "));
    if (noRepetition)
        setExpressionDisplay();
    m_lastOpStartIndex = -1;
}

void CalcEngine::changeLastBinaryOperator(int op, bool precedenceInversionToHigher) {
    truncateTokens(m_lastBinOpStartIndex);
    if (precedenceInversionToHigher)
        enclosePrecedenceInversionBrackets();
    addBinaryOperatorToHistory(op);
}

void CalcEngine::pushLastOperandStart(int index) {
    const int start = index == -1 ? m_lastOpStartIndex : index;
    if (m_curOperandIndex < MaxPrecedenceDepth)
        m_operandIndices[m_curOperandIndex++] = start;
}

void CalcEngine::popLastOperandStart() {
    if (m_curOperandIndex > 0)
        m_lastOpStartIndex = m_operandIndices[--m_curOperandIndex];
}

void CalcEngine::addOpenBraceToHistory() {
    const int start = addToken(QStringLiteral("("));
    pushLastOperandStart(start);
    setExpressionDisplay();
    m_lastBinOpStartIndex = -1;
}

void CalcEngine::addCloseBraceToHistory() {
    addToken(QStringLiteral(")"));
    setExpressionDisplay();
    popLastOperandStart();
    m_lastBinOpStartIndex = -1;
    m_bLastOpndBrace = true;
}

void CalcEngine::enclosePrecedenceInversionBrackets() {
    const int start = m_curOperandIndex > 0 ? m_operandIndices[m_curOperandIndex - 1] : 0;
    insertToken(QStringLiteral("("), start);
    addToken(QStringLiteral(")"));
}

void CalcEngine::addUnaryOperatorToHistory(int op, bool inverse) {
    // Postfix keys become prefix notation: 4 √ turns "4" into "√(4)". An
    // operand that already has brackets, "(2 + 2)", gets no second pair.
    QString text = unaryOperatorText(op, inverse);
    if (!m_bLastOpndBrace)
        text += '(';
    insertToken(text, m_lastOpStartIndex);
    if (!m_bLastOpndBrace)
        addToken(QStringLiteral(")"));
    setExpressionDisplay();
    m_bLastOpndBrace = false;
    m_lastBinOpStartIndex = -1;
}

void CalcEngine::completeHistoryLine(const QString &result, int opCode, const Real &operand) {
    m_history.prepend({tokensToText(m_tokens), result, m_currentVal, opCode, operand});
    // 0.12.0: also into the tab shown of Simple or Scientific (ModeSheets).
    emit calculationDone(m_history.constFirst().expression, result);
    if (m_history.size() > MaxHistoryItems)
        m_history.resize(MaxHistoryItems);
    ++m_stateRevision;
    reinitHistoryLine();
}

void CalcEngine::completeEquation(const QString &result, int opCode, const Real &operand) {
    addToken(QStringLiteral("="));
    setExpressionDisplay();
    completeHistoryLine(result, opCode, operand);
}

void CalcEngine::clearHistoryLine(const QString &errorText) {
    // After an error the expression stays on screen.
    if (errorText.isEmpty()) {
        clearExpressionDisplay();
        reinitHistoryLine();
    }
}

void CalcEngine::reinitHistoryLine() {
    m_lastOpStartIndex = -1;
    m_lastBinOpStartIndex = -1;
    m_curOperandIndex = 0;
    m_bLastOpndBrace = false;
    m_tokens.clear();
}

void CalcEngine::setExpressionDisplay() {
    m_expressionText = tokensToText(m_tokens);
}

void CalcEngine::clearExpressionDisplay() {
    m_expressionText.clear();
}

QString CalcEngine::tokensToText(const QStringList &tokens) {
    QString text = tokens.join(QString());
    // Windows draws '=' with a gap before it ("5 + 3 =").
    if (text.endsWith('=')) {
        text.chop(1);
        text = text.trimmed() + QStringLiteral(" =");
    }
    return text.trimmed();
}

QString CalcEngine::binaryOperatorText(int op) const {
    switch (op) {
    case IDC_ADD: return QStringLiteral("+");
    case IDC_SUB: return QStringLiteral("−");
    case IDC_MUL: return QStringLiteral("×");
    case IDC_DIV: return QStringLiteral("÷");
    case IDC_MOD: return QStringLiteral("Mod");
    case IDC_PWR: return QStringLiteral("^");
    case IDC_ROOT: return QStringLiteral("yroot");
    case IDC_LOGBASEY: return QStringLiteral("log base");
    default: return QString();
    }
}

QString CalcEngine::unaryOperatorText(int op, bool inverse) const {
    // Windows's CEngineStrings.resw: ₀ marks degrees, ᵣ radians, ₉ gradians.
    static const QString angleMarks[] = {QStringLiteral("₀"), QStringLiteral("ᵣ"), QStringLiteral("₉")};
    static const QString inverseMark = QStringLiteral("⁻¹");
    auto angled = [&](const char *name) {
        return QString::fromLatin1(name) + angleMarks[m_angle] + (inverse ? inverseMark : QString());
    };
    auto hyperbolic = [&](const char *name) {
        return QString::fromLatin1(name) + (inverse ? inverseMark : QString());
    };
    switch (op) {
    case IDC_SIN: return angled("sin");
    case IDC_COS: return angled("cos");
    case IDC_TAN: return angled("tan");
    case IDC_SEC: return angled("sec");
    case IDC_CSC: return angled("csc");
    case IDC_COT: return angled("cot");
    case IDC_SINH: return hyperbolic("sinh");
    case IDC_COSH: return hyperbolic("cosh");
    case IDC_TANH: return hyperbolic("tanh");
    case IDC_SECH: return hyperbolic("sech");
    case IDC_CSCH: return hyperbolic("csch");
    case IDC_COTH: return hyperbolic("coth");
    case IDC_LN: return inverse ? QStringLiteral("e^") : QStringLiteral("ln");
    case IDC_LOG: return QStringLiteral("log");
    case IDC_SQRT: return QStringLiteral("√");
    case IDC_SQR: return QStringLiteral("sqr");
    case IDC_CUB: return QStringLiteral("cube");
    case IDC_CUBEROOT: return QStringLiteral("cuberoot");
    case IDC_FAC: return QStringLiteral("fact");
    case IDC_REC: return QStringLiteral("1/");
    case IDC_DMS: return inverse ? QStringLiteral("degrees") : QStringLiteral("dms");
    case IDC_DEGREES: return QStringLiteral("degrees");
    case IDC_SIGN: return QStringLiteral("negate");
    case IDC_POW10: return QStringLiteral("10^");
    case IDC_POW2: return QStringLiteral("2^");
    case IDC_ABS: return QStringLiteral("abs");
    case IDC_CEIL: return QStringLiteral("ceil");
    case IDC_FLOOR: return QStringLiteral("floor");
    case IDC_PERCENT: return QStringLiteral("%");
    default: return QString();
    }
}
