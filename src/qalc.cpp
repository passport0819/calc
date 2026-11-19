#include "qalc.h"

#include "converter.h"
#include "freetext.h"
#include "real.h"

#include <algorithm>
#include <map>
#include <vector>

#include <QDir>
#include <QElapsedTimer>

#include <QRegularExpression>
#include <QCoreApplication>
#include <QFile>
#include <QHash>

#include <libqalculate/qalculate.h>

#include <clocale>
#include <locale.h>
#include <set>

namespace {

// libqalculate reads and prints numbers through the C library, which follows
// LC_NUMERIC: under German it would read "1.5" as 15. FreeText always hands
// over '.' as the decimal point, so every call runs under the C locale.
class CNumericLocale {
public:
    CNumericLocale() {
        static const locale_t c = newlocale(LC_NUMERIC_MASK, "C", static_cast<locale_t>(nullptr));
        m_previous = c ? uselocale(c) : static_cast<locale_t>(nullptr);
    }
    ~CNumericLocale() {
        if (m_previous)
            uselocale(m_previous);
    }
    CNumericLocale(const CNumericLocale &) = delete;
    CNumericLocale &operator=(const CNumericLocale &) = delete;

private:
    locale_t m_previous = static_cast<locale_t>(nullptr);
};

// Calculated with far more digits than shown, so rounding never shows.
constexpr int EvalPrecision = 40;
// Shown like calc's other modes: 16 significant digits.
constexpr int ShownPrecision = 16;
constexpr int NumberPrecision = 32;

QString fromStd(const std::string &s) { return QString::fromStdString(s); }

// What each notepad reference was typed as ("6.5 L / 100 km"), where its
// value has lost the units typed (libqalculate keeps L / km as m²). The
// unit a result comes back in is chosen from these, so a line that uses
// the name reads like the same amounts typed into it.
std::map<const Variable *, MathStructure> &typedForms() {
    static std::map<const Variable *, MathStructure> forms;
    return forms;
}

// What a variable stands for when units are chosen: its typed form, or its
// value when there is none.
const MathStructure *typedFormOf(const MathStructure &m) {
    if (!m.isVariable() || !m.variable()->isKnown())
        return nullptr;
    const auto found = typedForms().find(m.variable());
    return found != typedForms().end() ? &found->second : &static_cast<KnownVariable *>(m.variable())->get();
}

// Every unit in a structure, including those inside the values of variables
// (a notepad reference to "5 km" brings km with it).
void collectUnits(const MathStructure &m, std::set<Unit *> &units) {
    if (m.isUnit())
        units.insert(m.unit());
    if (m.isVariable() && m.variable()->isKnown())
        collectUnits(static_cast<KnownVariable *>(m.variable())->get(), units);
    for (size_t i = 0; i < m.size(); ++i)
        collectUnits(m[i], units);
}

// The units of a structure in the order they were typed, each once.
void unitsInOrder(const MathStructure &m, std::vector<Unit *> &units) {
    if (m.isUnit() && std::find(units.begin(), units.end(), m.unit()) == units.end())
        units.push_back(m.unit());
    if (const MathStructure *form = typedFormOf(m))
        unitsInOrder(*form, units);
    for (size_t i = 0; i < m.size(); ++i)
        unitsInOrder(m[i], units);
}

// A unit's prefix, nullptr for none (libqalculate also writes "none" as
// a null prefix of its own).
Prefix *prefixOf(const MathStructure &unit) {
    Prefix *prefix = unit.prefix();
    return prefix == CALCULATOR->getDecimalNullPrefix() || prefix == CALCULATOR->getBinaryNullPrefix() ? nullptr : prefix;
}

// The prefixes each unit was typed with (km, m: metre with kilo and none).
void typedPrefixes(const MathStructure &m, std::map<Unit *, std::set<Prefix *>> &prefixes) {
    if (m.isUnit())
        prefixes[m.unit()].insert(prefixOf(m));
    if (const MathStructure *form = typedFormOf(m))
        typedPrefixes(*form, prefixes);
    for (size_t i = 0; i < m.size(); ++i)
        typedPrefixes(m[i], prefixes);
}

// True when one unit appears with two prefixes in a calculated value:
// "0.02 kg/g" out of 10 kg / 500 g, "km·m²". libqalculate keeps typed
// prefixes, so such a value has not been cancelled or added yet.
bool mixedPrefixes(const MathStructure &value) {
    std::map<Unit *, std::set<Prefix *>> prefixes;
    typedPrefixes(value, prefixes);
    for (const auto &unit : prefixes)
        if (unit.second.size() > 1)
            return true;
    return false;
}

// An absolute temperature scale (°C, °F, °R): one of kelvin's kind other
// than kelvin itself, which also stands for a difference.
bool isTemperatureScale(Unit *unit) {
    static Unit *const kelvin = CALCULATOR->getUnit("K");
    return kelvin && unit != kelvin && unit->baseUnit() == kelvin;
}

// The temperature scales the terms of each sum in m were typed in, in
// typing order. Two of them in one sum have no meaning ("100 °F − 20 °C"
// mixes an absolute value with an offset); one scale with kelvin is a
// temperature changed by a difference ("20 °C + 5 K" = 25 °C).
void scalesInSums(const MathStructure &m, std::vector<Unit *> &scales, bool &kelvinToo) {
    if (const MathStructure *form = typedFormOf(m))
        scalesInSums(*form, scales, kelvinToo);
    if (m.isAddition()) {
        std::vector<Unit *> units;
        unitsInOrder(m, units);
        std::vector<Unit *> here;
        bool kelvin = false;
        for (Unit *unit : units) {
            if (isTemperatureScale(unit))
                here.push_back(unit);
            else if (unit == CALCULATOR->getUnit("K"))
                kelvin = true;
        }
        if (here.size() > 1 || (here.size() == 1 && kelvin)) {
            for (Unit *unit : here)
                if (std::find(scales.begin(), scales.end(), unit) == scales.end())
                    scales.push_back(unit);
            kelvinToo = kelvinToo || kelvin;
        }
    }
    for (size_t i = 0; i < m.size(); ++i)
        scalesInSums(m[i], scales, kelvinToo);
}

// libqalculate leaves 0⁰ as it is; calc's Scientific mode and Windows
// give 1. True when one was replaced.
bool zeroPowersToOne(MathStructure &m) {
    bool changed = false;
    for (size_t i = 0; i < m.size(); ++i)
        changed = zeroPowersToOne(m[i]) || changed;
    if (m.isPower() && m.size() == 2 && m[0].isZero() && m[1].isZero()) {
        m.set(1, 1, 0);
        changed = true;
    }
    return changed;
}

// 0 / 0 left as 0 × 0⁻¹: undefined rather than a division by zero.
bool zeroByZero(const MathStructure &m) {
    if (m.isMultiplication()) {
        bool zero = false, byZero = false;
        for (size_t i = 0; i < m.size(); ++i) {
            zero = zero || m[i].isZero();
            byZero = byZero || (m[i].isPower() && m[i].size() == 2 && m[i][0].isZero() && m[i][1].isNumber()
                                && m[i][1].number().isNegative());
        }
        if (zero && byZero)
            return true;
    }
    for (size_t i = 0; i < m.size(); ++i)
        if (zeroByZero(m[i]))
            return true;
    return false;
}

// An amount of a unit (300000 m) shown with the largest typed prefix that
// keeps the number at 1 or more (300 km); with L typed too, 1500 mL stays
// 1.5 L. None fits: the smallest typed one (0.5 km).
void usePrefix(MathStructure &m, const std::set<Prefix *> &typed) {
    if (!m.isMultiplication() || m.size() != 2 || !m[0].isNumber() || !m[1].isUnit() || prefixOf(m[1]))
        return;
    Number amount = m[0].number();
    amount.abs();
    auto valueOf = [](Prefix *prefix) { return prefix ? prefix->value() : Number(1, 1); };
    Prefix *best = nullptr;
    bool found = false;
    for (Prefix *prefix : typed) {
        const Number value = valueOf(prefix);
        if (amount.isGreaterThanOrEqualTo(value) && (!found || value.isGreaterThan(valueOf(best)))) {
            best = prefix;
            found = true;
        }
    }
    for (Prefix *prefix : typed) {
        if (!found || (!amount.isGreaterThanOrEqualTo(valueOf(best)) && valueOf(prefix).isLessThan(valueOf(best)))) {
            best = prefix;
            found = true;
        }
    }
    if (!best)
        return;
    m[0].number() /= best->value();
    m[1].setPrefix(best);
}

// The units of a structure raised to a power (m in m³).
void poweredUnits(const MathStructure &m, std::set<Unit *> &units) {
    if (m.isPower() && m.size() == 2 && m[0].isUnit())
        units.insert(m[0].unit());
    if (m.isVariable() && m.variable()->isKnown())
        poweredUnits(static_cast<KnownVariable *>(m.variable())->get(), units);
    for (size_t i = 0; i < m.size(); ++i)
        poweredUnits(m[i], units);
}

// True when m is one amount of exactly this unit: "18.5 L", "L".
bool isAmountOf(const MathStructure &m, Unit *unit) {
    if (m.isUnit())
        return m.unit() == unit;
    return m.isMultiplication() && m.size() == 2 && m[0].isNumber() && m[1].isUnit() && m[1].unit() == unit;
}

// A unit raised to a power that is no whole number ("4 × √(m)" out of
// "√(16 m)"), or a power with a unit in its exponent ("2^(3 m)"): no
// amount anybody can read.
bool unitPowerUnresolved(const MathStructure &m) {
    if (m.isPower() && m.size() == 2) {
        std::set<Unit *> base, exponent;
        collectUnits(m[0], base);
        collectUnits(m[1], exponent);
        if (!exponent.empty())
            return true;
        if (!base.empty() && !(m[1].isNumber() && m[1].number().isInteger()))
            return true;
    }
    for (size_t i = 0; i < m.size(); ++i)
        if (unitPowerUnresolved(m[i]))
            return true;
    return false;
}

// A result calc may show: numbers and units joined by arithmetic, nothing
// left unevaluated. why says what is wrong otherwise.
bool isPlain(const MathStructure &m, QString &why) {
    if (unitPowerUnresolved(m)) {
        if (why.isEmpty())
            why = QStringLiteral("No plain result");
        return false;
    }
    switch (m.type()) {
    case STRUCT_NUMBER: {
        const Number &n = m.number();
        if (n.hasImaginaryPart()) {
            why = QStringLiteral("Invalid input");
            return false;
        }
        // ln 0 is −∞: no number, as for a logarithm of a negative one.
        if (n.isInfinite()) {
            why = QStringLiteral("Invalid input");
            return false;
        }
        if (n.isUndefined()) {
            why = QStringLiteral("Result is undefined");
            return false;
        }
        return true;
    }
    case STRUCT_UNIT:
        return true;
    case STRUCT_MULTIPLICATION:
    case STRUCT_ADDITION:
    case STRUCT_POWER:
    case STRUCT_INVERSE:
    case STRUCT_DIVISION:
    case STRUCT_NEGATE:
        for (size_t i = 0; i < m.size(); ++i)
            if (!isPlain(m[i], why))
                return false;
        return true;
    case STRUCT_FUNCTION:
        // A function libqalculate could not calculate for a plain number:
        // tan 90°, outside of what the function is defined for.
        if (why.isEmpty())
            why = QStringLiteral("Invalid input");
        return false;
    default:
        if (why.isEmpty())
            why = QStringLiteral("not understood");
        return false;
    }
}

// Groups the integer digits of every number in a printed result with ','
// like calc's display; decimals, exponents and powers stay as they are. Also writes
// the exponent the way calc's other modes do ("1e30" -> "1e+30").
QString groupDigits(const QString &text) {
    QString out;
    out.reserve(text.size() + 8);
    int i = 0;
    while (i < text.size()) {
        const QChar c = text.at(i);
        if (!c.isDigit() || c.unicode() > 127) {
            out += c;
            ++i;
            continue;
        }
        int end = i;
        while (end < text.size() && text.at(end).isDigit() && text.at(end).unicode() <= 127)
            ++end;
        const QString run = text.mid(i, end - i);
        const QChar before = i > 0 ? text.at(i - 1) : QChar();
        // A power's exponent is no amount: "km^1000000".
        const bool decimals = before == QLatin1Char('.') || before == QLatin1Char('^');
        const bool exponent = (before == QLatin1Char('e') || before == QLatin1Char('-') || before == QLatin1Char('+'))
                              && i >= 2 && (text.at(i - 2).isDigit() || text.at(i - 2) == QLatin1Char('e'));
        if (decimals || exponent || run.size() <= 3) {
            out += run;
        } else {
            const int head = run.size() % 3;
            for (int k = 0; k < run.size(); ++k) {
                if (k > 0 && (k - head) % 3 == 0)
                    out += QLatin1Char(',');
                out += run.at(k);
            }
        }
        i = end;
    }
    static const QRegularExpression positiveExponent(QStringLiteral("(\\d)e(\\d)"));
    out.replace(positiveExponent, QStringLiteral("\\1e+\\2"));
    return out;
}

PrintOptions printOptions(bool unicode, bool longNames, int precision) {
    PrintOptions po;
    // libqalculate writes a whole number out in full up to 19 digits,
    // beyond the precision; calc shows 16 significant digits, so a larger
    // one switches to e-notation like every other result (1e+16).
    po.min_exp = precision;
    // Names with an underscore read as words: "fl oz", "nautical mile".
    po.hide_underscore_spaces = true;
    po.use_unicode_signs = unicode;
    po.abbreviate_names = !longNames;
    po.spacious = true;
    po.number_fraction_format = FRACTION_DECIMAL;
    po.interval_display = INTERVAL_DISPLAY_MIDPOINT;
    po.digit_grouping = DIGIT_GROUPING_NONE;
    po.decimalpoint_sign = ".";
    po.comma_sign = ",";
    po.lower_case_e = true;
    po.show_ending_zeroes = false;
    po.use_unit_prefixes = true;
    po.multiplication_sign = MULTIPLICATION_SIGN_X;
    po.division_sign = DIVISION_SIGN_SLASH;
    po.short_multiplication = false;
    po.excessive_parenthesis = false;
    return po;
}

// The largest binary exponent of a number, real and imaginary part, about
// log2 |n|; 0 for zero, infinity and undefined.
long binaryExponent(const Number &n) {
    long most = 0;
    if (n.isUndefined())
        return 0;
    if (n.isFloatingPoint()) {
        for (const mpfr_t *f : {&n.internalLowerFloat(), &n.internalUpperFloat()})
            if (mpfr_regular_p(*f))
                most = std::max(most, std::labs(long(mpfr_get_exp(*f))));
    } else if (!n.isInfinite(true)) {
        const mpq_t &q = n.internalRational();
        if (mpq_sgn(q) != 0)
            most = std::labs(long(mpz_sizeinbase(mpq_numref(q), 2)) - long(mpz_sizeinbase(mpq_denref(q), 2)));
    }
    if (const Number *imaginary = n.internalImaginary())
        most = std::max(most, binaryExponent(*imaginary));
    return most;
}

// A number in m too large (or too small) to be printed in time: libqalculate
// prints 6.8e+150514997 by working out 10^150514997 digit for digit, which
// takes up to a minute and cannot be stopped. A decimal exponent of a
// million (3,321,929 in binary) prints in a few milliseconds.
bool beyondPrinting(const MathStructure &m) {
    constexpr long Limit = 3321929; // 10^1,000,000 ≈ 2^3,321,928.1
    if (m.isNumber())
        return binaryExponent(m.number()) > Limit;
    for (size_t i = 0; i < m.size(); ++i)
        if (beyondPrinting(m[i]))
            return true;
    return false;
}

} // namespace

