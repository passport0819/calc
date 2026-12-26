#include "finance.h"

#include <QRegularExpression>
#include <vector>

#include "numbertext.h"

namespace {

// What a field holds, which decides its limits.
enum Kind {
    Amount, // 0 … 1e15
    Rate,   // 0 … 100 %
    Years,  // more than 0, at most 100, whole months (or whole periods)
    After,  // 0 … the useful life, whole months
};

struct Spec {
    const char *key;
    const char *label;       // the caption over the field
    const char *placeholder; // shown in the empty field
    const char *noun;        // as named in a reason: "Enter the <noun>"
    bool plural;             // "The years are …" rather than "… is …"
    Kind kind;
    bool optional;           // empty means 0 (or, for After, no book value)
};

// The fields of each calculation, in the order the page shows them and the
// order in which a problem is reported.
const std::vector<Spec> &specs(int calculation) {
    static const std::vector<Spec> all[Finance::CalculationCount] = {
        {
            {"compound.principal", QT_TR_NOOP("Starting amount"), "", QT_TR_NOOP("starting amount"), false, Amount, false},
            {"compound.rate", QT_TR_NOOP("Annual rate (%)"), "", QT_TR_NOOP("annual rate"), false, Rate, false},
            {"compound.years", QT_TR_NOOP("Years"), "", QT_TR_NOOP("years"), true, Years, false},
        },
        {
            {"loan.amount", QT_TR_NOOP("Loan amount"), "", QT_TR_NOOP("loan amount"), false, Amount, false},
            {"loan.rate", QT_TR_NOOP("Annual rate (%)"), "", QT_TR_NOOP("annual rate"), false, Rate, false},
            {"loan.years", QT_TR_NOOP("Term (years)"), "", QT_TR_NOOP("term"), false, Years, false},
        },
        {
            {"savings.deposit", QT_TR_NOOP("Monthly deposit"), "", QT_TR_NOOP("monthly deposit"), false, Amount, false},
            {"savings.rate", QT_TR_NOOP("Annual rate (%)"), "", QT_TR_NOOP("annual rate"), false, Rate, false},
            {"savings.years", QT_TR_NOOP("Years"), "", QT_TR_NOOP("years"), true, Years, false},
            {"savings.start", QT_TR_NOOP("Starting amount"), QT_TR_NOOP("0"), QT_TR_NOOP("starting amount"), false,
             Amount, true},
        },
        {
            {"depreciation.cost", QT_TR_NOOP("Purchase cost"), "", QT_TR_NOOP("purchase cost"), false, Amount, false},
            {"depreciation.residual", QT_TR_NOOP("Residual value"), QT_TR_NOOP("0"), QT_TR_NOOP("residual value"),
             false, Amount, true},
            {"depreciation.life", QT_TR_NOOP("Useful life (years)"), "", QT_TR_NOOP("useful life"), false, Years, false},
            {"depreciation.after", QT_TR_NOOP("Book value after"), QT_TR_NOOP("years, optional"),
             QT_TR_NOOP("years for the book value"), true, After, true},
        },
    };
    return all[qBound(0, calculation, int(Finance::CalculationCount) - 1)];
}

QString tr(const char *text) { return Finance::tr(text); }

// The number as calc shows it elsewhere: 16 significant digits, no noise.
QString shown(const Real &value) { return value.denoised().format(16); }

// Digit grouping for the whole-number part, as the converter and the
// display do: "1234567.89" → "1,234,567.89".
QString grouped(const QString &plain) {
    QString sign;
    QString body = plain;
    if (body.startsWith(QLatin1Char('-'))) {
        sign = QStringLiteral("-");
        body.remove(0, 1);
    }
    const int dot = body.indexOf(QLatin1Char('.'));
    QString integer = dot < 0 ? body : body.left(dot);
    const QString rest = dot < 0 ? QString() : body.mid(dot);
    for (int i = integer.size() - 3; i > 0; i -= 3)
        integer.insert(i, QLatin1Char(','));
    return sign + integer + rest;
}

// Whether value × perYear is a whole number (of months, quarters, …).
bool wholePeriods(const Real &years, int perYear, Real *periods) {
    *periods = (years * Real(perYear)).denoised();
    return periods->isInteger();
}

QString periodWord(int perYear) {
    switch (perYear) {
    case 2: return tr("half years");
    case 4: return tr("quarters");
    default: return tr("months");
    }
}

} // namespace

Finance::Finance(QObject *parent) : QObject(parent) { update(); }

