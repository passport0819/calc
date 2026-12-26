#include "qalc.h"

#include "converter.h"
#include "freetext.h"
#include "real.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <vector>

#include <QDir>
#include <QElapsedTimer>

#include <QRegularExpression>
#include <QCoreApplication>
#include <QFile>
#include <QHash>
#include <QSet>
#include <QThread>
#include <QThreadPool>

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

// The power of each unit in an amount as typed: L / km is {L: 1, m: −1}
// (the prefix aside), 5 kWh × 0.32 €/kWh is {€: 1}.
using UnitPowers = std::map<Unit *, int>;
// A quotient typed: its unit powers, whether it was divided by units alone
// ("€/kWh", not "100 km / 8 L"), and the prefix of each unit; none when one
// unit was typed with two ("5 kWh / 200 Wh").
struct TypedQuotient {
    UnitPowers powers;
    bool perUnit = false;
    std::map<Unit *, Prefix *> prefixes;
    bool operator==(const TypedQuotient &other) const {
        return powers == other.powers && perUnit == other.perUnit && prefixes == other.prefixes;
    }
};

// How temperatures of a scale (°C, °F) take part in an amount. One of them
// makes it a temperature, one taken from another a difference; beside
// kelvins libqalculate gives the difference in kelvins. A negative
// temperature added after another one is one taken from it ("30 °C +
// (−20 °C)"); one that stands first is a temperature ("−20 °C + 5 K").
struct Temperatures {
    double scales = 0;       // temperatures of a scale, the subtracted ones negative
    bool subtracted = false; // one was subtracted
    bool kelvins = false;    // kelvins take part
    // Multiplied or divided by a factor without units that is no plain
    // number ("20 °C × pi", "20 °C / √2"): scaled by an amount not worked
    // out here.
    bool otherFactor = false;
    // A notepad name that holds a temperature worked out as a difference
    // ("D = 30 °C − 20 °C"), or one it took part in: counted as one
    // temperature, but converted to no other scale and not to kelvins.
    bool heldDifference = false;
    // The amount is the difference of two temperatures and nothing else
    // ("30 °C − 20 °C", a name for it, a multiple of it): a number of
    // degrees, with no temperature left in it ("Innen + D" has one).
    bool pureDifference = false;
    // The first term of a sum is a negative temperature ("−(20 °C) + …").
    bool negatedFirst = false;
    bool any() const { return scales != 0 || subtracted || kelvins; }
    // "30 °C − 20 °C", "300 K − 20 °C": no temperature. "30 °C − 20 °C +
    // 10 °C + 5 K" is one again.
    bool difference() const { return subtracted && scales < 0.999; }
    // "20 °C + 20 °C", "2 × 20 °C": more than one temperature added.
    bool several() const { return scales > 1.001; }
    // Anything but exactly one temperature: a part of one ("20 °C / 2"),
    // a multiple, a negative one ("−(20 °C + 5 K)"). Beside kelvins
    // libqalculate scales the 273.15 K of the scale's zero with it, so
    // "20 °C / 2 + 5 K in °C" would be −121.575 °C.
    bool scaled() const { return scales != 0 && (otherFactor || std::abs(scales - 1) > 1e-9); }
    // Beside kelvins libqalculate counts each temperature from absolute
    // zero, which comes out right only when the temperatures add up to
    // none (a difference, "30 °C − 20 °C + 5 K"), to one ("20 °C + 5 K"),
    // or to one taken from kelvins ("300 K − 20 °C" is 6.85 K). Anything
    // else is no value (review 0.8.1: "300 K − 2 × 20 °C" was −286.3 K,
    // "−(20 °C) − 5 K" −298.15 K, "20 °C − 20 °C / 2 + 5 K" 151.575 K).
    bool meaninglessBesideKelvins() const {
        if (!kelvins || std::abs(scales) < 1e-9)
            return false;
        if (otherFactor)
            return true;
        return std::abs(scales - 1) > 1e-9 && !(std::abs(scales + 1) < 1e-9 && subtracted && !negatedFirst);
    }
};

// What a notepad reference was typed as ("6.5 L / 100 km"), where its value
// has lost the units typed (libqalculate keeps L / km as m²). The unit a
// result comes back in is chosen from these, so a line that uses the name
// reads like the same amounts typed into it. Worked out once, when the
// name's line is stored, from the summaries of the names it uses in turn:
// walking every use again would take uses^depth steps (a compound-interest
// sheet uses each year twice in the next).
struct TypedForm {
    Temperatures temperatures;                      // of the value it holds
    std::vector<Unit *> units;                      // in typing order, each once
    std::map<Unit *, std::set<Prefix *>> prefixes;  // the prefixes each was typed with
    std::map<Unit *, std::set<Prefix *>> amounts;   // the same for units typed as an amount's unit (250 g)
    UnitPowers powers;                              // of the whole line
    bool powersKnown = false;                       // false: no amount of units (a sum of two kinds)
    bool sameUnitsKnown = false;                    // the same, sums only of the very same units
    std::vector<TypedQuotient> quotients;           // each quotient typed (€/kWh, 100 km / 8 L)
    bool rate = false;                              // a rate of one kind typed as units alone (mg/kg)
    bool plain = false;                             // one amount and nothing else (250 ct)
    bool exchangeRates = false;                     // numbers and exchange rates typed, no amount (1.10 $/€)
};

// One entry per reference slot that holds a result: replaced when the slot
// is stored again, removed when it is cleared, so it never outgrows the
// notepad's lines.
std::map<const Variable *, TypedForm> &typedForms() {
    static std::map<const Variable *, TypedForm> forms;
    return forms;
}

// The typed form of a notepad reference, nullptr for anything else.
const TypedForm *typedFormOf(const MathStructure &m) {
    if (!m.isVariable())
        return nullptr;
    const auto found = typedForms().find(m.variable());
    return found != typedForms().end() ? &found->second : nullptr;
}

// A name that holds a difference of temperatures, and what it holds
// meanwhile when a line needs the difference in kelvins.
struct HeldDifference {
    KnownVariable *variable;
    MathStructure value;
    TypedForm form;
    void swap() {
        const MathStructure now = variable->get();
        variable->set(value);
        value = now;
        std::swap(typedForms()[variable], form);
    }
};

// The value of a variable that is no notepad reference (a constant): it
// holds no names, so it is walked like anything typed.
const MathStructure *constantValueOf(const MathStructure &m) {
    if (!m.isVariable() || !m.variable()->isKnown() || typedFormOf(m))
        return nullptr;
    return &static_cast<KnownVariable *>(m.variable())->get();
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
    auto add = [&units](Unit *unit) {
        if (std::find(units.begin(), units.end(), unit) == units.end())
            units.push_back(unit);
    };
    if (m.isUnit())
        add(m.unit());
    if (const TypedForm *form = typedFormOf(m))
        for (Unit *unit : form->units)
            add(unit);
    if (const MathStructure *value = constantValueOf(m))
        unitsInOrder(*value, units);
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
    if (const TypedForm *form = typedFormOf(m))
        for (const auto &unit : form->prefixes)
            prefixes[unit.first].insert(unit.second.begin(), unit.second.end());
    if (const MathStructure *value = constantValueOf(m))
        typedPrefixes(*value, prefixes);
    for (size_t i = 0; i < m.size(); ++i)
        typedPrefixes(m[i], prefixes);
}

// Holds no unit and no name: a number, or numbers joined ("−1 × 300").
bool numeric(const MathStructure &m) {
    if (m.isUnit() || m.isVariable() || m.isFunction())
        return false;
    for (size_t i = 0; i < m.size(); ++i)
        if (!numeric(m[i]))
            return false;
    return true;
}

// The prefixes of the units typed as the unit of an amount: "250 g" and
// "0.5 m" have one, "5 L/m²" and "100 m/s" have none for the metre (it is
// typed inside a quotient or a power, not as what an amount measures).
void amountPrefixes(const MathStructure &m, std::map<Unit *, std::set<Prefix *>> &prefixes) {
    if (m.isMultiplication()) {
        const MathStructure *unit = nullptr;
        bool amount = true;
        for (size_t i = 0; i < m.size() && amount; ++i) {
            if (m[i].isUnit() && !unit)
                unit = &m[i];
            else
                amount = numeric(m[i]);
        }
        if (amount && unit) {
            prefixes[unit->unit()].insert(prefixOf(*unit));
            return;
        }
    }
    if (const TypedForm *form = typedFormOf(m))
        for (const auto &unit : form->amounts)
            prefixes[unit.first].insert(unit.second.begin(), unit.second.end());
    for (size_t i = 0; i < m.size(); ++i)
        amountPrefixes(m[i], prefixes);
}

// Two units that measure the same thing (h and week, € and ct).
bool oneKind(Unit *a, Unit *b) {
    return a == b || (a->baseUnit() == b->baseUnit() && a->baseExponent() == b->baseExponent());
}

// The same powers of units of the same kinds, unit for unit (€/kWh and
// ct/kWh).
bool sameKinds(const UnitPowers &a, const UnitPowers &b) {
    if (a.size() != b.size())
        return false;
    for (const auto &unit : a) {
        bool found = false;
        for (const auto &other : b)
            found = found || (other.second == unit.second && oneKind(other.first, unit.first));
        if (!found)
            return false;
    }
    return true;
}

// The powers of the units of m as typed (see UnitPowers); false when m is
// no amount of units: a sum of two kinds, a unit under a root or in an
// exponent, a function of an amount.
// sameUnits: the terms of a sum must have the very same units (2 h + 30 min
// is no amount of one unit typed), not only units of the same kinds.
bool unitPowers(const MathStructure &m, UnitPowers &powers, bool sameUnits = false) {
    powers.clear();
    auto add = [&powers](const UnitPowers &more, int times) {
        for (const auto &unit : more) {
            const int power = (powers[unit.first] += unit.second * times);
            if (power == 0)
                powers.erase(unit.first);
        }
    };
    UnitPowers part;
    switch (m.type()) {
    case STRUCT_NUMBER:
        return true;
    case STRUCT_UNIT:
        powers[m.unit()] = 1;
        return true;
    case STRUCT_VARIABLE:
        if (const TypedForm *form = typedFormOf(m)) {
            powers = form->powers;
            return sameUnits ? form->sameUnitsKnown : form->powersKnown;
        }
        if (const MathStructure *value = constantValueOf(m))
            return unitPowers(*value, powers, sameUnits);
        return false;
    case STRUCT_NEGATE:
        return m.size() == 1 && unitPowers(m[0], powers, sameUnits);
    case STRUCT_INVERSE:
        if (m.size() != 1 || !unitPowers(m[0], part, sameUnits))
            return false;
        add(part, -1);
        return true;
    case STRUCT_MULTIPLICATION:
    case STRUCT_DIVISION:
        for (size_t i = 0; i < m.size(); ++i) {
            if (!unitPowers(m[i], part, sameUnits))
                return false;
            add(part, m.isDivision() && i > 0 ? -1 : 1);
        }
        return true;
    case STRUCT_POWER: {
        UnitPowers exponent;
        if (m.size() != 2 || !unitPowers(m[0], part, sameUnits) || !unitPowers(m[1], exponent, sameUnits) || !exponent.empty())
            return false;
        if (part.empty())
            return true;
        // As typed, "^ -1" is the negative of 1.
        const bool negated = m[1].isNegate() && m[1].size() == 1;
        const MathStructure &power = negated ? m[1][0] : m[1];
        if (!power.isNumber() || !power.number().isInteger() || !power.number().isLessThanOrEqualTo(1000)
            || !power.number().isGreaterThanOrEqualTo(-1000))
            return false;
        add(part, negated ? -power.number().intValue() : power.number().intValue());
        return true;
    }
    case STRUCT_ADDITION:
        // Terms in units of one kind add up in the first one's: 0.32 €/kWh
        // − 5 ct/kWh is {€: 1, W: −1, h: −1}.
        for (size_t i = 0; i < m.size(); ++i) {
            if (!unitPowers(m[i], part, sameUnits))
                return false;
            if (i == 0)
                powers = part;
            else if (sameUnits ? part != powers : !sameKinds(part, powers))
                return false;
        }
        return true;
    case STRUCT_FUNCTION:
        for (size_t i = 0; i < m.size(); ++i)
            if (!unitPowers(m[i], part, sameUnits) || !part.empty())
                return false;
        powers.clear();
        return true;
    default:
        return false;
    }
}

// Units alone, no number among them: "kWh", "m/s²".
bool unitsOnly(const MathStructure &m) {
    if (m.isUnit())
        return true;
    if (m.isPower())
        return m.size() == 2 && unitsOnly(m[0]) && m[1].isNumber();
    if (!m.isMultiplication() && !m.isDivision() && !m.isInverse())
        return false;
    for (size_t i = 0; i < m.size(); ++i)
        if (!unitsOnly(m[i]))
            return false;
    return m.size() > 0;
}

// The powers of each quotient typed in m: "0.32 €/kWh" has {€: 1, W: −1,
// h: −1}, "100 km / 8 L" {m: 1, L: −1}. The flag: divided by units alone,
// a price or rate per unit ("€/kWh", not "/ 8 L").
void typedQuotients(const MathStructure &m, std::vector<TypedQuotient> &quotients) {
    // Each once, or a name used twice per line would double them per line.
    auto add = [&quotients](const TypedQuotient &quotient) {
        if (std::find(quotients.begin(), quotients.end(), quotient) == quotients.end())
            quotients.push_back(quotient);
    };
    if (const TypedForm *form = typedFormOf(m))
        for (const TypedQuotient &quotient : form->quotients)
            add(quotient);
    UnitPowers powers;
    if (m.isDivision() && m.size() == 2 && unitPowers(m, powers) && !powers.empty()) {
        TypedQuotient quotient{powers, unitsOnly(m[1]), {}};
        std::map<Unit *, std::set<Prefix *>> prefixes;
        typedPrefixes(m, prefixes);
        if (std::all_of(prefixes.begin(), prefixes.end(), [](const auto &unit) { return unit.second.size() == 1; }))
            for (const auto &unit : prefixes)
                quotient.prefixes[unit.first] = *unit.second.begin();
        add(quotient);
    }
    for (size_t i = 0; i < m.size(); ++i)
        typedQuotients(m[i], quotients);
}

// A rate of one kind typed as units alone: "15 mg/kg", "5 ml / l" (an
// amount or a unit above, a unit of its kind alone below), directly or
// held by a name. "40 g / 80 kg" divides by an amount: no rate.
bool typedRate(const MathStructure &m) {
    if (const TypedForm *form = typedFormOf(m))
        return form->rate;
    std::vector<Unit *> above, below;
    // A unit or an amount of one ("mg", "15 mg") above, a unit below.
    auto take = [&](const MathStructure &factor, bool over) {
        if (factor.isUnit())
            (over ? above : below).push_back(factor.unit());
        else if (over && factor.isMultiplication() && factor.size() == 2 && numeric(factor[0]) && factor[1].isUnit())
            above.push_back(factor[1].unit());
        else if (factor.isPower() && factor.size() == 2 && factor[0].isUnit() && factor[1].isNumber())
            (factor[1].number().isPositive() == over ? above : below).push_back(factor[0].unit());
    };
    if (m.isMultiplication()) {
        for (size_t i = 0; i < m.size(); ++i)
            take(m[i], true);
    } else if (m.isDivision() && m.size() == 2) {
        take(m[0], true);
        take(m[1], false);
    }
    {
        for (Unit *a : above)
            for (Unit *b : below)
                if (oneKind(a, b))
                    return true;
    }
    for (size_t i = 0; i < m.size(); ++i)
        if (typedRate(m[i]))
            return true;
    return false;
}