// A currency raised to a power other than 1 or -1 somewhere in m.
bool currencyPowered(const MathStructure &m) {
    if (m.isPower() && m.size() == 2 && m[0].isUnit() && m[0].unit()->isCurrency()) {
        const MathStructure &e = m[1];
        if (!e.isNumber() || !(e.number().isOne() || e.number().isMinusOne()))
            return true;
    }
    for (size_t i = 0; i < m.size(); ++i)
        if (currencyPowered(m[i]))
            return true;
    return false;
}

QString &ratesDirectory() {
    static QString dir = [] {
        QString state = qEnvironmentVariable("XDG_STATE_HOME");
        if (state.isEmpty())
            state = QDir::homePath() + QStringLiteral("/.local/state");
        return state + QStringLiteral("/calc/qalculate");
    }();
    return dir;
}

// Points libqalculate at calc's own rate files; it reads the variable every
// time it looks for them.
void applyRatesDirectory() {
    QDir().mkpath(ratesDirectory());
    // Set only when it changes: libqalculate's own thread may read the
    // environment, and setting it is not safe while another thread reads.
    const QByteArray dir = QFile::encodeName(ratesDirectory());
    if (qgetenv("QALCULATE_USER_DIR") != dir)
        qputenv("QALCULATE_USER_DIR", dir);
}

