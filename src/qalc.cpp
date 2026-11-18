#include "qalc.h"

#include "converter.h"
#include "freetext.h"
#include "real.h"

#include <algorithm>
#include <map>
#include <vector>

#include <QDir>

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

// The units of a structure in the order they appear, each once.
void unitsInOrder(const MathStructure &m, std::vector<Unit *> &units) {
    if (m.isUnit() && std::find(units.begin(), units.end(), m.unit()) == units.end())
        units.push_back(m.unit());
    if (m.isVariable() && m.variable()->isKnown())
        unitsInOrder(static_cast<KnownVariable *>(m.variable())->get(), units);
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
    if (m.isVariable() && m.variable()->isKnown())
        typedPrefixes(static_cast<KnownVariable *>(m.variable())->get(), prefixes);
    for (size_t i = 0; i < m.size(); ++i)
        typedPrefixes(m[i], prefixes);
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

// A result calc may show: numbers and units joined by arithmetic, nothing
// left unevaluated. why says what is wrong otherwise.
bool isPlain(const MathStructure &m, QString &why) {
    switch (m.type()) {
    case STRUCT_NUMBER: {
        const Number &n = m.number();
        if (n.hasImaginaryPart()) {
            why = QStringLiteral("Invalid input");
            return false;
        }
        if (n.isInfinite() || n.isUndefined()) {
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
    default:
        if (why.isEmpty())
            why = QStringLiteral("not understood");
        return false;
    }
}

// Groups the integer digits of every number in a printed result with ','
// like calc's display; decimals and exponents stay as they are. Also writes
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
        const bool decimals = before == QLatin1Char('.');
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

PrintOptions printOptions(bool unicode, bool longNames) {
    PrintOptions po;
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
    bool lastOk = false;

    // Prints with the given number of significant digits.
    QString print(MathStructure m, int precision, bool unicode, bool longNames = false, bool format = true) {
        const PrintOptions po = printOptions(unicode, longNames);
        CALCULATOR->setPrecision(precision);
        if (format)
            m.format(po);
        const std::string text = m.print(po);
        CALCULATOR->setPrecision(EvalPrecision);
        return fromStd(text);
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
    // libqalculate's horsepower is 745.6999871… W, a slip in the seventh
    // digit; the mechanical horsepower is 550 ft·lbf/s = 745.69987158227022 W
    // exactly, as calc's converter has it.
    if (Unit *hp = CALCULATOR->getUnit("hp"); hp && hp->subtype() == SUBTYPE_ALIAS_UNIT)
        static_cast<AliasUnit *>(hp)->setExpression("745.69987158227022");

    // "2 kg 500 g" is one amount only when both units are of one kind.
    FreeText::setSameKind([this](const QString &a, const QString &b) { return sameKind(a, b); });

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

QSet<QString> Qalc::loadRates(const QString &dir, const QHash<QString, RateInfo> &info) {
    const CNumericLocale cLocale;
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
}

void Qalc::clearReference(int index) {
    // Undefined, never 0: a line that still uses it is not understood.
    if (KnownVariable *variable = d->references.value(index)) {
        MathStructure undefined;
        undefined.setUndefined();
        variable->set(undefined);
    }
}

bool Qalc::sameKind(const QString &a, const QString &b) {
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
            return false;
        bool rated = false, fixed = false;
        const QString code = currencyOf(*firstUnits.begin(), d->rates, rated, fixed);
        return !code.isEmpty() && code == currencyOf(*secondUnits.begin(), d->rates, rated, fixed);
    }
    static QHash<QString, bool> known;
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
    known.insert(key, same);
    return same;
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
        result.readAs += QStringLiteral(" → percent");
        // A sign the number does not carry: no plain number to copy.
        result.hasUnit = true;
        result.number.clear();
        return result;
    }
    Result result;
    d->lastOk = false;
    QString message;
    d->takeMessages(message); // drops anything left from before
    message.clear();

    MathStructure value, parsed, target;
    EvaluationOptions eo = d->eo;
    const std::string expression = english.toStdString();
    if (!CALCULATOR->calculate(&value, expression, TimeoutMs, eo, &parsed, &target)) {
        d->takeMessages(message);
        result.error = QStringLiteral("Too complex");
        return result;
    }
    if (d->takeMessages(message)) {
        if (qEnvironmentVariableIsSet("CALC_DEBUG_QALC"))
            qInfo("qalc: %s: %s", qPrintable(english), qPrintable(message));
        // The words calc's other modes use (Windows's).
        result.error = message.contains(QLatin1String("Division by zero")) ? QStringLiteral("Cannot divide by zero")
                                                                             : QStringLiteral("not understood");
        return result;
    }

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

    std::set<Unit *> resultUnits;
    collectUnits(value, resultUnits);
    if (!targetUnits.empty()) {
        for (Unit *unit : targetUnits) {
            if (!resultUnits.count(unit)) {
                if (qEnvironmentVariableIsSet("CALC_DEBUG_QALC"))
                    qInfo("qalc: %s: target missing in %s", qPrintable(english), qPrintable(d->print(value, ShownPrecision, true)));
                result.error = QStringLiteral("Cannot convert to %1").arg(d->print(target, ShownPrecision, true));
                return result;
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
        bool retyped = false;
        if (foreign || unadded || newPower) {
            // A unit that was typed, of the same kind as the result, reads
            // best: 7.4 L / 100 km × 250 km is 18.5 L, not 0.0185 m³
            // (libqalculate cancels L / km into m²). The first one typed wins.
            std::vector<Unit *> typed;
            unitsInOrder(parsed, typed);
            for (Unit *unit : typed) {
                if (unit->isCurrency())
                    continue;
                MathStructure converted = CALCULATOR->convert(value, unit, eo);
                if (qEnvironmentVariableIsSet("CALC_DEBUG_QALC"))
                    qInfo("qalc: %s: as %s: %s (from %s)", qPrintable(english), unit->referenceName().c_str(),
                          qPrintable(d->print(converted, ShownPrecision, true, false, false)),
                          qPrintable(d->print(value, ShownPrecision, true, false, false)));
                if (isAmountOf(converted, unit) && !d->takeMessages(message)) {
                    std::map<Unit *, std::set<Prefix *>> prefixes;
                    typedPrefixes(parsed, prefixes);
                    usePrefix(converted, prefixes[unit]);
                    value = converted;
                    retyped = true;
                    break;
                }
                d->takeMessages(message);
            }
        }
        if (foreign && !retyped) {
            eo.auto_post_conversion = POST_CONVERSION_OPTIMAL;
            MathStructure again;
            if (CALCULATOR->calculate(&again, expression, TimeoutMs, eo) && !d->takeMessages(message))
                value = again;
        }
        if (foreign || retyped) {
            resultUnits.clear();
            collectUnits(value, resultUnits);
        }
    }

    QString why;
    if (!isPlain(value, why)) {
        if (qEnvironmentVariableIsSet("CALC_DEBUG_QALC"))
            qInfo("qalc: %s: not plain: %s", qPrintable(english), qPrintable(d->print(value, ShownPrecision, true)));
        result.error = why;
        return result;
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
    result.text = groupDigits(d->print(value, ShownPrecision, true));
    // An amount of one currency: rounded like the converter rounds it, so
    // both show the same ("1,047,533.09 AOA"); libqalculate's own rounding
    // of currencies varies from 0 to 4 decimals.
    const MathStructure *amount = nullptr;
    const MathStructure *money = nullptr;
    if (value.isMultiplication() && value.size() == 2 && value[0].isNumber() && value[1].isUnit()
        && value[1].unit()->isCurrency()) {
        amount = &value[0];
        money = &value[1];
    }
    if (amount && money) {
        bool parsed = false;
        const Real number = Real::parse(d->print(*amount, EvalPrecision, false, false, false), &parsed);
        const QString shown = parsed ? Converter::formatAmount(number, fromStd(money->unit()->referenceName())) : QString();
        // An amount too small for cents keeps all its digits (0.00002 €).
        if (!shown.isEmpty())
            result.text = shown + QLatin1Char(' ') + fromStd(money->unit()->print(false, true, true));
    }
    if (!result.hasUnit && value.isNumber())
        result.number = d->print(value, NumberPrecision, false);
    QString readAs = d->print(parsed, ShownPrecision, true, true, false);
    if (!targetUnits.empty())
        readAs += QStringLiteral(" → ") + d->print(target, ShownPrecision, true, true, false);
    result.readAs = readAs;
    d->last = value;
    d->lastOk = true;
    return result;
}