int Finance::periodsPerYear(int compoundingIndex) {
    static const int periods[] = {1, 2, 4, 12};
    return periods[qBound(0, compoundingIndex, 3)];
}

// ---- Formulas ----

Real Finance::compoundAmount(const Real &principal, const Real &ratePercent, int perYear, int periods) {
    const Real perPeriod = ratePercent / Real(100) / Real(perYear);
    return principal * (Real(1) + perPeriod).pow(Real(periods));
}

// (1 + i)^periods − 1 as exp(periods · ln(1 + i)) − 1 through log1p and
// expm1, which keep every digit of a rate however small: worked out as
// (1 + i)^periods first, a rate below 10^-77 would vanish in the 1 (and the
// loan divide by zero), and a small one would lose most of its digits.
static Real growthLessOne(const Real &i, int periods) {
    Real r;
    mpfr_log1p(r.raw(), i.raw(), MPFR_RNDN);
    mpfr_mul_si(r.raw(), r.raw(), periods, MPFR_RNDN);
    mpfr_expm1(r.raw(), r.raw(), MPFR_RNDN);
    return r;
}

Real Finance::loanPayment(const Real &amount, const Real &ratePercent, int months) {
    if (ratePercent.isZero())
        return amount / Real(months);
    const Real i = ratePercent / Real(1200);
    // 1 − (1 + i)^−N
    return amount * i / -growthLessOne(i, -months);
}

Real Finance::savingsAmount(const Real &deposit, const Real &ratePercent, int months, const Real &start) {
    if (ratePercent.isZero())
        return start + deposit * Real(months);
    const Real i = ratePercent / Real(1200);
    const Real grown = growthLessOne(i, months);
    return start * (Real(1) + grown) + deposit * grown / i;
}

Real Finance::depreciationPerYear(const Real &cost, const Real &residual, const Real &life) {
    return (cost - residual) / life;
}

Real Finance::bookValue(const Real &cost, const Real &residual, const Real &life, const Real &after) {
    return cost - after * depreciationPerYear(cost, residual, life);
}

// ---- Text ----

QString Finance::plainMoney(const Real &value) {
    if (!value.isFinite())
        return QString();
    // Whole cents. denoised() first, so a typed 1.005 (stored a hair below)
    // is the 100.5 cents it stands for and rounds up like on paper.
    const Real cents = (value * Real(100)).denoised().round();
    mpz_t whole;
    mpz_init(whole);
    mpfr_get_z(whole, cents.raw(), MPFR_RNDN);
    const bool negative = mpz_sgn(whole) < 0;
    mpz_abs(whole, whole);
    std::vector<char> buffer(mpz_sizeinbase(whole, 10) + 2);
    mpz_get_str(buffer.data(), 10, whole);
    mpz_clear(whole);
    QString digits = QString::fromLatin1(buffer.data());
    while (digits.size() < 3)
        digits.prepend(QLatin1Char('0'));
    const QString text = digits.left(digits.size() - 2) + QStringLiteral(".") + digits.right(2);
    return negative ? QStringLiteral("-") + text : text;
}

QString Finance::money(const Real &value) {
    const QString plain = plainMoney(value);
    return plain.isEmpty() ? QStringLiteral("—") : grouped(plain);
}

Finance::Reading Finance::read(const QString &text, bool percent, bool thousands) {
    Reading reading;
    QString t = text.trimmed();
    if (t.isEmpty())
        return reading;
    if (percent && t.endsWith(QLatin1Char('%')))
        t = t.chopped(1).trimmed();
    // One separator before exactly three digits: thousands or a decimal?
    // Only where a thousand could stand at all; elsewhere it is the decimal
    // NumberText::plain reads a lone separator as.
    // The currency signs and every kind of space around the number (web
    // pages write "200.000 €" with a no-break one) as plain() drops them.
    static const QRegularExpression unclear(
        QStringLiteral("^[€$£¥\\s]*[-+\\x{2212}]?[€$£¥\\s]*[1-9][0-9]{0,2}[.,][0-9]{3}[€$£¥\\s]*$"),
        QRegularExpression::UseUnicodePropertiesOption);
    if (thousands && unclear.match(t).hasMatch()) {
        reading.state = Unclear;
        return reading;
    }
    const QString plain = NumberText::plain(t);
    bool ok = false;
    const Real value = plain.isEmpty() ? Real() : Real::parse(plain, &ok);
    if (!ok || !value.isFinite()) {
        reading.state = Unreadable;
        return reading;
    }
    reading.state = Number;
    reading.value = value;
    return reading;
}