// The currency a currency unit stands for: its own code ("USD"), the code of
// the unit it is defined by (US cent -> "USD", euro cent -> "EUR"), or empty
// when it is none of calc's. rated: calc has a rate for it; fixed: an old
// euro currency with its fixed conversion rate.
QString currencyOf(Unit *unit, const QHash<QString, Qalc::RateInfo> &rates, bool &rated, bool &fixed) {
    rated = fixed = false;
    for (int depth = 0; unit && depth < 8; ++depth) {
        const QString code = QString::fromStdString(unit->referenceName());
        if (code == QLatin1String("EUR"))
            return code;
        if (rates.contains(code)) {
            rated = true;
            return code;
        }
        if (Qalc::fixedEuroCurrencies().contains(code)) {
            fixed = true;
            return code;
        }
        if (unit->subtype() != SUBTYPE_ALIAS_UNIT)
            return {};
        unit = static_cast<AliasUnit *>(unit)->firstBaseUnit();
    }
    return {};
}

struct Qalc::Private {
    EvaluationOptions eo;
    QHash<QString, Qalc::RateInfo> rates;
    QHash<int, KnownVariable *> references;
    MathStructure last;
    // What the last line was typed as (its target when it converts).
    MathStructure lastTyped;
    bool lastOk = false;
    Unit *wattHour = nullptr;

    // The time limit of one line: everything libqalculate does for it
    // (calculating, converting, printing) comes out of TimeoutMs, counted
    // from the start of evaluate(). timedOut: something was stopped, or
    // found no time left; the line is then "Too complex".
    QElapsedTimer clock;
    bool timedOut = false;

    void startClock() {
        clock.start();
        timedOut = false;
    }
    int remaining() const { return TimeoutMs - int(clock.elapsed()); }

    // Runs work under libqalculate's control with the time that is left;
    // false when it was stopped. (libqalculate reads 0 as "no limit", so
    // no time left means it does not run at all.)
    template <typename Work> bool controlled(Work work) {
        const int ms = remaining();
        if (ms < 1) {
            timedOut = true;
            return false;
        }
        CALCULATOR->startControl(ms);
        work();
        const bool stopped = CALCULATOR->aborted();
        CALCULATOR->stopControl();
        timedOut = timedOut || stopped;
        return !stopped;
    }

