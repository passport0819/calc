#include "qalc.h"

#include <QRegularExpression>
#include <QCoreApplication>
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

struct Qalc::Private {
    EvaluationOptions eo;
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
    if (!CALCULATOR)
        new Calculator(true);
    // libqalculate calculates in a thread of its own (for the time limit);
    // it must end before the program does, or the program never exits.
    qAddPostRoutine([] { CALCULATOR->terminateThreads(); });
    // Only the definitions that ship with libqalculate; the user's own
    // Qalculate! definitions and exchange rates stay out of calc.
    CALCULATOR->loadGlobalDefinitions();
    CALCULATOR->useDecimalPoint(false);
    CALCULATOR->setPrecision(EvalPrecision);

    // The German "Pfund": 500 g. FreeText asks which pound is meant.
    if (Unit *gram = CALCULATOR->getUnit("g"))
        CALCULATOR->addUnit(new AliasUnit("Mass", "pfund_de", "", "", "Pfund (500 g)", gram, "500", 1, "", false, true));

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

Qalc::Result Qalc::evaluate(const QString &english) {
    const CNumericLocale cLocale;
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
        if (foreign) {
            eo.auto_post_conversion = POST_CONVERSION_OPTIMAL;
            MathStructure again;
            if (CALCULATOR->calculate(&again, expression, TimeoutMs, eo) && !d->takeMessages(message))
                value = again;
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

    result.ok = true;
    result.hasUnit = !resultUnits.empty();
    result.text = groupDigits(d->print(value, ShownPrecision, true));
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