namespace {

// "“200.000” is unclear: type 200000 or 200".
QString unclearReason(const QString &text) {
    static const QRegularExpression parts(QStringLiteral("^[^-\\x{2212}0-9]*([-\\x{2212}]?)[^0-9]*([0-9]+)[.,]([0-9]{3})"));
    const QRegularExpressionMatch m = parts.match(text);
    const QString sign = m.captured(1).isEmpty() ? QString() : QStringLiteral("-");
    const QString whole = sign + m.captured(2) + m.captured(3);
    QString fraction = m.captured(3);
    while (fraction.endsWith(QLatin1Char('0')))
        fraction.chop(1);
    QString decimal = sign + m.captured(2) + (fraction.isEmpty() ? QString() : QStringLiteral(".") + fraction);
    // Three decimals again would be as unclear as what was typed: a fourth
    // digit says it is the decimal ("1.2340").
    if (fraction.size() == 3)
        decimal += QLatin1Char('0');
    return Finance::tr("“%1” is unclear: type %2 or %3").arg(text.trimmed(), whole, decimal);
}

} // namespace

Finance::Outcome Finance::evaluate(int calculation, const QVariantMap &inputs) {
    calculation = qBound(0, calculation, int(CalculationCount) - 1);
    Outcome out;
    out.mainValue = QStringLiteral("—");
    // Named also without a result, so the page says what the dash stands for.
    static const char *const mainLabels[] = {QT_TR_NOOP("Final amount"), QT_TR_NOOP("Monthly payment"),
                                             QT_TR_NOOP("Final amount"), QT_TR_NOOP("Depreciation per year")};
    out.mainLabel = tr(mainLabels[calculation]);
    const auto fail = [&out](const QString &reason) {
        out.reason = reason;
        return out;
    };
    const int perYear = calculation == Compound
        ? qBound(1, inputs.value(QStringLiteral("compound.perYear"), 1).toInt(), 12) : 12;
    if (perYear != 1 && perYear != 2 && perYear != 4 && perYear != 12)
        return fail(tr("Choose how often interest is added"));

    const std::vector<Spec> &fields = specs(calculation);
    std::vector<Real> values(fields.size());
    std::vector<bool> given(fields.size(), true);
    for (size_t n = 0; n < fields.size(); ++n) {
        const Spec &spec = fields[n];
        const QString noun = tr(spec.noun);
        const QString text = inputs.value(QString::fromLatin1(spec.key)).toString();
        // A rate and years are at most 100: no thousand fits there.
        const Reading reading = read(text, spec.kind == Rate, spec.kind == Amount);
        if (reading.state == Empty) {
            if (!spec.optional)
                return fail(tr("Enter the %1").arg(noun));
            given[n] = false;
            values[n] = Real(0);
            continue;
        }
        if (reading.state == Unclear)
            return fail(unclearReason(text));
        if (reading.state == Unreadable)
            return fail((spec.plural ? tr("The %1 are not a number") : tr("The %1 is not a number")).arg(noun));
        const Real v = reading.value;
        // Only a whole term or life is counted in years in the reason itself.
        const QString yearsWord = spec.plural ? QString() : tr(" years");
        switch (spec.kind) {
        case Amount:
            if (v.isNegative())
                return fail(tr("The %1 cannot be negative").arg(noun));
            if (v > maximumAmount())
                return fail(tr("The %1 can be at most %2").arg(noun, grouped(maximumAmount().format(16, false))));
            break;
        case Rate:
            if (v.isNegative())
                return fail(tr("The %1 cannot be negative").arg(noun));
            if (v > maximumRate())
                return fail(tr("The %1 can be at most 100 %").arg(noun));
            break;
        case Years: {
            if (v.sign() <= 0)
                return fail(tr("The %1 must be more than 0%2").arg(noun, yearsWord));
            if (v > maximumYears())
                return fail(tr("The %1 can be at most 100%2").arg(noun, yearsWord));
            Real periods;
            if (!wholePeriods(v, perYear, &periods)) {
                if (calculation != Compound)
                    return fail(tr("The %1 must be a whole number of months (%2 years are %3 months)")
                                    .arg(noun, shown(v), shown(periods)));
                if (perYear == 1)
                    return fail(tr("With yearly compounding the years must be whole"));
                return fail(tr("The %1 must come out in whole %2 (%3 years are %4 %2)")
                                .arg(noun, periodWord(perYear), shown(v), shown(periods)));
            }
            break;
        }
        case After: {
            if (v.isNegative())
                return fail(tr("The %1 cannot be negative").arg(noun));
            // The useful life comes right before and is already checked.
            if (v > values[n - 1])
                return fail(tr("The %1 cannot exceed the useful life").arg(noun));
            Real months;
            if (!wholePeriods(v, 12, &months))
                return fail(tr("The %1 must be a whole number of months (%2 years are %3 months)")
                                .arg(noun, shown(v), shown(months)));
            break;
        }
        }
        if (QLatin1String(spec.key) == QLatin1String("depreciation.residual") && v > values[0])
            return fail(tr("The residual value cannot exceed the purchase cost"));
        values[n] = v;
    }

    const auto months = [](const Real &years) { return int((years * Real(12)).denoised().toLongLong()); };
    out.ok = true;
    switch (calculation) {
    case Compound: {
        const int periods = int((values[2] * Real(perYear)).denoised().toLongLong());
        out.main = compoundAmount(values[0], values[1], perYear, periods);
        out.rows = {{tr("Interest earned"), money(out.main - values[0])}};
        break;
    }
    case Loan: {
        const int n = months(values[2]);
        out.main = loanPayment(values[0], values[1], n);
        const Real total = out.main * Real(n);
        out.rows = {{tr("Total paid"), money(total)}, {tr("Total interest"), money(total - values[0])}};
        break;
    }
    case Savings: {
        const int n = months(values[2]);
        out.main = savingsAmount(values[0], values[1], n, values[3]);
        const Real deposited = values[3] + values[0] * Real(n);
        out.rows = {{tr("Total deposited"), money(deposited)}, {tr("Interest earned"), money(out.main - deposited)}};
        break;
    }
    default: {
        out.main = depreciationPerYear(values[0], values[1], values[2]);
        out.rows = {{tr("Per month"), money(out.main / Real(12))}};
        if (given[3]) {
            const Real after = values[3].denoised();
            const QString label = after == Real(1) ? tr("Book value after %1 year") : tr("Book value after %1 years");
            out.rows.append({label.arg(shown(after)), money(bookValue(values[0], values[1], values[2], values[3]))});
        }
        break;
    }
    }
    // The limits leave no room for it, but never "ok" without a number.
    if (!out.main.isFinite()) {
        out.ok = false;
        out.rows.clear();
        return fail(tr("The result cannot be calculated"));
    }
    out.mainValue = money(out.main);
    const int n = calculation == Compound ? int((values[2] * Real(perYear)).denoised().toLongLong())
                                          : int((values[2] * Real(12)).denoised().toLongLong());
    buildPlan(calculation, values, perYear, n, &out);
    return out;
}