    // CALCULATOR->calculate() with the time that is left.
    bool calculate(MathStructure &out, const std::string &expression, const EvaluationOptions &eo,
                   MathStructure *parsed = nullptr, MathStructure *target = nullptr) {
        const int ms = remaining();
        if (ms < 1 || !CALCULATOR->calculate(&out, expression, ms, eo, parsed, target)) {
            timedOut = true;
            return false;
        }
        return true;
    }

    // Prints with the given number of significant digits. autoPrefixes:
    // libqalculate picks each unit's prefix (500 mm); otherwise the units
    // keep the prefixes they carry (0.5 m).
    QString print(MathStructure m, int precision, bool unicode, bool longNames = false, bool format = true,
                  bool autoPrefixes = true) {
        PrintOptions po = printOptions(unicode, longNames, precision);
        po.use_unit_prefixes = autoPrefixes;
        CALCULATOR->setPrecision(precision);
        std::string text;
        controlled([&] {
            if (format)
                m.format(po);
            text = m.print(po);
        });
        CALCULATOR->setPrecision(EvalPrecision);
        return fromStd(text);
    }

    // A value as the notepad shows it: digits grouped, and an amount of one
    // currency rounded like the converter rounds it, so both show the same
    // ("1,047,533.09 AOA"); libqalculate's own rounding of currencies varies
    // from 0 to 4 decimals.
    QString show(const MathStructure &value, bool autoPrefixes = true) {
        QString text = groupDigits(print(value, ShownPrecision, true, false, true, autoPrefixes));
        if (value.isMultiplication() && value.size() == 2 && value[0].isNumber() && value[1].isUnit()
            && value[1].unit()->isCurrency()) {
            bool parsed = false;
            const Real number = Real::parse(print(value[0], EvalPrecision, false, false, false), &parsed);
            QString shown = parsed ? Converter::formatAmount(number, fromStd(value[1].unit()->referenceName())) : QString();
            // An amount too small for cents keeps all its digits (0.00002 €).
            if (!shown.isEmpty()) {
                // The converter writes '-'; every other result has '−'.
                if (shown.startsWith(QLatin1Char('-')))
                    shown.replace(0, 1, QChar(0x2212));
                text = shown + QLatin1Char(' ') + fromStd(value[1].unit()->print(false, true, true));
            }
        }
        return displayNames(text);
    }

    // Names libqalculate has no symbol for: the euro cent (its own name is
    // "eurocent") and calc's German Pfund.
    static QString displayNames(QString text) {
        static const QRegularExpression cent(QStringLiteral("\\beurocents?\\b"));
        static const QRegularExpression pfund(QStringLiteral("\\bpfund[_ ]de\\b"));
        text.replace(cent, QStringLiteral("ct"));
        text.replace(pfund, QStringLiteral("Pfund"));
        return text;
    }

    // Collects the messages of the last call; true when one of them means
    // the expression was not read as typed.
    bool takeMessages(QString &first) {
        bool bad = false;
        while (CalculatorMessage *message = CALCULATOR->message()) {
            // "5 km / 2 h" is read as 5 km / (2 h), which readAs shows;
            // libqalculate only warns that a reader might differ.
            const bool harmless = message->type() == MESSAGE_WARNING
                                  && fromStd(message->message()).contains(QLatin1String("ambiguous"));
            if (!harmless && (message->type() == MESSAGE_ERROR || message->type() == MESSAGE_WARNING)) {
                bad = true;
                if (first.isEmpty())
                    first = fromStd(message->message());
            }
            CALCULATOR->nextMessage();
        }
        return bad;
    }
};

Qalc &Qalc::instance() {
    static Qalc qalc;
    return qalc;
}

Qalc::Qalc() : d(new Private) {
    const CNumericLocale cLocale;
    applyRatesDirectory();
    if (!CALCULATOR)
        new Calculator(true);
    // libqalculate calculates in a thread of its own (for the time limit);
    // it must end before the program does, or the program never exits.
    qAddPostRoutine([] { CALCULATOR->terminateThreads(); });
    // Only the definitions that ship with libqalculate; the user's own
    // Qalculate! definitions and exchange rates stay out of calc. The rates
    // must be there before the definitions, or "$", "£" and "¥" are not
    // tied to their currencies. Their age shows as the rates date of each
    // result; libqalculate's warning about it would refuse every line.
    CALCULATOR->setExchangeRatesWarningEnabled(false);
    CALCULATOR->loadExchangeRates();
    CALCULATOR->loadGlobalDefinitions();
    if (Unit *euro = CALCULATOR->getUnit("EUR"))
        CALCULATOR->setLocalCurrency(euro);
    // Amounts read like every other result, number first: "125 $", not
    // "$ × 125" (calc prints with an explicit multiplication sign).
    CALCULATOR->place_currency_code_before = false;
    CALCULATOR->place_currency_sign_before = false;
    CALCULATOR->place_currency_code_before_negative = false;
    CALCULATOR->place_currency_sign_before_negative = false;
    // No currency counts until calc's rate table says where its rate is from.
    loadRates(ratesDirectory(), {});
    CALCULATOR->useDecimalPoint(false);
    CALCULATOR->setPrecision(EvalPrecision);

    // The German "Pfund": 500 g. FreeText asks which pound is meant.
    if (Unit *gram = CALCULATOR->getUnit("g"))
        CALCULATOR->addUnit(new AliasUnit("Mass", "pfund_de", "", "", "Pfund (500 g)", gram, "500", 1, "", false, true));
    // libqalculate has no watt-hour; calc shows an amount of energy typed
    // in watt-hours (or as watts × hours) in them: "3,500 kWh", not
    // 12,600,000,000 J.
    if (Unit *joule = CALCULATOR->getUnit("J")) {
        auto *wattHour = new AliasUnit("Energy", "Wh", "", "", "Watt-hour", joule, "3600", 1, "", false, true);
        ExpressionName symbol = wattHour->getName(1);
        symbol.abbreviation = true;
        symbol.case_sensitive = true;
        wattHour->setName(symbol, 1);
        CALCULATOR->addUnit(wattHour);
        d->wattHour = wattHour;
    }
    // Names of libqalculate's that are no words or symbols on the screen.
    // The year's symbols "a_j" and "yr" stop being symbols, so a year is
    // shown as "year", like "month" and "week".
    if (Unit *year = CALCULATOR->getUnit("year")) {
        for (size_t i = 1; i <= year->countNames(); ++i) {
            if (year->getName(i).name != "a_j" && year->getName(i).name != "yr")
                continue;
            ExpressionName name = year->getName(i);
            name.abbreviation = false;
            year->setName(name, i);
        }
    }
    // The calorie's first symbol is "cal_th"; behind "cal", "kcal" shows.
    if (Unit *calorie = CALCULATOR->getUnit("cal_th")) {
        for (size_t i = 1; i <= calorie->countNames(); ++i) {
            if (calorie->getName(i).name != "cal_th")
                continue;
            const ExpressionName name = calorie->getName(i);
            calorie->removeName(i);
            calorie->addName(name);
            break;
        }
    }
    // bit and bar have no symbol, so their prefixes were written out
    // ("kilobit", "millibar"); their names serve as symbols too.
    for (const char *unitName : {"bit", "bar"}) {
        if (Unit *unit = CALCULATOR->getUnit(unitName)) {
            ExpressionName symbol(unitName);
            symbol.abbreviation = true;
            symbol.case_sensitive = true;
            unit->addName(symbol);
        }
    }

    // libqalculate's horsepower is 745.6999871… W, a slip in the seventh
    // digit; the mechanical horsepower is 550 ft·lbf/s = 745.69987158227022 W
    // exactly, as calc's converter has it.
    if (Unit *hp = CALCULATOR->getUnit("hp"); hp && hp->subtype() == SUBTYPE_ALIAS_UNIT)
        static_cast<AliasUnit *>(hp)->setExpression("745.69987158227022");

    // "2 kg 500 g" is one amount only when both units are of one kind,
    // the second smaller than the first.
    FreeText::setUnitRatio([this](const QString &a, const QString &b) { return unitRatio(a, b); });
    // "Wurzel aus 16 m²" takes the unit into the root, "√16 km/h" does not.
    FreeText::setPlainRoot([this](const QString &unit, int degree) { return rootIsPlain(unit, degree); });

    EvaluationOptions &eo = d->eo;
    eo.approximation = APPROXIMATION_APPROXIMATE;
    eo.interval_calculation = INTERVAL_CALCULATION_NONE;
    eo.mixed_units_conversion = MIXED_UNITS_CONVERSION_NONE;
    eo.auto_post_conversion = POST_CONVERSION_NONE;
    eo.keep_prefixes = true;
    eo.allow_complex = true;
    eo.parse_options.angle_unit = ANGLE_UNIT_DEGREES;
    eo.parse_options.unknowns_enabled = false;
    eo.parse_options.limit_implicit_multiplication = true;
    eo.parse_options.dot_as_separator = false;
    eo.parse_options.comma_as_separator = false;
}

