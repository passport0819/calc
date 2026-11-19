#include "real.h"

#include <QRandomGenerator>
#include <climits>
#include <clocale>
#include <locale.h>
#include <cstring>
#include <utility>

namespace {
constexpr mpfr_rnd_t Rnd = MPFR_RNDN;

// The first `count` significant decimal digits of a finite, nonzero value,
// rounded half away from zero, and the decimal exponent in mpfr_get_str's
// sense (0.d1d2… × 10^exponent). Ratpak's NumberToString rounds the exact
// rational by adding 5 one place below the last shown digit, with the
// number's sign, so an exact tie such as 0.11111111111111115 always goes up
// in magnitude. mpfr_get_str would round the binary value to nearest-even
// instead, and a decimal tie lands on whichever side the binary error falls.
// So twenty more digits are fetched first (well inside the 77 the 256-bit
// value holds, so binary noise cannot reach them), and the decimal string is
// rounded by hand.
QString roundedDigits(mpfr_srcptr value, int count, mpfr_exp_t *exponent, bool *negative) {
    char *text = mpfr_get_str(nullptr, exponent, 10, static_cast<size_t>(count + 20), value, MPFR_RNDN);
    QString digits = QString::fromLatin1(text);
    mpfr_free_str(text);
    *negative = digits.startsWith('-');
    if (*negative)
        digits.remove(0, 1);
    const bool roundUp = digits.at(count).unicode() >= '5';
    digits.truncate(count);
    if (roundUp) {
        int i = count - 1;
        while (i >= 0 && digits.at(i) == '9') {
            digits[i] = '0';
            --i;
        }
        if (i >= 0) {
            digits[i] = QChar(digits.at(i).unicode() + 1);
        } else {
            // 999… carried into a new leading digit.
            digits = QStringLiteral("1") + QString(count - 1, '0');
            ++*exponent;
        }
    }
    return digits;
}

// See Real::isShortDecimal. The candidate decimal is found by rounding to
// CleanDigits, far more than the ShortDigits it may have and far fewer than
// the 77 the value holds; it counts only when the value lies within
// 2^-NoiseBits of it, which is room for the few units in the last place
// that a chain of correctly rounded operations leaves (every computed whole
// number in the tests, tan 45°, 3.3 ÷ 0.3, asin 0.5, is within 2^-254) and
// no more: 1 + 10^-61 is 10^-61 away from 1, far outside, and keeps its
// last digit.
constexpr int CleanDigits = 60;
constexpr int ShortDigits = 40;
constexpr long NoiseBits = 240;

// A whole number that the 256 bits hold exactly and that no rounding
// produced: it stands only for itself (10^61 + 7, 2^200, 50!). A rounded
// whole number, or one beyond 2^256 whose last digits are not held, is not.
bool exactWhole(mpfr_srcptr value, bool rounded) {
    return !rounded && mpfr_number_p(value) && mpfr_integer_p(value) && !mpfr_zero_p(value)
           && mpfr_get_exp(value) <= Real::Precision;
}

// The short decimal a finite value stands for, as an integer mantissa and a
// power of ten ("-123e-7"), without a decimal point, so that MPFR reads it
// the same in every locale. Zero is "0e0". Returns false for a value that is
// not short. An exact value (see exactWhole) must equal the decimal.
bool shortDecimalText(mpfr_srcptr value, bool exact, QByteArray *text) {
    if (!mpfr_number_p(value))
        return false;
    if (mpfr_zero_p(value)) {
        *text = "0e0";
        return true;
    }
    mpfr_exp_t exponent = 0;
    bool negative = false;
    QString digits = roundedDigits(value, CleanDigits, &exponent, &negative);
    while (digits.size() > 1 && digits.endsWith('0'))
        digits.chop(1);
    if (digits.size() > ShortDigits)
        return false;
    // 0.d1d2…dn × 10^exponent = d1d2…dn × 10^(exponent − n).
    const QByteArray candidate =
        ((negative ? "-" : "") + digits + 'e' + QString::number(static_cast<long>(exponent) - digits.size()))
            .toLatin1();
    // The decimal read with 512 bits is off by 2^-512 of itself at most, so
    // the distance measured is the value's own distance from it.
    mpfr_t decimal, distance;
    mpfr_inits2(2 * Real::Precision, decimal, distance, static_cast<mpfr_ptr>(nullptr));
    mpfr_set_str(decimal, candidate.constData(), 10, Rnd);
    mpfr_sub(distance, value, decimal, Rnd);
    bool near = mpfr_zero_p(distance);
    if (!near && !exact) {
        mpfr_abs(decimal, decimal, Rnd);
        mpfr_mul_2si(decimal, decimal, -NoiseBits, Rnd);
        near = mpfr_cmpabs(distance, decimal) <= 0;
    }
    mpfr_clears(decimal, distance, static_cast<mpfr_ptr>(nullptr));
    if (near)
        *text = candidate;
    return near;
}
} // namespace

