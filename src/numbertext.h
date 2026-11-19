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
//   - a space, no-break space (U+00A0, U+202F), thin space (U+2009) or
//     apostrophe (' ’) between digits groups them, and is dropped, only in
//     the whole-number part, only in the shape 1-3 digits then groups of
//     exactly three, and only one kind of separator throughout ("1 234 567",
//     "1'234.50"); anything else between digits, a line break or tab among
//     them, means two numbers and the text is refused ("10 20", "5'10",
//     "10\n20");
//   - a currency sign (€ $ £ ¥) at either end is dropped;
//     "−" counts as "-", a leading "+" is allowed;
//   - '.' and ',' both present: the one that comes last is the decimal sign
//     and may occur once; the other one groups ("1.234,56", "1,234.56");
//   - one of them several times: it groups ("1.000.000", "1,234,567");
//   - one of them once: it is the decimal sign ("1,5", "1.5", "1,234" = 1.234);
//   - groups must be groups of three digits after 1-3 leading digits that
//     do not start with 0, otherwise the text is refused rather than
//     guessed ("1,23,4", "1.2.3", "0 123", "0.123.456"); no grouping style
//     writes a first group of 0, so such a text is two numbers or a code;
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
    // Space-like grouping. Only these characters group, never a line break
    // or a tab: two lines or two spreadsheet cells are two numbers.
    static const QString separators = QStringLiteral(" \u00A0\u202F\u2009'\u2019");
    static const QRegularExpression separatorBetweenDigits(
        QStringLiteral("(?<=[0-9])[ \\x{00A0}\\x{202F}\\x{2009}'\\x{2019}](?=[0-9])"));
    const QRegularExpressionMatch separated = separatorBetweenDigits.match(t);
    if (separated.hasMatch()) {
        const QChar separator = separated.captured(0).at(0);
        // The whole-number part runs up to the first character that is
        // neither a digit nor this separator.
        int end = 0;
        while (end < t.size()
               && ((t.at(end) >= QLatin1Char('0') && t.at(end) <= QLatin1Char('9')) || t.at(end) == separator))
            ++end;
        QString whole = t.left(end);
        const QString rest = t.mid(end);
        const QString digit = QStringLiteral("[0-9]");
        const QRegularExpression groups(QStringLiteral("^[1-9]%1{0,2}(?:%2%1{3})+$")
                                            .arg(digit, QRegularExpression::escape(QString(separator))));
        if (!groups.match(whole).hasMatch())
            return {};
        for (const QChar c : rest) {
            if (separators.contains(c))
                return {};
        }
        whole.remove(separator);
        t = whole + rest;
    }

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
        static const QRegularExpression groups(QStringLiteral("^[1-9][0-9]{0,2}(?:[.,][0-9]{3})+$"));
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
