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

    // The number this value stands for, which is what floor, ceil, n! and
    // Mod act on, by one rule taken in this order:
    //  1. A whole number below 2^256 in magnitude is held exactly by the 256
    //     bits and is exactly that number (10^61 + 7, 2^200, 50!).
    //     So is a value whose stored bits are, written out, a decimal of at
    //     most 77 digits (10^60 + 0.5): nothing in it is noise. A noisy
    //     value fills its 256 bits and has more digits than that.
    //  2. A value of 2^256 or more has lost its last digits, so its place
    //     between two whole numbers is unknown (3^200, 10^99 + 90, a typed
    //     10^99 too): floor and ceil leave it as it is, and its remainder
    //     is unknown.
    //  3. Any other value that agrees with a decimal of at most 40
    //     significant digits in its first 60 is that decimal: binary noise
    //     sits in the last dozen or so of the 77 digits a value holds, so
    //     0.1 × 3 is 0.3, 3.3 ÷ 0.3 is 11 and (100000.3 − 100000) × 10 is 3.
    //     Otherwise it is the value itself (1 ÷ 3, √2, π). A typed value
    //     that differs from a short decimal only beyond its 60th digit
    //     (1 + 10^-61) counts as that decimal too.
    // denoised() returns that number, so 10.999…9 from 3.3 ÷ 0.3 floors to
    // the 11 the display shows while a typed 2.9999999 stays below 3.
    Real denoised() const;
    // The remainder of the numbers this value and `divisor` stand for (see
    // denoised), with the sign of the dividend. Decimals and whole numbers
    // are divided exactly (1 mod 0.1 = 0, 2^200 mod 7 = 4, 1.1 × 10^45
    // mod 7 = 1); any other value by what is stored, like fmod. *known
    // becomes false for a dividend of 2^256 or more (rule 2), and for a
    // quotient beyond about 10^19728.
    Real decimalRemainder(const Real &divisor, bool *known) const;
    // The sum of the numbers this value and `other` stand for. Decimals and
    // whole numbers up to 10^70 are added exactly and rounded once, so
    // 10^20 + 0.1 − 10^20 is 0.1 to the last bit and 10^60 + 1 − 10^60 is 1.
    // Any other sum is that of the stored values, snapped (see below): what
    // is left of √2² + √3 − 2 − √3 is 0.
    Real decimalSum(const Real &other) const;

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
};