// The year-by-year plan, period by period on the balance (see Outcome).
void Finance::buildPlan(int calculation, const std::vector<Real> &values, int perYear, int periods, Outcome *out) {
    if (calculation == Depreciation || periods <= 0)
        return;
    // Exactly half a cent, not the double next to it (F-005): 0.005 shows as 0.01.
    const Real halfCent = Real(1) / Real(200);
    // Denoised first: period by period, 0.01 − 12 · 0.01/24 comes out a
    // trace under half a cent.
    const auto cents = [&halfCent](const Real &v) {
        const Real clean = v.denoised();
        return clean.abs() < halfCent ? Real(0) : clean;
    };
    QList<QList<Real>> years;
    QStringList labels;
    QList<Real> total;
    const bool loan = calculation == Loan;
    const int perPlanYear = calculation == Compound ? perYear : 12;
    const Real rate = calculation == Compound ? values[1] / Real(100) / Real(perYear) : values[1] / Real(1200);
    Real balance = calculation == Savings ? values[3] : values[0];
    for (int start = 0, year = 1; start < periods; start += perPlanYear, ++year) {
        Real interest(0), repaid(0);
        for (int p = start; p < periods && p < start + perPlanYear; ++p) {
            const Real due = balance * rate;
            interest += due;
            if (loan) {
                repaid += out->main - due;
                balance -= out->main - due;
            } else {
                balance += due + (calculation == Savings ? values[0] : Real(0));
            }
        }
        labels << QString::number(year);
        years << (loan ? QList<Real>{interest, repaid, cents(balance)} : QList<Real>{interest, balance});
    }
    if (loan) {
        out->planHeader = {tr("Year"), tr("Interest"), tr("Repayment"), tr("Balance")};
        total = {out->main * Real(periods) - values[0], values[0]};
    } else {
        out->planHeader = {tr("Year"), tr("Interest"), tr("Balance")};
        const Real paidIn = calculation == Savings ? values[3] + values[0] * Real(periods) : values[0];
        total = {out->main - paidIn, out->main};
    }
    const auto line = [&](const QString &label, const QList<Real> &row, bool shown) {
        QStringList texts{label};
        for (const Real &v : row)
            texts << (shown ? money(v) : plainMoney(v));
        while (texts.size() < out->planHeader.size())
            texts << QString();
        return texts;
    };
    QStringList copy{out->planHeader.join(QLatin1Char('\t'))};
    for (int i = 0; i < years.size(); ++i) {
        out->plan << line(labels.at(i), years.at(i), true);
        copy << line(labels.at(i), years.at(i), false).join(QLatin1Char('\t'));
    }
    out->plan << line(tr("Total"), total, true);
    copy << line(tr("Total"), total, false).join(QLatin1Char('\t'));
    out->planText = copy.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

// ---- The model ----

QStringList Finance::calculations() {
    return {tr("Compound interest"), tr("Loan payment"), tr("Savings plan"), tr("Straight-line depreciation")};
}

QStringList Finance::compoundingNames() {
    return {tr("Yearly"), tr("Half-yearly"), tr("Quarterly"), tr("Monthly")};
}

void Finance::setCalculation(int calculation) {
    if (calculation == m_calculation || calculation < 0 || calculation >= CalculationCount)
        return;
    m_calculation = calculation;
    emit calculationChanged();
    update();
}

void Finance::setCompounding(int index) {
    if (index == m_compounding || index < 0 || index > 3)
        return;
    m_compounding = index;
    emit inputsChanged();
    update();
}

QVariantList Finance::fields() const {
    QVariantList list;
    for (const Spec &spec : specs(m_calculation)) {
        list.append(QVariantMap{{QStringLiteral("key"), QString::fromLatin1(spec.key)},
                                {QStringLiteral("label"), tr(spec.label)},
                                {QStringLiteral("placeholder"), *spec.placeholder ? tr(spec.placeholder) : QString()},
                                {QStringLiteral("optional"), spec.optional}});
    }
    return list;
}

QString Finance::assumption() const {
    switch (m_calculation) {
    case Compound:
        return tr("Interest is added at the end of each period at the annual rate divided by the periods per year; "
                  "nothing is paid in or taken out.");
    case Loan:
        return tr("Monthly payments, interest charged monthly at one twelfth of the annual rate; "
                  "totals use the payment before rounding to cents.");
    case Savings:
        return tr("Deposits at the end of each month, interest credited monthly at one twelfth of the annual rate; "
                  "the starting amount counts as deposited.");
    default:
        return tr("The same amount every year, from the purchase cost down to the residual value; "
                  "a month is one twelfth of a year.");
    }
}

QVariantList Finance::rows() const {
    QVariantList list;
    for (const Row &row : m_outcome.rows)
        list.append(QVariantMap{{QStringLiteral("label"), row.label}, {QStringLiteral("value"), row.value}});
    return list;
}

void Finance::setInput(const QString &key, const QString &text) {
    if (m_inputs.value(key).toString() == text && m_inputs.contains(key))
        return;
    m_inputs.insert(key, text);
    emit inputsChanged();
    update();
}

void Finance::clearShown() {
    bool changed = false;
    for (const Spec &spec : specs(m_calculation))
        changed |= m_inputs.remove(QString::fromLatin1(spec.key)) > 0;
    if (m_calculation == Compound && m_compounding != 0) {
        m_compounding = 0;
        changed = true;
    }
    if (!changed)
        return;
    emit inputsChanged();
    update();
}

QVariantList Finance::plan() const {
    QVariantList list;
    for (const QStringList &row : m_outcome.plan)
        list.append(row);
    return list;
}

void Finance::clear() {
    m_inputs.clear();
    m_compounding = 0;
    emit inputsChanged();
    update();
}

QString Finance::copyText() const { return m_outcome.ok ? plainMoney(m_outcome.main) : QString(); }

bool Finance::handleKey(int key, const QString &text, int modifiers) {
    Q_UNUSED(key);
    Q_UNUSED(text);
    Q_UNUSED(modifiers);
    return false;
}

void Finance::update() {
    QVariantMap inputs = m_inputs;
    inputs.insert(QStringLiteral("compound.perYear"), periodsPerYear(m_compounding));
    m_outcome = evaluate(m_calculation, inputs);
    emit resultChanged();
}