Real::Real() { mpfr_init2(m_value, Precision); mpfr_set_zero(m_value, 1); }
Real::Real(double value) { mpfr_init2(m_value, Precision); mpfr_set_d(m_value, value, Rnd); }
Real::Real(int value) { mpfr_init2(m_value, Precision); mpfr_set_si(m_value, value, Rnd); }
Real::Real(long long value) { mpfr_init2(m_value, Precision); mpfr_set_sj(m_value, value, Rnd); }
Real::Real(const Real &other) : m_rounded(other.m_rounded) {
    mpfr_init2(m_value, Precision);
    mpfr_set(m_value, other.m_value, Rnd);
}
Real::Real(Real &&other) noexcept : m_rounded(other.m_rounded) {
    // MPFR has no cheap move; swapping with a fresh value keeps both valid.
    mpfr_init2(m_value, Precision);
    mpfr_swap(m_value, other.m_value);
}
Real::~Real() { mpfr_clear(m_value); }

Real &Real::operator=(const Real &other) {
    if (this != &other) {
        mpfr_set(m_value, other.m_value, Rnd);
        m_rounded = other.m_rounded;
    }
    return *this;
}

Real &Real::operator=(Real &&other) noexcept {
    if (this != &other) {
        mpfr_swap(m_value, other.m_value);
        std::swap(m_rounded, other.m_rounded);
    }
    return *this;
}

Real Real::parse(const QString &text, bool *ok) {
    QString cleaned = text.trimmed();
    cleaned.remove(' ');
    cleaned.replace(',', '.');
    // MPFR wants a digit before an exponent mark, "1.e+16" is fine, but it
    // rejects a lone "." and "e5"; a leading "." gets a zero.
    if (cleaned.startsWith('.') || cleaned.startsWith("-.") || cleaned.startsWith("+.")) {
        const int dot = cleaned.indexOf('.');
        cleaned.insert(dot, '0');
    }
    Real result;
    const QByteArray bytes = cleaned.toLatin1();
    char *end = nullptr;
    const bool valid = !bytes.isEmpty() && cleaned.size() == bytes.size()
                       && mpfr_strtofr(result.m_value, bytes.constData(), &end, 10, Rnd) >= INT_MIN
                       && end == bytes.constData() + bytes.size() && bytes.at(0) != 'e' && bytes.at(0) != 'E'
                       && !cleaned.contains("nan", Qt::CaseInsensitive)
                       && !cleaned.contains("inf", Qt::CaseInsensitive)
                       && !cleaned.contains('@');
    if (ok)
        *ok = valid;
    return valid ? result : Real();
}

namespace {

// MPFR writes and reads the radix point of the process locale, which
// QGuiApplication sets from the environment: "0x2,8p+0" under de_DE. The
// saved text must not depend on it, so it is always written and read with
// the C locale's '.', for this thread only.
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

} // namespace

QString Real::toExact() const {
    const CNumericLocale cLocale;
    char *text = nullptr;
    if (mpfr_asprintf(&text, "%Ra", m_value) < 0 || !text)
        return {};
    const QString result = QString::fromLatin1(text);
    mpfr_free_str(text);
    return result;
}

