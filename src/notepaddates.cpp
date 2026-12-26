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
    bool phrase = false;    // several words for one day ("nächster Freitag"): no note alone
    QString read;           // "read as" for a phrase counted from today ("2026-11-13 + 3 days")
    bool outOfRange = false; // a phrase whose day lies outside the Date mode's range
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

// today/heute 0, tomorrow/morgen 1, yesterday/gestern -1, übermorgen 2,
// vorgestern -2 (0.14.0); nothing else.
std::optional<int> dayWord(const QString &word) {
    static const QHash<QString, int> words = {
        {"today", 0},     {"heute", 0},   {"tomorrow", 1},     {"morgen", 1},
        {"yesterday", -1}, {"gestern", -1}, {"übermorgen", 2}, {"vorgestern", -2},
    };
    const auto found = words.constFind(word.toLower());
    if (found == words.cend())
        return std::nullopt;
    return *found;
}

// The days of the week (0.14.0), Qt's numbers (Monday 1 … Sunday 7). The
// full names stand alone ("Freitag + 1 Woche"); the short ones only after
// "next", "last" or "this" ("nächster Mo"), since "so", "do", "mi" or "sun"
// alone are words or units.
int weekdayOf(const QString &word, bool shortToo) {
    static const QHash<QString, int> full = {
        {"montag", 1},   {"dienstag", 2}, {"mittwoch", 3}, {"donnerstag", 4}, {"freitag", 5},
        {"samstag", 6},  {"sonnabend", 6}, {"sonntag", 7}, {"monday", 1},     {"tuesday", 2},
        {"wednesday", 3}, {"thursday", 4}, {"friday", 5},  {"saturday", 6},   {"sunday", 7},
    };
    static const QHash<QString, int> brief = {
        {"mo", 1},  {"di", 2},   {"mi", 3},   {"do", 4},    {"fr", 5},   {"sa", 6},  {"so", 7},
        {"mon", 1}, {"tue", 2},  {"tues", 2}, {"wed", 3},   {"thu", 4},  {"thur", 4}, {"thurs", 4},
        {"fri", 5}, {"sat", 6},  {"sun", 7},
    };
    const QString lower = word.toLower();
    if (const int day = full.value(lower))
        return day;
    return shortToo ? brief.value(lower) : 0;
}

// The word before a weekday: 1 the next one after today, -1 the last one
// before today, 0 today or else the next one.
std::optional<int> weekdayQualifier(const QString &word) {
    static const QHash<QString, int> words = {
        {"nächster", 1},  {"nächsten", 1},   {"nächste", 1},    {"kommender", 1},  {"kommenden", 1},
        {"kommende", 1},  {"next", 1},       {"coming", 1},     {"letzter", -1},   {"letzten", -1},
        {"letzte", -1},   {"voriger", -1},   {"vorigen", -1},   {"vorige", -1},    {"vergangener", -1},
        {"vergangenen", -1}, {"vergangene", -1}, {"last", -1},  {"previous", -1},  {"diesen", 0},
        {"dieser", 0},    {"diese", 0},      {"this", 0},
    };
    const auto found = words.constFind(word.toLower());
    if (found == words.cend())
        return std::nullopt;
    return *found;
}