void Qalc::setRatesDir(const QString &dir) {
    ratesDirectory() = dir;
    if (CALCULATOR)
        applyRatesDirectory();
}

const QStringList &Qalc::fixedEuroCurrencies() {
    // The currencies replaced by the euro, which libqalculate defines with
    // their irrevocable conversion rates.
    static const QStringList codes = {"ATS", "BEF", "BGN", "CYP", "DEM", "EEK", "ESP", "FIM", "FRF", "GRD", "HRK",
                                      "IEP", "ITL", "LTL", "LUF", "LVL", "MTL", "NLG", "PTE", "SIT", "SKK"};
    return codes;
}

namespace {
int &ratesGeneration() {
    static int generation = 0;
    return generation;
}
} // namespace

int Qalc::generation() {
    return ratesGeneration();
}

QSet<QString> Qalc::loadRates(const QString &dir, const QHash<QString, RateInfo> &info) {
    const CNumericLocale cLocale;
    ++ratesGeneration();
    ratesDirectory() = dir;
    applyRatesDirectory();
    if (!info.isEmpty())
        CALCULATOR->loadExchangeRates();
    QString ignored;
    d->takeMessages(ignored);
    d->rates = info;
    QSet<QString> active;
    static const QRegularExpression code(QStringLiteral("^[A-Z]{3}$"));
    for (Unit *unit : CALCULATOR->units) {
        if (!unit->isCurrency())
            continue;
        const QString name = fromStd(unit->referenceName());
        if (!code.match(name).hasMatch())
            continue; // euro cent, US cent: follow their currency
        // libqalculate also makes a bare unit for every unknown code in the
        // market file (crypto tokens such as "NFT", named by their code);
        // only the currencies it defines with a name count.
        const bool named = fromStd(unit->title(false)) != name && !unit->title(false).empty();
        const bool on = name == QLatin1String("EUR") || fixedEuroCurrencies().contains(name)
                        || (info.contains(name) && named);
        unit->setActive(on);
        if (on)
            active.insert(name);
    }
    FreeText::setCurrencyCodes(active);
    return active;
}

QString Qalc::currencyTitle(const QString &code) const {
    for (Unit *unit : CALCULATOR->units)
        if (unit->isCurrency() && fromStd(unit->referenceName()) == code)
            return fromStd(unit->title(false));
    return code;
}

QString Qalc::referenceName(int index) {
    return QStringLiteral("zzcalcref%1").arg(index);
}

bool Qalc::knows(const QString &name) const {
    const CNumericLocale cLocale;
    const std::string n = name.toStdString();
    if (CALCULATOR->getActiveFunction(n) || CALCULATOR->getActiveVariable(n))
        return true;
    // A unit, possibly with a prefix ("km"), reads as one unit and nothing
    // else: no product of several units, no message.
    MathStructure parsed;
    QString message;
    CALCULATOR->parse(&parsed, n, d->eo.parse_options);
    const bool bad = d->takeMessages(message);
    return !bad && parsed.isUnit();
}

void Qalc::storeLastAs(int index) {
    KnownVariable *&variable = d->references[index];
    if (!variable) {
        variable = new KnownVariable("", referenceName(index).toStdString(), MathStructure());
        CALCULATOR->addVariable(variable);
    }
    MathStructure value = d->last;
    if (!d->lastOk)
        value.setUndefined();
    variable->set(value);
    if (d->lastOk)
        typedForms()[variable] = d->lastTyped;
    else
        typedForms().erase(variable);
}

void Qalc::clearReference(int index) {
    // Undefined, never 0: a line that still uses it is not understood.
    if (KnownVariable *variable = d->references.value(index)) {
        MathStructure undefined;
        undefined.setUndefined();
        variable->set(undefined);
        typedForms().erase(variable);
    }
}

bool Qalc::sameKind(const QString &a, const QString &b) {
    return unitRatio(a, b) > 0;
}