Real Real::fromExact(const QString &text, bool *ok) {
    const CNumericLocale cLocale;
    Real result;
    // A hexadecimal number has no other use for ',', so a comma written by
    // a locale-dependent writer still reads as the radix point.
    QByteArray bytes = text.toLatin1();
    bytes.replace(',', '.');
    char *end = nullptr;
    // Base 0 reads MPFR's hexadecimal "0x1.8p+3" as well as "nan" and "inf".
    const bool valid = !bytes.isEmpty() && text.size() == bytes.size()
                       && mpfr_strtofr(result.m_value, bytes.constData(), &end, 0, Rnd) >= INT_MIN
                       && end == bytes.constData() + bytes.size();
    if (ok)
        *ok = valid;
    return valid ? result : Real();
}

Real Real::pi() { Real r; mpfr_const_pi(r.m_value, Rnd); r.m_rounded = true; return r; }
Real Real::e() {
    Real r;
    mpfr_set_ui(r.m_value, 1, Rnd);
    mpfr_exp(r.m_value, r.m_value, Rnd);
    r.m_rounded = true;
    return r;
}
Real Real::nan() { Real r; mpfr_set_nan(r.m_value); return r; }

Real Real::random() {
    // 64 random bits are plenty for a calculator's rand key.
    Real r;
    mpfr_set_ui_2exp(r.m_value, 0, 0, Rnd);
    const quint64 bits = QRandomGenerator::global()->generate64();
    mpfr_set_uj(r.m_value, bits, Rnd);
    mpfr_div_2ui(r.m_value, r.m_value, 64, Rnd);
    return r;
}

// MPFR returns 0 when the result is exact; anything else means it had to
// round, and the result remembers that (see isRounded).
#define REAL_UNARY(name, fn) \
    Real Real::name() const { \
        Real r; \
        r.m_rounded = fn(r.m_value, m_value, Rnd) != 0 || m_rounded; \
        return r; \
    }
#define REAL_BINARY(op, fn) \
    Real Real::operator op(const Real &o) const { \
        Real r; \
        r.m_rounded = fn(r.m_value, m_value, o.m_value, Rnd) != 0 || m_rounded || o.m_rounded; \
        return r; \
    }

REAL_BINARY(+, mpfr_add)
REAL_BINARY(-, mpfr_sub)
REAL_BINARY(*, mpfr_mul)
REAL_BINARY(/, mpfr_div)

Real Real::operator-() const { Real r; mpfr_neg(r.m_value, m_value, Rnd); r.m_rounded = m_rounded; return r; }

bool Real::operator==(const Real &o) const { return mpfr_equal_p(m_value, o.m_value); }
bool Real::operator<(const Real &o) const { return mpfr_less_p(m_value, o.m_value); }
bool Real::operator<=(const Real &o) const { return mpfr_lessequal_p(m_value, o.m_value); }

bool Real::isZero() const { return mpfr_zero_p(m_value); }
bool Real::isNegative() const { return mpfr_sgn(m_value) < 0 && !mpfr_nan_p(m_value); }
bool Real::isInteger() const { return mpfr_integer_p(m_value); }
bool Real::isFinite() const { return mpfr_number_p(m_value); }
bool Real::isNaN() const { return mpfr_nan_p(m_value); }
int Real::sign() const { return mpfr_nan_p(m_value) ? 0 : mpfr_sgn(m_value) < 0 ? -1 : mpfr_sgn(m_value) > 0 ? 1 : 0; }

double Real::toDouble() const { return mpfr_get_d(m_value, Rnd); }

long long Real::toLongLong() const {
    if (mpfr_nan_p(m_value))
        return 0;
    if (!mpfr_fits_intmax_p(m_value, MPFR_RNDZ))
        return isNegative() ? LLONG_MIN : LLONG_MAX;
    return static_cast<long long>(mpfr_get_sj(m_value, MPFR_RNDZ));
}