QDate weekdayFrom(QDate today, int weekday, int which) {
    const int ahead = (weekday - today.dayOfWeek() + 7) % 7;
    if (which > 0)
        return today.addDays(ahead == 0 ? 7 : ahead);
    if (which < 0) {
        const int back = (today.dayOfWeek() - weekday + 7) % 7;
        return today.addDays(back == 0 ? -7 : -back);
    }
    return today.addDays(ahead);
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
                bool typedDates, QDate today, const QMap<QString, QString> &choices) {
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
    // Thousands in groups, as FreeText reads them: "1 000", "1.000.000",
    // and "1.000" or "1,000" when the line's answer says so.
    static const QRegularExpression grouped(
        QStringLiteral("[1-9]\\d{0,2}([ \u00A0\u202F.,])\\d{3}(?:\\1\\d{3})*(?![.,\\s]?\\d)"));
    auto thousands = [&choices](const QRegularExpressionMatch &m) {
        const QChar separator = m.captured(1).at(0);
        if (separator.isSpace() || m.captured().count(separator) > 1)
            return true;
        return choices.value(separator == QLatin1Char(',') ? QStringLiteral("comma3") : QStringLiteral("dot3"))
               == QLatin1String("thousands");
    };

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
            const QRegularExpressionMatch g = grouped.match(expr, i, QRegularExpression::NormalMatch,
                                                            QRegularExpression::AnchorAtOffsetMatchOption);
            const bool whole = g.hasMatch() && thousands(g);
            if (whole)
                t.typed = g.captured().remove(g.captured(1));
            i += int(whole ? g.capturedLength() : n.capturedLength());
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

    // An operand stands at the start and the end of the line, beside an
    // operator and inside parentheses ("(nächster Freitag) + 1 Tag",
    // review F-004).
    auto opAt = [&tokens](int at) {
        if (at < 0 || at >= tokens.size())
            return true;
        const Token &t = tokens.at(at);
        return t.kind == Kind::Plus || t.kind == Kind::Minus || t.kind == Kind::OtherOp
               || t.typed == QLatin1String("(") || t.typed == QLatin1String(")");
    };
    auto durationAt = [&tokens](int at) {
        return at + 1 < tokens.size() && tokens.at(at).kind == Kind::Number && tokens.at(at + 1).kind == Kind::Word
               && unitOf(tokens.at(at + 1).typed) != Unit::None;
    };
    // Today plus or minus the durations from..to (pairs of number and
    // unit), as one date: "24.12.2026 - in 3 Tagen" is 24.12.2026 minus
    // that day, not minus today plus 3 days (review F-002).
    auto fromToday = [&tokens, &today](int from, int to, bool plus, const QString &typed) {
        Token t;
        t.kind = Kind::Date;
        t.typed = typed;
        t.phrase = true;
        int years = 0, months = 0, days = 0;
        QStringList read;
        for (int d = from; d < to; d += 2) {
            QString digits = tokens.at(d).typed;
            while (digits.size() > 1 && digits.startsWith(QLatin1Char('0')))
                digits.remove(0, 1);
            if (digits.size() > 6) {
                t.outOfRange = true;
                return t;
            }
            const int amount = digits.toInt();
            switch (unitOf(tokens.at(d + 1).typed)) {
            case Unit::Day:
                days += amount;
                read << plural(amount, "day", "days");
                break;
            case Unit::Week:
                days += amount * 7;
                read << plural(amount, "week", "weeks");
                break;
            case Unit::Month:
                months += amount;
                read << plural(amount, "month", "months");
                break;
            case Unit::Year:
                years += amount;
                read << plural(amount, "year", "years");
                break;
            case Unit::None: break;
            }
        }
        const std::optional<QDate> moved = plus ? DateCalc::addDuration(today, years, months, days)
                                                : DateCalc::subtractDuration(today, years, months, days);
        if (!moved) {
            t.outOfRange = true;
            return t;
        }
        t.date = *moved;
        t.read = today.toString(Qt::ISODate) + (plus ? QStringLiteral(" + ") : QStringLiteral(" − "))
                 + read.join(QLatin1Char(' '));
        return t;
    };
    auto durationEnd = [&durationAt](int from) {
        int d = from;
        while (durationAt(d))
            d += 2;
        return d;
    };
    // 0.14.0: "nächster Freitag", "last monday", "this friday" are one day;
    // "in 3 Tagen" is today + 3 days, "vor 3 Tagen" and "3 days ago" today
    // − 3 days. Only standing where an operand stands, so "5 km in m" or
    // "1 Tag in h" stay conversions, and "in 3 Tagen Zahnarzt" a note
    // (review F-003).
    for (int k = 0; k < tokens.size(); ++k) {
        const Token &t = tokens.at(k);
        if (t.kind != Kind::Word || !opAt(k - 1))
            continue;
        const QString lower = t.typed.toLower();
        if (const auto which = weekdayQualifier(t.typed); which && k + 1 < tokens.size()
                                                           && tokens.at(k + 1).kind == Kind::Word) {
            if (const int weekday = weekdayOf(tokens.at(k + 1).typed, true)) {
                Token day;
                day.kind = Kind::Date;
                day.typed = t.typed + QLatin1Char(' ') + tokens.at(k + 1).typed;
                day.phrase = true;
                day.date = weekdayFrom(today, weekday, *which);
                tokens.removeAt(k + 1);
                tokens[k] = day;
                continue;
            }
        }
        if ((lower == QLatin1String("in") || lower == QLatin1String("vor")) && durationAt(k + 1)) {
            const int end = durationEnd(k + 1);
            if (!opAt(end))
                continue;
            QStringList typed;
            for (int d = k; d < end; ++d)
                typed << tokens.at(d).typed;
            const Token day = fromToday(k + 1, end, lower == QLatin1String("in"), typed.join(QLatin1Char(' ')));
            tokens.remove(k + 1, end - k - 1);
            tokens[k] = day;
            continue;
        }
    }
    for (int k = 0; k < tokens.size(); ++k) {
        if (!durationAt(k) || !opAt(k - 1))
            continue;
        const int end = durationEnd(k);
        if (end >= tokens.size() || tokens.at(end).kind != Kind::Word
            || tokens.at(end).typed.toLower() != QLatin1String("ago") || !opAt(end + 1))
            continue;
        QStringList typed;
        for (int d = k; d <= end; ++d)
            typed << tokens.at(d).typed;
        const Token day = fromToday(k, end, false, typed.join(QLatin1Char(' ')));
        tokens.remove(k + 1, end - k);
        tokens[k] = day;
    }

    // Parentheses around one date or word alone change nothing: "(heute)
    // + 3 Tage", "(2026-12-24) + 1 day" (pull request 5).
    for (int k = 1; k + 1 < tokens.size(); ++k) {
        const Token &t = tokens.at(k);
        if ((t.kind == Kind::Date || t.kind == Kind::Word) && tokens.at(k - 1).typed == QLatin1String("(")
            && tokens.at(k + 1).typed == QLatin1String(")")) {
            tokens.removeAt(k + 1);
            tokens.removeAt(k - 1);
            // The word is now at k - 1: look at it again, so a second pair
            // around it goes too ("((heute))").
            k = qMax(0, k - 2);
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
            } else if (const int weekday = weekdayOf(t.typed, false)) {
                t.kind = Kind::Date;
                t.date = weekdayFrom(today, weekday, 0);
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
            if (t.outOfRange) {
                r.error = DateCalc::longDate(QDate());
                return r;
            }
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
        bool compound = false; // "2026-11-13 + 3 days" for "in 3 Tagen"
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
            o.compound = !t.read.isEmpty();
            o.read = t.reference ? names.value(t.typed, t.typed)
                     : o.compound ? t.read
                                  : t.date.toString(Qt::ISODate);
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

    // A phrase counted from today is one date among others: in brackets.
    if (operands.size() > 1)
        for (Operand &o : operands)
            if (o.compound)
                o.read = QLatin1Char('(') + o.read + QLatin1Char(')');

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
    r.bareWord = tokens.size() == 1 && !tokens.first().reference && !tokens.first().phrase
                 && tokens.first().typed.at(0).isLetter();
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

bool countsFromToday(const QString &text, const QSet<QString> &names) {
    // A name of several words ("Freitag Termin") is taken out as a whole
    // first (CodeRabbit); a plain search, no expression per name, since
    // such names are few and a file may have thousands (re-audit F-006).
    QString part = text;
    for (const QString &name : names) {
        if (!name.contains(QLatin1Char(' ')))
            continue;
        for (qsizetype at = part.indexOf(name, 0, Qt::CaseInsensitive); at >= 0;
             at = part.indexOf(name, at + 1, Qt::CaseInsensitive)) {
            const bool startsWord = at == 0 || !(part.at(at - 1).isLetterOrNumber() || part.at(at - 1) == '_');
            const qsizetype end = at + name.size();
            const bool endsWord = end >= part.size() || !(part.at(end).isLetterOrNumber() || part.at(end) == '_');
            if (startsWord && endsWord)
                part.replace(at, name.size(), QString(name.size(), QLatin1Char(' ')));
        }
    }
    // Whole words only; the short weekdays only after "next", "last" or
    // "this", as evaluate() reads them.
    static const QRegularExpression words(
        QStringLiteral("(?<![\\p{L}\\p{N}_])(?:today|heute|tomorrow|morgen|yesterday|gestern|übermorgen|vorgestern|"
                       "montag|dienstag|mittwoch|donnerstag|freitag|samstag|sonnabend|sonntag|monday|tuesday|"
                       "wednesday|thursday|friday|saturday|sunday|ago|"
                       "(?:nächste[rn]?|kommende[rn]?|next|coming|letzte[rn]?|vorige[rn]?|vergangene[rn]?|last|"
                       "previous|diese[rn]?|this)\\s+(?:mo|di|mi|do|fr|sa|so|mon|tues?|wed|thu|thurs?|fri|sat|sun)"
                       ")(?![\\p{L}\\p{N}_])"
                       // "in 14 Tagen", "in 3Tagen": any amount, glued or not (review F-001).
                       "|(?<![\\p{L}\\p{N}_])(?:in|vor)\\s+\\d"),
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
    // A name the file defines stands for its own line, even when it is
    // spelled like a weekday (review F-005); only the words found are
    // looked up, so a long file stays quick (re-audit F-006).
    QRegularExpressionMatchIterator it = words.globalMatch(part);
    while (it.hasNext())
        if (!names.contains(it.next().captured().toLower()))
            return true;
    return false;
}

} // namespace NotepadDates