// Only numbers and exchange rates typed as money per one unit of another
// currency ("1.10 $/€"), multiplied, divided or, of the same two currencies,
// added: no rate of the table takes part, however they are combined. An
// amount or a price among them ("5 € / 5 $", "20 €/h") makes it false.
bool exchangeRatesAlone(const MathStructure &m) {
    if (const TypedForm *form = typedFormOf(m))
        return form->exchangeRates;
    if (const MathStructure *value = constantValueOf(m))
        return exchangeRatesAlone(*value);
    if (m.isNumber())
        return true;
    if (m.isUnit() || m.isVariable())
        return false;
    UnitPowers powers;
    if (m.isDivision() && m.size() == 2 && unitsOnly(m[1]) && unitPowers(m, powers, true) && powers.size() == 2) {
        const auto one = powers.begin(), other = std::next(one);
        if (one->first->isCurrency() && other->first->isCurrency() && one->second * other->second == -1)
            return true;
    }
    if (m.isAddition() && !unitPowers(m, powers, true))
        return false;
    for (size_t i = 0; i < m.size(); ++i)
        if (!exchangeRatesAlone(m[i]))
            return false;
    return m.size() > 0;
}

// Units of one kind left side by side in a calculated value, unadded or
// uncancelled: "500 kg·g", "0.02 kg/g", "10 GB/MB", "0.06 m/cm".
bool kindTwice(const MathStructure &value) {
    std::vector<Unit *> units;
    std::function<void(const MathStructure &)> walk = [&](const MathStructure &m) {
        if (m.isUnit())
            units.push_back(m.unit());
        for (size_t i = 0; i < m.size(); ++i)
            walk(m[i]);
    };
    walk(value);
    for (size_t a = 0; a < units.size(); ++a)
        for (size_t b = a + 1; b < units.size(); ++b)
            if (oneKind(units[a], units[b]))
                return true;
    return false;
}