REAL_UNARY(abs, mpfr_abs)
REAL_UNARY(sqrt, mpfr_sqrt)
REAL_UNARY(cbrt, mpfr_cbrt)
REAL_UNARY(exp, mpfr_exp)
REAL_UNARY(ln, mpfr_log)
REAL_UNARY(log10, mpfr_log10)
REAL_UNARY(log2, mpfr_log2)
REAL_UNARY(sin, mpfr_sin)
REAL_UNARY(cos, mpfr_cos)
REAL_UNARY(tan, mpfr_tan)
REAL_UNARY(asin, mpfr_asin)
REAL_UNARY(acos, mpfr_acos)
REAL_UNARY(atan, mpfr_atan)
REAL_UNARY(sinh, mpfr_sinh)
REAL_UNARY(cosh, mpfr_cosh)
REAL_UNARY(tanh, mpfr_tanh)
REAL_UNARY(asinh, mpfr_asinh)
REAL_UNARY(acosh, mpfr_acosh)
REAL_UNARY(atanh, mpfr_atanh)
#undef REAL_UNARY
#undef REAL_BINARY

// mpfr_floor and friends take no rounding mode, so they get their own
// bodies. Their return value says whether the result differs from the
// operand, which is the point of them, not a rounding error: the result is
// as exact as the operand.
Real Real::floor() const { Real r; mpfr_floor(r.m_value, m_value); r.m_rounded = m_rounded; return r; }
Real Real::ceil() const { Real r; mpfr_ceil(r.m_value, m_value); r.m_rounded = m_rounded; return r; }
Real Real::trunc() const { Real r; mpfr_trunc(r.m_value, m_value); r.m_rounded = m_rounded; return r; }
Real Real::round() const { Real r; mpfr_round(r.m_value, m_value); r.m_rounded = m_rounded; return r; }
Real Real::frac() const { return *this - trunc(); }

Real Real::fmod(const Real &divisor) const {
    Real r;
    r.m_rounded = mpfr_fmod(r.m_value, m_value, divisor.m_value, Rnd) != 0 || m_rounded || divisor.m_rounded;
    return r;
}

bool Real::isShortDecimal() const {
    QByteArray text;
    return shortDecimalText(m_value, exactWhole(m_value, m_rounded), &text);
}

Real Real::denoised() const {
    QByteArray text;
    if (!shortDecimalText(m_value, exactWhole(m_value, m_rounded), &text))
        return *this;
    Real r;
    mpfr_set_str(r.m_value, text.constData(), 10, Rnd);
    r.m_rounded = m_rounded;
    return r;
}

