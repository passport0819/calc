#include "notepaddates.h"

#include <QList>
#include <QRegularExpression>

#include "datecalc.h"

namespace NotepadDates {

namespace {

enum class Kind {
    Date,     // a typed date, a word for a day or a name holding a date
    Number,   // whole digits
    Word,     // anything spelled with letters (units among them)
    Plus,     // +
    Minus,    // - − –
    OtherOp,  // * × / ÷ ^ ·: ends a word like an operator, calculates nothing here
    Other,    // anything else
};

struct Token {
    Kind kind = Kind::Other;
    QString typed;
    QDate date;
    bool reference = false; // a name holding a date
};

// The duration units, German and English, as the Date mode has them.
enum class Unit { None, Day, Week, Month, Year };

Unit unitOf(const QString &word) {
    static const QHash<QString, Unit> units = {
        {"day", Unit::Day},       {"days", Unit::Day},       {"tag", Unit::Day},      {"tage", Unit::Day},
        {"tagen", Unit::Day},     {"week", Unit::Week},      {"weeks", Unit::Week},   {"woche", Unit::Week},
        {"wochen", Unit::Week},   {"month", Unit::Month},    {"months", Unit::Month}, {"monat", Unit::Month},
        {"monate", Unit::Month},  {"monaten", Unit::Month},  {"year", Unit::Year},    {"years", Unit::Year},
        {"jahr", Unit::Year},     {"jahre", Unit::Year},     {"jahren", Unit::Year},
    };
    return units.value(word.toLower(), Unit::None);
}

// today/heute 0, tomorrow/morgen 1, yesterday/gestern -1; nothing else.
std::optional<int> dayWord(const QString &word) {
    static const QHash<QString, int> words = {
        {"today", 0}, {"heute", 0}, {"tomorrow", 1}, {"morgen", 1}, {"yesterday", -1}, {"gestern", -1},
    };
    const auto found = words.constFind(word.toLower());
    if (found == words.cend())
        return std::nullopt;
    return *found;
}

// "1/2/2026" is day/month/year as long as that is a day (the answer to the
// question says so); "12/31/2026" can only be month/day/year.
QDate typedDate(const QRegularExpressionMatch &m) {
    if (!m.captured(1).isEmpty())
        return QDate(m.captured(1).toInt(), m.captured(2).toInt(), m.captured(3).toInt());
    const int a = m.captured(4).toInt(), b = m.captured(5).toInt(), y = m.captured(6).toInt();
    const QDate dayFirst(y, b, a);
    return dayFirst.isValid() ? dayFirst : QDate(y, a, b);
}

struct Duration {
    int years = 0, months = 0, weeks = 0, days = 0;
    QStringList read; // "1 year", "2 months"
};

QString plural(qint64 n, const char *one, const char *many) {
    return QStringLiteral("%1 %2").arg(n).arg(QLatin1String(qAbs(n) == 1 ? one : many));
}

} // namespace

Result evaluate(const QString &expr, const QHash<QString, QDate> &dates, const QHash<QString, QString> &names,
                bool typedDates, QDate today) {
    Result r;
    // Written tight, with nothing glued on, as FreeText finds the spellings
    // it asks about.
    static const QRegularExpression typed(
        QStringLiteral("(?<![^\\s(])(?:(\\d{4})-(\\d{2})-(\\d{2})|(\\d{1,2})/(\\d{1,2})/(\\d{4}))(?![^\\s)])"));
    static const QRegularExpression dottedDate(
        // Plus and minus may stand right beside it ("24.12.2026-heute").
        QStringLiteral("(?<![^\\s(+\\-\u2212\u2013])(\\d{1,2})\\.(\\d{1,2})\\.(\\d{4})(?![^\\s)+\\-\u2212\u2013])"));
    static const QRegularExpression word(QStringLiteral("[\\p{L}_][\\p{L}\\p{N}_]*"),
                                         QRegularExpression::UseUnicodePropertiesOption);
    static const QRegularExpression number(QStringLiteral("\\d+"));

    QList<Token> tokens;
    for (int i = 0; i < expr.size();) {
        const QChar c = expr.at(i);
        if (c.isSpace()) {
            ++i;
            continue;
        }
        Token t;
        // Day.month.year ("24.12.2026", "1.2.2026"): a date without a
        // question, since a grouped number has three digits after a dot.
        const QRegularExpressionMatch dotted = dottedDate.match(expr, i, QRegularExpression::NormalMatch,
                                                                QRegularExpression::AnchorAtOffsetMatchOption);
        if (dotted.hasMatch()) {
            t.kind = Kind::Date;
            t.typed = dotted.captured();
            t.date = QDate(dotted.captured(3).toInt(), dotted.captured(2).toInt(), dotted.captured(1).toInt());
            tokens << t;
            i += int(dotted.capturedLength());
            continue;
        }
        if (typedDates) {
            const QRegularExpressionMatch m = typed.match(expr, i, QRegularExpression::NormalMatch,
                                                          QRegularExpression::AnchorAtOffsetMatchOption);
            if (m.hasMatch()) {
                t.kind = Kind::Date;
                t.typed = m.captured();
                t.date = typedDate(m);
                tokens << t;
                i += int(m.capturedLength());
                continue;
            }
        }
        const QRegularExpressionMatch w =
            word.match(expr, i, QRegularExpression::NormalMatch, QRegularExpression::AnchorAtOffsetMatchOption);
        const QRegularExpressionMatch n =
            number.match(expr, i, QRegularExpression::NormalMatch, QRegularExpression::AnchorAtOffsetMatchOption);
        if (w.hasMatch()) {
            t.kind = Kind::Word;
            t.typed = w.captured();
            i += int(w.capturedLength());
        } else if (n.hasMatch()) {
            t.kind = Kind::Number;
            t.typed = n.captured();
            i += int(n.capturedLength());
        } else {
            t.typed = c;
            if (c == QLatin1Char('+'))
                t.kind = Kind::Plus;
            else if (c == QLatin1Char('-') || c == QChar(0x2212) || c == QChar(0x2013))
                t.kind = Kind::Minus;
            else if (QStringLiteral("*×/÷^·").contains(c))
                t.kind = Kind::OtherOp;
            ++i;
        }
        tokens << t;
    }

    // Parentheses around one date or word alone change nothing: "(heute)
    // + 3 Tage", "(2026-12-24) + 1 day" (pull request 5).
    for (int k = 1; k + 1 < tokens.size(); ++k) {
        const Token &t = tokens.at(k);
        if ((t.kind == Kind::Date || t.kind == Kind::Word) && tokens.at(k - 1).typed == QLatin1String("(")
            && tokens.at(k + 1).typed == QLatin1String(")")) {
            tokens.removeAt(k + 1);
            tokens.removeAt(k - 1);
            --k;
        }
    }

    auto isOp = [&tokens](int at) {
        if (at < 0 || at >= tokens.size())
            return true; // the start and the end of the line count as one
        const Kind k = tokens.at(at).kind;
        return k == Kind::Plus || k == Kind::Minus || k == Kind::OtherOp;
    };
    // Words for days and typed dates are dates only standing alone between
    // operators ("Morgen" in "1 Morgen in m²" is the unit, "heute" in "heute
    // einkaufen" a note); a name holding a date is one wherever it stands.
    QString first; // the first date as typed, for the message
    for (int k = 0; k < tokens.size(); ++k) {
        Token &t = tokens[k];
        const bool alone = isOp(k - 1) && isOp(k + 1);
        if (t.kind == Kind::Word && dates.contains(t.typed)) {
            t.kind = Kind::Date;
            t.date = dates.value(t.typed);
            t.reference = true;
        } else if (t.kind == Kind::Word && alone) {
            if (const auto offset = dayWord(t.typed)) {
                t.kind = Kind::Date;
                t.date = today.addDays(*offset);
            }
        } else if (t.kind == Kind::Date && !alone) {
            t.kind = Kind::Other;
        }
        if (t.kind == Kind::Date && first.isEmpty())
            first = t.reference ? names.value(t.typed, t.typed) : t.typed;
    }
    if (first.isEmpty())
        return r;
    r.matched = true;
    // A typed day that its month does not have ("2026-02-31", "31/04/2026"):
    // FreeText only asks whether it is a date (internal review I-02).
    for (const Token &t : std::as_const(tokens))
        if (t.kind == Kind::Date && !t.reference) {
            if (!t.date.isValid()) {
                r.error = QStringLiteral("“%1” is not a date").arg(t.typed);
                return r;
            }
            // Outside the Date mode's range (1601 to 9999), as there (F-012).
            if (!DateCalc::inSupportedRange(t.date)) {
                r.error = DateCalc::longDate(QDate());
                return r;
            }
        }
    const QString refused = QStringLiteral("“%1” is a date: add or subtract days, weeks, months or years").arg(first);

    // date | duration, joined by + and −.
    struct Operand {
        bool isDate = false;
        QDate date;
        Duration duration;
        QString read;
    };
    QList<Operand> operands;
    QList<Kind> ops;
    int k = 0;
    while (true) {
        if (k >= tokens.size()) {
            // "today +": still being typed.
            r.partial = !ops.isEmpty();
            if (!r.partial)
                r.error = refused;
            return r;
        }
        Operand o;
        const Token &t = tokens.at(k);
        if (t.kind == Kind::Date) {
            o.isDate = true;
            o.date = t.date;
            o.read = t.reference ? names.value(t.typed, t.typed) : t.date.toString(Qt::ISODate);
            ++k;
        } else {
            bool any = false;
            while (k + 1 < tokens.size() && tokens.at(k).kind == Kind::Number && tokens.at(k + 1).kind == Kind::Word) {
                const Unit unit = unitOf(tokens.at(k + 1).typed);
                if (unit == Unit::None)
                    break;
                QString digits = tokens.at(k).typed;
                // Leading zeros do not make an amount large (I-03).
                while (digits.size() > 1 && digits.startsWith(QLatin1Char('0')))
                    digits.remove(0, 1);
                if (digits.size() > 6) {
                    r.error = DateCalc::longDate(QDate());
                    return r;
                }
                const int amount = digits.toInt();
                switch (unit) {
                case Unit::Day:
                    o.duration.days += amount;
                    o.duration.read << plural(amount, "day", "days");
                    break;
                case Unit::Week:
                    o.duration.weeks += amount;
                    o.duration.read << plural(amount, "week", "weeks");
                    break;
                case Unit::Month:
                    o.duration.months += amount;
                    o.duration.read << plural(amount, "month", "months");
                    break;
                case Unit::Year:
                    o.duration.years += amount;
                    o.duration.read << plural(amount, "year", "years");
                    break;
                case Unit::None: break;
                }
                any = true;
                k += 2;
            }
            if (!any) {
                r.error = refused;
                return r;
            }
            o.read = o.duration.read.join(QLatin1Char(' '));
        }
        operands << o;
        if (k >= tokens.size())
            break;
        const Kind op = tokens.at(k).kind;
        if (op != Kind::Plus && op != Kind::Minus) {
            r.error = refused;
            return r;
        }
        ops << op;
        ++k;
    }

    // From the left: date ± duration is a date, duration + date too, date
    // − date the days between them; nothing goes on after a number of days.
    enum class Value { Date, Duration, Days };
    Value value = operands.first().isDate ? Value::Date : Value::Duration;
    QDate date = operands.first().date;
    Duration duration = operands.first().duration;
    qint64 days = 0;
    QString read = operands.first().read;
    for (int i = 1; i < operands.size(); ++i) {
        const Operand &o = operands.at(i);
        const bool plus = ops.at(i - 1) == Kind::Plus;
        read += (plus ? QStringLiteral(" + ") : QStringLiteral(" − ")) + o.read;
        std::optional<QDate> moved;
        if (value == Value::Date && !o.isDate) {
            const int ds = o.duration.weeks * 7 + o.duration.days;
            moved = plus ? DateCalc::addDuration(date, o.duration.years, o.duration.months, ds)
                         : DateCalc::subtractDuration(date, o.duration.years, o.duration.months, ds);
        } else if (value == Value::Duration && o.isDate && plus) {
            moved = DateCalc::addDuration(o.date, duration.years, duration.months, duration.weeks * 7 + duration.days);
        } else if (value == Value::Date && o.isDate && !plus) {
            days = o.date.daysTo(date);
            value = Value::Days;
            continue;
        } else {
            r.error = refused;
            return r;
        }
        if (!moved) {
            r.error = DateCalc::longDate(QDate());
            return r;
        }
        date = *moved;
        value = Value::Date;
    }
    if (value == Value::Duration) {
        r.error = refused;
        return r;
    }
    r.bareWord = tokens.size() == 1 && !tokens.first().reference && tokens.first().typed.at(0).isLetter();
    r.readAs = read;
    if (value == Value::Date) {
        if (!DateCalc::inSupportedRange(date)) {
            r.error = DateCalc::longDate(QDate());
            return r;
        }
        r.isDate = true;
        r.date = date;
        r.text = DateCalc::longDate(date);
    } else {
        r.days = days;
        r.text = DateCalc::daysText(days);
    }
    return r;
}

} // namespace NotepadDates