// Cancels units of one kind with opposite powers, in typing order: € / h ×
// min is money, h / week × week is hours.
void cancelKinds(UnitPowers &powers, const std::vector<Unit *> &order) {
    for (Unit *a : order) {
        for (Unit *b : order) {
            if (a == b || !powers.count(a) || !powers.count(b) || !oneKind(a, b))
                continue;
            int &pa = powers[a], &pb = powers[b];
            if ((pa > 0) == (pb > 0))
                continue;
            const int both = std::min(std::abs(pa), std::abs(pb));
            pa += pa > 0 ? -both : both;
            pb += pb > 0 ? -both : both;
            if (pa == 0)
                powers.erase(a);
            if (pb == 0)
                powers.erase(b);
        }
    }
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

// The first two temperature scales one sum in m was typed with, in typing
// order (names count with the units they were typed with). Two of them in
// one sum have no meaning: "100 °F − 20 °C" mixes an absolute value with an
// offset. Empty when no sum has two.
std::vector<Unit *> twoScalesInASum(const MathStructure &m) {
    if (m.isAddition()) {
        std::vector<Unit *> units, scales;
        unitsInOrder(m, units);
        for (Unit *unit : units)
            if (isTemperatureScale(unit))
                scales.push_back(unit);
        if (scales.size() > 1)
            return scales;
    }
    for (size_t i = 0; i < m.size(); ++i) {
        std::vector<Unit *> scales = twoScalesInASum(m[i]);
        if (!scales.empty())
            return scales;
    }
    return {};
}

// The terms of a sum in typing order, parentheses around added terms
// dropped: "(20 °C + 5 K) − 20 °C" has three.
void sumTerms(const MathStructure &sum, std::vector<const MathStructure *> &terms) {
    for (size_t i = 0; i < sum.size(); ++i) {
        if (sum[i].isAddition())
            sumTerms(sum[i], terms);
        else
            terms.push_back(&sum[i]);
    }
}

// One amount as typed, nothing calculated: "250 ct", "−250 ct", a unit a
// line was converted to ("ct"), or a name holding one of these.
bool plainAmount(const MathStructure &m) {
    if (const TypedForm *form = typedFormOf(m))
        return form->plain;
    if (m.isUnit())
        return true;
    if (m.isNegate())
        return m.size() == 1 && plainAmount(m[0]);
    if (!m.isMultiplication() || m.size() != 2)
        return false;
    // "−250 ct" is read as −1 × 250 ct.
    if (m[0].isNumber() && m[0].number().isMinusOne() && m[1].isMultiplication())
        return plainAmount(m[1]);
    const MathStructure &number = m[0].isNegate() && m[0].size() == 1 ? m[0][0] : m[0];
    return number.isNumber() && m[1].isUnit();
}

// A sum anywhere in a calculated value: its terms could not be added ("5 €
// + 1", "(20 € + 5 km) × h^−1", "1 / (5 € + 3)"), or not yet, for the
// prefixes kept ("(3 g + 500 mg) × kg^−1"). nullptr when there is none.
const MathStructure *sumLeft(const MathStructure &value) {
    if (value.isAddition())
        return &value;
    for (size_t i = 0; i < value.size(); ++i)
        if (const MathStructure *sum = sumLeft(value[i]))
            return sum;
    return nullptr;
}

// The gray or the sievert somewhere in a value: libqalculate's unit for J/kg
// and m²/s². calc shows no radiation dose (4.18 kJ/kg is a heating value).
bool hasDose(const MathStructure &value) {
    static Unit *const gray = CALCULATOR->getUnit("Gy"), *const sievert = CALCULATOR->getUnit("Sv");
    std::set<Unit *> units;
    collectUnits(value, units);
    return (gray && units.count(gray)) || (sievert && units.count(sievert));
}

// The unit of an amount typed as a number and one unit ("20 °C", "−5 K"),
// nullptr for anything else.
Unit *typedAmountUnit(const MathStructure &m) {
    if (m.isMultiplication() && m.size() == 2 && numeric(m[0]) && m[1].isUnit())
        return m[1].unit();
    return nullptr;
}

// Whether a structure of numbers alone ("−20", "−1 × 300") is below zero.
bool negativeNumber(const MathStructure &m) {
    if (m.isNumber())
        return m.number().isNegative();
    if (m.isNegate() && m.size() == 1)
        return !negativeNumber(m[0]);
    if (m.isMultiplication()) {
        bool negative = false;
        for (size_t i = 0; i < m.size(); ++i)
            negative = negative != negativeNumber(m[i]);
        return negative;
    }
    return false;
}

// The scale of a line that is literally one temperature of a scale plus or
// minus amounts of kelvins: "20 °C + 5 K", "21 °C − 3 K", "20 °C + 5 K +
// 5 K" (shown in °C). nullptr for every other line, which is shown as 0.6.4
// showed it: names ("Innen + 2 K"), a difference of two temperatures
// ("30 °C − 20 °C + 5 K" = 15 K), products ("20 °C + 2 × 5 K").
Unit *scaleChangedByKelvins(const MathStructure &parsed) {
    static Unit *const kelvin = CALCULATOR->getUnit("K");
    if (!parsed.isAddition())
        return nullptr;
    std::vector<const MathStructure *> terms;
    sumTerms(parsed, terms);
    Unit *scale = nullptr;
    int kelvins = 0;
    for (const MathStructure *term : terms) {
        Unit *unit = typedAmountUnit(*term);
        if (unit && isTemperatureScale(unit) && !scale) {
            scale = unit;
            continue;
        }
        // Kelvins added or subtracted ("− 5 K" is −1 × 5 K).
        if (!unit && term->isMultiplication() && term->size() == 2 && (*term)[0].isNumber()
            && (*term)[0].number().isMinusOne())
            unit = typedAmountUnit((*term)[1]);
        else if (!unit && term->isNegate() && term->size() == 1)
            unit = typedAmountUnit((*term)[0]);
        if (!unit || unit != kelvin)
            return nullptr;
        ++kelvins;
    }
    return scale && kelvins > 0 ? scale : nullptr;
}

// How temperatures take part in m as typed (see Temperatures).
Temperatures temperaturesIn(const MathStructure &m) {
    static Unit *const kelvin = CALCULATOR->getUnit("K");
    Temperatures t;
    if (const TypedForm *form = typedFormOf(m))
        return form->temperatures;
    Unit *unit = m.isUnit() ? m.unit() : typedAmountUnit(m);
    if (unit) {
        t.scales = isTemperatureScale(unit) ? 1 : 0;
        t.kelvins = unit == kelvin;
        return t;
    }
    auto scaled = [](Temperatures part, double by) {
        part.scales *= by;
        return part;
    };
    if (m.isAddition()) {
        for (size_t i = 0; i < m.size(); ++i) {
            Temperatures term = temperaturesIn(m[i]);
            // "30 °C + (−20 °C)": the second one is taken from the first.
            if (i > 0 && term.scales > 0) {
                Unit *scale = typedAmountUnit(m[i]);
                if (scale && isTemperatureScale(scale) && negativeNumber(m[i][0]))
                    term.scales = -term.scales;
            }
            t.scales += term.scales;
            t.subtracted = t.subtracted || term.subtracted || term.scales < 0;
            // A negative first term is negated, not taken from anything
            // ("−(20 °C) − 5 K").
            t.negatedFirst = t.negatedFirst || (i == 0 && term.scales < 0);
            t.kelvins = t.kelvins || term.kelvins;
            t.otherFactor = t.otherFactor || term.otherFactor;
            t.heldDifference = t.heldDifference || term.heldDifference;
        }
        t.pureDifference = t.subtracted && std::abs(t.scales) < 1e-9 && !t.kelvins && !t.otherFactor && !t.heldDifference;
        return t;
    }
    if (m.isNegate() && m.size() == 1)
        return scaled(temperaturesIn(m[0]), -1);
    if (m.isMultiplication() || m.isDivision()) {
        // One factor with temperatures, times or divided by plain numbers
        // and other units; anything else is no amount of temperature.
        double by = 1;
        int found = 0;
        bool other = false;
        // The units of the other factors: when they cancel ("50 cm / 1 m"),
        // they are a number not worked out here (review 0.8.1 F-004).
        UnitPowers rest;
        std::vector<Unit *> restOrder;
        bool restUnits = false;
        for (size_t i = 0; i < m.size(); ++i) {
            if (m[i].isNumber()) {
                const double number = m[i].number().floatValue();
                by *= m.isDivision() && i > 0 ? (number != 0 ? 1 / number : 0) : number;
                continue;
            }
            if (m[i].isInverse() && m[i].size() == 1 && m[i][0].isNumber()) {
                const double number = m[i][0].number().floatValue();
                by *= number != 0 ? 1 / number : 0;
                continue;
            }
            const Temperatures factor = temperaturesIn(m[i]);
            if (!factor.any()) {
                // A constant, a root, a function of numbers: a number all
                // the same, but not one known here ("20 °C × pi + 5 K in
                // °C" was 652.8 °C). Other units change no temperature.
                if (m[i].containsType(STRUCT_UNIT, false, true, true) == 0) {
                    other = true;
                    continue;
                }
                UnitPowers part;
                if (!unitPowers(m[i], part)) {
                    other = true;
                    continue;
                }
                restUnits = true;
                const int sign = m.isDivision() && i > 0 ? -1 : 1;
                for (const auto &unit : part)
                    if ((rest[unit.first] += sign * unit.second) == 0)
                        rest.erase(unit.first);
                unitsInOrder(m[i], restOrder);
                continue;
            }
            if (m.isDivision() && i > 0)
                return {};
            ++found;
            t = factor;
        }
        if (found != 1)
            return {};
        if (restUnits) {
            cancelKinds(rest, restOrder);
            other = other || rest.empty();
        }
        t = scaled(t, by);
        t.otherFactor = t.otherFactor || other;
        return t;
    }
    // The size of a difference is one too.
    if (m.isFunction() && m.size() == 1 && m.function() == CALCULATOR->getActiveFunction("abs"))
        return temperaturesIn(m[0]);
    return t;
}

// m with every notepad name replaced by what it holds, so the units of a
// scale behind a name are seen too.
MathStructure withNamesExpanded(const MathStructure &m) {
    if (typedFormOf(m) && m.variable()->isKnown())
        return withNamesExpanded(static_cast<KnownVariable *>(m.variable())->get());
    MathStructure copy(m);
    for (size_t i = 0; i < copy.size(); ++i)
        copy[i].set(withNamesExpanded(m[i]));
    return copy;
}

// How often a temperature scale (°C, °F) stands in m, the first one, and
// whether kelvins do.
void scalesAndKelvins(const MathStructure &m, int &scales, Unit *&first, bool &kelvins) {
    static Unit *const kelvin = CALCULATOR->getUnit("K");
    if (m.isUnit()) {
        if (isTemperatureScale(m.unit())) {
            ++scales;
            if (!first)
                first = m.unit();
        }
        kelvins = kelvins || m.unit() == kelvin;
    }
    for (size_t i = 0; i < m.size(); ++i)
        scalesAndKelvins(m[i], scales, first, kelvins);
}

// Every unit of a temperature scale in m replaced.
void replaceScales(MathStructure &m, const MathStructure &by) {
    if (m.isUnit() && isTemperatureScale(m.unit())) {
        m.set(by);
        return;
    }
    for (size_t i = 0; i < m.size(); ++i)
        replaceScales(m[i], by);
}

// The temperature unit of a line that is one temperature amount alone
// ("−300 °C", "−10 K", a name holding one), also negated or times numbers
// ("−(300 °C)", "−T", "2 × −150 °C"), nullptr for any other line.
// A name met again on the way (a cycle) ends the search; the structure
// itself is finite, so there is no depth limit to slip under.
Unit *singleTemperature(const MathStructure &m, std::set<const Variable *> &seen) {
    static Unit *const kelvin = CALCULATOR->getUnit("K");
    if (typedFormOf(m)) {
        if (!seen.insert(m.variable()).second)
            return nullptr;
        return singleTemperature(static_cast<KnownVariable *>(m.variable())->get(), seen);
    }
    if (m.isNegate() && m.size() == 1)
        return singleTemperature(m[0], seen);
    if (m.isMultiplication()) {
        Unit *found = nullptr;
        for (size_t i = 0; i < m.size(); ++i) {
            if (numeric(m[i]))
                continue;
            if (found)
                return nullptr;
            found = singleTemperature(m[i], seen);
            if (!found)
                return nullptr;
        }
        return found;
    }
    Unit *unit = m.isUnit() ? m.unit() : nullptr;
    return unit && (unit == kelvin || isTemperatureScale(unit)) ? unit : nullptr;
}

Unit *singleTemperature(const MathStructure &m) {
    std::set<const Variable *> seen;
    return singleTemperature(m, seen);
}

// The power of each unit in a structure of units and numbers: "km/h" is
// {m: 1, h: −1}. A unit in perPrefix counts once per prefix ("mg/kg" is
// {mg: 1, kg: −1}). False when a power is no whole number or something
// else than units and numbers is in it.
using PrefixedPowers = std::map<std::pair<Unit *, Prefix *>, int>;

bool prefixedPowers(const MathStructure &m, const std::set<Unit *> &perPrefix, PrefixedPowers &powers, int times) {
    switch (m.type()) {
    case STRUCT_NUMBER:
        return true;
    case STRUCT_UNIT:
        powers[{m.unit(), perPrefix.count(m.unit()) ? prefixOf(m) : nullptr}] += times;
        return true;
    case STRUCT_MULTIPLICATION:
        for (size_t i = 0; i < m.size(); ++i)
            if (!prefixedPowers(m[i], perPrefix, powers, times))
                return false;
        return true;
    case STRUCT_DIVISION:
        return m.size() == 2 && prefixedPowers(m[0], perPrefix, powers, times)
               && prefixedPowers(m[1], perPrefix, powers, -times);
    case STRUCT_INVERSE:
        return m.size() == 1 && prefixedPowers(m[0], perPrefix, powers, -times);
    case STRUCT_NEGATE:
        return m.size() == 1 && prefixedPowers(m[0], perPrefix, powers, times);
    case STRUCT_POWER:
        if (m.size() != 2 || !m[1].isNumber() || !m[1].number().isInteger() || !m[1].number().isLessThanOrEqualTo(1000)
            || !m[1].number().isGreaterThanOrEqualTo(-1000))
            return false;
        return prefixedPowers(m[0], perPrefix, powers, times * m[1].number().intValue());
    default:
        return false;
    }
}

// A converted value is an amount of exactly the target, or of a whole power
// of it: every unit with the target's power times one whole k. "3.28 ft"
// is no amount of ft², "1 N·m" none of N, "3.28 ft·in/in" none of ft·in;
// (5 kg)² in lb is 121.5 lb² (k = 2), 1 / (5 kg) in lb 0.0907 lb^−1
// (k = −1).
bool landsIn(const MathStructure &value, const MathStructure &target, int &k) {
    std::map<Unit *, std::set<Prefix *>> targetPrefixes;
    std::function<void(const MathStructure &)> walk = [&](const MathStructure &m) {
        if (m.isUnit())
            targetPrefixes[m.unit()].insert(prefixOf(m));
        for (size_t i = 0; i < m.size(); ++i)
            walk(m[i]);
    };
    walk(target);
    std::set<Unit *> perPrefix;
    for (const auto &unit : targetPrefixes)
        if (unit.second.size() > 1)
            perPrefix.insert(unit.first);
    PrefixedPowers want, got;
    if (!prefixedPowers(target, perPrefix, want, 1) || !prefixedPowers(value, perPrefix, got, 1))
        return false;
    for (PrefixedPowers *powers : {&want, &got})
        for (auto it = powers->begin(); it != powers->end();)
            it = it->second == 0 ? powers->erase(it) : std::next(it);
    if (want.empty() || want.size() != got.size())
        return false;
    k = 0;
    for (const auto &unit : want) {
        const auto found = got.find(unit.first);
        if (found == got.end() || found->second % unit.second != 0)
            return false;
        const int times = found->second / unit.second;
        if (times == 0 || (k && times != k))
            return false;
        k = times;
    }
    return true;
}

// A unit (with its prefix) and its power in an amount.
struct Factor {
    MathStructure unit;
    int power;
};

// The units of an amount with their powers, as they stand, in order:
// "2 €/kg" has €¹ and kg⁻¹. False for anything but numbers and whole
// powers of units multiplied and divided.
bool unitFactors(const MathStructure &m, std::vector<Factor> &factors, int times = 1) {
    switch (m.type()) {
    case STRUCT_NUMBER:
        return true;
    case STRUCT_UNIT:
        factors.push_back({m, times});
        return true;
    case STRUCT_MULTIPLICATION:
        for (size_t i = 0; i < m.size(); ++i)
            if (!unitFactors(m[i], factors, times))
                return false;
        return true;
    case STRUCT_DIVISION:
        return m.size() == 2 && unitFactors(m[0], factors, times) && unitFactors(m[1], factors, -times);
    case STRUCT_INVERSE:
        return m.size() == 1 && unitFactors(m[0], factors, -times);
    case STRUCT_NEGATE:
        return m.size() == 1 && unitFactors(m[0], factors, times);
    case STRUCT_POWER:
        if (m.size() != 2 || !m[0].isUnit() || !m[1].isNumber() || !m[1].number().isInteger()
            || !m[1].number().isLessThanOrEqualTo(1000) || !m[1].number().isGreaterThanOrEqualTo(-1000))
            return false;
        factors.push_back({m[0], times * m[1].number().intValue()});
        return true;
    default:
        return false;
    }
}

// Rates of one unit in several prefixes added, as libqalculate leaves them
// with the prefixes kept: "(3 g + 500 mg) × kg^−1".
bool addedRates(const MathStructure &value) {
    const MathStructure *sum = nullptr;
    std::vector<Factor> factors;
    if (!value.isMultiplication())
        return false;
    for (size_t i = 0; i < value.size(); ++i) {
        if (value[i].isAddition() && !sum)
            sum = &value[i];
        else if (!unitFactors(value[i], factors))
            return false;
    }
    if (!sum || factors.size() != 1 || factors[0].power != -1)
        return false;
    for (size_t i = 0; i < sum->size(); ++i) {
        std::vector<Factor> term;
        if (!unitFactors((*sum)[i], term) || term.size() != 1 || term[0].power != 1
            || term[0].unit.unit() != factors[0].unit.unit())
            return false;
    }
    return true;
}

// The units of the first rate of one unit in m ("3 g/kg": g and kg^−1), the
// names in it replaced by what they hold. Empty when there is none.
std::vector<Factor> firstRate(const MathStructure &m) {
    std::vector<Factor> factors;
    if (unitFactors(m, factors) && factors.size() == 2 && factors[0].unit.unit() == factors[1].unit.unit()
        && std::abs(factors[0].power) == 1 && factors[0].power == -factors[1].power)
        return factors;
    for (size_t i = 0; i < m.size(); ++i) {
        factors = firstRate(m[i]);
        if (!factors.empty())
            return factors;
    }
    return {};
}

// An amount of one unit ("700 g", "1 W"): that unit, nullptr otherwise.
Unit *amountUnit(const MathStructure &m) {
    if (m.isUnit())
        return m.unit();
    if (m.isMultiplication() && m.size() == 2 && m[0].isNumber() && m[1].isUnit())
        return m[1].unit();
    return nullptr;
}

// The prefixes calc forced on a value for showing it (the null prefix of
// "250 g") dropped again, so a name holding it calculates like 0.6.4's
// value and is shown by the rules of the line that uses it.
void dropNullPrefixes(MathStructure &m) {
    if (m.isUnit() && (m.prefix() == CALCULATOR->getDecimalNullPrefix() || m.prefix() == CALCULATOR->getBinaryNullPrefix()))
        m.setPrefix(nullptr);
    for (size_t i = 0; i < m.size(); ++i)
        dropNullPrefixes(m[i]);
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

// Gives a unit the prefix typed; none is set as libqalculate's own null
// prefix, since a unit without any prints with its default one when
// prefixes are kept: 250 g would print as 0.25 kg (the gram's default is
// kilo, as the kilogram is the base unit).
void setTypedPrefix(MathStructure &unit, Prefix *prefix) {
    unit.setPrefix(prefix ? prefix : CALCULATOR->getDecimalNullPrefix());
}

// A factor of an amount as it is shown, its missing prefix forced (see
// setTypedPrefix).
MathStructure shownFactor(const Factor &factor, int power) {
    MathStructure unit(factor.unit);
    setTypedPrefix(unit, prefixOf(factor.unit));
    if (power != 1)
        unit.raise(MathStructure(power, 1, 0));
    return unit;
}

// An amount of a unit (300000 m) shown with the largest typed prefix that
// keeps the number at 1 or more (300 km); with L typed too, 1500 mL stays
// 1.5 L. None fits: the smallest typed one (0.5 km).
// keepNone: the typed absence of a prefix is kept too (250 g); without it,
// as in 0.6.4, libqalculate picks a prefix there when printing.
void usePrefix(MathStructure &m, const std::set<Prefix *> &typed, bool keepNone = true) {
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
    if (!found || (!best && !keepNone))
        return;
    if (best)
        m[0].number() /= best->value();
    setTypedPrefix(m[1], best);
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

// The units of a structure raised to a power beyond ±1 (m in m³ and in
// mm^−2, not s in m/s).
void squaredUnits(const MathStructure &m, std::set<Unit *> &units) {
    if (m.isPower() && m.size() == 2 && m[0].isUnit() && m[1].isNumber() && !m[1].number().isOne()
        && !m[1].number().isMinusOne())
        units.insert(m[0].unit());
    if (m.isVariable() && m.variable()->isKnown())
        squaredUnits(static_cast<KnownVariable *>(m.variable())->get(), units);
    for (size_t i = 0; i < m.size(); ++i)
        squaredUnits(m[i], units);
}

// True when m is one amount of exactly this unit: "18.5 L", "L".
bool isAmountOf(const MathStructure &m, Unit *unit) {
    if (m.isUnit())
        return m.unit() == unit;
    return m.isMultiplication() && m.size() == 2 && m[0].isNumber() && m[1].isUnit() && m[1].unit() == unit;
}

long binaryExponent(const Number &n);

// The decimal exponent of a number as written ("1e60" is read as 1 × 10^60,
// "2^100" as a power): log10 of its size, NaN when m is no such number.
double writtenMagnitude(const MathStructure &m) {
    constexpr double nan = std::numeric_limits<double>::quiet_NaN();
    switch (m.type()) {
    case STRUCT_NUMBER: {
        if (!m.number().isReal())
            return nan;
        Number size = m.number();
        size.abs();
        if (size.isZero())
            return 0;
        if (size.isLessThan(Number(1, 1, 300)) && size.isGreaterThan(Number(1, 1, -300)))
            return std::log10(size.floatValue());
        // Beyond a double: the binary exponent tells the decimal one.
        const double decimal = double(binaryExponent(size)) * std::log10(2.0);
        return size.isGreaterThan(1) ? decimal : -decimal;
    }
    case STRUCT_NEGATE:
        return m.size() == 1 ? writtenMagnitude(m[0]) : nan;
    case STRUCT_MULTIPLICATION: {
        double sum = 0;
        for (size_t i = 0; i < m.size(); ++i)
            sum += writtenMagnitude(m[i]);
        return sum;
    }
    case STRUCT_POWER: {
        if (m.size() != 2 || !m[1].isNumber() || !m[1].number().isReal())
            return nan;
        const double exponent = m[1].number().floatValue();
        return std::abs(exponent) < 1e7 ? writtenMagnitude(m[0]) * exponent : nan;
    }
    default:
        return nan;
    }
}

// The decimal exponent of the largest number written in m, the values of
// names included; most is raised to it.
void largestMagnitude(const MathStructure &m, double &most) {
    const double here = writtenMagnitude(m);
    if (!std::isnan(here))
        most = std::max(most, here);
    if (m.isVariable() && m.variable()->isKnown())
        largestMagnitude(static_cast<KnownVariable *>(m.variable())->get(), most);
    for (size_t i = 0; i < m.size(); ++i)
        largestMagnitude(m[i], most);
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
        // The exponent's sign is '−' (U+2212) in results, '-' or '+' in
        // libqalculate's plain text.
        const bool sign = before == QLatin1Char('-') || before == QLatin1Char('+') || before == QChar(0x2212);
        // A negative one too: "m^−1234".
        const bool decimals = before == QLatin1Char('.') || before == QLatin1Char('^')
                              || (sign && i >= 2 && text.at(i - 2) == QLatin1Char('^'));
        const bool exponent = (before == QLatin1Char('e') || sign) && i >= 2
                              && (text.at(i - 2).isDigit() || text.at(i - 2) == QLatin1Char('e'));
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

PrintOptions printOptions(bool unicode, bool longNames, int precision, bool typed = false) {
    PrintOptions po;
    // libqalculate writes a whole number out in full up to 19 digits,
    // beyond the precision; calc shows 16 significant digits, so a larger
    // one switches to e-notation like every other result (1e+16). What was
    // typed ("read as") keeps its digits: 12345678901234567 − 1 must not
    // read as 1.234567890123457e16 − 1.
    if (!typed)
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
// takes up to a minute and cannot be stopped. Where this limit lies decides
// alone, by the size of the numbers and never by the clock, whether a line
// is shown: a line with 1e+100000 costs about 4 ms more than one with 1,
// far inside the time limit however busy the machine; with 1e+999999 it
// was about 50 ms on a quiet machine and the whole 300 ms on a busy one,
// so such a line was shown or "Too complex" by chance.
bool beyondPrinting(const MathStructure &m) {
    constexpr long Limit = 332193; // 10^100,000 ≈ 2^332,192.8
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

// The codes of every currency but the euro (USD, GBP, CHF, ...), as
// libqalculate names them: cents beside one are refused. Named for the
// dollars it held until 0.8.0; filled when rates are loaded.
QSet<QString> &dollarCodes() {
    static QSet<QString> codes{QStringLiteral("USD")};
    return codes;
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

namespace {
int &timeLimit() {
    static int limit = Qalc::TimeoutMs;
    return limit;
}
bool s_readingOutOfTime = false;

// What FreeText asks while it reads a line: at most TimeoutMs, less when
// the limit is lower. False, with the mark set, when that was too short.
bool calculateForReading(MathStructure &out, const std::string &expression, const EvaluationOptions &eo) {
    const int ms = qMin(timeLimit(), Qalc::TimeoutMs);
    // (libqalculate reads 0 as "do not wait".)
    if (ms >= 1 && CALCULATOR->calculate(&out, expression, ms, eo))
        return true;
    s_readingOutOfTime = true;
    return false;
}
} // namespace

void Qalc::setTimeLimit(int ms) { timeLimit() = qMax(0, ms); }
int Qalc::currentTimeLimit() { return timeLimit(); }
void Qalc::setReadingOutOfTime(bool out) { s_readingOutOfTime = out; }
bool Qalc::readingOutOfTime() { return s_readingOutOfTime; }

struct Qalc::Private {
    EvaluationOptions eo;
    QHash<QString, Qalc::RateInfo> rates;
    QHash<int, KnownVariable *> references;
    MathStructure last;
    // What the last line was typed as (its target when it converts).
    MathStructure lastTyped;
    Temperatures lastTemperatures; // how temperatures take part in last
    bool lastOk = false;
    Unit *wattHour = nullptr;

    // The time limit of one line: everything libqalculate does for it
    // (calculating, converting, printing) comes out of TimeoutMs, counted
    // from the start of evaluate(). timedOut: something was stopped, or
    // found no time left; the line is then "Too complex".
    QElapsedTimer clock;
    bool timedOut = false;

    // Set while evaluate() calculates the part of a line before its
    // conversion: that comes out of the line's own time.
    bool nested = false;

    void startClock() {
        if (nested)
            return;
        clock.start();
        timedOut = false;
    }
    int remaining() const { return timeLimit() - int(clock.elapsed()); }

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

    // CALCULATOR->calculate() with the time that is left. libqalculate
    // works in a thread of its own and, given a time, looks once a
    // millisecond whether that is done, longer than most lines take. So it
    // is only started (0: no waiting) and waited for here: the first two
    // milliseconds in short steps, then as libqalculate does.
    bool calculate(MathStructure &out, const std::string &expression, const EvaluationOptions &eo,
                   MathStructure *parsed = nullptr, MathStructure *target = nullptr) {
        int ms = remaining();
        if (ms < 1 || !CALCULATOR->calculate(&out, expression, 0, eo, parsed, target)) {
            timedOut = true;
            return false;
        }
        QElapsedTimer waited;
        waited.start();
        while (CALCULATOR->busy() && waited.nsecsElapsed() < 2000000)
            QThread::usleep(20);
        ms -= int(waited.elapsed());
        for (; ms > 0 && CALCULATOR->busy(); --ms)
            QThread::msleep(1);
        if (CALCULATOR->busy()) {
            if (!CALCULATOR->abort())
                out.setAborted();
            timedOut = true;
            return false;
        }
        // What the other thread wrote before it said that it is done.
        std::atomic_thread_fence(std::memory_order_acquire);
        return true;
    }

    // Prints with the given number of significant digits. autoPrefixes:
    // libqalculate picks each unit's prefix (500 mm); otherwise the units
    // keep the prefixes they carry (0.5 m). typed: what was typed, with its
    // digits (see printOptions).
    QString print(MathStructure m, int precision, bool unicode, bool longNames = false, bool format = true,
                  bool autoPrefixes = true, bool typed = false) {
        PrintOptions po = printOptions(unicode, longNames, precision, typed);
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

    // The prefix libqalculate picks for an amount of one unit when it prints
    // it ("5 km" for 5000 m) is one the notepad reads: a result is also put
    // back into a line (from the history, a copy). "5 kt" would be knots
    // there, "5 ronto-metres" nothing. True without a prefix, too.
    bool prefixReadsBack(const MathStructure &value) {
        MathStructure shown(value);
        const PrintOptions po = printOptions(true, false, ShownPrecision);
        CALCULATOR->setPrecision(ShownPrecision);
        const bool done = controlled([&] { shown.format(po); });
        CALCULATOR->setPrecision(EvalPrecision);
        if (shown.isNegate() && shown.size() == 1)
            shown = MathStructure(shown[0]);
        if (!done || !shown.isMultiplication() || shown.size() != 2 || !shown[1].isUnit())
            return true;
        Prefix *prefix = prefixOf(shown[1]);
        if (!prefix)
            return true;
        static std::map<std::pair<Unit *, Prefix *>, bool> known;
        const std::pair<Unit *, Prefix *> key(shown[1].unit(), prefix);
        if (const auto found = known.find(key); found != known.end())
            return found->second;
        shown[0].set(2, 1, 0);
        const QString text = show(shown, false);
        if (timedOut)
            return true;
        const FreeText::Translation read = FreeText::translate(text);
        bool same = false;
        if (read.hasValue && !read.partial && read.questions.isEmpty() && read.unknownWord.isEmpty()) {
            MathStructure parsed;
            CALCULATOR->parse(&parsed, read.english.toStdString(), eo.parse_options);
            QString ignored;
            same = !takeMessages(ignored) && parsed.isMultiplication() && parsed.size() == 2 && parsed[0].isNumber()
                   && parsed[0].number().equals(Number(2, 1, 0)) && parsed[1].isUnit() && parsed[1].unit() == key.first
                   && prefixOf(parsed[1]) == prefix;
        }
        known[key] = same;
        return same;
    }

    // Names libqalculate has no symbol for: the euro cent (its own name is
    // "eurocent"), calc's German Pfund, ampere-hours and watt-hours.
    static QString displayNames(QString text) {
        static const QRegularExpression cent(QStringLiteral("\\beurocents?\\b"));
        static const QRegularExpression pfund(QStringLiteral("\\bpfund[_ ]de\\b"));
        // Ampere-hours and watt-hours as they are typed ("60 Ah", "kWh/m²",
        // "kg/Ah"): only the units FreeText reads, and only where nothing
        // else is multiplied with them.
        static const QRegularExpression under(QStringLiteral("\\((m?A|[kM]?W)·h\\)"));
        static const QRegularExpression hours(
            QStringLiteral("(?<![\\p{L}\\p{No}·/])(m?A|[kM]?W)·h(?![\\p{L}\\p{No}·^⁻])"));
        // Most results have none of them; the plain search is the cheap part.
        if (text.contains(QLatin1String("eurocent")))
            text.replace(cent, QStringLiteral("ct"));
        if (text.contains(QLatin1String("pfund")))
            text.replace(pfund, QStringLiteral("Pfund"));
        // libqalculate sorts the units of a target its own way ("€/(h·kW)").
        static const QRegularExpression turned(
            QStringLiteral("(?<![\\p{L}\\p{No}·/])h·(m?A|[kM]?W)(?![\\p{L}\\p{No}·^⁻])"));
        if (text.contains(QStringLiteral("h·")))
            text.replace(turned, QStringLiteral("\\1·h"));
        if (text.contains(QStringLiteral("·h"))) {
            text.replace(under, QStringLiteral("\\1h"));
            text.replace(hours, QStringLiteral("\\1h"));
        }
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

    // The names in m that hold nothing but a difference of temperatures (see
    // pureDifference), each once, with that difference in kelvins: "10 °C"
    // is 10 K, "9 °F" 5 K. False when one could not be worked out, or a
    // temperature stands in a sum.
    bool heldDifferences(const MathStructure &m, Unit *kelvin, std::vector<HeldDifference> &held,
                         std::set<const Variable *> &seen) {
        if (const TypedForm *form = typedFormOf(m); form && m.variable()->isKnown()) {
            auto *variable = static_cast<KnownVariable *>(m.variable());
            const MathStructure amount = variable->get();
            Unit *scale = amount.isUnit() ? amount.unit() : typedAmountUnit(amount);
            if (!form->temperatures.pureDifference || !scale || !isTemperatureScale(scale) || !seen.insert(variable).second)
                return true;
            // The amount and its zero in kelvins: apart by the difference.
            MathStructure zero(0, 1, 0), above, below;
            zero.multiply(MathStructure(scale));
            const bool done = controlled([&] {
                above = CALCULATOR->convert(amount, kelvin, eo);
                below = CALCULATOR->convert(zero, kelvin, eo);
            });
            QString ignored;
            if (takeMessages(ignored) || !done || !isAmountOf(above, kelvin) || !isAmountOf(below, kelvin) || above.isUnit()
                || below.isUnit())
                return false;
            Number difference = above[0].number();
            difference -= below[0].number();
            MathStructure kelvins(difference);
            kelvins.multiply(MathStructure(kelvin));
            TypedForm typed;
            typed.temperatures.kelvins = true;
            typed.units = {kelvin};
            typed.prefixes[kelvin] = {nullptr};
            typed.amounts = typed.prefixes;
            typed.powers[kelvin] = 1;
            typed.powersKnown = typed.sameUnitsKnown = typed.plain = true;
            held.push_back({variable, kelvins, typed});
            return true;
        }
        // Only multiplied or divided: a sum of temperatures stays refused
        // ("1 h / (D + 2 K)").
        if (m.isAddition()) {
            std::vector<const MathStructure *> terms;
            sumTerms(m, terms);
            UnitPowers powers;
            for (const MathStructure *term : terms)
                if (unitPowers(*term, powers) && powers.size() == 1 && isTemperatureScale(powers.begin()->first))
                    return false;
        }
        for (size_t i = 0; i < m.size(); ++i)
            if (!heldDifferences(m[i], kelvin, held, seen))
                return false;
        return true;
    }

    // The first sum in m, as typed, with two terms that cannot be added:
    // their quotient keeps a unit ("5 €" and "1", "3 kg" and "4 m"). Sums
    // inside a term come first. first and second stay nullptr when there
    // is none; false when it ran out of time.
    bool unaddable(const MathStructure &m, const EvaluationOptions &eo, const MathStructure *&first,
                   const MathStructure *&second) {
        for (size_t i = 0; i < m.size() && !first; ++i)
            if (!unaddable(m[i], eo, first, second))
                return false;
        if (first || !m.isAddition())
            return true;
        std::vector<const MathStructure *> terms;
        sumTerms(m, terms);
        // Each pair is a calculation; a long sum is left to the kinds.
        if (terms.size() > 12)
            return true;
        EvaluationOptions plain = eo;
        plain.keep_prefixes = false;
        // A zero adds to anything ("5 kg + 0 + 3 m" cannot add 5 kg and
        // 3 m); divided by, it would leave the other term's unit.
        std::vector<bool> zero(terms.size(), false);
        for (size_t a = 0; a < terms.size(); ++a) {
            MathStructure term = *terms[a];
            if (!controlled([&] { term.eval(plain); }))
                return false;
            QString ignored;
            takeMessages(ignored);
            zero[a] = term.isZero() || (term.isMultiplication() && term.size() > 0 && term[0].isZero());
        }
        for (size_t a = 0; a < terms.size(); ++a) {
            for (size_t b = a + 1; b < terms.size(); ++b) {
                if (zero[a] || zero[b])
                    continue;
                MathStructure ratio = *terms[a];
                ratio.divide(*terms[b]);
                if (!controlled([&] { ratio.eval(plain); }))
                    return false;
                QString ignored;
                takeMessages(ignored);
                std::set<Unit *> left;
                collectUnits(ratio, left);
                if (!left.empty()) {
                    first = terms[a];
                    second = terms[b];
                    return true;
                }
            }
        }
        return true;
    }

    // A value converted to a unit is still the same quantity: its ratio to
    // the value before is the number 1. libqalculate converts to a unit of
    // the inverse kind by inverting the number (1 / (50 Hz) "as" Hz is 50 Hz),
    // which is never the value. 0 against 0 compares the units alone.
    bool sameQuantity(const MathStructure &before, const MathStructure &after, const EvaluationOptions &eo) {
        EvaluationOptions plain = eo;
        plain.keep_prefixes = false;
        auto ratioOf = [&](const MathStructure &a, const MathStructure &b, MathStructure &ratio) {
            ratio = a;
            ratio.divide(b);
            const bool done = controlled([&] { ratio.eval(plain); });
            QString ignored;
            takeMessages(ignored);
            return done && ratio.isNumber() && ratio.number().isReal() && !ratio.number().isInfinite();
        };
        MathStructure ratio;
        if (ratioOf(before, after, ratio) && !ratio.number().isZero()) {
            Number off = ratio.number();
            off -= 1;
            off.abs();
            return off.isLessThan(Number(1, 1, -20));
        }
        auto unitsAlone = [](MathStructure m) {
            if (m.isMultiplication() && m.size() > 1 && m[0].isNumber())
                m[0].set(1, 1, 0);
            else if (m.isNumber())
                m.set(1, 1, 0);
            return m;
        };
        const bool zeroBefore = before.isZero() || (before.isMultiplication() && before.size() > 0 && before[0].isZero());
        return zeroBefore && ratioOf(unitsAlone(before), unitsAlone(after), ratio);
    }

    // m is a plain number once everything in it is cancelled.
    bool pureNumber(MathStructure m, Number &number) {
        EvaluationOptions plain = eo;
        plain.keep_prefixes = false;
        const bool done = controlled([&] { m.eval(plain); });
        QString ignored;
        if (takeMessages(ignored) || !done || !m.isNumber() || !m.number().isReal() || m.number().isInfinite())
            return false;
        number = m.number();
        return true;
    }

    // The amount before in these units: (before / units) × units, when that
    // quotient is a plain number. typed: the units as a line would have them
    // typed, what is divided by behind one '/'.
    bool inUnits(const MathStructure &before, const std::vector<Factor> &factors, MathStructure &out, MathStructure &typed) {
        MathStructure units, over, under;
        bool any = false, anyOver = false, anyUnder = false;
        auto put = [](MathStructure &product, bool &started, const MathStructure &factor) {
            if (started)
                product.multiply(factor, true);
            else
                product = factor;
            started = true;
        };
        for (const Factor &factor : factors) {
            put(units, any, shownFactor(factor, factor.power));
            MathStructure plainUnit(factor.unit);
            if (std::abs(factor.power) != 1)
                plainUnit.raise(MathStructure(std::abs(factor.power), 1, 0));
            put(factor.power > 0 ? over : under, factor.power > 0 ? anyOver : anyUnder, plainUnit);
        }
        MathStructure ratio(before);
        ratio.divide(units);
        Number number;
        if (!any || !pureNumber(ratio, number))
            return false;
        out = MathStructure(number);
        for (const Factor &factor : factors)
            out.multiply(shownFactor(factor, factor.power), true);
        if (!anyOver)
            over.set(1, 1, 0);
        typed = over;
        if (anyUnder)
            typed.transform(STRUCT_DIVISION, under);
        return true;
    }

    // A term of a sum for "Cannot add 3 kWh and 5": its value, in the units
    // typed where libqalculate has others for it (10.8 kg·m²/ms²).
    QString showTerm(const MathStructure &term, const EvaluationOptions &eo) {
        MathStructure value = term;
        if (!controlled([&] { value.eval(eo); }))
            return {};
        QString ignored;
        takeMessages(ignored);
        std::vector<Unit *> typed;
        unitsInOrder(term, typed);
        std::set<Unit *> units;
        collectUnits(value, units);
        const bool foreign = std::any_of(units.begin(), units.end(), [&](Unit *unit) {
            return std::find(typed.begin(), typed.end(), unit) == typed.end();
        });
        UnitPowers powers;
        if (!foreign || !unitPowers(term, powers))
            return show(value);
        std::map<Unit *, std::set<Prefix *>> prefixes;
        typedPrefixes(term, prefixes);
        cancelKinds(powers, typed);
        Unit *watt = CALCULATOR->getUnit("W"), *hour = CALCULATOR->getUnit("h");
        const bool wattHours = wattHour && powers.count(watt) && powers.count(hour) && powers[watt] == powers[hour];
        std::vector<Factor> factors;
        for (Unit *unit : typed) {
            if (!powers.count(unit) || (wattHours && unit == hour))
                continue;
            MathStructure factor(wattHours && unit == watt ? wattHour : unit);
            setTypedPrefix(factor, *prefixes[unit].begin());
            factors.push_back({factor, powers[unit]});
        }
        MathStructure amount, asTyped;
        return inUnits(value, factors, amount, asTyped) ? show(amount, false) : show(value);
    }

    // "100 km/h in mi", "2 €/kg in lb": before is an amount of several units
    // and the target, one unit (or a power of one), is of the kind of exactly
    // one of them, with its power; only that one is replaced. "5 g/kg in
    // g/g": a ratio of one kind (or a number out of amounts of that kind,
    // "40 g / 80 kg") in the ratio of one unit to itself.
    bool partialConversion(const MathStructure &before, const MathStructure &target, const std::set<Unit *> &fromUnits,
                           MathStructure &out, MathStructure &typed) {
        std::vector<Factor> have, want;
        if (!unitFactors(before, have) || !unitFactors(target, want) || want.empty())
            return false;
        // A temperature in a rate is a difference, a scale is none; units
        // that are no multiple of their base unit have no rate either.
        static Unit *const kelvin = CALCULATOR->getUnit("K");
        auto unfit = [](Unit *unit) { return isTemperatureScale(unit) || unit->hasNonlinearRelationToBase(); };
        for (const std::vector<Factor> *factors : {&have, &want})
            for (const Factor &factor : *factors)
                if (unfit(factor.unit.unit()))
                    return false;
        if (want.size() == 2 && want[0].power == 1 && want[1].power == -1 && want[0].unit.unit() == want[1].unit.unit()
            && prefixOf(want[0].unit) == prefixOf(want[1].unit)) {
            Unit *unit = want[0].unit.unit();
            if (unit == kelvin || unit->isCurrency())
                return false;
            if (have.empty()) {
                for (Unit *from : fromUnits)
                    if (!oneKind(from, unit))
                        return false;
                if (fromUnits.empty())
                    return false;
            } else if (have.size() != 2 || have[0].power * have[1].power != -1 || !oneKind(have[0].unit.unit(), unit)
                       || !oneKind(have[1].unit.unit(), unit)) {
                return false;
            }
            return inUnits(before, want, out, typed);
        }
        // Watt-hours are read as watts × hours.
        Unit *watt = CALCULATOR->getUnit("W"), *hour = CALCULATOR->getUnit("h");
        if (wattHour && want.size() == 2 && want[0].power == 1 && want[1].power == 1 && want[0].unit.unit() == watt
            && want[1].unit.unit() == hour) {
            MathStructure unit(wattHour);
            setTypedPrefix(unit, prefixOf(want[0].unit));
            want = {{unit, 1}};
        }
        if (want.size() != 1 || want[0].power < 1 || have.size() < 2 || want[0].unit.unit() == kelvin)
            return false;
        int matches = 0;
        size_t match = 0;
        for (size_t i = 0; i < have.size(); ++i) {
            // The powers of both, whatever side of the '/' the unit is on.
            MathStructure ratio = shownFactor(have[i], std::abs(have[i].power));
            ratio.divide(shownFactor(want[0], want[0].power));
            Number ignored;
            if (pureNumber(ratio, ignored)) {
                ++matches;
                match = i;
            }
            if (timedOut)
                return false;
        }
        // The very unit it has already is nothing to convert ("300 €/month
        // in €" asks for money, which it is not).
        if (matches != 1
            || (have[match].unit.unit() == want[0].unit.unit() && prefixOf(have[match].unit) == prefixOf(want[0].unit)))
            return false;
        have[match] = {want[0].unit, have[match].power > 0 ? want[0].power : -want[0].power};
        return inUnits(before, have, out, typed);
    }
};

Qalc &Qalc::instance() {
    static Qalc qalc;
    return qalc;
}

namespace {
// libqalculate sets the locale of the whole program here (to "C"), which no
// other thread may do.
void createCalculator() {
    const CNumericLocale cLocale;
    applyRatesDirectory();
    if (!CALCULATOR)
        new Calculator(true);
}
} // namespace

namespace {
// Set in the main thread: the other one may still be loading.
bool s_loadsAhead = false;
} // namespace

void Qalc::loadAhead() {
    createCalculator();
    s_loadsAhead = true;
    QThreadPool::globalInstance()->start([] { instance(); });
}

Qalc::Qalc() : d(new Private) {
    createCalculator();
    const CNumericLocale cLocale;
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
    // libqalculate's millimetre of mercury is the torr (101325/760 Pa); the
    // mmHg is 133.322387415 Pa (NIST SP 811), as calc's converter has it.
    // They differ from the seventh digit on, which the notepad shows.
    if (Unit *mmHg = CALCULATOR->getUnit("mmHg"), *pascal = CALCULATOR->getUnit("Pa");
        mmHg && pascal && mmHg->subtype() == SUBTYPE_ALIAS_UNIT) {
        static_cast<AliasUnit *>(mmHg)->setBaseUnit(pascal);
        static_cast<AliasUnit *>(mmHg)->setExpression("133.322387415");
    }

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
    // The other thread reads the directory while it loads.
    if (s_loadsAhead)
        instance();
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
        // Every currency but the euro, a dollar ("Canadian Dollar") or not
        // ("50 £ + 50 cents" was 58.79 €, the user's choice in 0.8.1): which
        // cents are meant beside one calc does not know.
        if (name != QLatin1String("EUR"))
            dollarCodes().insert(name);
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
    FreeText::setDollarCodes(dollarCodes());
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

int Qalc::typedFormsHeld() const {
    return int(typedForms().size());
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
    if (d->lastOk) {
        // Worked out from the forms of the names it uses, not from theirs
        // in turn: each name is walked once, when its line is stored.
        TypedForm form;
        unitsInOrder(d->lastTyped, form.units);
        typedPrefixes(d->lastTyped, form.prefixes);
        amountPrefixes(d->lastTyped, form.amounts);
        form.rate = typedRate(d->lastTyped);
        form.plain = plainAmount(d->lastTyped);
        form.exchangeRates = exchangeRatesAlone(d->lastTyped);
        form.temperatures = d->lastTemperatures;
        form.powersKnown = unitPowers(d->lastTyped, form.powers);
        UnitPowers same;
        form.sameUnitsKnown = unitPowers(d->lastTyped, same, true);
        typedQuotients(d->lastTyped, form.quotients);
        typedForms()[variable] = std::move(form);
    } else {
        typedForms().erase(variable);
    }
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
    // Out of time (a busy machine) says nothing about the units: asked
    // again the next time, never remembered as "not of one kind".
    if (!calculateForReading(ratio, expression, eo))
        return 0;
    const bool same = !d->takeMessages(message) && ratio.isNumber() && ratio.number().isReal()
                      && ratio.number().isPositive();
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
    // As in unitRatio(): out of time is no answer to remember.
    if (!calculateForReading(root, expression, eo))
        return false;
    const bool plain = !d->takeMessages(message) && isPlain(root, why);
    collectUnits(root, units);
    const bool result = plain && !units.empty();
    known.insert(key, result);
    return result;
}

bool Qalc::lastOutOfTime() const { return d->timedOut; }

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
    // "0,75 as fraction", "255 in hex", "5 in bin", "1,5 h as duration"
    // (since 0.10.0): the value shown another way. Calculated as it is, so a
    // name for the line holds the value itself, like "in %".
    static const QRegularExpression toForm(QStringLiteral("^(.*\\S)\\s+to\\s+(fraction|hex|bin|duration)$"));
    const QRegularExpressionMatch shownAs = toForm.match(english);
    if (shownAs.hasMatch()) {
        Result result = evaluate(shownAs.captured(1));
        if (!result.ok)
            return result;
        const QString form = shownAs.captured(2);
        const auto refuse = [this](const QString &why) {
            d->lastOk = false;
            Result refused;
            refused.error = why;
            return refused;
        };
        const QString minus(QChar(0x2212));
        // Every digit of a whole number, in base 10 or 16 or 2.
        const auto digits = [](mpz_srcptr z, int base) {
            std::vector<char> buffer(mpz_sizeinbase(z, base) + 2);
            mpz_get_str(buffer.data(), base, z);
            QString text = QString::fromLatin1(buffer.data()).toUpper();
            if (text.startsWith(QLatin1Char('-')))
                text.remove(0, 1);
            return text;
        };
        const bool number = !result.hasUnit && d->last.isNumber() && d->last.number().isReal();
        // Exactly the fraction the value is; a root, pi or anything else
        // libqalculate holds only to some digits has none.
        const bool exact = number && d->last.number().isRational() && !d->last.number().isApproximate();
        if (form == QLatin1String("fraction")) {
            if (result.hasUnit || !number)
                return refuse(QStringLiteral("Only a number without a unit can be shown as a fraction"));
            if (!exact)
                return refuse(QStringLiteral("No exact fraction: the value is not exact"));
            const mpq_t &q = d->last.number().internalRational();
            const QString numerator = digits(mpq_numref(q), 10), denominator = digits(mpq_denref(q), 10);
            if (numerator.size() > 16 || denominator.size() > 16)
                return refuse(QStringLiteral("No short fraction: more than 16 digits"));
            // A whole number stays as it is shown anyway ("6/3" is 2).
            if (denominator != QLatin1String("1"))
                result.text = (mpq_sgn(q) < 0 ? minus : QString()) + numerator + QLatin1Char('/') + denominator;
            result.readAs += QStringLiteral(" → fraction");
        } else if (form == QLatin1String("hex") || form == QLatin1String("bin")) {
            const bool hex = form == QLatin1String("hex");
            const QString name = hex ? QStringLiteral("hex") : QStringLiteral("binary");
            if (!exact || !d->last.number().isInteger())
                return refuse(QStringLiteral("Only a whole number can be shown in %1").arg(name));
            const mpq_t &q = d->last.number().internalRational();
            if (mpz_sizeinbase(mpq_numref(q), 2) > 64)
                return refuse(QStringLiteral("Too large to show in %1: more than 64 bits").arg(name));
            result.text = (mpq_sgn(q) < 0 ? minus : QString()) + (hex ? QStringLiteral("0x") : QStringLiteral("0b"))
                          + digits(mpq_numref(q), hex ? 16 : 2);
            result.readAs += hex ? QStringLiteral(" → hexadecimal") : QStringLiteral(" → binary");
        } else {
            // In seconds, then days, hours, minutes and seconds, leaving out
            // what is zero. Weeks, months and years are not used: a month
            // and a year have no one length.
            static Unit *const second = CALCULATOR->getUnit("s");
            const QString noTime = QStringLiteral("Only an amount of time can be shown as a duration");
            if (!result.time || !second)
                return refuse(noTime);
            MathStructure inSeconds;
            const bool done = d->controlled([&] { inSeconds = CALCULATOR->convert(d->last, second, d->eo); });
            QString ignored;
            d->takeMessages(ignored);
            if (!done || d->timedOut)
                return refuse(QStringLiteral("Too complex"));
            Number seconds;
            if (inSeconds.isUnit() && inSeconds.unit() == second)
                seconds.set(1, 1, 0);
            else if (inSeconds.isZero())
                seconds.clear();
            else if (isAmountOf(inSeconds, second) && inSeconds.isMultiplication() && inSeconds[0].isNumber()
                     && inSeconds[0].number().isReal())
                seconds = inSeconds[0].number();
            else
                return refuse(noTime);
            const bool negative = seconds.isNegative();
            if (negative)
                seconds.negate();
            // Round to the shown precision before splitting: libqalculate
            // may hand over an interval or a value a hair off ("√2² × 60 s"),
            // and splitting that first gives "1.5 min 30 s" or "59 min 60 s".
            // Rounded first, 60 s carry over into a minute by themselves.
            // When the precision does not reach down to a second, only
            // days are shown, as a decimal number.
            bool onlyDays = false;
            if (!seconds.isZero()) {
                seconds.intervalToMidValue();
                Number order = seconds;
                order.log(10);
                // The logarithm of an approximate value is an interval
                // again, one that may straddle a whole number (0.1 s).
                order.intervalToMidValue();
                order.floor();
                if (!order.isInteger())
                    return refuse(QStringLiteral("Too complex"));
                const long exponent = order.lintValue() - ShownPrecision + 1;
                const Number scale(1, 1, exponent);
                seconds /= scale;
                seconds.round();
                seconds *= scale;
                onlyDays = exponent > 0;
            }
            QStringList parts;
            if (onlyDays) {
                seconds /= 86400;
                parts << groupDigits(d->print(MathStructure(seconds), ShownPrecision, true)) + QStringLiteral(" d");
                seconds.clear();
            }
            static const struct {
                long length;
                const char *unit;
            } steps[] = {{86400, "d"}, {3600, "h"}, {60, "min"}};
            for (const auto &step : steps) {
                if (onlyDays)
                    break;
                Number count = seconds;
                count /= step.length;
                count.floor();
                if (count.isZero())
                    continue;
                parts << groupDigits(d->print(MathStructure(count), ShownPrecision, true)) + QLatin1Char(' ')
                             + QLatin1String(step.unit);
                count *= step.length;
                seconds -= count;
            }
            if (!seconds.isZero() || parts.isEmpty())
                parts << d->print(MathStructure(seconds), ShownPrecision, true) + QStringLiteral(" s");
            if (d->timedOut)
                return refuse(QStringLiteral("Too complex"));
            const QString text = parts.join(QLatin1Char(' '));
            result.text = negative ? minus + QLatin1Char('(') + text + QLatin1Char(')') : text;
            result.readAs += QStringLiteral(" → duration");
        }
        // No plain number to copy or keep in the memory, as with "in %".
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
    // As libqalculate calculated it, before calc chose units for it: the
    // noise check below calculates it again the same way.
    MathStructure raw = value;
    const EvaluationOptions firstEo = eo;

    std::set<Unit *> inputUnits;
    collectUnits(parsed, inputUnits);
    std::set<Unit *> targetUnits;
    collectUnits(target, targetUnits);

    static const QRegularExpression toWord(QStringLiteral("\\bto\\b"));
    std::string from = expression;
    std::set<Unit *> fromUnits;
    if (targetUnits.empty() && english.contains(toWord)) {
        // "to" with something that is not a unit.
        result.error = QStringLiteral("not understood");
        return result;
    }
    if (!targetUnits.empty()) {
        // libqalculate gives a value without a unit the base unit of the
        // target's kind: "1000 to g" would be 1000 kg, "1 to °F" 1 K. Only
        // what was typed before the conversion counts.
        std::string to;
        if (CALCULATOR->separateToExpression(from, to, eo)) {
            MathStructure typedFrom;
            CALCULATOR->parse(&typedFrom, from, eo.parse_options);
            d->takeMessages(message);
            collectUnits(typedFrom, fromUnits);
            if (fromUnits.empty()) {
                result.error = QStringLiteral("Cannot convert: no unit to convert from");
                return result;
            }
        }
    }

    // Two temperature scales in one sum mean nothing ("100 °F − 20 °C" is
    // neither 32 °F nor 64 °F).
    const std::vector<Unit *> scales = twoScalesInASum(parsed);
    if (!scales.empty()) {
        result.error = QStringLiteral("Cannot add %1 and %2")
                           .arg(fromStd(scales[0]->print(false, true, true)), fromStd(scales[1]->print(false, true, true)));
        return result;
    }

    // The check above follows the shape of the line; whatever shape it
    // misses ("20 °C × 50 cm / 1 m + 5 K", "1 h / (20 °C + 20 °C + 5 K)",
    // review 0.8.1 round 2) is caught by working the line out once more
    // with every temperature of the scale read as kelvins. Beside kelvins
    // the two may differ only by the scale's zero taken none or one time,
    // or taken away once from kelvins alone ("300 K − 20 °C"); anything
    // else counts temperatures from absolute zero and has no value.
    // Returns false when the line ran out of time.
    auto zeroPointCheck = [&](bool &meaningless) {
        meaningless = false;
        static Unit *const kelvinUnit = CALCULATOR->getUnit("K");
        const MathStructure expanded = withNamesExpanded(parsed);
        int scaleCount = 0;
        Unit *scale = nullptr;
        bool kelvins = false;
        scalesAndKelvins(expanded, scaleCount, scale, kelvins);
        if (scale && kelvins && kelvinUnit) {
            // value in kelvins where it is an amount of them
            auto work = [&](MathStructure m, MathStructure &out) {
                const bool done = d->controlled([&] {
                    m.eval(eo);
                    out = CALCULATOR->convert(m, kelvinUnit, eo);
                });
                QString ignored;
                d->takeMessages(ignored);
                return done;
            };
            auto kelvinNumber = [&](const MathStructure &m, double &number) {
                if (!isAmountOf(m, kelvinUnit))
                    return false;
                number = m.isUnit() ? 1 : m[0].number().floatValue();
                return true;
            };
            // The scale's zero and one degree of it, in kelvins.
            MathStructure offset(0, 1, 0), oneDegree(1, 1, 0), zeroPoint, onePoint;
            offset.multiply(MathStructure(scale));
            oneDegree.multiply(MathStructure(scale));
            if (!work(offset, zeroPoint) || !work(oneDegree, onePoint))
                return false;
            double z = 0, step = 0;
            const bool known = kelvinNumber(zeroPoint, z) && kelvinNumber(onePoint, step);
            step -= z;
            MathStructure asKelvins(expanded), alone(expanded), degree(step), zero(0, 1, 0);
            degree.multiply(MathStructure(kelvinUnit));
            replaceScales(asKelvins, degree);
            zero.multiply(MathStructure(kelvinUnit));
            replaceScales(alone, zero);
            MathStructure typed, read, kelvinsAlone;
            if (known && (!work(expanded, typed) || !work(asKelvins, read) || !work(alone, kelvinsAlone)))
                return false;
            double a = 0, b = 0, k = 0;
            if (known && std::abs(z) > 1e-12 && step > 0) {
                if (kelvinNumber(typed, a) && kelvinNumber(read, b)) {
                    const double times = (a - b) / z;
                    if (qEnvironmentVariableIsSet("CALC_DEBUG_QALC"))
                        fprintf(stderr, "qalc: zero point check: %g K as typed, %g K with the scale read as kelvins, zero %g K\n",
                                a, b, z);
                    const bool once = std::abs(times - 1) < 1e-9;
                    const bool none = std::abs(times) < 1e-9;
                    const bool takenFromKelvins = std::abs(times + 1) < 1e-9 && scaleCount == 1
                                                  && kelvinNumber(kelvinsAlone, k) && k > 0;
                    meaningless = !once && !none && !takenFromKelvins;
                } else {
                    // Not an amount of kelvins (h/K, K²): the zero may not
                    // matter at all.
                    // Both zero: no zero point in it (CodeRabbit:
                    // "(30 °C − 20 °C − 10 K) × 1 K").
                    auto isZero = [](const MathStructure &m) {
                        return m.isZero() || (m.isMultiplication() && m.size() > 0 && m[0].isZero());
                    };
                    if (isZero(typed) && isZero(read))
                        return true;
                    MathStructure ratio(typed);
                    ratio.divide(read);
                    if (!d->controlled([&] { ratio.eval(eo); }))
                        return false;
                    QString ignored;
                    d->takeMessages(ignored);
                    meaningless = !(ratio.isNumber() && std::abs(ratio.number().floatValue() - 1) < 1e-9);
                    if (qEnvironmentVariableIsSet("CALC_DEBUG_QALC"))
                        fprintf(stderr, "qalc: zero point check: %s as typed, %s with the scale read as kelvins\n",
                                qPrintable(d->print(typed, ShownPrecision, true)), qPrintable(d->print(read, ShownPrecision, true)));
                }
            }
        }
        return true;
    };
    const QString countedFromZero = QStringLiteral("Temperatures here would be counted from absolute zero: "
                                                   "only kelvins can be added to one temperature");
    // Such a line may multiply or divide a difference held by a name ("D =
    // 30 °C − 20 °C", then "D × 100 W/K"): it is calculated with the name
    // holding the difference in kelvins (10 K), as the difference typed in
    // its place is. False when no name in the line holds one.
    auto withDifferencesInKelvins = [&](Result &out) {
        static Unit *const kelvinUnit = CALCULATOR->getUnit("K");
        std::vector<HeldDifference> held;
        std::set<const Variable *> seen;
        if (!kelvinUnit || !d->heldDifferences(parsed, kelvinUnit, held, seen) || held.empty())
            return false;
        for (HeldDifference &difference : held)
            difference.swap();
        const bool nestedBefore = d->nested;
        d->nested = true; // in the time of this line
        out = evaluate(english);
        d->nested = nestedBefore;
        for (HeldDifference &difference : held)
            difference.swap();
        return true;
    };

    // More than one temperature, or a part or multiple of one, with kelvins
    // has no value: libqalculate counts each from absolute zero ("20 °C +
    // 20 °C + 5 K" was 591.3 K, "20 °C / 2 + 5 K" 151.575 K). Refused as
    // with a conversion (the user's choice in 0.8.1).
    if (targetUnits.empty()) {
        const Temperatures temperatures = temperaturesIn(parsed);
        // A name that holds a difference as a temperature would count from
        // absolute zero too ("D + 2 K" was 285.15 K, typed it is 12 K).
        // A difference with kelvins stays ("300 K − 20 °C" is 6.85 K).
        if (temperatures.kelvins && (temperatures.meaninglessBesideKelvins() || temperatures.heldDifference)) {
            result.error = temperatures.heldDifference ? QStringLiteral("A temperature difference cannot be added to kelvins")
                           : temperatures.several()    ? QStringLiteral("Temperatures cannot be added together, only kelvins to one")
                                                       : QStringLiteral("A scaled temperature cannot be added to kelvins");
            return d->timedOut ? tooComplex : result;
        }
        bool meaningless = false;
        if (!zeroPointCheck(meaningless))
            return tooComplex;
        if (meaningless) {
            if (withDifferencesInKelvins(result))
                return result;
            result.error = countedFromZero;
            return result;
        }
    }

    std::set<Unit *> resultUnits;
    // The units a result is shown with are those it carries; libqalculate
    // picks prefixes only for a value no typed unit was chosen for.
    bool autoPrefixes = true;
    // What a name of this line holds: the value shown, unless said below.
    MathStructure stored;
    bool storedApart = false;
    // The result is an exchange rate typed ("1.10 $/€").
    bool exchangeRate = false;
    // Nothing but exchange rates typed and numbers: none of the table's.
    bool ratesAlone = false;
    // What the line counts as typed for a later line that uses its name.
    MathStructure countsAs = targetUnits.empty() ? parsed : target;
    if (!targetUnits.empty()) {
        collectUnits(value, resultUnits);
        // The unit alone ("m"), without libqalculate's 1 before it.
        MathStructure unitOnly = target;
        if (unitOnly.isMultiplication() && unitOnly.size() > 1 && unitOnly[0].isOne())
            unitOnly.delChild(1, true);
        const QString cannot = QStringLiteral("Cannot convert to %1")
                                   .arg(Private::displayNames(d->print(unitOnly, ShownPrecision, true, false, false)));
        // The result is an amount of the target and nothing else (see
        // landsIn). A target of the inverse kind is asked for: 5 min/km in
        // km/h is 12 km/h, 5 L/100 km in km/L 20 km/L.
        int power = 0;
        const bool lands = landsIn(value, unitOnly, power);
        if (!lands || power != 1) {
            if (qEnvironmentVariableIsSet("CALC_DEBUG_QALC"))
                qInfo("qalc: %s: not in the target: %s", qPrintable(english), qPrintable(d->print(value, ShownPrecision, true)));
            // One unit of what the line comes to may still be the target's
            // (see partialConversion): the amount as it would be shown
            // without the conversion. Before a power of the target, too:
            // 6.5 L / 100 km in mi is 0.105 L/mi, not 2.5e−14 mi².
            bool partly = false;
            if (!d->nested && from != expression) {
                d->nested = true;
                const bool shown = evaluate(fromStd(from)).ok;
                d->nested = false;
                const MathStructure before = d->last;
                d->lastOk = false;
                partly = shown && d->partialConversion(before, unitOnly, fromUnits, value, countsAs);
            }
            if (d->timedOut)
                return tooComplex;
            if (!partly && !lands) {
                result.error = cannot;
                return result;
            }
            if (partly) {
                autoPrefixes = false;
                resultUnits.clear();
                collectUnits(value, resultUnits);
            }
        }
        // A difference of temperatures, or more than one temperature, has
        // no place on a scale where libqalculate has it in kelvins: "30 °C
        // − 20 °C + 5 K in °C" is no −258.15 °C, "20 °C + 20 °C + 5 K in °C"
        // no 318.15 °C, and neither has a part or a negative of one ("20 °C
        // / 2 + 5 K in °C" no −121.575 °C). Without kelvins a difference is
        // in the scale it was typed in and stays there: "30 °C − 20 °C" is
        // 10 °C, but no 50 °F and no 283.15 K.
        static Unit *const kelvinUnit = CALCULATOR->getUnit("K");
        const Temperatures temperatures = temperaturesIn(parsed);
        Unit *typedScale = nullptr;
        {
            std::vector<Unit *> typedUnits;
            unitsInOrder(parsed, typedUnits);
            for (Unit *unit : typedUnits)
                if (!typedScale && isTemperatureScale(unit))
                    typedScale = unit;
        }
        for (Unit *unit : targetUnits) {
            const bool toScale = isTemperatureScale(unit);
            // Also in a compound target ("K/s", review 0.8.1 F-003).
            const bool toKelvins = unit == kelvinUnit;
            // With kelvins only exactly one temperature goes onto a scale
            // (re-audit F-015: "20 °C / 2 + 5 K in °C" was −121.575 °C).
            // Nor to kelvins: "20 °C + 20 °C + 5 K in K" was 591.3 K, counted
            // from absolute zero (the user's choice in 0.8.1).
            // "−(20 °C) − 5 K" counts as subtracted but is a scaled one.
            const bool difference = (temperatures.difference() && !temperatures.meaninglessBesideKelvins())
                                    || temperatures.heldDifference;
            // A held difference with kelvins goes onto no scale ("D + 2 K
            // in °C"); a difference with kelvins stays in kelvins ("300 K −
            // 20 °C in K" is 6.85 K).
            const bool refused = (temperatures.heldDifference && (toScale || toKelvins)
                                  && (unit != typedScale || temperatures.kelvins))
                                 || (temperatures.kelvins
                                         ? (toScale && difference)
                                               || ((toScale || toKelvins) && temperatures.meaninglessBesideKelvins())
                                         : temperatures.difference() && (toScale || toKelvins) && unit != typedScale);
            if (refused) {
                result.error = (difference ? QStringLiteral("A temperature difference cannot be converted to %1")
                                : temperatures.several()  ? QStringLiteral("A sum of temperatures cannot be converted to %1")
                                                          : QStringLiteral("A scaled temperature cannot be converted to %1"))
                                   .arg(Private::displayNames(d->print(unitOnly, ShownPrecision, true, false, false)));
                return d->timedOut ? tooComplex : result;
            }
        }
        // Whatever shape the checks above miss ("… in K/s").
        {
            bool meaningless = false;
            if (!zeroPointCheck(meaningless))
                return tooComplex;
            if (meaningless) {
                if (withDifferencesInKelvins(result))
                    return result;
                result.error = countedFromZero;
                return result;
            }
        }
        // One temperature converted to or from a scale is an absolute one:
        // below 0 K it exists nowhere ("−300 °C in K" is no −26.85 K). Any
        // other line is as 0.6.4 had it: kelvins alone may be a difference
        // ("−5 K in K"), and so may a sum ("(20 °C + 5 K) − 30 °C in K").
        static Unit *const kelvin = CALCULATOR->getUnit("K");
        Unit *one = singleTemperature(parsed);
        bool scale = one && isTemperatureScale(one), temperatureTarget = false;
        for (Unit *unit : targetUnits) {
            scale = scale || isTemperatureScale(unit);
            temperatureTarget = temperatureTarget || unit == kelvin || isTemperatureScale(unit);
        }
        if (one && scale && temperatureTarget && kelvin) {
            MathStructure inKelvins;
            if (!d->controlled([&] { inKelvins = CALCULATOR->convert(value, kelvin, eo); }))
                return tooComplex;
            d->takeMessages(message);
            // Below by more than the rounding of 40 digits: −273.15 °C is 0 K.
            if (isAmountOf(inKelvins, kelvin) && inKelvins.isMultiplication()
                && inKelvins[0].number().isLessThan(Number(-1, 1, -20))) {
                result.error = QStringLiteral("Below absolute zero");
                return result;
            }
        }
    } else {
        // The units of the result are chosen in two steps. First what 0.6.4
        // showed: libqalculate's result, then the unit typed first of the
        // result's kind with the largest typed prefix that keeps the number
        // at 1 or more (0.6.2/0.6.3). The rules calc has had since replace
        // it only where they were made for (see the choice below), so they
        // never change a result 0.6.4 had right.
        std::vector<Unit *> typed;
        unitsInOrder(parsed, typed);
        std::map<Unit *, std::set<Prefix *>> prefixes, amounts;
        typedPrefixes(parsed, prefixes);
        amountPrefixes(parsed, amounts);
        static Unit *const gram = CALCULATOR->getUnit("g");
        Unit *watt = CALCULATOR->getUnit("W");
        Unit *hour = CALCULATOR->getUnit("h");
        // Watts typed with hours stand for watt-hours (kWh is kW × h),
        // with the watt's prefix: 2 kW × 3 h is 6 kWh, not 21,600,000 J.
        const bool wattHours = d->wattHour && watt && hour && std::find(typed.begin(), typed.end(), watt) != typed.end()
                               && std::find(typed.begin(), typed.end(), hour) != typed.end();
        if (d->wattHour && watt && prefixes.count(watt))
            prefixes[d->wattHour] = prefixes[watt];

        // A value as an amount of a typed unit of its kind: 7.4 L / 100 km
        // × 250 km is 18.5 L, not 0.0185 m³ (libqalculate cancels L / km
        // into m²). The first one typed wins. newer: watt-hours too, and a
        // typed absence of a prefix is kept (250 g); 0.6.4 had neither.
        // False when it ran out of time.
        bool inverted = false;
        auto retype = [&](MathStructure &v, bool newer, bool &retyped) {
            for (Unit *typedUnit : typed) {
                if (typedUnit->isCurrency())
                    continue;
                for (Unit *unit : {newer && typedUnit == watt && wattHours ? d->wattHour : nullptr, typedUnit}) {
                    if (!unit)
                        continue;
                    MathStructure converted;
                    if (!d->controlled([&] { converted = CALCULATOR->convert(v, unit, eo); }))
                        return false;
                    if (qEnvironmentVariableIsSet("CALC_DEBUG_QALC"))
                        qInfo("qalc: %s: as %s: %s (from %s)", qPrintable(english), unit->referenceName().c_str(),
                              qPrintable(d->print(converted, ShownPrecision, true, false, false)),
                              qPrintable(d->print(v, ShownPrecision, true, false, false)));
                    const bool clean = !d->takeMessages(message);
                    if (clean && isAmountOf(converted, unit)) {
                        if (!d->sameQuantity(v, converted, eo)) {
                            inverted = true;
                            continue;
                        }
                        usePrefix(converted, prefixes[typedUnit], newer);
                        v = converted;
                        retyped = true;
                        return true;
                    }
                }
            }
            return true;
        };
        // libqalculate's own choice of units for the line, the optimal ones
        // (J for W × h in base units).
        auto optimal = [&](const EvaluationOptions &options, MathStructure &out) {
            EvaluationOptions again = options;
            again.auto_post_conversion = POST_CONVERSION_OPTIMAL;
            const bool done = d->calculate(out, expression, again) && !d->takeMessages(message);
            d->takeMessages(message);
            return done;
        };

        // 0.6.4's result. Units of the result that were never typed (the
        // units cancelled into base units), a sum left over in two units of
        // one kind (500 mL + 1 L) or a power nobody typed (m³ out of L / km
        // × km): a typed unit of the result's kind, else the optimal unit.
        MathStructure six = raw;
        std::set<Unit *> sixUnits;
        collectUnits(six, sixUnits);
        bool sixForeign = false;
        for (Unit *unit : sixUnits)
            sixForeign = sixForeign || !inputUnits.count(unit);
        std::set<Unit *> poweredIn, poweredOut;
        poweredUnits(parsed, poweredIn);
        poweredUnits(six, poweredOut);
        bool sixNewPower = false;
        for (Unit *unit : poweredOut)
            sixNewPower = sixNewPower || !poweredIn.count(unit);
        bool sixRetyped = false;
        if ((sixForeign || (six.isAddition() && !sixUnits.empty()) || sixNewPower) && !retype(six, false, sixRetyped))
            return tooComplex;
        // A unit of the inverse kind is no unit of the value (1 / (50 Hz) is
        // 0.02 s, never 50 Hz): libqalculate's choice then.
        if ((sixForeign || inverted) && !sixRetyped) {
            MathStructure again;
            if (optimal(firstEo, again) && !hasDose(again))
                six = again;
        }
        if (d->timedOut)
            return tooComplex;

        // The newer rules, worked out on their own. One unit with two
        // prefixes in the value (0.02 kg/g out of 10 kg / 500 g, 2,000
        // GB/MB): calculated again without the typed prefixes, so kg and g
        // cancel to 20.
        const bool mixed = mixedPrefixes(value);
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
        collectUnits(value, resultUnits);
        bool foreign = false;
        for (Unit *unit : resultUnits)
            foreign = foreign || !inputUnits.count(unit);
        const bool unadded = value.isAddition() && !resultUnits.empty();
        poweredOut.clear();
        poweredUnits(value, poweredOut);
        bool newPower = false;
        for (Unit *unit : poweredOut)
            newPower = newPower || !poweredIn.count(unit);
        bool retyped = false;
        if ((foreign || unadded || newPower || mixed || wattHours) && !retype(value, true, retyped))
            return tooComplex;

        // The units of the line as typed, units of one kind cancelled
        // (€ / h × min is money), watts with hours as watt-hours.
        auto normalised = [&](UnitPowers powers) {
            cancelKinds(powers, typed);
            if (d->wattHour && watt && hour && powers.count(watt) && powers.count(hour)
                && powers[watt] == powers[hour]) {
                powers[d->wattHour] = powers[watt];
                powers.erase(watt);
                powers.erase(hour);
            }
            return powers;
        };
        UnitPowers powers;
        const bool powersKnown = unitPowers(parsed, powers);
        if (powersKnown)
            powers = normalised(powers);
        bool temperature = false;
        for (const auto &unit : powers)
            temperature = temperature || isTemperatureScale(unit.first) || unit.first == CALCULATOR->getUnit("K");
        const bool hasUnits = !resultUnits.empty();
        // The units of the line come to one kind: the result is an amount of
        // the first unit typed of that kind. 40 h/week × 4 weeks is 160 h
        // (libqalculate says 0.95 week), 8 h × 5 d/week is 5.71 h.
        Unit *kindUnit = nullptr;
        UnitPowers sameUnits;
        if (unitPowers(parsed, sameUnits, true) && hasUnits && !temperature && powers.size() == 1 && powers.begin()->second == 1) {
            kindUnit = powers.begin()->first;
            // Money is the currency the line comes to (5 $ × 2 €/$ is €).
            for (auto it = typed.rbegin(); it != typed.rend() && !kindUnit->isCurrency(); ++it)
                if (oneKind(*it, kindUnit))
                    kindUnit = *it;
            if (!retyped && !isAmountOf(value, kindUnit)) {
                MathStructure converted;
                if (!d->controlled([&] { converted = CALCULATOR->convert(value, kindUnit, eo); }))
                    return tooComplex;
                const bool clean = !d->takeMessages(message);
                if (clean && isAmountOf(converted, kindUnit) && d->sameQuantity(value, converted, eo)) {
                    usePrefix(converted, prefixes[kindUnit == d->wattHour ? watt : kindUnit]);
                    value = converted;
                    retyped = true;
                }
            }
        }
        // Two units of one kind in what was typed, apart (h and s in "100
        // km/h / 8 s"): no quotient anybody typed as one.
        bool twoOfAKind = false;
        for (const auto &a : powers)
            for (const auto &b : powers)
                twoOfAKind = twoOfAKind || (a.first != b.first && oneKind(a.first, b.first));
        // The units of the line come to a quotient that was typed as one:
        // 0.32 €/kWh stays 0.32 €/kWh (libqalculate: 0.0000000889 €/J),
        // 6.5 L / 100 km is 0.065 L/km (not 65,000 μm²), 100 km / 8 L is
        // 12.5 km/L. Each unit keeps the one prefix it was typed with.
        UnitPowers calculated;
        const bool sameAsTyped = unitPowers(value, calculated) && normalised(calculated) == powers;
        std::map<Unit *, std::set<Prefix *>> shownPrefixes;
        typedPrefixes(value, shownPrefixes);
        bool samePrefixes = true;
        for (const auto &unit : powers)
            samePrefixes = samePrefixes && shownPrefixes[unit.first] == prefixes[unit.first];
        // With a unit typed in several prefixes (MWh and kWh) the first such
        // quotient gives them all: 300 €/MWh + 5 ct/kWh is 350 €/MWh.
        bool quotient = false, typedPerUnit = false, onePrefix = true, crossed = false;
        std::set<Unit *> cancelledMoney; // currencies typed that the line comes to nothing of
        std::map<Unit *, Prefix *> quotientPrefixes;
        // The value printed as it is, or with libqalculate's prefixes, shows
        // a unit with a prefix nobody typed it with ("5.3 kB/ms").
        auto prefixNotTyped = [&](MathStructure v, bool automatic) {
            PrintOptions po = printOptions(true, false, ShownPrecision);
            po.use_unit_prefixes = automatic;
            d->controlled([&] { v.format(po); });
            std::map<Unit *, std::set<Prefix *>> printed;
            typedPrefixes(v, printed);
            for (const auto &unit : printed)
                for (Prefix *prefix : unit.second)
                    if (!prefixes.count(unit.first) || !prefixes[unit.first].count(prefix))
                        return true;
            return false;
        };
        std::vector<TypedQuotient> quotients;
        if (powersKnown)
            typedQuotients(parsed, quotients);
        if (!retyped && powersKnown && hasUnits && !temperature && !twoOfAKind && !amountUnit(value)) {
            bool over = false, under = false;
            for (const auto &unit : powers) {
                over = over || unit.second > 0;
                under = under || unit.second < 0;
                onePrefix = onePrefix && prefixes[unit.first].size() == 1;
            }
            bool typedAsQuotient = false;
            for (const TypedQuotient &typedQuotient : quotients) {
                if (normalised(typedQuotient.powers) == powers) {
                    typedAsQuotient = true;
                    typedPerUnit = typedPerUnit || typedQuotient.perUnit;
                    if (quotientPrefixes.empty())
                        quotientPrefixes = typedQuotient.prefixes;
                }
            }
            if (onePrefix) {
                quotientPrefixes.clear();
                for (const auto &unit : powers)
                    quotientPrefixes[unit.first] = *prefixes[unit.first].begin();
            } else if (d->wattHour && watt && quotientPrefixes.count(watt)) {
                quotientPrefixes[d->wattHour] = quotientPrefixes[watt];
            }
            // Rates multiplied, one unit of the first in the second again
            // (0.30 €/kWh × 2 kW, 20 €/h × 1.10 $/€), or watts per something
            // × hours (1,000 W/m² × 5 h): what is left is a quotient too.
            // Each unit left was typed with one prefix.
            UnitPowers uncancelled, sameUnits;
            unitPowers(parsed, uncancelled);
            // A sum counts in the units of its first term: the other's have
            // not cancelled (30 ct/L − 12 €/mL).
            const bool noMixedSum = unitPowers(parsed, sameUnits, true);
            crossed = d->wattHour && powers.count(d->wattHour);
            for (Unit *unit : typed) {
                crossed = crossed || !uncancelled.count(unit);
                if (noMixedSum && unit->isCurrency() && !uncancelled.count(unit))
                    cancelledMoney.insert(unit);
            }
            crossed = crossed && onePrefix && !typedAsQuotient && !sameAsTyped;
            quotient = over && under && !quotientPrefixes.empty()
                       && (crossed || (typedAsQuotient && !sameAsTyped)
                           || (typedPerUnit && sameAsTyped && (onePrefix ? !samePrefixes : prefixNotTyped(value, !mixed))));
        }
        if (quotient) {
            // Amount = (value / the units) × the units, in typing order.
            std::vector<Unit *> order = typed;
            if (powers.count(d->wattHour))
                std::replace(order.begin(), order.end(), watt, d->wattHour);
            std::vector<MathStructure> factors;
            for (Unit *unit : order) {
                if (!powers.count(unit))
                    continue;
                MathStructure factor(unit);
                setTypedPrefix(factor, quotientPrefixes[unit]);
                if (powers[unit] != 1)
                    factor.raise(MathStructure(powers[unit], 1, 0));
                factors.push_back(factor);
            }
            MathStructure units = factors.front();
            for (size_t i = 1; i < factors.size(); ++i)
                units.multiply(factors[i], true);
            MathStructure ratio = value;
            ratio.divide(units);
            EvaluationOptions plain = eo;
            plain.keep_prefixes = false;
            if (!d->controlled([&] { ratio.eval(plain); }))
                return tooComplex;
            quotient = ratio.isNumber() && ratio.number().isReal() && !d->takeMessages(message);
            if (quotient) {
                MathStructure amount(ratio);
                for (const MathStructure &factor : factors)
                    amount.multiply(factor, true);
                value = amount;
                retyped = true;
            }
            d->takeMessages(message);
        }
        // Rates of one unit in two prefixes added come to a number (0.0035);
        // they are shown as the first one: 3 g/kg + 500 mg/kg is 3.5 g/kg.
        if (!retyped && value.isNumber() && typedRate(parsed) && addedRates(six)) {
            const std::vector<Factor> rate = firstRate(withNamesExpanded(parsed));
            MathStructure amount, ignored;
            if (!rate.empty() && d->inUnits(value, rate, amount, ignored)) {
                value = amount;
                retyped = true;
            }
        }
        // A root of a unit left as it is ("2 × cbrt(L)" out of the cube
        // root of 8 L) may come out plain in other units (0.2 m).
        const bool rootLeft = unitPowerUnresolved(value);
        if ((foreign || rootLeft) && !retyped) {
            MathStructure again;
            if (optimal(eo, again) && !hasDose(again))
                value = again;
            if (d->timedOut)
                return tooComplex;
        }

        // The choice. 0.6.4's result stays, but for:
        // (1) a result that is no plain amount: units of one kind left side
        //     by side ("500 kg·g", "0.02 kg/g", "10 GB/MB"), a sum left over,
        //     a unit in an exponent. A rate typed as units alone ("15 mg/kg")
        //     is such an amount, as typed.
        QString sixWhy;
        const bool sixPlain = isPlain(six, sixWhy) && !sumLeft(six) && !(kindTwice(six) && !typedRate(parsed));
        Unit *sixUnit = amountUnit(six);
        bool newer = !sixPlain;
        // (2) energy typed in watt-hours or as watts × hours, in watt-hours.
        if (!newer && d->wattHour && isAmountOf(value, d->wattHour))
            newer = true;
        // (3) one kind: 40 h/week × 4 weeks is 160 h where 0.6.4 had 0.95
        //     week; 0.6.4's 3.6 km out of 1 m/s × 1 h stays.
        if (!newer && kindUnit && isAmountOf(value, kindUnit) && sixUnit != kindUnit)
            newer = true;
        // (4) where 0.6.4 showed one unit, it stays: 1 J / 1 s is 1 W,
        //     12 V / 0.5 A 24 Ω, 24 Wh / 12 V 7,200 C.
        // (5) a quotient typed, where 0.6.4 had units nobody typed (€/J
        //     for €/kWh, μm² for L/km), or a price per unit lost the prefix
        //     typed (a name holding 0.32 €/kWh as 0.00032 €/Wh); 1,000 W/s
        //     for 1 kW / 1 s stays.
        //     Where rates were multiplied, also for the price in another
        //     currency than the line comes to (20 €/h × 1.10 $/€ is 22
        //     $/h, 22 $/h / (1.10 $/€) is 20 €/h) and where a unit that cancels is left in another's place
        //     (40 h/week × 20 €/h is 800 €/week, not 4.76 €/h).
        if (!newer && !sixUnit && quotient) {
            std::map<Unit *, std::set<Prefix *>> sixPrefixes;
            typedPrefixes(six, sixPrefixes);
            for (const auto &unit : powers)
                newer = newer || (typedPerUnit && onePrefix && sixPrefixes[unit.first] != prefixes[unit.first]);
            newer = newer || (typedPerUnit && !onePrefix && prefixNotTyped(six, true));
            UnitPowers sixPowers;
            newer = newer || (crossed && unitPowers(six, sixPowers) && normalised(sixPowers) != powers);
            std::set<Unit *> shownUnits, squaredIn, squaredOut;
            collectUnits(six, shownUnits);
            squaredUnits(parsed, squaredIn);
            squaredUnits(six, squaredOut);
            // Euro and cents are one currency: 0.0015 €/W stays.
            auto currencyLeft = [&](Unit *unit) {
                bool rated = false, fixed = false;
                const QString currency = currencyOf(unit, d->rates, rated, fixed);
                return std::any_of(powers.begin(), powers.end(), [&](const auto &left) {
                    return left.first->isCurrency() && currencyOf(left.first, d->rates, rated, fixed) == currency;
                });
            };
            for (Unit *unit : shownUnits)
                newer = newer || !inputUnits.count(unit) || (cancelledMoney.count(unit) && !currencyLeft(unit))
                        || (crossed && unit->isCurrency() && !powers.count(unit));
            for (Unit *unit : squaredOut)
                newer = newer || !squaredIn.count(unit);
        }
        if (!newer && !sixUnit) {
            // (6) a result that libqalculate cancelled into base units, away
            //     from units typed (km/h and s into kg·m²/s³), that is one
            //     named unit: W. 9.81 m/s² × 70 kg stays kg·m/s², as typed.
            sixUnits.clear();
            collectUnits(six, sixUnits);
            bool base = sixUnits.size() >= 2, cancelled = false;
            for (Unit *unit : sixUnits)
                base = base && unit->subtype() == SUBTYPE_BASE_UNIT;
            for (Unit *unit : inputUnits)
                cancelled = cancelled || (!unit->isCurrency() && !sixUnits.count(unit));
            base = base && cancelled;
            MathStructure again;
            // Not the gray or the sievert: m²/s² from two speeds is no
            // radiation dose (10 m/s × 36 km/h stays 100 m²/s²).
            if (base && optimal(firstEo, again) && amountUnit(again)
                && !amountUnit(again)->isCurrency() && !hasDose(again))
                six = again;
            if (d->timedOut)
                return tooComplex;
        }
        if (newer) {
            autoPrefixes = !retyped;
            // After the calculation without typed prefixes, a prefix is
            // chosen only for an amount of one unit. Among several units
            // libqalculate may put it on a squared second (70 kg × 9.81
            // m/s² × 3 km as 2.0601 kg·m²/ms²).
            if (mixed) {
                std::set<Unit *> left;
                collectUnits(value, left);
                autoPrefixes = autoPrefixes && left.size() <= 1;
            }
            // An amount of a unit typed without a prefix has libqalculate's:
            // 6000 m² / 200 cm is 3 km. Not grams, and not energy, which is
            // shown with the watt's prefix as typed.
            if (retyped && value.isMultiplication() && value.size() == 2 && value[0].isNumber() && value[1].isUnit()
                && !prefixOf(value[1]) && value[1].unit() != gram && value[1].unit() != d->wattHour
                && !value[1].unit()->isCurrency()) {
                dropNullPrefixes(value);
                autoPrefixes = true;
            }
        } else {
            value = six;
            // An amount of a unit's reciprocal keeps the prefix it has: 1 /
            // (2 W) is 0.5 W^−1, not 500 kW^−1.
            // Grams without a prefix would print as kilograms then; they
            // get libqalculate's prefix: 100 / (2 g) is 50 g^−1.
            autoPrefixes = !(value.isMultiplication() && value.size() == 2 && value[0].isNumber() && value[1].isPower()
                             && value[1][0].isUnit() && value[1][1].isNumber() && value[1][1].number().isNegative())
                           || (value[1][0].unit() == gram && !prefixOf(value[1][0]));
        }
        if (qEnvironmentVariableIsSet("CALC_DEBUG_QALC"))
            qInfo("qalc: %s: 0.6.4 %s, shown %s", qPrintable(english), qPrintable(d->print(six, ShownPrecision, true)),
                  newer ? "the newer rules" : "0.6.4's");
        // An amount of a unit typed with one prefix only (or none), and
        // typed as an amount's unit, has libqalculate's prefix, as in 0.6.4
        // (500 m + 500 m is 1 km, 1 L / 4 is 250 mL), but for plain grams:
        // never typed with a prefix and with no other unit of mass, they
        // stay grams (800 g + 300 g is 1,100 g). So does a unit that would
        // not read back (see prefixReadsBack).
        if (autoPrefixes && value.isMultiplication() && value.size() == 2 && value[0].isNumber() && value[1].isUnit()
            && !value[1].unit()->isCurrency() && amounts.count(value[1].unit()) && prefixes[value[1].unit()].size() == 1) {
            Prefix *typedPrefix = *prefixes[value[1].unit()].begin();
            bool pureGrams = value[1].unit() == gram && !typedPrefix;
            for (Unit *unit : typed)
                pureGrams = pureGrams && (unit == gram || !oneKind(unit, gram));
            if (pureGrams || !d->prefixReadsBack(value)) {
                if (Prefix *now = prefixOf(value[1]))
                    value[0].number() *= now->value();
                if (typedPrefix)
                    value[0].number() /= typedPrefix->value();
                setTypedPrefix(value[1], typedPrefix);
                autoPrefixes = false;
            }
        }
        // A line that is one temperature changed by kelvins is shown in its
        // scale (20 °C + 5 K = 25 °C); its name holds 0.6.4's kelvins.
        static Unit *const kelvin = CALCULATOR->getUnit("K");
        if (Unit *scale = scaleChangedByKelvins(parsed); scale && isAmountOf(value, kelvin)) {
            if (value.isMultiplication() && value[0].number().isLessThan(Number(-1, 1, -20))) {
                result.error = QStringLiteral("Below absolute zero");
                return result;
            }
            MathStructure converted;
            if (!d->controlled([&] { converted = CALCULATOR->convert(value, scale, eo); }))
                return tooComplex;
            const bool clean = !d->takeMessages(message);
            if (clean && isAmountOf(converted, scale) && d->sameQuantity(value, converted, eo)) {
                stored = value;
                storedApart = true;
                value = converted;
            }
        }
        // An exchange rate typed ("1.10 $/€", also times a number, or a name
        // holding one) is shown as typed: as an amount it is today's rate
        // taken out of it, 0.967. The name still holds that number, so
        // 100 € × Kurs is 110 $. A ratio of two amounts (5 € / 5 $) is no
        // rate, it stays a number.
        // Rates turned round or multiplied (1 / Kurs, 1.10 $/€ × 0.90 £/$)
        // are a rate too, 0.909 €/$ and 0.99 £/€. What is no rate of two
        // currencies then (Kurs × Kurs) means nothing.
        // The two currencies uncancelled, as typed: of one kind, they cancel
        // in powers.
        UnitPowers rate;
        const bool amountTyped = value.isNumber() && unitPowers(parsed, rate);
        ratesAlone = amountTyped && exchangeRatesAlone(parsed);
        if (amountTyped && rate.size() == 2) {
            const auto one = rate.begin(), other = std::next(one);
            bool ratedOne = false, fixed = false;
            const bool currencies = one->first->isCurrency() && other->first->isCurrency() && one->second * other->second == -1
                                    && currencyOf(one->first, d->rates, ratedOne, fixed)
                                           != currencyOf(other->first, d->rates, ratedOne, fixed);
            bool perUnit = ratesAlone;
            for (const TypedQuotient &typedQuotient : quotients)
                perUnit = perUnit || (typedQuotient.perUnit && typedQuotient.powers == rate);
            MathStructure amount, ignored;
            const auto over = one->second > 0 ? one : other, under = one->second > 0 ? other : one;
            std::vector<Factor> units;
            units.push_back({MathStructure(over->first), 1});
            units.push_back({MathStructure(under->first), -1});
            if (currencies && perUnit && d->inUnits(value, units, amount, ignored)) {
                stored = value;
                storedApart = true;
                value = amount;
                autoPrefixes = false;
                exchangeRate = true;
            }
        }
        if (ratesAlone && !exchangeRate && !rate.empty()) {
            QSet<QString> currencies;
            for (const auto &unit : rate) {
                bool isRated = false, isFixed = false;
                currencies << currencyOf(unit.first, d->rates, isRated, isFixed);
            }
            if (currencies.size() > 1) {
                result.error = QStringLiteral("not understood");
                return result;
            }
        }
        resultUnits.clear();
        collectUnits(value, resultUnits);
    }

    // A conversion can carry a value beyond printing too (1e99999 ly in pm).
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
    // 3 m"), also inside a quotient or product ("1 / (5 € + 3)", "20 €/h +
    // 5 km/h"). No result is better than one that is not a number.
    if (const MathStructure *sum = sumLeft(value); sum && sum->size() >= 2) {
        // Named as typed: the first sum typed with two terms that do not
        // add up ("(5 € + 1) × 2" cannot add 5 € and 1; libqalculate has
        // multiplied it out to 10 € + 2).
        const MathStructure *first = nullptr, *second = nullptr;
        if (!d->unaddable(parsed, eo, first, second))
            return tooComplex;
        if (first && second) {
            const QString a = d->showTerm(*first, eo), b = d->showTerm(*second, eo);
            result.error = QStringLiteral("Cannot add %1 and %2").arg(a, b);
            return d->timedOut ? tooComplex : result;
        }
        // Not found as typed: only the kinds, never values rearranged by
        // libqalculate. In the order their units were typed.
        std::vector<Unit *> order;
        unitsInOrder(parsed, order);
        auto rank = [&order](const MathStructure &term) {
            std::vector<Unit *> units;
            unitsInOrder(term, units);
            const auto found = units.empty() ? order.end() : std::find(order.begin(), order.end(), units.front());
            return found == order.end() ? -1 : int(found - order.begin());
        };
        auto kind = [this](const MathStructure &term) {
            std::set<Unit *> units;
            collectUnits(term, units);
            if (units.empty())
                return QStringLiteral("a plain number");
            MathStructure unitPart = term;
            if (unitPart.isMultiplication() && unitPart.size() > 1 && unitPart[0].isNumber())
                unitPart.delChild(1, true);
            return QStringLiteral("an amount in %1")
                .arg(Private::displayNames(d->print(unitPart, ShownPrecision, true, false, false)));
        };
        const int one = rank((*sum)[0]), other = rank((*sum)[1]);
        const bool swap = one >= 0 && other >= 0 && other < one;
        result.error = QStringLiteral("Cannot add %1 and %2").arg(kind((*sum)[swap ? 1 : 0]), kind((*sum)[swap ? 0 : 1]));
        return d->timedOut ? tooComplex : result;
    }

    // Money squared (5 € × 3 $, 5 € ^ 2) or a product of two currencies
    // means nothing; a ratio of two amounts (100 € / 5 $ = 20) does.
    int currenciesInResult = 0;
    for (Unit *unit : resultUnits)
        currenciesInResult += unit->isCurrency() ? 1 : 0;
    if ((currenciesInResult > 1 && !exchangeRate) || currencyPowered(value)) {
        result.error = QStringLiteral("not understood");
        return result;
    }

    // What is 0 calculated with 40 digits comes out as noise around 1e−70
    // (sin 180°, √2 × √2 − 2), times whatever it was multiplied by
    // (sin 180° × 1e60 is noise of 1e−10, cos 90° × 10 N noise in newtons).
    // A result tiny beside the largest number in the line is calculated
    // again with twice the digits: noise shrinks with them by tens of orders
    // of magnitude and is 0; an honest value (2e−80, 1e−30 × 2, sin 1e−60)
    // stays, with the finer digits (sin 180° + 1e−60 is 1e−60).
    auto coefficient = [](MathStructure &m) -> Number * {
        if (m.isNumber())
            return &m.number();
        if (m.isMultiplication() && m.size() >= 2 && m[0].isNumber()) {
            for (size_t i = 1; i < m.size(); ++i)
                if (!m[i].isUnit() && !(m[i].isPower() && m[i][0].isUnit()))
                    return nullptr;
            return &m[0].number();
        }
        return nullptr;
    };
    if (Number *number = coefficient(raw); number && !number->isZero() && number->isReal()) {
        // libqalculate may hold such a value as a narrow interval around 0
        // (√2 × √2 − 2): its middle is the size shown, its far end the
        // most the finer one can be.
        Number size = *number;
        size.intervalToMidValue();
        size.abs();
        double largest = 0;
        largestMagnitude(parsed, largest);
        const double sizeMagnitude = writtenMagnitude(MathStructure(size));
        if (sizeMagnitude < largest - 20) {
            CALCULATOR->setPrecision(2 * EvalPrecision);
            MathStructure finer;
            const bool calculated = d->calculate(finer, expression, firstEo) && !d->takeMessages(message);
            CALCULATOR->setPrecision(EvalPrecision);
            d->takeMessages(message);
            if (d->timedOut)
                return tooComplex;
            if (calculated && zeroPowersToOne(finer) && !d->controlled([&] { finer.eval(firstEo); }))
                return tooComplex;
            Number *finerNumber = calculated ? coefficient(finer) : nullptr;
            if (finerNumber && finerNumber->isReal()) {
                Number finerSize = *finerNumber;
                finerSize.abs();
                finerSize = finerSize.upperEndPoint();
                Number limit = size;
                limit *= Number(1, 1, -20);
                if (finerSize.isZero() || finerSize.isLessThan(limit)) {
                    if (Number *shown = coefficient(value))
                        shown->clear();
                    else
                        value.set(0, 1, 0);
                } else if (value.isNumber() && finer.isNumber()) {
                    value = finer;
                }
            }
        }
    }

    // Where the rates of the currencies involved come from. A rate is only
    // used when two different currencies meet ("100 € in $", "5 € + 2 $");
    // "100 $ + 19 %" uses none and shows no rates date, nor does an exchange
    // rate shown as typed.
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
    if (!ratesAlone && involved.size() > (exchangeRate && !sumLeft(parsed) ? 2 : 1)) {
        QStringList sources;
        for (const QString &code : std::as_const(rated)) {
            result.currencies << code;
            const RateInfo &info = d->rates[code];
            if (!result.ratesDate.isValid() || info.date < result.ratesDate)
                result.ratesDate = info.date;
            if (!sources.contains(info.source))
                sources << info.source;
            result.ratesOffline = result.ratesOffline || info.offline;
        }
        std::sort(result.currencies.begin(), result.currencies.end());
        std::sort(sources.begin(), sources.end());
        result.ratesSource = sources.join(QStringLiteral(", "));
        result.fixedRate = anyFixed && result.currencies.isEmpty();
    }
    for (Unit *unit : resultUnits) {
        bool isRated = false, isFixed = false;
        if (unit->isCurrency()) {
            const QString currency = currencyOf(unit, d->rates, isRated, isFixed);
            result.dollars = result.dollars || currency == QLatin1String("USD") || dollarCodes().contains(currency);
        }
    }

    // Cents that come to a euro or more are shown in euro: 5 ct × 30 is
    // 1.50 €. An amount just typed stays as typed, and the name of the line
    // holds the cents, so it calculates like the line typed in its place.
    static Unit *const cent = CALCULATOR->getUnit("eurocent"), *const euro = CALCULATOR->getUnit("EUR");
    if (targetUnits.empty() && cent && euro && value.isMultiplication() && isAmountOf(value, cent) && !plainAmount(parsed)) {
        Number size = value[0].number();
        size.abs();
        if (size.isGreaterThanOrEqualTo(100)) {
            if (!storedApart)
                stored = value;
            storedApart = true;
            value[0].number() /= 100;
            value[1].setUnit(euro);
        }
    }

    result.ok = true;
    result.hasUnit = !resultUnits.empty();
    if (Unit *unit = value.isUnit() ? value.unit() : typedAmountUnit(value)) {
        result.money = unit->isCurrency();
        static Unit *const hour = CALCULATOR->getUnit("h");
        result.time = hour && oneKind(unit, hour);
    }
    result.text = d->show(value, autoPrefixes);
    if (!result.hasUnit && value.isNumber())
        result.number = d->print(value, NumberPrecision, false);
    // "read as" keeps every digit typed, however many: printed with as many
    // significant digits as the longest number typed has.
    int typedDigits = ShownPrecision;
    static const QRegularExpression typedNumber(QStringLiteral("\\d[\\d.]*"));
    for (QRegularExpressionMatchIterator it = typedNumber.globalMatch(english); it.hasNext();) {
        const QString number = it.next().captured(0);
        typedDigits = std::max(typedDigits, int(number.size() - number.count(QLatin1Char('.'))));
    }
    QString readAs = d->print(parsed, typedDigits, true, true, false, true, true);
    if (!targetUnits.empty())
        readAs += QStringLiteral(" → ") + d->print(target, typedDigits, true, true, false, true, true);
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
    if (!storedApart)
        stored = value;
    dropNullPrefixes(stored);
    d->last = stored;
    d->lastTyped = countsAs;
    // A name that holds an amount of a scale holds a temperature ("D = 30
    // °C − 20 °C" is 10 °C in "D + 2 K"). Worked out as a difference it
    // goes onto no other scale: "D in °F" is refused as "30 °C − 20 °C in
    // °F" is (the user's choice in 0.8.1; until 0.8.0 it was 50 °F).
    d->lastTemperatures = temperaturesIn(parsed);
    // "1 °C" is stored as the unit alone (review 0.8.1 F-001).
    if (Unit *unit = stored.isUnit() ? stored.unit() : typedAmountUnit(stored); unit && isTemperatureScale(unit)) {
        const bool difference = d->lastTemperatures.difference() || d->lastTemperatures.heldDifference;
        const bool pure = d->lastTemperatures.pureDifference;
        d->lastTemperatures = Temperatures();
        d->lastTemperatures.pureDifference = pure;
        d->lastTemperatures.scales = 1;
        d->lastTemperatures.heldDifference = difference;
    }
    d->lastOk = true;
    return result;
}