Real Real::decimalRemainder(const Real &divisor, bool *known) const {
    *known = true;
    if (!isFinite() || !divisor.isFinite() || divisor.isZero())
        return fmod(divisor);
    if (isZero())
        return Real();

    // How far the remainder can be off when the operands carry rounding
    // noise of 2^-NoiseBits: the quotient times the divisor's noise is the
    // dividend's noise, so it is that of the larger of the two.
    Real uncertainty = qMax(abs(), divisor.abs());
    mpfr_mul_2si(uncertainty.m_value, uncertainty.m_value, -NoiseBits, Rnd);
    Real digitsShown;
    mpfr_set_str(digitsShown.m_value, "1e-34", 10, Rnd);
    const Real allowed = divisor.abs() * digitsShown;
    // A rounded value may have lost more than noise on its way: 10^99 + 90
    // is held as 10^99, which is a clean decimal but not the angle that was
    // meant. Once that loss can reach the digits of the remainder, the
    // remainder is unknown (mod 360 of it is 10, of 10^99 it is 280).
    if ((m_rounded || divisor.m_rounded) && uncertainty > allowed) {
        *known = false;
        return Real();
    }

    QByteArray dividendText;
    QByteArray divisorText;
    const bool dividendExact = exactWhole(m_value, m_rounded);
    const bool divisorExact = exactWhole(divisor.m_value, divisor.m_rounded);
    const bool dividendShort = shortDecimalText(m_value, dividendExact, &dividendText);
    const bool divisorShort = shortDecimalText(divisor.m_value, divisorExact, &divisorText);
    if ((dividendShort || dividendExact) && (divisorShort || divisorExact)) {
        // Both stand for decimals, which binary cannot hold exactly (0.1),
        // or are exact whole numbers. Decimals are read again with enough
        // bits that their error times the quotient stays far below the
        // divisor: 512 bits plus the quotient's own bits; whole numbers are
        // copied as they are. fmod is exact on what it is given, so the
        // remainder is then off by at most a few times |divisor| × 2^-512.
        const long gap = qMax(0L, static_cast<long>(mpfr_get_exp(m_value) - mpfr_get_exp(divisor.m_value)));
        // 2^65536 is about 10^19728: no quotient a calculator can show.
        if (gap > 65536) {
            *known = false;
            return Real();
        }
        const mpfr_prec_t bits = 512 + gap;
        mpfr_t x, y, r, limit, distance;
        mpfr_inits2(bits, x, y, r, limit, distance, static_cast<mpfr_ptr>(nullptr));
        if (dividendShort)
            mpfr_set_str(x, dividendText.constData(), 10, Rnd);
        else
            mpfr_set(x, m_value, Rnd);
        if (divisorShort)
            mpfr_set_str(y, divisorText.constData(), 10, Rnd);
        else
            mpfr_set(y, divisor.m_value, Rnd);
        mpfr_fmod(r, x, y, Rnd);
        // The exact remainder is a whole multiple of the last digit of the
        // dividend or the divisor, whichever is coarser, so it is 0 or at
        // least |divisor| × 2^-300 or so (a decimal of at most 40 digits,
        // a whole number below 2^256), and anything within |divisor| ×
        // 2^-496 of 0 or of the divisor is the error of the binary reading:
        // the remainder is 0 (1 mod 0.1, 5.5 mod 1.1). A dividend smaller
        // than the divisor is its own remainder and is never snapped.
        mpfr_abs(limit, y, Rnd);
        mpfr_mul_2si(limit, limit, -496, Rnd);
        // distance = |divisor| − |remainder|.
        mpfr_abs(distance, r, Rnd);
        mpfr_neg(distance, distance, Rnd);
        if (mpfr_sgn(y) < 0)
            mpfr_sub(distance, distance, y, Rnd);
        else
            mpfr_add(distance, distance, y, Rnd);
        Real result;
        if ((mpfr_cmpabs(x, y) >= 0 && mpfr_cmpabs(r, limit) <= 0) || mpfr_cmp(distance, limit) <= 0)
            mpfr_set_zero(result.m_value, 1);
        else
            mpfr_set(result.m_value, r, Rnd);
        result.m_rounded = m_rounded || divisor.m_rounded;
        mpfr_clears(x, y, r, limit, distance, static_cast<mpfr_ptr>(nullptr));
        return result;
    }

    // Otherwise the binary values are divided, and they stand for numbers
    // that may lie anywhere within the uncertainty around them.
    const Real r = fmod(divisor);
    if (abs() < divisor.abs()) {
        // Its own remainder, unless it is the divisor within noise.
        return divisor.abs() - abs() <= uncertainty ? Real() : r;
    }
    if (uncertainty > allowed) {
        *known = false;
        return Real();
    }
    if (r.abs() <= uncertainty || divisor.abs() - r.abs() <= uncertainty)
        return Real();
    // A remainder tiny next to the dividend, (1 + 10^-61) mod 1, would show
    // digits the noise has already reached.
    if (uncertainty > r.abs() * digitsShown) {
        *known = false;
        return Real();
    }
    return r;
}

Real Real::pow(const Real &exponent) const {
    Real r;
    r.m_rounded = mpfr_pow(r.m_value, m_value, exponent.m_value, Rnd) != 0 || m_rounded || exponent.m_rounded;
    return r;
}

Real Real::root(const Real &degree) const {
    if (degree.isZero())
        return nan();
    // A whole degree uses MPFR's exact root, which also takes odd roots of
    // negative numbers (∛−8 = −2); anything else is x^(1/degree).
    if (degree.isInteger() && degree.abs() <= Real(1000000)) {
        const long n = static_cast<long>(degree.toLongLong());
        Real r;
        r.m_rounded = mpfr_rootn_si(r.m_value, m_value, n, Rnd) != 0 || m_rounded || degree.m_rounded;
        return r;
    }
    if (isNegative())
        return nan();
    return pow(Real(1) / degree);
}