double Qalc::unitRatio(const QString &a, const QString &b) {
    const CNumericLocale cLocale;
    QString message;
    d->takeMessages(message);
    MathStructure first, second;
    CALCULATOR->parse(&first, a.toStdString(), d->eo.parse_options);
    CALCULATOR->parse(&second, b.toStdString(), d->eo.parse_options);
    std::set<Unit *> units;
    collectUnits(first, units);
    collectUnits(second, units);
    bool money = false;
    for (Unit *unit : units)
        money = money || unit->isCurrency();
    if (money) {
        // Money of one currency only: "5 € 50 Cent" is 5.50 €, but
        // "5 € 3 $" is no amount anybody writes.
        std::set<Unit *> firstUnits, secondUnits;
        collectUnits(first, firstUnits);
        collectUnits(second, secondUnits);
        if (firstUnits.size() != 1 || secondUnits.size() != 1 || !first.isUnit() || !second.isUnit())
            return 0;
        bool rated = false, fixed = false;
        const QString code = currencyOf(*firstUnits.begin(), d->rates, rated, fixed);
        if (code.isEmpty() || code != currencyOf(*secondUnits.begin(), d->rates, rated, fixed))
            return 0;
        // One currency: the ratio of its units is fixed (1 € = 100 ct).
    }
    static QHash<QString, double> known;
    const QString key = a + QLatin1Char('|') + b;
    const auto found = known.constFind(key);
    if (found != known.cend())
        return *found;
    // Of one kind when the ratio of the two has no unit left (kg / g = 1000).
    MathStructure ratio;
    // Without prefixes kept, or kg / g would stay as it is.
    EvaluationOptions eo = d->eo;
    eo.keep_prefixes = false;
    const std::string expression = QStringLiteral("(%1)/(%2)").arg(a, b).toStdString();
    const bool same = CALCULATOR->calculate(&ratio, expression, TimeoutMs, eo) && !d->takeMessages(message)
                      && ratio.isNumber() && ratio.number().isReal() && ratio.number().isPositive();
    const double value = same ? ratio.number().floatValue() : 0;
    // Money is not kept: a rate can change; units of one currency do not.
    if (!money)
        known.insert(key, value);
    return value;
}

bool Qalc::rootIsPlain(const QString &unit, int degree) {
    const CNumericLocale cLocale;
    static QHash<QString, bool> known;
    const QString key = unit + QLatin1Char('|') + QString::number(degree);
    const auto found = known.constFind(key);
    if (found != known.cend())
        return *found;
    QString message;
    d->takeMessages(message);
    MathStructure root;
    EvaluationOptions eo = d->eo;
    eo.keep_prefixes = false;
    eo.auto_post_conversion = POST_CONVERSION_OPTIMAL;
    const std::string expression = QStringLiteral("(1 %1)^(1/%2)").arg(unit).arg(degree).toStdString();
    std::set<Unit *> units;
    QString why;
    const bool plain = CALCULATOR->calculate(&root, expression, TimeoutMs, eo) && !d->takeMessages(message)
                       && isPlain(root, why);
    collectUnits(root, units);
    const bool result = plain && !units.empty();
    known.insert(key, result);
    return result;
}

