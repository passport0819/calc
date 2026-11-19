#pragma once

#include <QString>
#include <mpfr.h>

// A real number with far more precision than the display ever shows, so that
// 0.1 + 0.2 shows 0.3 and 1 ÷ 3 × 3 shows 1, the way the Windows calculator's
// rational arithmetic does. It wraps MPFR at 256 bits (about 77 decimal
// digits); the display rounds to 16 or 32 significant digits, so the rounding
// noise in the last few bits never reaches the screen.
class Real {
public:
    static constexpr mpfr_prec_t Precision = 256;

    Real();
    Real(double value);
    Real(int value);
    Real(long long value);
    Real(const Real &other);
    Real(Real &&other) noexcept;
    ~Real();
    Real &operator=(const Real &other);
    Real &operator=(Real &&other) noexcept;

    // Parses plain decimal text: "12", "-0.5", ".5", "1.5e-7", "1.e+16".
    // Accepts '.' or ',' as the decimal point and ignores spaces; anything
    // else sets *ok to false and returns zero.
    static Real parse(const QString &text, bool *ok = nullptr);

    static Real pi();
    static Real e();
    static Real nan();
    // Uniform in [0, 1), from a process-wide generator.
    static Real random();

    Real operator-() const;
    Real operator+(const Real &o) const;
    Real operator-(const Real &o) const;
    Real operator*(const Real &o) const;
    // Division by zero gives NaN or ±infinity; callers check isZero() first
    // when they need to report "Cannot divide by zero".
    Real operator/(const Real &o) const;
    Real &operator+=(const Real &o) { return *this = *this + o; }
    Real &operator-=(const Real &o) { return *this = *this - o; }
    Real &operator*=(const Real &o) { return *this = *this * o; }
    Real &operator/=(const Real &o) { return *this = *this / o; }

    bool operator==(const Real &o) const;
    bool operator!=(const Real &o) const { return !(*this == o); }
    bool operator<(const Real &o) const;
    bool operator<=(const Real &o) const;
    bool operator>(const Real &o) const { return o < *this; }
    bool operator>=(const Real &o) const { return o <= *this; }

    bool isZero() const;
    bool isNegative() const;
    bool isInteger() const;
    bool isFinite() const; // false for NaN and infinities
    bool isNaN() const;
    int sign() const;      // -1, 0, 1 (0 for NaN)

    double toDouble() const;
    // Truncates toward zero; clamps to the long long range.
    long long toLongLong() const;

    // Elementary functions. Domain errors give NaN, overflows infinity.
    Real abs() const;
    Real sqrt() const;
    Real cbrt() const;
    Real pow(const Real &exponent) const;  // negative base needs an integer or odd-root exponent
    Real root(const Real &degree) const;   // the degree-th root, x^(1/degree); odd roots of negatives work
    Real exp() const;
    Real ln() const;
    Real log10() const;
    Real log2() const;
    Real log(const Real &base) const;
    Real sin() const;   // radians
    Real cos() const;
    Real tan() const;
    Real asin() const;
    Real acos() const;
    Real atan() const;
    Real sinh() const;
    Real cosh() const;
    Real tanh() const;
    Real asinh() const;
    Real acosh() const;
    Real atanh() const;
    Real floor() const;
    Real ceil() const;
    Real trunc() const;
    Real round() const; // half away from zero
    Real frac() const;  // this - trunc()
    // Remainder with the sign of the dividend, like C fmod.
    Real fmod(const Real &divisor) const;
    // Γ(x + 1): n! for whole numbers, and the gamma extension otherwise.
    Real factorial() const;

    // True when an operation on the way to this value had to round its
    // result (1 ÷ 3, √2, 10^99 + 90, which 256 bits hold only as 10^99).
    // Typed and pasted numbers are not "rounded" in this sense even when
    // binary cannot hold them (0.1, 10^5000): they stand for the decimal
    // that was typed, see isShortDecimal(). A value computed only from
    // exact operations (2^200, 10^61 + 7, 50!) is not rounded either.
    bool isRounded() const { return m_rounded; }