Real Real::log(const Real &base) const {
    if (base <= Real(0) || base == Real(1))
        return nan();
    return ln() / base.ln();
}

Real Real::factorial() const {
    // Γ has poles at the negative whole numbers, where n! is undefined.
    if (isNegative() && isInteger())
        return nan();
    Real r;
    Real x = *this + Real(1);
    r.m_rounded = mpfr_gamma(r.m_value, x.m_value, Rnd) != 0 || x.m_rounded;
    return r;
}

Real Real::snapped(const Real &scale) const {
    if (!isFinite() || isZero())
        return *this;
    Real limit = scale.abs();
    if (limit.isZero() || !limit.isFinite())
        return *this;
    // 10⁻⁶⁰ leaves 17 decimal digits of headroom below the 256-bit precision
    // and 28 above the 32 digits the scientific display can show.
    Real tiny;
    mpfr_set_str(tiny.m_value, "1e-60", 10, Rnd);
    return abs() < limit * tiny ? Real() : *this;
}

Real Real::roundedToSignificant(int digits) const {
    if (!isFinite() || isZero())
        return *this;
    mpfr_exp_t exponent = 0;
    bool negative = false;
    const QString mantissa = roundedDigits(m_value, digits, &exponent, &negative);
    const QString literal = (negative ? "-0." : "0.") + mantissa + "e" + QString::number(exponent);
    return parse(literal);
}

QString Real::toString(int digits) const {
    if (!isFinite())
        return {};
    return roundedToSignificant(digits).format(digits);
}

QString Real::format(int maxDigits, bool scientific) const {
    if (!isFinite())
        return {};
    if (isZero())
        return scientific ? QStringLiteral("0.e+0") : QStringLiteral("0");

    // Significant digits, rounded once, and the decimal exponent of the
    // leading digit (1.0 → 0, 0.05 → −2, 12 → 1).
    mpfr_exp_t exponent = 0;
    bool negative = false;
    QString digits = roundedDigits(m_value, maxDigits, &exponent, &negative);
    long lead = static_cast<long>(exponent) - 1;
    const QString sign = negative ? QStringLiteral("-") : QString();

    auto stripZeros = [](QString s) {
        while (s.size() > 1 && s.endsWith('0'))
            s.chop(1);
        return s;
    };

    auto scientificText = [&](const QString &d, bool forcePoint) {
        const QString trimmed = stripZeros(d);
        QString mantissa = trimmed.left(1);
        if (trimmed.size() > 1)
            mantissa += '.' + trimmed.mid(1);
        else if (forcePoint)
            mantissa += '.';
        return sign + mantissa + 'e' + (lead < 0 ? '-' : '+') + QString::number(lead < 0 ? -lead : lead);
    };

    if (scientific)
        return scientificText(digits, true);

    // Too big for plain notation: more integer digits than the display holds.
    if (lead >= maxDigits)
        return scientificText(digits, false);

    if (lead >= 0) {
        const QString trimmed = stripZeros(digits);
        const int integerDigits = static_cast<int>(lead) + 1;
        if (trimmed.size() <= integerDigits)
            return sign + trimmed + QString(integerDigits - trimmed.size(), '0');
        return sign + trimmed.left(integerDigits) + '.' + trimmed.mid(integerDigits);
    }

    // Below one: the Windows calculator keeps plain notation for at most two
    // zeros after the point (ratpak's MAX_ZEROS_AFTER_DECIMAL).
    const long zeros = -lead - 1;
    if (zeros > 2)
        return scientificText(digits, false);
    // The plain text holds at most maxDigits digits after the point, so the
    // significant digits shrink by the leading zeros; round again for that.
    const int significant = maxDigits - static_cast<int>(zeros);
    const QString d2 = roundedDigits(m_value, significant, &exponent, &negative);
    // Rounding can carry into a new leading digit (0.0999… → 0.1).
    const long lead2 = static_cast<long>(exponent) - 1;
    if (lead2 >= 0)
        return sign + "1";
    const QString trimmed = stripZeros(d2);
    return sign + "0." + QString(static_cast<int>(-lead2 - 1), '0') + trimmed;
}