Qalc::Result Qalc::evaluate(const QString &english) {
    const CNumericLocale cLocale;
    // "0,25 in %": the value in percent. Calculated as it is, so a name
    // for the line holds 0.25, and shown times 100 with the sign.
    static const QRegularExpression toPercent(QStringLiteral("^(.*\\S)\\s+to\\s*%$"));
    const QRegularExpressionMatch percent = toPercent.match(english);
    if (percent.hasMatch()) {
        Result result = evaluate(percent.captured(1));
        if (!result.ok)
            return result;
        if (result.hasUnit || !d->last.isNumber() || !d->last.number().isReal()) {
            d->lastOk = false;
            Result refused;
            refused.error = QStringLiteral("Cannot convert to %");
            return refused;
        }
        Number hundred = d->last.number();
        hundred *= 100;
        result.text = groupDigits(d->print(MathStructure(hundred), ShownPrecision, true)) + QStringLiteral(" %");
        if (d->timedOut) {
            d->lastOk = false;
            Result refused;
            refused.error = QStringLiteral("Too complex");
            return refused;
        }
        result.readAs += QStringLiteral(" → percent");
        // A sign the number does not carry: no plain number to copy.
        result.hasUnit = true;
        result.number.clear();
        return result;
    }
    Result result;
    d->lastOk = false;
    d->startClock();
    QString message;
    d->takeMessages(message); // drops anything left from before
    message.clear();

    // Every way out after this point that has run out of time says so.
    const Result tooComplex = [] {
        Result r;
        r.error = QStringLiteral("Too complex");
        return r;
    }();

    MathStructure value, parsed, target;
    EvaluationOptions eo = d->eo;
    const std::string expression = english.toStdString();
    if (!d->calculate(value, expression, eo, &parsed, &target)) {
        d->takeMessages(message);
        return tooComplex;
    }
    if (d->takeMessages(message)) {
        if (qEnvironmentVariableIsSet("CALC_DEBUG_QALC"))
            qInfo("qalc: %s: %s", qPrintable(english), qPrintable(message));
        // The words calc's other modes use (Windows's).
        if (message.contains(QLatin1String("Division by zero")))
            result.error = zeroByZero(value) ? QStringLiteral("Result is undefined") : QStringLiteral("Cannot divide by zero");
        else if (message.contains(QLatin1String("overflow"), Qt::CaseInsensitive))
            result.error = QStringLiteral("Overflow");
        else
            result.error = QStringLiteral("not understood");
        return result;
    }
    // A number nobody could print in time, typed or worked out.
    if (beyondPrinting(value) || beyondPrinting(parsed) || beyondPrinting(target))
        return tooComplex;
    if (zeroPowersToOne(value) && !d->controlled([&] { value.eval(eo); }))
        return tooComplex;

    std::set<Unit *> inputUnits;
    collectUnits(parsed, inputUnits);
    std::set<Unit *> targetUnits;
    collectUnits(target, targetUnits);

    static const QRegularExpression toWord(QStringLiteral("\\bto\\b"));
    if (targetUnits.empty() && english.contains(toWord)) {
        // "to" with something that is not a unit.
        result.error = QStringLiteral("not understood");
        return result;
    }
    if (!targetUnits.empty()) {
        // libqalculate gives a value without a unit the base unit of the
        // target's kind: "1000 to g" would be 1000 kg, "1 to °F" 1 K. Only
        // what was typed before the conversion counts.
        std::string from = expression, to;
        if (CALCULATOR->separateToExpression(from, to, eo)) {
            MathStructure typedFrom;
            CALCULATOR->parse(&typedFrom, from, eo.parse_options);
            d->takeMessages(message);
            std::set<Unit *> fromUnits;
            collectUnits(typedFrom, fromUnits);
            if (fromUnits.empty()) {
                result.error = QStringLiteral("Cannot convert: no unit to convert from");
                return result;
            }
        }
    }

    // Two temperature scales in one sum mean nothing ("100 °F − 20 °C" is
    // neither 32 °F nor 64 °F); a scale and kelvin is a temperature changed
    // by a difference, shown in that scale.
    std::vector<Unit *> scales;
    bool kelvinToo = false;
    scalesInSums(parsed, scales, kelvinToo);
    if (scales.size() > 1) {
        result.error = QStringLiteral("Cannot add %1 and %2")
                           .arg(fromStd(scales[0]->print(false, true, true)), fromStd(scales[1]->print(false, true, true)));
        return result;
    }

    // One unit with two prefixes in the value (0.02 kg/g out of 10 kg /
    // 500 g, 2,000 GB/MB): calculated again without the typed prefixes, so
    // kg and g cancel to 20; the unit is then chosen like below.
    const bool mixed = targetUnits.empty() && mixedPrefixes(value);
    if (mixed) {
        eo.keep_prefixes = false;
        MathStructure again;
        if (d->calculate(again, expression, eo) && !d->takeMessages(message)) {
            zeroPowersToOne(again);
            value = again;
            d->controlled([&] { value.eval(eo); });
        }
        d->takeMessages(message);
        if (d->timedOut)
            return tooComplex;
    }

    std::set<Unit *> resultUnits;
    collectUnits(value, resultUnits);
    // The units a result is shown with are those it carries; libqalculate
    // picks prefixes only for a value no typed unit was chosen for.
    bool autoPrefixes = true;
    if (!targetUnits.empty()) {
        for (Unit *unit : targetUnits) {
            if (!resultUnits.count(unit)) {
                if (qEnvironmentVariableIsSet("CALC_DEBUG_QALC"))
                    qInfo("qalc: %s: target missing in %s", qPrintable(english), qPrintable(d->print(value, ShownPrecision, true)));
                // The unit alone ("m"), without libqalculate's 1 before it.
                MathStructure unitOnly = target;
                if (unitOnly.isMultiplication() && unitOnly.size() > 1 && unitOnly[0].isOne())
                    unitOnly.delChild(1, true);
                result.error = QStringLiteral("Cannot convert to %1").arg(d->print(unitOnly, ShownPrecision, true, false, false));
                return d->timedOut ? tooComplex : result;
            }
        }
    } else {
        // Units of the result that were never typed: the units cancelled
        // into base units (W × h → kg × m² / s²). The optimal unit reads
        // better then (J).
        bool foreign = false;
        for (Unit *unit : resultUnits)
            foreign = foreign || !inputUnits.count(unit);
        // A sum left over in two units of one kind (500 mL + 1 L) has
        // not been added up yet.
        const bool unadded = value.isAddition() && !resultUnits.empty();
        // A power nobody typed (m³ out of L / km × km).
        std::set<Unit *> poweredIn, poweredOut;
        poweredUnits(parsed, poweredIn);
        poweredUnits(value, poweredOut);
        bool newPower = false;
        for (Unit *unit : poweredOut)
            newPower = newPower || !poweredIn.count(unit);
        // A unit that was typed, of the same kind as the result, reads
        // best: 7.4 L / 100 km × 250 km is 18.5 L, not 0.0185 m³
        // (libqalculate cancels L / km into m²). The first one typed wins.
        // Watts typed with hours stand for watt-hours (kWh is kW × h),
        // with the watt's prefix: 2 kW × 3 h is 6 kWh, not 21,600,000 J.
        std::vector<Unit *> typed;
        unitsInOrder(parsed, typed);
        std::map<Unit *, std::set<Prefix *>> prefixes;
        typedPrefixes(parsed, prefixes);
        Unit *watt = CALCULATOR->getUnit("W");
        Unit *hour = CALCULATOR->getUnit("h");
        const bool wattHours = d->wattHour && watt && hour && std::find(typed.begin(), typed.end(), watt) != typed.end()
                               && std::find(typed.begin(), typed.end(), hour) != typed.end();
        bool retyped = false;
        if (foreign || unadded || newPower || mixed || wattHours) {
            for (Unit *typedUnit : typed) {
                if (typedUnit->isCurrency())
                    continue;
                for (Unit *unit : {typedUnit == watt && wattHours ? d->wattHour : nullptr, typedUnit}) {
                    if (!unit)
                        continue;
                    MathStructure converted;
                    if (!d->controlled([&] { converted = CALCULATOR->convert(value, unit, eo); }))
                        return tooComplex;
                    if (qEnvironmentVariableIsSet("CALC_DEBUG_QALC"))
                        qInfo("qalc: %s: as %s: %s (from %s)", qPrintable(english), unit->referenceName().c_str(),
                              qPrintable(d->print(converted, ShownPrecision, true, false, false)),
                              qPrintable(d->print(value, ShownPrecision, true, false, false)));
                    if (isAmountOf(converted, unit) && !d->takeMessages(message)) {
                        usePrefix(converted, prefixes[typedUnit]);
                        value = converted;
                        retyped = true;
                        break;
                    }
                    d->takeMessages(message);
                }
                if (retyped)
                    break;
            }
        }
        // A root of a unit left as it is ("2 × cbrt(L)" out of the cube
        // root of 8 L) may come out plain in other units (0.2 m).
        const bool rootLeft = unitPowerUnresolved(value);
        if ((foreign || rootLeft) && !retyped) {
            eo.auto_post_conversion = POST_CONVERSION_OPTIMAL;
            MathStructure again;
            if (d->calculate(again, expression, eo) && !d->takeMessages(message))
                value = again;
            eo.auto_post_conversion = POST_CONVERSION_NONE;
            if (d->timedOut)
                return tooComplex;
        }
        // A temperature changed by kelvins, in the scale it was typed in.
        if (scales.size() == 1 && kelvinToo) {
            MathStructure converted;
            if (!d->controlled([&] { converted = CALCULATOR->convert(value, scales[0], eo); }))
                return tooComplex;
            if (isAmountOf(converted, scales[0]) && !d->takeMessages(message)) {
                value = converted;
                retyped = true;
            }
            d->takeMessages(message);
        }
        // An amount of a unit typed with one prefix only keeps it: 0.5 m
        // stays 0.5 m (libqalculate would show 500 mm), 0.25 L stays
        // 0.25 L. A unit chosen above already has the typed prefix.
        if (retyped) {
            autoPrefixes = false;
        } else if (value.isMultiplication() && value.size() == 2 && value[0].isNumber() && value[1].isUnit()
                   && !value[1].unit()->isCurrency() && prefixes[value[1].unit()].size() == 1) {
            Prefix *typedPrefix = *prefixes[value[1].unit()].begin();
            Prefix *now = prefixOf(value[1]);
            if (now)
                value[0].number() *= now->value();
            if (typedPrefix)
                value[0].number() /= typedPrefix->value();
            value[1].setPrefix(typedPrefix);
            autoPrefixes = false;
        }
        if (foreign || rootLeft || retyped || mixed) {
            resultUnits.clear();
            collectUnits(value, resultUnits);
        }
    }

    // A conversion can carry a value beyond printing too (1e999999 ly in pm).
    if (beyondPrinting(value))
        return tooComplex;

    QString why;
    if (!isPlain(value, why)) {
        if (qEnvironmentVariableIsSet("CALC_DEBUG_QALC"))
            qInfo("qalc: %s: not plain: %s", qPrintable(english), qPrintable(d->print(value, ShownPrecision, true)));
        result.error = why;
        return result;
    }
    // A sum left over: amounts that cannot be added ("5 € + 1", "5 kg +
    // 3 m"). No result is better than one that is not a number.
    if (value.isAddition() && value.size() >= 2) {
        // Named in the order they were typed (libqalculate sorts them).
        std::vector<Unit *> order;
        unitsInOrder(parsed, order);
        auto rank = [&order](const MathStructure &term) {
            std::vector<Unit *> units;
            unitsInOrder(term, units);
            const auto found = units.empty() ? order.end() : std::find(order.begin(), order.end(), units.front());
            return found == order.end() ? -1 : int(found - order.begin());
        };
        const int first = rank(value[0]), second = rank(value[1]);
        const bool swap = first >= 0 && second >= 0 && second < first;
        result.error = QStringLiteral("Cannot add %1 and %2").arg(d->show(value[swap ? 1 : 0]), d->show(value[swap ? 0 : 1]));
        return d->timedOut ? tooComplex : result;
    }

    // Money squared (5 € × 3 $, 5 € ^ 2) or a product of two currencies
    // means nothing; a ratio of two amounts (100 € / 5 $ = 20) does.
    int currenciesInResult = 0;
    for (Unit *unit : resultUnits)
        currenciesInResult += unit->isCurrency() ? 1 : 0;
    if (currenciesInResult > 1 || currencyPowered(value)) {
        result.error = QStringLiteral("not understood");
        return result;
    }

    // What is 0 calculated with 40 digits comes out as noise around 1e−70
    // (sin 180°, √2 × √2 − 2). A tiny result is calculated again with
    // twice the digits: noise shrinks with them by tens of orders of
    // magnitude, an honest value (2e−80, sin 1e−60) stays as it is.
    if (Number *number = value.isNumber() ? &value.number() : nullptr;
        number && !number->isZero() && number->isReal()) {
        // libqalculate may hold such a value as a narrow interval around 0
        // (√2 × √2 − 2): its middle is the size shown, its far end the
        // most the finer one can be.
        Number size = *number;
        size.intervalToMidValue();
        size.abs();
        if (size.isLessThan(Number(1, 1, -20))) {
            CALCULATOR->setPrecision(2 * EvalPrecision);
            MathStructure finer;
            const bool calculated = d->calculate(finer, expression, eo) && !d->takeMessages(message);
            CALCULATOR->setPrecision(EvalPrecision);
            d->takeMessages(message);
            if (d->timedOut)
                return tooComplex;
            if (calculated && zeroPowersToOne(finer) && !d->controlled([&] { finer.eval(eo); }))
                return tooComplex;
            if (calculated && finer.isNumber() && finer.number().isReal()) {
                Number finerSize = finer.number();
                finerSize.abs();
                finerSize = finerSize.upperEndPoint();
                Number limit = size;
                limit *= Number(1, 1, -20);
                if (finerSize.isZero() || finerSize.isLessThan(limit))
                    value.set(0, 1, 0);
            }
        }
    }

    // Where the rates of the currencies involved come from. A rate is only
    // used when two different currencies meet ("100 € in $", "5 € + 2 $");
    // "100 $ + 19 %" uses none and shows no rates date.
    std::set<Unit *> all = inputUnits;
    all.insert(targetUnits.begin(), targetUnits.end());
    all.insert(resultUnits.begin(), resultUnits.end());
    QStringList involved, rated;
    bool anyFixed = false;
    for (Unit *unit : all) {
        if (!unit->isCurrency())
            continue;
        bool isRated = false, isFixed = false;
        const QString code = currencyOf(unit, d->rates, isRated, isFixed);
        if (code.isEmpty() || involved.contains(code))
            continue;
        involved << code;
        if (isRated)
            rated << code;
        anyFixed = anyFixed || isFixed;
    }
    if (involved.size() > 1) {
        QStringList sources;
        for (const QString &code : std::as_const(rated)) {
            result.currencies << code;
            const RateInfo &info = d->rates[code];
            if (!result.ratesDate.isValid() || info.date < result.ratesDate)
                result.ratesDate = info.date;
            if (!sources.contains(info.source))
                sources << info.source;
        }
        std::sort(result.currencies.begin(), result.currencies.end());
        std::sort(sources.begin(), sources.end());
        result.ratesSource = sources.join(QStringLiteral(", "));
        result.fixedRate = anyFixed && result.currencies.isEmpty();
    }

    result.ok = true;
    result.hasUnit = !resultUnits.empty();
    result.text = d->show(value, autoPrefixes);
    if (!result.hasUnit && value.isNumber())
        result.number = d->print(value, NumberPrecision, false);
    QString readAs = d->print(parsed, ShownPrecision, true, true, false);
    if (!targetUnits.empty())
        readAs += QStringLiteral(" → ") + d->print(target, ShownPrecision, true, true, false);
    // libqalculate writes long names that have an underscore as one word
    // ("NauticalMile", "FluidOunce"); calc writes them as words.
    static const QRegularExpression joined(QStringLiteral("\\b[A-Z][a-z]+(?:[A-Z][a-z]+)+\\b"));
    for (QRegularExpressionMatchIterator it = joined.globalMatch(readAs); it.hasNext();) {
        const QString word = it.next().captured(0);
        QString spaced;
        for (const QChar c : word)
            spaced += (c.isUpper() && !spaced.isEmpty() ? QStringLiteral(" ") : QString()) + c.toLower();
        readAs.replace(word, spaced);
    }
    result.readAs = Private::displayNames(readAs);
    // Printing ran out of time: no half-printed result.
    if (d->timedOut)
        return tooComplex;
    d->last = value;
    d->lastTyped = targetUnits.empty() ? parsed : target;
    d->lastOk = true;
    return result;
}
