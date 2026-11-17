#pragma once

#include <QRegularExpression>
#include <QString>

// One rule for a number that arrives as text from outside (the clipboard),
// shared by Scientific and the converter, so the same text is the same number
// in both. Programmer keeps Windows's own rules for integers.
//
// plain() returns the number in calc's own plain form, "-1234.56e-7"
// (ASCII digits, '.' as the decimal point, no grouping), or an empty string
// when the text is not one number. The rule follows the notepad's FreeText
// and the owner's recorded choice that a lone comma is a decimal comma:
//   - white space, no-break spaces and apostrophes between digits are grouping
//     and dropped; a currency sign (€ $ £ ¥) at either end is dropped;
//     "−" counts as "-", a leading "+" is allowed;
//   - '.' and ',' both present: the one that comes last is the decimal sign
//     and may occur once; the other one groups ("1.234,56", "1,234.56");
//   - one of them several times: it groups ("1.000.000", "1,234,567");
//   - one of them once: it is the decimal sign ("1,5", "1.5", "1,234" = 1.234);
//   - groups must be groups of three digits after 1-3 leading digits,
//     otherwise the text is refused rather than guessed ("1,23,4", "1.2.3");
//   - an exponent "e-7" / "E+3" may follow.
namespace NumberText {

inline QString plain(const QString &pasted) {
    QString t = pasted.trimmed();
    // Currency signs at the ends, then what only groups digits.
    static const QString currency = QStringLiteral("€$£¥");
    while (!t.isEmpty() && currency.contains(t.at(0)))
        t = t.mid(1).trimmed();
    while (!t.isEmpty() && currency.contains(t.at(t.size() - 1)))
        t = t.left(t.size() - 1).trimmed();
    t.replace(QChar(0x2212), QLatin1Char('-'));
    // A sign may stand before the currency sign too ("-€5" was handled
    // above only as "€-5"): take the sign off first, then look again.
    QString sign;
    if (t.startsWith(QLatin1Char('-')) || t.startsWith(QLatin1Char('+'))) {
        if (t.at(0) == QLatin1Char('-'))
            sign = QStringLiteral("-");
        t = t.mid(1).trimmed();
        while (!t.isEmpty() && currency.contains(t.at(0)))
            t = t.mid(1).trimmed();
    }
    static const QRegularExpression grouping(QStringLiteral("(?<=[0-9])[\\s\\x{00A0}\\x{202F}\\x{2009}'’](?=[0-9])"));
    t.remove(grouping);

    static const QRegularExpression shape(QStringLiteral("^([0-9.,]+)(?:[eE]([-+]?)([0-9]+))?$"));
    const QRegularExpressionMatch m = shape.match(t);
    if (!m.hasMatch())
        return {};
    QString mantissa = m.captured(1);

    const int dots = mantissa.count(QLatin1Char('.'));
    const int commas = mantissa.count(QLatin1Char(','));
    QChar decimal; // null: none
    QChar group;   // null: none
    if (dots && commas) {
        decimal = mantissa.lastIndexOf(QLatin1Char('.')) > mantissa.lastIndexOf(QLatin1Char(',')) ? QLatin1Char('.')
                                                                                                 : QLatin1Char(',');
        group = decimal == QLatin1Char('.') ? QLatin1Char(',') : QLatin1Char('.');
        if (mantissa.count(decimal) != 1)
            return {};
    } else if (dots > 1 || commas > 1) {
        group = dots ? QLatin1Char('.') : QLatin1Char(',');
    } else if (dots == 1 || commas == 1) {
        decimal = dots ? QLatin1Char('.') : QLatin1Char(',');
    }

    QString integer = mantissa;
    QString fraction;
    if (!decimal.isNull()) {
        const int at = mantissa.indexOf(decimal);
        integer = mantissa.left(at);
        fraction = mantissa.mid(at + 1);
    }
    if (!group.isNull()) {
        if (fraction.contains(group))
            return {};
        static const QRegularExpression groups(QStringLiteral("^[0-9]{1,3}(?:[.,][0-9]{3})+$"));
        if (!groups.match(integer).hasMatch())
            return {};
        integer.remove(group);
    }
    if (integer.isEmpty() && fraction.isEmpty())
        return {};
    if (integer.isEmpty())
        integer = QStringLiteral("0");

    QString result = sign + integer;
    if (!decimal.isNull())
        result += QLatin1Char('.') + fraction;
    if (m.capturedLength(3) > 0)
        result += QLatin1Char('e') + m.captured(2) + m.captured(3);
    return result;
}

} // namespace NumberText