    // The decimal number this value stands for. A value lies next to the
    // decimal it stands for: a typed decimal within half a unit in the last
    // of its 256 bits, a result such as 0.1 × 3, 3.3 ÷ 0.3 or tan 45° within
    // the few units of rounding noise its operations left. So a value that
    // differs from a decimal of at most 40 significant digits by no more
    // than 2^-240 of itself (about 10^-72) stands for that decimal; such a
    // value is "short". Anything farther off is a number of its own: 1 ÷ 3,
    // π, and 1 + 10^-61, whose last digit is as real as the 1. A whole
    // number that the 256 bits hold exactly and that no rounding produced
    // (10^61 + 7) stands only for itself, and is short only when it is a
    // short decimal exactly.
    bool isShortDecimal() const;
    // The short decimal this value stands for, or the value itself when it
    // is not short. Functions that cut at whole numbers (floor, ceil, n!)
    // read their operand through it, so 10.999…9 from 3.3 ÷ 0.3 counts as
    // the 11 the display shows while a typed 2.9999999 stays below 3.
    Real denoised() const;
    // The remainder of this value divided by `divisor`, with the sign of the
    // dividend, as the numbers they stand for give it. Short decimals and
    // exact whole numbers are divided exactly (1 mod 0.1 = 0, 10^99 mod
    // 360 = 280, 2^200 mod 7 = 4, (10^61 + 7) mod 10 = 7). Any other value
    // is known to about 2^-240 of the larger operand, and a remainder
    // within that of 0 or of the divisor is 0. *known becomes false when
    // the remainder cannot be known to the digits the display shows: when
    // that uncertainty, or the rounding a rounded dividend went through,
    // is more than 10^-34 of the divisor or of the remainder (3^200 mod 7,
    // (10^99 + 90) mod 360, e^2000 mod 7).
    Real decimalRemainder(const Real &divisor, bool *known) const;

    // Zero when this value is pure rounding noise next to `scale`, for
    // example sin(π) or √2² − 2: anything below scale × 10⁻⁶⁰ snaps to 0.
    Real snapped(const Real &scale) const;

    // Rounds to `digits` significant decimal digits, an exact tie away from
    // zero like ratpak.
    Real roundedToSignificant(int digits) const;

    // The display text in the Windows calculator's rules, without digit
    // grouping and with '.' as the decimal point:
    //  - rounded to `maxDigits` significant digits, an exact tie away from
    //    zero (ratpak adds half a unit below the last digit), trailing zeros
    //    dropped;
    //  - plain notation while the number fits: at most `maxDigits` digits in
    //    total and at most two zeros between the point and the first
    //    significant digit (0.001 stays, 0.0001 becomes 1e-4);
    //  - scientific otherwise, as "1.234e+20" or "1e-7";
    //  - `scientific` forces it, always with a point: "5.e+0", "1.5e+3"
    //    (the F-E key). Callers that need ratpak's F-E rounding for numbers
    //    below one (fewer digits the more zeros lead) ask for fewer digits.
    // NaN and infinities return an empty string; callers show an error text.
    QString format(int maxDigits, bool scientific = false) const;

    // Every bit of the value as text ("0x1.5555p-2", "-0x8p-3", "nan",
    // "inf"), for saving to a file; fromExact() reads it back unchanged.
    QString toExact() const;
    // Reads toExact()'s text. Anything else sets *ok to false and returns zero.
    static Real fromExact(const QString &text, bool *ok = nullptr);

    // Exact decimal text with up to `digits` significant digits, for tests
    // and for storing values (no grouping, plain or "e" notation).
    QString toString(int digits = 40) const;

    mpfr_srcptr raw() const { return m_value; }
    mpfr_ptr raw() { return m_value; }

private:
    mpfr_t m_value;
    bool m_rounded = false;
};
