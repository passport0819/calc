#include "aihelper.h"

#include "freetext.h"
#include "qalc.h"
#include "tls.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QHash>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <functional>

namespace Ai {

namespace {

// A placeholder as the model writes it back: "N12", not inside a word
// ("N1kg" still counts, "AN1" does not).
const QRegularExpression &placeholderPattern() {
    static const QRegularExpression re(QStringLiteral("(?<![\\p{L}\\p{Nd}_])N(\\d+)(?!\\d)"),
                                       QRegularExpression::UseUnicodePropertiesOption);
    return re;
}

// A name of the notepad as a whole word, in any case, the way the notepad
// finds it in a line.
QRegularExpression namePattern(const QString &name) {
    return QRegularExpression(
        QStringLiteral("(?<![\\p{L}\\p{Nd}_])%1(?![\\p{L}\\p{Nd}_])").arg(QRegularExpression::escape(name)),
        QRegularExpression::UseUnicodePropertiesOption | QRegularExpression::CaseInsensitiveOption);
}

bool isMinus(QChar c) {
    return c == QLatin1Char('-') || c == QChar(0x2212) || c == QChar(0x2013);
}

// True when the masked line has, ending at j, a unit or currency right
// after an amount: "N1 €", "N1€", "N1 Euro", "N1 kg", "(N1 + N2) EUR". A
// minus after it subtracts; "bis", "dann" or "Kontostand" are wording.
bool unitAfterAmount(const QString &line, int j) {
    int start = j;
    if (QChar::category(line.at(j).unicode()) == QChar::Symbol_Currency) {
        // one sign: "€", "$"
    } else {
        const auto unitChar = [](QChar c) {
            return c.isLetter() || c == QChar(0x00B2) || c == QChar(0x00B3) || c == QChar(0x00B0);
        };
        if (!unitChar(line.at(j)))
            return false;
        while (start > 0 && unitChar(line.at(start - 1)))
            --start;
    }
    int k = start - 1;
    while (k >= 0 && line.at(k).isSpace())
        --k;
    if (k < 0 || !(line.at(k).isDigit() || line.at(k) == QLatin1Char(')') || line.at(k) == QLatin1Char('%')))
        return false;
    // As calc reads it after a number: a unit or currency (also one without
    // a rate, or "Pfund" that asks which), not an operator or an unknown word.
    const FreeText::Translation t = FreeText::translate(QStringLiteral("1 ") + line.mid(start, j - start + 1));
    if (t.partial || (!t.unknownWord.isEmpty() && !t.currency))
        return false;
    const QString english = t.english.trimmed();
    return english.startsWith(QLatin1String("1 ")) && !english.mid(2).trimmed().isEmpty();
}

// The word or sign that unitAfterAmount() found to end at j is money.
bool moneyAt(const QString &line, int j) {
    if (QChar::category(line.at(j).unicode()) == QChar::Symbol_Currency)
        return true;
    int start = j;
    while (start > 0 && line.at(start - 1).isLetter())
        --start;
    const FreeText::Translation t = FreeText::translate(QStringLiteral("1 ") + line.mid(start, j - start + 1));
    if (t.currency)
        return true; // one without a rate
    if (t.partial || !t.unknownWord.isEmpty() || !t.questions.isEmpty())
        return false;
    return Qalc::instance().evaluate(QStringLiteral("%1 to EUR").arg(t.english.trimmed())).ok;
}

// The terms of the expression's top-level sum: "N1 - N1 / (1 + N2%)" has
// two, "(N1 + N2%) / 100" one. A conversion ("to USD") belongs to the last.
// A sign ("N1 / 100 * -N2%") is part of its term, not the start of one.
QStringList topLevelTerms(const QString &expression) {
    QStringList terms;
    int depth = 0, start = 0;
    QChar last; // the last character that is not a space
    for (int i = 0; i < expression.size(); ++i) {
        const QChar c = expression.at(i);
        if (c == QLatin1Char('('))
            ++depth;
        else if (c == QLatin1Char(')'))
            depth = qMax(0, depth - 1);
        else if (depth == 0 && (c == QLatin1Char('+') || isMinus(c))
                 && (last.isLetterOrNumber() || last == QLatin1Char(')') || last == QLatin1Char('%'))) {
            terms << expression.mid(start, i - start);
            start = i + 1;
        }
        if (!c.isSpace())
            last = c;
    }
    terms << expression.mid(start);
    return terms;
}

// The unit calc writes for a word after a number ("Kilometer" is "km",
// "Jahre" is "year", "Euro" is "EUR"), or empty when calc reads no unit of
// its own there: an operator or conversion word ("to", "x"), an unknown
// word ("Stück"), one that asks back ("Pfund") or a currency without rate.
QString unitOf(const QString &word) {
    const FreeText::Translation t = FreeText::translate(QStringLiteral("1 ") + word);
    const QString english = t.english.trimmed();
    if (t.partial || t.currency || !t.unknownWord.isEmpty() || !t.questions.isEmpty()
        || !english.startsWith(QLatin1String("1 ")))
        return {};
    return english.mid(2).trimmed();
}

bool isTimeUnit(const QString &unit) {
    return !unit.isEmpty() && Qalc::instance().sameKind(unit, QStringLiteral("s"));
}

// "year", "Jahr", "Jahre", "YEAR": what calc reads as the year.
bool isYear(const QString &word) {
    return word.compare(QLatin1String("yr"), Qt::CaseInsensitive) == 0 || unitOf(word) == QLatin1String("year");
}

// True when calc reads unit as a unit that is no money: it calculates
// "1 <unit>" with a unit and cannot convert that to euros ("kWh", "MWh",
// "m^3", "GiB", "km/h"). A currency, a price ("EUR/kg") converts or
// fails otherwise; anything calc could not settle counts as money.
bool noMoney(const QString &unit) {
    if (unit.isEmpty())
        return false;
    const Qalc::Result amount = Qalc::instance().evaluate(QStringLiteral("1 ") + unit);
    if (!amount.ok || !amount.hasUnit)
        return false;
    const Qalc::Result euros = Qalc::instance().evaluate(QStringLiteral("1 %1 to EUR").arg(unit));
    return !euros.ok && euros.error.startsWith(QLatin1String("Cannot convert"));
}

// The answer with every operator and function calc reads as a word or
// another sign (FreeText::translate: "durch", "geteilt durch", "÷", ":",
// "mal", "×", "minus", "−", "hoch", "**", "Betrag") written as the symbol
// the checks below look for, so no spelling slips past them (audit R06).
// Only for the checks: what is calculated stays as the model wrote it.
QString symbolic(QString expression) {
    const auto word = [](const char *alternatives) {
        return QRegularExpression(QStringLiteral("(?<![\\p{L}\\p{N}_])(?:%1)(?![\\p{L}\\p{N}_])").arg(QLatin1String(alternatives)),
                                  QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
    };
    static const QRegularExpression divide = word("(?:geteilt|dividiert|divided)(?:\\s+(?:durch|by))?|durch");
    static const QRegularExpression times = word("(?:multipliziert|multiplied)(?:\\s+(?:mit|by))?|mal|times");
    static const QRegularExpression minus = word("minus|weniger");
    static const QRegularExpression plus = word("plus|und");
    static const QRegularExpression power = word("hoch");
    static const QRegularExpression absolute = word("betrag");
    expression.replace(divide, QStringLiteral("/"));
    expression.replace(times, QStringLiteral("*"));
    expression.replace(minus, QStringLiteral("-"));
    expression.replace(plus, QStringLiteral("+"));
    expression.replace(power, QStringLiteral("^"));
    expression.replace(absolute, QStringLiteral("abs"));
    expression.replace(QStringLiteral("**"), QStringLiteral("^"));
    for (const QChar c : {QChar(0x00F7), QChar(u':')})
        expression.replace(c, QLatin1Char('/'));
    for (const QChar c : {QChar(0x00D7), QChar(0x00B7), QChar(0x22C5)})
        expression.replace(c, QLatin1Char('*'));
    for (const QChar c : {QChar(0x2212), QChar(0x2013)})
        expression.replace(c, QLatin1Char('-'));
    return expression;
}

// A percent divided by 100 a second time in the same product.
bool percentTwice(const QString &written) {
    const QString expression = symbolic(written);
    // "100%" is 1: a model that writes it meant "* 100" ("(N2 - N1) / N1 * 100%").
    static const QRegularExpression hundredPercent(QStringLiteral("(?<![\\d.])100\\s*(?:%|(?:percent|pct|prozent)\\b)"),
                                                   QRegularExpression::CaseInsensitiveOption);
    if (expression.contains(hundredPercent))
        return true;
    static const QRegularExpression percent(QStringLiteral("%|\\b(?:percent|pct|prozent)\\b"),
                                            QRegularExpression::CaseInsensitiveOption);
    // "/ 100", "/ (100 + N1)", "* 0.01", "* .01"; the word after the 100
    // is captured.
    static const QRegularExpression hundredth(
        QStringLiteral("/\\s*\\(?\\s*100(?![\\d.])\\s*([\\p{L}_µ][\\p{L}\\p{N}_²³]*)?|\\*\\s*\\(?\\s*0?\\.01(?!\\d)"),
        QRegularExpression::UseUnicodePropertiesOption);
    // Only a price or amount per hundred units is no hundredth: "N2 EUR /
    // 100 g", "/ 100 ml", "/ 100 km". The 100 is followed by a mass, volume
    // or length calc knows, and what is divided is no percent ("N1% / 100
    // kg" divides the percent). A conversion word, a constant, a currency,
    // a word calc does not know ("Stück") or anything else after the 100
    // leaves it a hundredth ("/ 100 to EUR", "/ 100 e").
    static const QRegularExpression percentBefore(QStringLiteral("(?:%|\\b(?:percent|pct|prozent))[\\s)]*$"),
                                                  QRegularExpression::CaseInsensitiveOption);
    const auto perHundredUnits = [](const QString &term, const QRegularExpressionMatch &m) {
        if (term.at(m.capturedStart()) != QLatin1Char('/'))
            return false;
        const QString unit = unitOf(m.captured(1));
        if (unit.isEmpty() || term.left(m.capturedStart()).contains(percentBefore))
            return false;
        Qalc &q = Qalc::instance();
        return q.sameKind(unit, QStringLiteral("kg")) || q.sameKind(unit, QStringLiteral("L"))
               || q.sameKind(unit, QStringLiteral("m"));
    };
    for (const QString &term : topLevelTerms(expression)) {
        if (!term.contains(percent))
            continue;
        QRegularExpressionMatchIterator it = hundredth.globalMatch(term);
        while (it.hasNext()) {
            if (!perHundredUnits(term, it.next()))
                return true;
        }
    }
    return false;
}

// The term with only its units of time (times) or only its other units as
// calc's English; everything else is 1, every placeholder a number of its
// own. Empty when calc cannot read it.
QString unitsOf(QString term, bool times) {
    int from = 0;
    for (;;) {
        const QRegularExpressionMatch m = placeholderPattern().match(term, from);
        if (!m.hasMatch())
            break;
        const QString number = QString::number(2.1 + 1.6 * m.captured(1).toInt());
        term.replace(m.capturedStart(), m.capturedLength(), number);
        from = int(m.capturedStart() + number.size());
    }
    static const QSet<QString> functions{"sqrt", "cbrt", "round", "abs", "ln", "log10", "sin", "cos", "tan", "pi", "e",
                                         "percent", "pct", "prozent", "per", "pro", "wurzel", "hoch", "squared"};
    static const QRegularExpression word(QStringLiteral("\\p{Sc}|(?<!\\d)[\\p{L}_°µ][\\p{L}\\p{N}_²³]*|(?<=\\d)[\\p{L}_°µ][\\p{L}_²³]*"),
                                         QRegularExpression::UseUnicodePropertiesOption);
    QList<QPair<int, int>> drop;
    QRegularExpressionMatchIterator it = word.globalMatch(term);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        QString w = m.captured();
        while (w.endsWith(QChar(0x00B2)) || w.endsWith(QChar(0x00B3)))
            w.chop(1); // the exponent stays
        if (functions.contains(w.toLower()) || isTimeUnit(unitOf(w)) == times)
            continue;
        drop << qMakePair(int(m.capturedStart()), int(w.size()));
    }
    for (int i = int(drop.size()) - 1; i >= 0; --i) {
        int b = drop.at(i).first - 1;
        while (b >= 0 && term.at(b).isSpace())
            --b;
        const bool operand = b >= 0
                             && (term.at(b).isLetterOrNumber() || term.at(b) == QLatin1Char(')') || term.at(b) == QLatin1Char('%')
                                 || QChar::category(term.at(b).unicode()) == QChar::Symbol_Currency);
        term.replace(drop.at(i).first, drop.at(i).second, operand ? QStringLiteral(" * 1 ") : QStringLiteral(" 1 "));
    }
    const FreeText::Translation t = FreeText::translate(term);
    return t.unknownWord.isEmpty() && t.questions.isEmpty() && !t.partial ? t.english.trimmed() : QString();
}

// The units of the term other than time do not cancel ("km / km", "kWh / J").
bool unitStays(const QString &term) {
    const QString english = unitsOf(term, false);
    if (english.isEmpty())
        return false;
    const Qalc::Result r = Qalc::instance().evaluate(english);
    return r.ok && r.hasUnit;
}

// The units of time in the term cancel out exactly: a year it is divided
// by is taken back ("/ year * N2 month"), and what takes it back is not
// divided by itself again ("/ year * s / s") or taken twice ("/ year *
// month * month" is a time, "/ year * year * year" a year). The term's
// times alone come to a plain number.
bool timeCancels(const QString &term) {
    const QString english = unitsOf(term, true);
    if (english.isEmpty())
        return false;
    const Qalc::Result r = Qalc::instance().evaluate(english);
    return r.ok && !r.hasUnit;
}

// The term names a year and calc reads its times alone as a time to a
// negative power, whatever the spelling: "/ (N3) year" (calc reads it as
// "/ (N3 year)"), "* year^-1", "* (N3 year)^-1". Decided by libqalculate:
// the times times 1 s, 1 s², 1 s³ come to a plain number.
bool dividedByYear(const QString &term) {
    static const QRegularExpression word(QStringLiteral("[\\p{L}_][\\p{L}\\p{N}_]*"),
                                         QRegularExpression::UseUnicodePropertiesOption);
    bool year = false;
    QRegularExpressionMatchIterator it = word.globalMatch(term);
    while (it.hasNext() && !year)
        year = isYear(it.next().captured());
    if (!year)
        return false;
    const QString english = unitsOf(term, true);
    if (english.isEmpty())
        return false;
    for (int power = 1; power <= 3; ++power) {
        const Qalc::Result r = Qalc::instance().evaluate(QStringLiteral("(%1) * (1 s)^%2").arg(english).arg(power));
        if (r.ok && !r.hasUnit)
            return true;
    }
    return false;
}

// True when every word of a term is clearly not money and at least one is a
// unit: "N1 km", "N1 kWh * N2", "N1 MWh", "N1 m³", but not "N1 EUR",
// "N1 Euro", "N1 eur", "N1 €", "N2 * N1%" (no unit: the money may be in the
// number) or "Kapital * N1%" (a name may hold money). What is no money is
// what calc reads as a unit that is no currency (noMoney). Placeholders,
// numbers, functions, constants, percent and times say nothing either way.
bool clearlyNoMoney(QString term) {
    term.replace(placeholderPattern(), QStringLiteral(" "));
    static const QRegularExpression currencySign(QStringLiteral("\\p{Sc}"), QRegularExpression::UseUnicodePropertiesOption);
    if (term.contains(currencySign))
        return false;
    static const QSet<QString> neutral{"sqrt", "cbrt", "round", "abs", "ln", "log10", "sin", "cos", "tan", "pi", "e",
                                       "percent", "pct", "prozent", "per", "pro"};
    // Words that FreeText reads as a mass but a sentence may mean as money.
    static const QSet<QString> moneyToo{"pound", "pounds", "pfund", "pfd"};
    static const QRegularExpression word(QStringLiteral("[\\p{L}_°µ][\\p{L}\\p{N}_²³]*"),
                                         QRegularExpression::UseUnicodePropertiesOption);
    bool unit = false;
    QRegularExpressionMatchIterator it = word.globalMatch(term);
    while (it.hasNext()) {
        const QString w = it.next().captured();
        if (neutral.contains(w.toLower()))
            continue;
        if (moneyToo.contains(w.toLower()))
            return false;
        const QString u = unitOf(w);
        if (isTimeUnit(u))
            continue;
        if (!noMoney(u))
            return false;
        unit = true;
    }
    return unit;
}

// Blanks every divisor in parentheses ("/ (N1 month)", "/ (year * N3
// month)"): what stands in one divides and takes nothing back. *year: one
// of them holds the year.
QString withoutDivisors(QString term, bool *year) {
    static const QRegularExpression word(QStringLiteral("[\\p{L}_][\\p{L}\\p{N}_]*"),
                                         QRegularExpression::UseUnicodePropertiesOption);
    for (int i = 0; i < term.size(); ++i) {
        if (term.at(i) != QLatin1Char('/'))
            continue;
        int open = i + 1;
        while (open < term.size() && term.at(open).isSpace())
            ++open;
        if (open >= term.size() || term.at(open) != QLatin1Char('('))
            continue;
        int depth = 0, end = open;
        for (; end < term.size(); ++end) {
            if (term.at(end) == QLatin1Char('('))
                ++depth;
            else if (term.at(end) == QLatin1Char(')') && --depth == 0)
                break;
        }
        QRegularExpressionMatchIterator words = word.globalMatch(term.mid(open, end - open));
        while (words.hasNext() && !*year)
            *year = isYear(words.next().captured());
        for (int k = i; k <= end && k < term.size(); ++k)
            term[k] = QLatin1Char(' ');
    }
    return term;
}

// Money divided by a year that nothing takes back: "N1 EUR * N2% / 1 year"
// is money per year where the line asked for money. The year in any
// spelling calc reads ("year", "Year", "Jahr", "Jahre", "per Jahr"). A
// time multiplied in the same product outside the divisor ("N1 EUR / 1
// year * N2 month", "N1 EUR * N2% * N3 Monate / Jahr") takes it back; one
// inside the divisor ("/ (year * N3 month)") does not. A conversion to a
// unit that is no currency ("to EUR/month", "to kW") is right or refused
// by calc. How the money is spelled does not matter: only an amount that
// is clearly no money ("N1 km / 1 year", "N1 MWh / Jahr") may be divided
// by a year (clearlyNoMoney).
bool moneyPerYear(const QString &written) {
    const QString expression = symbolic(written);
    static const QRegularExpression to(QStringLiteral("\\bto\\b"));
    QString calculated = expression, target;
    const QRegularExpressionMatch conversion = to.match(expression);
    if (conversion.hasMatch()) {
        calculated = expression.left(conversion.capturedStart());
        target = expression.mid(conversion.capturedEnd()).trimmed();
    }
    if (!target.isEmpty() && noMoney(unitOf(target)))
        return false;
    // "per" and "pro" divide like "/".
    static const QRegularExpression perWord(QStringLiteral("\\b(?:per|pro)\\b"), QRegularExpression::CaseInsensitiveOption);
    // "/ year", "/ 1 Jahr", and with any number or placeholder before the
    // year, "/ N3 year", "/ 2 Jahre", which divides like "/ (N3 year)".
    static const QRegularExpression divisor(
        QStringLiteral("/\\s*(?:(?:N\\d+|\\d+(?:[.,]\\d+)?)\\s*)?([\\p{L}_][\\p{L}\\p{N}_]*)"),
        QRegularExpression::UseUnicodePropertiesOption);
    // A time that multiplies, at the start of the product or after "*",
    // maybe inside parentheses: "* N3 month", "* (N3 month / 1 year)",
    // "N3 d * ...".
    static const QRegularExpression timesWord(
        QStringLiteral("(?:^|\\*)\\s*\\(*\\s*(?:N\\d+|\\d+(?:\\.\\d+)?)?\\s*([\\p{L}_][\\p{L}\\p{N}_]*)"),
        QRegularExpression::UseUnicodePropertiesOption);
    for (QString term : topLevelTerms(calculated)) {
        term.replace(perWord, QStringLiteral("/  ")); // as long as "per"
        // The year's divisors go, "/ 1 Jahr" and all a "/ (...)" holds;
        // what is left is multiplied.
        bool year = false;
        QString rest = term;
        QRegularExpressionMatchIterator it = divisor.globalMatch(term);
        while (it.hasNext()) {
            const QRegularExpressionMatch m = it.next();
            if (isYear(m.captured(1))) {
                year = true;
                rest.replace(m.capturedStart(), m.capturedLength(), QString(m.capturedLength(), QLatin1Char(' ')));
            }
        }
        rest = withoutDivisors(rest, &year);
        // A year the patterns above miss: "/ (N3) year", "* year^-1".
        if (!year)
            year = dividedByYear(term);
        if (!year)
            continue;
        bool takenBack = false;
        QRegularExpressionMatchIterator times = timesWord.globalMatch(rest);
        while (times.hasNext() && !takenBack)
            takenBack = isTimeUnit(unitOf(times.next().captured(1)));
        // A unit that cancels ("* s / s", "* km / km") says nothing.
        if (takenBack && timeCancels(term))
            continue;
        if (!clearlyNoMoney(rest) || !unitStays(term))
            return true;
    }
    return false;
}


// A German number below 100 in one word, as plain letters ("fuenf"):
// "ein", "zwoelf", "dreiundzwanzig"; -1 for any other word.
int germanBelowHundred(const QString &w) {
    static const QHash<QString, int> units{{"ein", 1},    {"eins", 1},  {"zwei", 2},   {"zwo", 2},  {"drei", 3}, {"vier", 4},
                                           {"fuenf", 5},  {"sechs", 6}, {"sieben", 7}, {"acht", 8}, {"neun", 9}};
    static const QHash<QString, int> teens{{"zehn", 10},     {"elf", 11},      {"zwoelf", 12},   {"dreizehn", 13},
                                           {"vierzehn", 14}, {"fuenfzehn", 15}, {"sechzehn", 16}, {"siebzehn", 17},
                                           {"achtzehn", 18}, {"neunzehn", 19}};
    static const QHash<QString, int> tens{{"zwanzig", 20}, {"dreissig", 30}, {"vierzig", 40}, {"fuenfzig", 50},
                                          {"sechzig", 60}, {"siebzig", 70},  {"achtzig", 80}, {"neunzig", 90}};
    for (const auto *list : {&units, &teens, &tens})
        if (const auto it = list->constFind(w); it != list->cend())
            return it.value();
    const int und = int(w.indexOf(QLatin1String("und")));
    if (und <= 0)
        return -1;
    const QString unit = w.left(und);
    const int ten = tens.value(w.mid(und + 3), 0);
    return ten && units.contains(unit) && unit != QLatin1String("eins") ? units.value(unit) + ten : -1;
}

// Up to 999, and the hundreds of years and prices ("neunzehnhundertneunzig").
int germanHundreds(const QString &w) {
    const int at = int(w.indexOf(QLatin1String("hundert")));
    if (at < 0)
        return germanBelowHundred(w);
    const QString before = w.left(at);
    const int hundreds = before.isEmpty() ? 1 : germanBelowHundred(before);
    if (hundreds < 1 || hundreds > 19 || hundreds == 10 || before == QLatin1String("eins"))
        return -1;
    QString rest = w.mid(at + 7);
    if (rest.isEmpty())
        return hundreds * 100;
    if (rest.startsWith(QLatin1String("und")))
        rest = rest.mid(3);
    const int r = germanBelowHundred(rest);
    return r < 1 ? -1 : hundreds * 100 + r;
}

// The number one German word writes, below a million; -1 when it is none.
// "ein" alone is the article.
int germanNumber(const QString &w) {
    if (w == QLatin1String("null"))
        return 0;
    if (w == QLatin1String("ein"))
        return -1;
    const int at = int(w.indexOf(QLatin1String("tausend")));
    if (at < 0)
        return germanHundreds(w);
    const QString before = w.left(at);
    const int thousands = before.isEmpty() ? 1 : germanHundreds(before);
    if (thousands < 1 || thousands > 999 || before == QLatin1String("eins"))
        return -1;
    QString rest = w.mid(at + 7);
    if (rest.isEmpty())
        return thousands * 1000;
    if (rest.startsWith(QLatin1String("und")))
        rest = rest.mid(3);
    const int r = germanHundreds(rest);
    return r < 1 || r > 999 ? -1 : thousands * 1000 + r;
}

// An English number word on its own ("seven", "hundred"); 0 for "zero",
// -1 for any other word.
int englishWord(const QString &w) {
    static const QHash<QString, int> values{
        {"zero", 0},      {"one", 1},       {"two", 2},        {"three", 3},     {"four", 4},     {"five", 5},
        {"six", 6},       {"seven", 7},     {"eight", 8},      {"nine", 9},      {"ten", 10},     {"eleven", 11},
        {"twelve", 12},   {"thirteen", 13}, {"fourteen", 14},  {"fifteen", 15},  {"sixteen", 16}, {"seventeen", 17},
        {"eighteen", 18}, {"nineteen", 19}, {"twenty", 20},    {"thirty", 30},   {"forty", 40},   {"fourty", 40},
        {"fifty", 50},    {"sixty", 60},    {"seventy", 70},   {"eighty", 80},   {"ninety", 90},  {"hundred", 100},
        {"thousand", 1000}};
    return values.value(w, -1);
}

// The number the words write together ("two hundred and five", "twenty
// three"); -1 when they are not one number.
int englishNumber(const QStringList &words) {
    int i = 0;
    const auto value = [&](int at) { return at < words.size() ? englishWord(words.at(at)) : -1; };
    const auto skipAnd = [&] {
        if (i + 1 < words.size() && words.at(i) == QLatin1String("and"))
            ++i;
    };
    const auto belowHundred = [&]() -> int {
        const int v = value(i);
        if (v < 1 || v > 90)
            return -1;
        ++i;
        const int unit = value(i);
        if (v >= 20 && unit >= 1 && unit <= 9) {
            ++i;
            return v + unit;
        }
        return v;
    };
    const auto hundreds = [&]() -> int {
        int v = value(i) == 100 ? 1 : belowHundred();
        if (v < 0)
            return -1;
        if (value(i) != 100)
            return v;
        if (v > 19)
            return -1;
        ++i;
        v *= 100;
        const int mark = i;
        skipAnd();
        const int rest = belowHundred();
        if (rest < 0)
            i = mark;
        return rest < 0 ? v : v + rest;
    };
    if (words.size() == 1 && value(0) == 0)
        return 0;
    int v = value(0) == 1000 ? 1 : hundreds();
    if (v < 0)
        return -1;
    if (value(i) == 1000 && v <= 999) {
        ++i;
        v *= 1000;
        const int mark = i;
        skipAnd();
        const int rest = hundreds();
        if (rest > 999)
            return -1;
        if (rest < 0)
            i = mark;
        else
            v += rest;
    }
    return i == words.size() ? v : -1;
}

// The number and a half one German word writes, as plain letters: "2.5" for
// "zweieinhalb" and "zweiundeinhalb", "1.5" for "eineinhalb" and
// "anderthalb", "2500" for "zweieinhalbtausend"; empty for any other word.
QString germanHalves(const QString &w) {
    QString base = w;
    const bool thousands = base.endsWith(QLatin1String("tausend"));
    if (thousands)
        base.chop(7);
    int whole = base == QLatin1String("anderthalb") ? 1 : -1;
    if (base.endsWith(QLatin1String("einhalb"))) {
        base.chop(7);
        if (base.endsWith(QLatin1String("und")))
            base.chop(3);
        whole = base == QLatin1String("ein") ? 1 : base == QLatin1String("eins") ? -1 : germanNumber(base);
    }
    if (whole < 1 || whole > 99)
        return {};
    return thousands ? QString::number(whole * 1000 + 500) : QString::number(whole) + QStringLiteral(".5");
}

// The count in "dreimal"; -1 for any other word. "einmal" is no count,
// "hundertmal" may mean often.
int germanCount(const QString &w) {
    const int count = w.endsWith(QLatin1String("mal")) ? germanNumber(w.chopped(3)) : -1;
    return count >= 2 && count <= 99 ? count : -1;
}

// True when a word, as plain letters, writes a number in any form the
// line's number words take: "drei", "seven", "dreimal", "zweieinhalb",
// "twenty-three", "fuenf-zwanzig". "ein" and "einmal" are wording.
bool numberLike(const QString &plain) {
    if (germanNumber(plain) >= 0 || englishWord(plain) >= 0 || germanCount(plain) >= 0 || !germanHalves(plain).isEmpty())
        return true;
    const QStringList parts = plain.split(QLatin1Char('-'));
    return parts.size() > 1 && std::all_of(parts.cbegin(), parts.cend(), [](const QString &p) {
               return germanNumber(p) >= 0 || englishWord(p) >= 0;
           });
}

struct NumberWord {
    int start;
    int length;
    QString numeral; // "30" for "dreißig"
};

// The numbers a line writes as words, German or English. Narrow on purpose:
// a word that may mean anything else ("ein", "die Elf", "Mehl sieben",
// "halb drei", "ein paar hundert") or is part of a longer word stays
// wording. A number word that is a number but cannot be read as one here
// sets *unread: beside another number ("5 hundert", "zwei Komma fünf",
// "zehn zwanzig", "fünf und zwanzig"), glued to a sign ("zwei,fünf",
// "zwei/drei") or only numbers joined by a hyphen ("zwei-drei"). Such a
// line is never sent (clean()), so no number word leaves as typed. A count
// ("dreimal") ends its number: "dreimal fünf" is two, 3 and 5. digits: the
// numbers in digits; names: names of the notepad in the line, which stay
// as they are.
QList<NumberWord> numberWords(const QString &line, const QList<QPair<int, int>> &digits, const QStringList &names,
                              bool *unread) {
    // Every word of the line, with what it may be.
    struct Word {
        int start;
        int end;
        QString plain;         // lower case, "ß" and umlauts in letters
        bool capital = false;
        // Written as a word of its kind may be: small, in capitals, or with
        // a capital first letter; AsNoun is that capital in the middle of a
        // sentence ("eine Vier in Mathe").
        enum { Mixed, AsNoun, Plain } written = Mixed;
        bool free = false;     // no part of a longer word, a decimal number or a range
        bool named = false;    // part of a name of the notepad
        int german = -1;       // its German number
        int englishParts = 0;  // how many English number words it holds
        QString suffixed;      // "2.5" for "zweieinhalb", "3" for "dreimal"
        int suffix = 0;        // the letters of "mal" that stay
    };
    const auto isSpaceOr = [&line](int at, const QString &characters) {
        return at < 0 || at >= line.size() || line.at(at).isSpace() || characters.contains(line.at(at));
    };
    QList<QPair<int, int>> taken; // the names, from-to
    for (const QString &name : names) {
        if (name.trimmed().isEmpty())
            continue;
        QRegularExpressionMatchIterator it = namePattern(name.trimmed()).globalMatch(line);
        while (it.hasNext()) {
            const QRegularExpressionMatch m = it.next();
            taken << qMakePair(int(m.capturedStart()), int(m.capturedEnd()));
        }
    }
    static const QRegularExpression wordPattern(QStringLiteral("[\\p{L}\\p{M}]+(?:-[\\p{L}\\p{M}]+)*"),
                                                QRegularExpression::UseUnicodePropertiesOption);
    QList<Word> all;
    QRegularExpressionMatchIterator it = wordPattern.globalMatch(line);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        Word w;
        w.start = int(m.capturedStart());
        w.end = int(m.capturedEnd());
        const QString typed = m.captured().normalized(QString::NormalizationForm_C);
        w.plain = typed.toLower();
        w.plain.replace(QChar(0x00DF), QLatin1String("ss")).replace(QChar(0x00E4), QLatin1String("ae"));
        w.plain.replace(QChar(0x00F6), QLatin1String("oe")).replace(QChar(0x00FC), QLatin1String("ue"));
        // Where a sentence starts: the line, after ".", ":" and the like,
        // after a list's dash.
        int before = w.start - 1;
        while (before >= 0 && (line.at(before).isSpace() || QStringLiteral("(\"„“»«'").contains(line.at(before))))
            --before;
        const bool first = before < 0 || QStringLiteral(".!?:;").contains(line.at(before))
                           || (before == 0 && (isMinus(line.at(0)) || QStringLiteral("*•").contains(line.at(0))));
        w.capital = typed.at(0).isUpper();
        const bool capitals = typed.size() > 1 && std::none_of(typed.cbegin(), typed.cend(), [](QChar c) {
                                  return c.isLower() && c.unicode() != 0x00DF; // "DREIßIG"
                              });
        const QStringList typedParts = typed.split(QLatin1Char('-')); // "Twenty-Three"
        const bool titled = std::all_of(typedParts.cbegin(), typedParts.cend(),
                                        [](const QString &t) { return t.mid(1) == t.mid(1).toLower(); });
        if (capitals || (titled && (first || typed == typed.toLower())))
            w.written = Word::Plain;
        else if (titled)
            w.written = Word::AsNoun;
        // Alone: no part of a longer word, a decimal number or a range.
        static const QString open = QStringLiteral("([\"'„“»«+*×·=~≈<>€$£");
        const bool signBefore = w.start > 0 && isMinus(line.at(w.start - 1)) && isSpaceOr(w.start - 2, QStringLiteral("("));
        const bool leftFree = isSpaceOr(w.start - 1, open) || signBefore;
        static const QString close = QStringLiteral(")]\"“”»«%€$£+*×·=;?!");
        const bool rightFree = isSpaceOr(w.end, close)
                               || (QStringLiteral(".,:…").contains(line.at(w.end)) && isSpaceOr(w.end + 1, QStringLiteral(")\"“”")));
        w.free = leftFree && rightFree;
        w.named = std::any_of(taken.cbegin(), taken.cend(),
                              [&w](const QPair<int, int> &t) { return w.start < t.second && t.first < w.end; });
        all << w;
    }
    const auto isNumber = [&all](int i) {
        return i >= 0 && i < all.size() && (all.at(i).german >= 0 || all.at(i).englishParts > 0 || !all.at(i).suffixed.isEmpty());
    };
    // Only space between word i and the next.
    const auto joined = [&](int i) {
        return i >= 0 && i + 1 < all.size()
               && line.mid(all.at(i).end, all.at(i + 1).start - all.at(i).end).trimmed().isEmpty();
    };
    const auto wordAt = [&all](int i) { return i >= 0 && i < all.size() ? all.at(i).plain : QString(); };
    // The word right before or after, with only space between.
    const auto previous = [&](int i) { return joined(i - 1) ? wordAt(i - 1) : QString(); };
    const auto next = [&](int i) { return joined(i) ? wordAt(i + 1) : QString(); };
    const auto lineHas = [&all](const QSet<QString> &words) {
        return std::any_of(all.cbegin(), all.cend(), [&words](const Word &w) { return words.contains(w.plain); });
    };
    const auto digitsEndAt = [&](int at) {
        return std::any_of(digits.cbegin(), digits.cend(), [&](const QPair<int, int> &d) {
            const int end = d.first + d.second;
            return end <= at && line.mid(end, at - end).trimmed().isEmpty();
        });
    };
    const auto digitsStartAt = [&](int at) {
        return std::any_of(digits.cbegin(), digits.cend(), [&](const QPair<int, int> &d) {
            return d.first >= at && line.mid(at, d.first - at).trimmed().isEmpty();
        });
    };
    static const QSet<QString> halves{"halb", "viertel", "dreiviertel", "half", "quarter", "kurz"};
    static const QSet<QString> clock{"vor", "nach", "past"};
    static const QSet<QString> point{"komma", "punkt", "point"};
    static const QSet<QString> vague{"paar",  "einige", "mehrere", "viele", "wenige", "etliche", "zig", "few",
                                     "several", "some", "many",   "couple", "vom"};
    static const QSet<QString> operatorBefore{"plus", "minus", "mal", "durch", "hoch", "times"};
    static const QSet<QString> operatorAfter{"plus",  "minus",   "mal",        "durch", "geteilt", "hoch",
                                             "times", "divided", "multiplied"};
    static const QSet<QString> measure{"prozent", "percent", "euro", "euros", "dollar", "dollars", "cent", "cents", "grad", "degrees"};
    static const QSet<QString> round{"hundert", "tausend", "hundred", "thousand"};
    // An amount goes on right after word i: a unit, a currency or a percent
    // ("Vier Stunden", "Zehn %", not "Vier in Mathe"), or the hundreds and
    // thousands it counts ("Acht Hundert Euro").
    const auto counts = [&](int i) {
        int right = all.at(i).end;
        while (right < line.size() && line.at(right).isSpace())
            ++right;
        if (right < line.size() && QStringLiteral("%€$£¥").contains(line.at(right)))
            return true;
        const QString after = next(i);
        if (after.isEmpty() || measure.contains(after))
            return !after.isEmpty();
        if (round.contains(after))
            return isNumber(i + 1);
        const Word &unit = all.at(i + 1);
        return after != QLatin1String("in") && !unitOf(line.mid(unit.start, unit.end - unit.start)).isEmpty();
    };
    // Which words are numbers, the last first: whether one written as a noun
    // is depends on what follows it.
    for (int i = int(all.size()) - 1; i >= 0; --i) {
        Word &w = all[i];
        if (w.named || w.written == Word::Mixed || !numberLike(w.plain))
            continue;
        // "die Elf", "eine Vier in Mathe": a noun, unless an amount goes on
        // after it. No noun is spelled like a number above twelve.
        const int small = qMax(germanNumber(w.plain), englishWord(w.plain));
        if (w.written == Word::AsNoun && small >= 0 && small <= 12 && !counts(i))
            continue;
        if (!w.free) {
            // A number word glued to a sign or a digit: "zwei,fünf",
            // "zwei/drei", "5-drei", "dreimal/2", "twenty-three/2".
            *unread = true;
            continue;
        }
        w.german = germanNumber(w.plain);
        if (w.german >= 0)
            continue;
        // "dreimal" is "3mal", "zweieinhalb" 2.5.
        w.suffixed = germanHalves(w.plain);
        if (const int count = germanCount(w.plain); count >= 0) {
            w.suffixed = QString::number(count);
            w.suffix = 3;
        }
        const QStringList parts = w.plain.split(QLatin1Char('-'));
        if (std::all_of(parts.cbegin(), parts.cend(), [](const QString &p) { return englishWord(p) >= 0; })
            && (parts.size() == 1 || (parts.size() == 2 && englishNumber(parts) > 20 && englishNumber(parts) < 100)))
            w.englishParts = int(parts.size());
        // Numbers joined by a hyphen and no number together: "zwei-drei",
        // "two-three".
        if (parts.size() > 1 && w.englishParts == 0)
            *unread = true;
    }
    // A number that cannot be read safely here: the line stays home.
    const auto unsafe = [unread]() {
        *unread = true;
        return QString();
    };
    // What may stand beside the words first to last, and their number.
    const auto accepted = [&](int first, int last) -> QString {
        const int from = all.at(first).start, to = all.at(last).end;
        const QString before = previous(first), after = next(last);
        if (digitsEndAt(from) || (all.at(last).suffix == 0 && digitsStartAt(to)))
            return unsafe(); // "5 hundert", "zwei 500 Euro Scheine", but "dreimal 5"
        // Only the clock time or the vague amount itself is wording; a
        // number word beside it ("halb drei fünf Euro") is no part of it
        // and cannot be told apart from it safely: the line stays here.
        const auto wording = [&](bool alone) { return alone ? QString() : unsafe(); };
        if (halves.contains(before))
            return wording(first == last); // "halb drei", a clock time
        if (point.contains(before) || point.contains(after))
            return unsafe(); // "zwei Komma fünf"
        // Clock times and "fünf vor zwölf", "ten to five".
        const bool to2 = !lineHas({QStringLiteral("from")});
        const auto clockWord = [&](const QString &w) { return clock.contains(w) || (to2 && w == QLatin1String("to")); };
        if (clockWord(after) && joined(last + 1) && (isNumber(last + 2) || digitsStartAt(all.at(last + 1).end)))
            return wording(first == last);
        if (clockWord(before) && first >= 2 && joined(first - 2)
            && (isNumber(first - 2) || halves.contains(wordAt(first - 2))))
            return wording(first == last);
        if (clockWord(before) && digitsEndAt(all.at(first - 1).start))
            return wording(first == last);
        QStringList words;
        for (int i = first; i <= last; ++i)
            words << all.at(i).plain.split(QLatin1Char('-'));
        // "ein paar hundert", "a couple of hundred", "ein paar hundert
        // tausend"; not "ein paar hundert fünf".
        if (round.contains(words.first())
            && (vague.contains(before) || (before == QLatin1String("of") && previous(first - 1) == QLatin1String("couple"))))
            return wording(std::all_of(words.cbegin(), words.cend(), [](const QString &w) { return round.contains(w); }));
        if (first == last) {
            const Word &w = all.at(first);
            // "fünf und zwanzig" may be 25.
            const auto unitAndTen = [&](int unit, int ten) {
                return isNumber(unit) && isNumber(ten) && all.at(unit).german >= 1 && all.at(unit).german <= 9
                       && all.at(ten).german >= 20 && all.at(ten).german <= 90 && all.at(ten).german % 10 == 0;
            };
            if (after == QLatin1String("und") && joined(last + 1) && unitAndTen(first, first + 2))
                return unsafe();
            if (before == QLatin1String("und") && joined(first - 2) && unitAndTen(first - 2, first))
                return unsafe();
            int left = from - 1, right = to;
            while (left >= 0 && line.at(left).isSpace())
                --left;
            while (right < line.size() && line.at(right).isSpace())
                ++right;
            // Part of a calculation: a sign or a word of one beside it. A
            // sign that starts the line counts when it is glued to the word
            // ("-eins kg"), not as a list's dash ("- eins von 5").
            const bool calculated = operatorBefore.contains(before) || operatorAfter.contains(after) || measure.contains(after)
                                    || (left >= 0 && (left > 0 || left == from - 1)
                                        && (isMinus(line.at(left)) || QStringLiteral("+*×·/÷=").contains(line.at(left))))
                                    || (right < line.size() && QStringLiteral("+*×·/÷%€$£").contains(line.at(right)));
            static const QSet<QString> onlyCalculated{"eins", "null", "one", "zero"};
            if (onlyCalculated.contains(w.plain) && !calculated)
                return {};
            // "acht geben", "in acht nehmen".
            static const QSet<QString> heed{"geben", "gib", "gibt", "gebt", "gebe", "gab", "gegeben", "nehmen",
                                            "nimm", "nimmt", "genommen", "ausser", "lassen"};
            if (w.plain == QLatin1String("acht") && lineHas(heed))
                return {};
            // The verb "sieben".
            if (w.plain == QLatin1String("sieben") && !calculated) {
                const bool listed = (before == QLatin1String("und") && isNumber(first - 2))
                                    || (left >= 0 && line.at(left) == QLatin1Char(',') && isNumber(first - 1));
                const bool counts = !after.isEmpty() && (all.at(first + 1).capital || !unitOf(after).isEmpty());
                if (!listed && !counts)
                    return {};
            }
            // The English elf.
            static const QSet<QString> english{"the", "a", "an", "of", "for", "how", "much", "many", "what", "is", "are",
                                               "and", "on", "with", "costs", "each", "to"};
            if (w.plain == QLatin1String("elf") && lineHas(english))
                return {};
            if (!w.suffixed.isEmpty())
                return w.suffixed;
            if (w.german >= 0)
                return QString::number(w.german);
        } else if (all.at(first).german >= 0 || all.at(last).german >= 0) {
            // Two German words are one number only as "zwei hundert",
            // "zwanzig tausend" and "zweieinhalb tausend".
            if (last != first + 1)
                return unsafe();
            const Word &w = all.at(first);
            const bool half = w.german < 0 && !w.suffixed.isEmpty() && w.suffix == 0;
            const double many = half ? w.suffixed.toDouble() : w.german;
            if (many > 1 && many < 10 && words.last() == QLatin1String("hundert"))
                return QString::number(std::llround(many * 100));
            if (many > 1 && many < 1000 && words.last() == QLatin1String("tausend"))
                return QString::number(std::llround(many * 1000));
            return unsafe(); // "zehn zwanzig", "zwei fünf"
        }
        const int number = englishNumber(words);
        return number < 0 ? unsafe() : QString::number(number);
    };
    QList<NumberWord> found;
    const auto add = [&](int first, int last) {
        const QString numeral = accepted(first, last);
        if (!numeral.isEmpty()) {
            const int start = all.at(first).start;
            found << NumberWord{start, all.at(last).end - all.at(last).suffix - start, numeral};
        }
    };
    for (int i = 0; i < all.size(); ++i) {
        if (!isNumber(i))
            continue;
        // The numbers side by side, "and" only after "hundred" or "thousand".
        int last = i;
        QList<int> ands;
        for (;;) {
            if (joined(last) && isNumber(last + 1) && all.at(last).suffix == 0) {
                ++last;
            } else if (joined(last) && wordAt(last + 1) == QLatin1String("and") && joined(last + 1) && isNumber(last + 2)
                       && all.at(last + 2).englishParts > 0
                       && (wordAt(last) == QLatin1String("hundred") || wordAt(last) == QLatin1String("thousand"))) {
                ands << last + 1;
                last += 2;
            } else {
                break;
            }
        }
        QStringList words;
        for (int k = i; k <= last; ++k)
            words << all.at(k).plain.split(QLatin1Char('-'));
        if (ands.isEmpty()) {
            add(i, last);
        } else if (englishNumber(words) >= 0) {
            // "sum of two hundred and five" may be 205 or a sum.
            static const QSet<QString> several{"sum", "add", "adding", "total", "average", "mean", "between", "product",
                                               "difference", "both", "compare"};
            if (!lineHas(several))
                add(i, last);
            else
                unsafe();
        } else {
            int first = i;
            for (const int at : std::as_const(ands)) {
                add(first, at - 1);
                first = at + 1;
            }
            add(first, last);
        }
        i = last;
    }
    return found;
}

// Where the parenthesis opened at open closes; the end when it does not.
int closing(const QString &s, int open) {
    int depth = 0, at = open;
    for (; at < s.size(); ++at) {
        if (s.at(at) == QLatin1Char('('))
            ++depth;
        else if (s.at(at) == QLatin1Char(')') && --depth == 0)
            break;
    }
    return at;
}

// s without the parentheses around all of it.
QString withoutOuter(QString s) {
    s = s.trimmed();
    while (s.startsWith(QLatin1Char('(')) && closing(s, 0) == s.size() - 1)
        s = s.mid(1, s.size() - 2).trimmed();
    return s;
}

// The placeholders of s that are in wanted.
QStringList placeholdersOf(const QString &s, const QSet<QString> &wanted) {
    QStringList found;
    QRegularExpressionMatchIterator it = placeholderPattern().globalMatch(s);
    while (it.hasNext()) {
        const QString n = it.next().captured(1);
        if (wanted.contains(n))
            found << n;
    }
    return found;
}

// True when a power's exponent may be even ("2", "(4)", "N2"), so that the
// power takes a sign back.
bool evenPower(const QString &exponent) {
    static const QRegularExpression number(QStringLiteral("^[\\s(]*(\\d+(?:[.,]\\d+)?)"));
    const QRegularExpressionMatch m = number.match(exponent);
    if (!m.hasMatch())
        return placeholderPattern().match(exponent).hasMatch();
    bool whole = false;
    const int n = m.captured(1).toInt(&whole);
    return whole && n > 0 && n % 2 == 0;
}

// What stands under a root (a square root) is one product with an even
// power of one of the negative numbers, or with the same one twice:
// "(-N1)^2", "2 * (-N1)^4", "-N1 * -N1". Its root is their abs(). A sum
// ("(-N1)^2 + N2^2", a distance) is none. It looks into a factor in
// parentheses only when that is shorter than what it had ("((-N1)^2)",
// not "(-N1) m"), so it always comes back; nesting deeper than any answer
// needs counts as even, which refuses the answer.
bool evenProduct(const QString &under, const QSet<QString> &negative, int level = 0) {
    if (level > 32)
        return true;
    const QString product = withoutOuter(under);
    if (topLevelTerms(product).size() > 1)
        return false;
    // The factors, split at "*" and "/" and where two stand side by side,
    // which multiplies as well: "1 ((-N1)^2)", "((-N1)^2) 1", "((-N1)^2) %",
    // "(-N1) (-N1)". A "(" right after a word is what a function takes
    // ("sqrt(", "abs(") and stays with it.
    QStringList factors;
    int depth = 0, start = 0;
    for (int i = 0; i < product.size(); ++i) {
        const QChar c = product.at(i);
        if (depth == 0 && c == QLatin1Char('(')) {
            int b = i - 1;
            while (b >= start && product.at(b).isSpace())
                --b;
            if (b >= start
                && (product.at(b).isDigit() || product.at(b) == QLatin1Char(')') || product.at(b) == QLatin1Char('%')
                    || (product.at(b).isLetter() && b < i - 1))) {
                factors << product.mid(start, i - start);
                start = i;
            }
        }
        depth += c == QLatin1Char('(') ? 1 : c == QLatin1Char(')') ? -1 : 0;
        if (depth == 0 && (c == QLatin1Char('*') || c == QLatin1Char('/'))) {
            factors << product.mid(start, i - start);
            start = i + 1;
        } else if (depth == 0 && c == QLatin1Char(')')) {
            int a = i + 1;
            while (a < product.size() && product.at(a).isSpace())
                ++a;
            if (a < product.size()
                && (product.at(a).isLetterOrNumber() || product.at(a) == QLatin1Char('_') || product.at(a) == QLatin1Char('%'))) {
                factors << product.mid(start, i + 1 - start);
                start = i + 1;
            }
        }
    }
    factors << product.mid(start);
    QSet<QString> seen;
    for (const QString &factor : std::as_const(factors)) {
        int power = -1;
        depth = 0;
        for (int i = 0; i < factor.size() && power < 0; ++i) {
            const QChar c = factor.at(i);
            depth += c == QLatin1Char('(') ? 1 : c == QLatin1Char(')') ? -1 : 0;
            if (depth == 0 && c == QLatin1Char('^'))
                power = i;
        }
        const QStringList inside = placeholdersOf(power < 0 ? factor : factor.left(power), negative);
        if (inside.isEmpty())
            continue;
        if (power >= 0) {
            if (evenPower(factor.mid(power + 1)))
                return true;
            continue;
        }
        if (factor.trimmed().startsWith(QLatin1Char('(')) && withoutOuter(factor) != factor.trimmed()
            && evenProduct(factor, negative, level + 1))
            return true;
        if (topLevelTerms(withoutOuter(factor)).size() > 1)
            continue;
        for (const QString &n : inside) {
            if (seen.contains(n))
                return true;
            seen.insert(n);
        }
    }
    return false;
}

// True when calc calculates the exponent to a whole number, without a unit
// ("2", "(4/2)", "(1 * 1)"); false for a fraction ("(2/4)", "0.5"), a
// placeholder, whose number the model does not know, and anything calc
// cannot calculate.
bool wholeNumber(const QString &exponent) {
    if (exponent.trimmed().isEmpty() || placeholderPattern().match(exponent).hasMatch())
        return false;
    const FreeText::Translation t = FreeText::translate(exponent);
    if (t.partial || !t.unknownWord.isEmpty() || !t.questions.isEmpty())
        return false;
    const Qalc::Result r = Qalc::instance().evaluate(t.english);
    if (!r.ok || r.hasUnit || r.number.isEmpty())
        return false;
    bool ok = false;
    const double v = r.number.toDouble(&ok);
    return ok && std::isfinite(v) && v == std::floor(v);
}

// True when the answer takes the square root of an even power of a number
// with a typed minus, in any spelling calc reads ("sqrt((-N1)^2)",
// "√((-N1)²)", "Wurzel aus ((-N1) hoch 2)", "((-N1)^2)^0.5", "((-N1)^2)^(2/4)",
// "sqrt((-N1) to the power of 2)"): abs() again.
bool rootOfEvenPower(const QString &expression, const QSet<QString> &negative) {
    QString e = expression;
    static const QRegularExpression squared(
        QStringLiteral("\\x{00B2}|\\bsquared\\b|\\b(?:im|zum)\\s+quadrat\\b"),
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
    static const QRegularExpression cubed(QStringLiteral("\\x{00B3}|\\bcubed\\b|\\bhoch\\s+drei\\b"),
                                          QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
    static const QRegularExpression power(QStringLiteral("\\*\\*|\\bhoch\\b|\\bto\\s+the\\s+power\\s+of\\b"),
                                          QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression times(QStringLiteral("[\\x{00D7}\\x{00B7}\\x{22C5}]|\\b(?:mal|times)\\b"),
                                          QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
    e.replace(squared, QStringLiteral("^2"));
    e.replace(cubed, QStringLiteral("^3"));
    e.replace(power, QStringLiteral("^"));
    e.replace(times, QStringLiteral("*"));
    static const QRegularExpression root(
        QStringLiteral("(?:(?<![\\p{L}\\p{N}_])(?:sqrt|wurzel|quadratwurzel|(?<!cube )root)|\\x{221A})\\s*(?:(?:aus|von|of)\\s*)?\\("),
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
    QRegularExpressionMatchIterator roots = root.globalMatch(e);
    while (roots.hasNext()) {
        const int open = int(roots.next().capturedEnd()) - 1;
        const int close = closing(e, open);
        QString under = e.mid(open, close - open + 1);
        // "sqrt (-N1)^2" may be the root of the power.
        static const QRegularExpression powerAfter(QStringLiteral("^\\s*\\^\\s*\\(?\\s*(?:N\\d+|\\d+)"));
        const QRegularExpressionMatch after = powerAfter.match(e.mid(close + 1));
        if (after.hasMatch())
            under += after.captured();
        if (evenProduct(under, negative))
            return true;
    }
    // A power of such a product: "((-N1)^2)^0.5", "^(1/2)", "^(2/4)",
    // "^(0.5 * 1)". The exponent is calculated as calc reads it; a whole
    // number keeps an even power ("((-N1)^2)^2"), anything else (a
    // fraction, a placeholder, what calc cannot calculate) may be a root.
    static const QRegularExpression powerOf(QStringLiteral("\\)\\s*\\^\\s*"));
    QRegularExpressionMatchIterator powers = powerOf.globalMatch(e);
    while (powers.hasNext()) {
        const QRegularExpressionMatch m = powers.next();
        const int close = int(m.capturedStart());
        int depth = 0, open = close;
        for (; open >= 0; --open) {
            if (e.at(open) == QLatin1Char(')'))
                ++depth;
            else if (e.at(open) == QLatin1Char('(') && --depth == 0)
                break;
        }
        if (open < 0 || !evenProduct(e.mid(open, close - open + 1), negative))
            continue;
        // Powers are right-associative: in "^2^(1-2)" the exponent is the
        // whole chain, 2^(1-2) = 1/2, not 2.
        int from = int(m.capturedEnd());
        QString exponent;
        for (;;) {
            QString part;
            if (from < e.size() && e.at(from) == QLatin1Char('(')) {
                part = e.mid(from, closing(e, from) - from + 1);
            } else {
                static const QRegularExpression token(QStringLiteral("^[+\\-\\x{2212}]?\\s*(?:[\\d.,]+|[\\p{L}_][\\p{L}\\p{N}_]*)"),
                                                      QRegularExpression::UseUnicodePropertiesOption);
                part = token.match(e.mid(from)).captured();
            }
            exponent += part;
            from += int(part.size());
            static const QRegularExpression next(QStringLiteral("^\\s*\\^\\s*"));
            const QRegularExpressionMatch more = next.match(e.mid(from));
            if (part.isEmpty() || !more.hasMatch())
                break;
            exponent += QLatin1Char('^');
            from += int(more.capturedLength());
        }
        if (!wholeNumber(exponent))
            return true;
    }
    return false;
}

// A minus in the expression at k is an operator: an operand stands before it.
bool binaryMinus(const QString &expression, int k) {
    int b = k - 1;
    while (b >= 0 && expression.at(b).isSpace())
        --b;
    if (b < 0)
        return false;
    const QChar c = expression.at(b);
    return c.isLetterOrNumber() || c == QLatin1Char(')') || c == QLatin1Char('%') || c == QLatin1Char('_');
}

// The placeholder at from-to of the answer, a discount ("−20%"), is taken
// off: it, or what it multiplies, is subtracted from something ("N1 * (1 -
// N2%)", "N1 - N2%", "N1 - N1 * N2%", "(100 - N2) / 100", "N1 + N1 *
// -N2%"), not divided by, raised to a power or added. negative: the numbers
// typed with a minus of their own.
bool takenOff(const QString &e, int from, int to, const QSet<QString> &negative) {
    // Written as a percentage.
    static const QRegularExpression percentSign(QStringLiteral("^\\s*(?:%|(?:percent|pct|prozent)\\b)"),
                                                QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression hundredth(QStringLiteral("^\\s*/\\s*100(?![\\d.])"));
    const QString n = QRegularExpression::escape(e.mid(from, to - from));
    const QString before = e.left(from), after = e.mid(to);
    bool percent = after.contains(percentSign);
    if (!percent && after.contains(hundredth)) {
        // "1 - N2 / 100", "N1 * N2 / 100", "N2 / 100 * N1".
        static const QRegularExpression factorBefore(QStringLiteral("(?:\\*\\s*|(?<![\\p{L}\\d.])1\\s*[-\\x{2212}\\x{2013}]\\s*\\(?\\s*)$"),
                                                     QRegularExpression::UseUnicodePropertiesOption);
        static const QRegularExpression factorAfter(QStringLiteral("^\\s*/\\s*100\\s*\\*"));
        percent = before.contains(factorBefore) || after.contains(factorAfter);
    }
    if (!percent) {
        // "(100 - N2) / 100"
        static const QRegularExpression hundredBefore(QStringLiteral("\\(\\s*100\\s*[-\\x{2212}\\x{2013}]\\s*$"));
        static const QRegularExpression hundredAfter(QStringLiteral("^\\s*\\)\\s*/\\s*100(?![\\d.])"));
        percent = before.contains(hundredBefore) && after.contains(hundredAfter);
    }
    if (!percent)
        return false;
    bool minus = false, subtracted = false;
    int left = from - 1, right = to;
    if (const QRegularExpressionMatch m = percentSign.match(after); m.hasMatch())
        right += int(m.capturedLength());
    for (;;) {
        // left and right are the places beside the factor: the placeholder,
        // later each parenthesis around it.
        while (left >= 0 && e.at(left).isSpace())
            --left;
        while (right < e.size() && e.at(right).isSpace())
            ++right;
        static const QString power = QStringLiteral("^²³⁴");
        if (right < e.size() && (power.contains(e.at(right)) || e.mid(right, 2) == QLatin1String("**")))
            return false;
        // A divisor, an exponent or what a function takes ("abs(").
        if (left >= 0 && !isMinus(e.at(left)) && !QStringLiteral("(+*×·").contains(e.at(left)))
            return false;
        if (left > 0 && e.at(left) == QLatin1Char('*') && e.at(left - 1) == QLatin1Char('*'))
            return false;
        // To the start of its term, then to the parenthesis around it.
        int depth = 0;
        bool inTerm = true;
        for (; left >= 0; --left) {
            const QChar c = e.at(left);
            if (c == QLatin1Char(')')) {
                ++depth;
            } else if (c == QLatin1Char('(')) {
                if (depth == 0)
                    break;
                --depth;
            } else if (depth == 0 && inTerm && (c == QLatin1Char('+') || isMinus(c))) {
                const bool operation = binaryMinus(e, left);
                // The sign of a number typed with one ("-N1 * (1 - N2%)")
                // belongs to that number.
                static const QRegularExpression number(QStringLiteral("^[\\s(]*N(\\d+)"));
                const QRegularExpressionMatch own = number.match(e.mid(left + 1));
                const bool typed = !operation && own.hasMatch() && negative.contains(own.captured(1));
                if (isMinus(c) && !typed)
                    minus = !minus;
                if (operation) {
                    inTerm = false;
                    subtracted = subtracted || minus;
                }
            }
        }
        if (left < 0)
            return minus && subtracted;
        right = closing(e, left) + 1;
        --left;
        // A postfix percent is no operator.
        while (right < e.size() && (e.at(right).isSpace() || e.at(right) == QLatin1Char('%')))
            ++right;
    }
}

// The amount a discount follows in the masked line, the minus at minus:
// "N1" in "Jacke N1 € −N2%" and "Jacke N1 -N2%", "(N1 + N2)" in "(N1 +
// N2) € −N3%". Empty when there is none or it holds no placeholder.
QString amountBefore(const QString &line, int minus) {
    int k = minus - 1;
    while (k >= 0 && line.at(k).isSpace())
        --k;
    // Past the unit or currency after the amount.
    while (k >= 0 && !line.at(k).isDigit() && line.at(k) != QLatin1Char(')') && line.at(k) != QLatin1Char('(')
           && !isMinus(line.at(k)))
        --k;
    if (k < 0 || line.at(k) == QLatin1Char('(') || isMinus(line.at(k)))
        return {};
    int from = k;
    if (line.at(k) == QLatin1Char(')')) {
        int depth = 0;
        for (; from >= 0; --from) {
            if (line.at(from) == QLatin1Char(')'))
                ++depth;
            else if (line.at(from) == QLatin1Char('(') && --depth == 0)
                break;
        }
        if (from < 0)
            return {};
    } else {
        while (from > 0 && line.at(from - 1).isDigit())
            --from;
        --from; // the "N"
    }
    if (from < 0)
        return {};
    const QString amount = line.mid(from, k - from + 1);
    return placeholderPattern().match(amount).hasMatch() ? amount : QString();
}

// The answer with every placeholder a number (value), every name of the
// notepad a number, without a conversion, calculated as calc reads it.
// The result is empty when calc cannot read it.
QString discountTrial(QString expression, const std::function<QString(const QString &)> &value, const QStringList &names) {
    static const QRegularExpression to(QStringLiteral("\\bto\\b"));
    const QRegularExpressionMatch conversion = to.match(expression);
    if (conversion.hasMatch())
        expression = expression.left(conversion.capturedStart());
    QStringList byLength = names;
    std::stable_sort(byLength.begin(), byLength.end(), [](const QString &a, const QString &b) { return a.size() > b.size(); });
    for (int i = 0; i < byLength.size(); ++i) {
        if (!byLength.at(i).trimmed().isEmpty())
            expression.replace(namePattern(byLength.at(i)), QStringLiteral("(%1)").arg(3.3 + 0.7 * i));
    }
    QString out;
    int last = 0;
    QRegularExpressionMatchIterator it = placeholderPattern().globalMatch(expression);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        out += expression.mid(last, m.capturedStart() - last) + value(m.captured(1));
        last = int(m.capturedEnd());
    }
    out += expression.mid(last);
    const FreeText::Translation t = FreeText::translate(out);
    if (t.partial || !t.unknownWord.isEmpty() || !t.questions.isEmpty() || t.english.trimmed().isEmpty())
        return {};
    return t.english.trimmed();
}

// True when calc's reading of the answer takes the discount d (in percent)
// off the amount it follows (amountText, masked as typed), whatever else
// is added: with every other number fixed, the answer counts the amount a
// once, f(a, 0) - f(0, 0) is (f(a, 0) - f(a, p)) * 100 / p, and loses
// exactly a * p / 100 with it, f(a, 0) - f(a, p). "N1 * (1 - N2%)", "N1 -
// N2%", "N1 - N1 * N2% + N3" pass; "N1 + (1 - N2%)" (80.8 for 80 −20%),
// "N1 + N1 * (1 - N2%)", "(N1 + N1) * (1 - N2%)" (128) and anything calc
// cannot calculate do not. negative: the numbers typed with a minus of
// their own ("Konto -N1 € −N2%"); the amount keeps it.
bool discountComesOff(const QString &expression, const QString &d, const QString &amountText, const QStringList &names,
                      const QSet<QString> &negative) {
    QStringList amount;
    QRegularExpressionMatchIterator it = placeholderPattern().globalMatch(amountText);
    while (it.hasNext())
        amount << it.next().captured(1);
    if (amount.isEmpty() || amount.contains(d))
        return false;
    constexpr double percent = 17;
    const auto trial = [&](bool withAmount, bool withDiscount) {
        return discountTrial(
            expression,
            [&](const QString &n) {
                if (n == d)
                    return withDiscount ? QString::number(percent) : QStringLiteral("0");
                if (amount.contains(n) && !withAmount)
                    return QStringLiteral("0");
                return QString::number(2.1 + 1.6 * n.toInt());
            },
            names);
    };
    const QString full = trial(true, false), off = trial(true, true), none = trial(false, false);
    // The amount as typed, with the same numbers and the signs typed. A
    // minus the amount's text holds itself ("(-N1 + N2)") is in it already;
    // only one it does not hold ("N1" of "Konto -N1 € −N2%") is added.
    QSet<QString> signedInText;
    QRegularExpressionMatchIterator own = placeholderPattern().globalMatch(amountText);
    while (own.hasNext()) {
        const QRegularExpressionMatch m = own.next();
        int b = int(m.capturedStart()) - 1;
        while (b >= 0 && (amountText.at(b).isSpace() || amountText.at(b) == QLatin1Char('(')))
            --b;
        if (b >= 0 && isMinus(amountText.at(b)))
            signedInText.insert(m.captured(1));
    }
    const QString typed = discountTrial(
        amountText,
        [&](const QString &n) {
            const bool sign = negative.contains(n) && !signedInText.contains(n);
            return QStringLiteral("(%1)").arg((sign ? -1 : 1) * (2.1 + 1.6 * n.toInt()));
        },
        names);
    if (full.isEmpty() || off.isEmpty() || none.isEmpty() || typed.isEmpty())
        return false;
    const auto equals = [](const QString &calculation, double expected) {
        const Qalc::Result r = Qalc::instance().evaluate(calculation);
        if (!r.ok || r.hasUnit || r.number.isEmpty())
            return false;
        bool ok = false;
        const double v = r.number.toDouble(&ok);
        return ok && std::abs(v - expected) < 1e-9;
    };
    // The share taken off what the amount adds: the amount is counted once.
    if (!equals(QStringLiteral("((%1) - (%2)) / ((%1) - (%3))").arg(full, off, none), percent / 100))
        return false;
    // As much as the typed amount loses, not a multiple of it ("(N1 + N1) *
    // (1 - N2%)"). The answer's unit (EUR) goes; the typed amount has none.
    return equals(QStringLiteral("stripunits((%1) - (%2)) / (stripunits(%3) * %4 / 100)").arg(full, off, typed).arg(percent), 1);
}

// Text from the model or the server that goes on the screen: "<" and ">"
// become look-alikes, so no label can read it as markup (audit R01: an
// <img> in an answer would be loaded from the net).
QString withoutMarkup(QString text) {
    text.replace(QLatin1Char('<'), QChar(0x2039));
    text.replace(QLatin1Char('>'), QChar(0x203A));
    return text;
}

} // namespace

Masked mask(const QString &line, const QStringList &names) {
    Masked m;
    m.text = line;
    const QList<QPair<int, int>> digits = FreeText::numberSpans(line);
    QList<NumberWord> all = numberWords(line, digits, names, &m.unread);
    int before = -1; // where the number before ends, when that is one to three digits
    for (const auto &span : digits) {
        QString typed = line.mid(span.first, span.second);
        // Digits that look like thousands but are not read as one number
        // ("10 000,500", "12  500"): two placeholders would hide from the
        // model that they may belong together, so the line stays here.
        static const QRegularExpression first(QStringLiteral("^[0-9]{1,3}$"));
        static const QRegularExpression group(QStringLiteral("^[0-9]{3}(?![0-9])"));
        if (before >= 0 && group.match(typed).hasMatch()
            && std::all_of(line.cbegin() + before, line.cbegin() + span.first,
                           [](QChar c) { return c.isSpace() || c.category() == QChar::Other_Format; }))
            m.unread = true;
        before = first.match(typed).hasMatch() ? span.first + span.second : -1;
        // One number typed with its thousands apart ("12 500") goes back
        // into the answer as one ("12500").
        typed.removeIf([](QChar c) { return c.isSpace(); });
        all << NumberWord{span.first, span.second, typed};
    }
    std::sort(all.begin(), all.end(), [](const NumberWord &a, const NumberWord &b) { return a.start < b.start; });
    // From the back, so earlier positions stay valid; numbered from the front.
    for (int i = int(all.size()) - 1; i >= 0; --i)
        m.text.replace(all.at(i).start, all.at(i).length, QStringLiteral("N%1").arg(i + 1));
    for (const NumberWord &n : std::as_const(all))
        m.numbers << n.numeral;
    return m;
}

bool clean(const Masked &masked, const QStringList &names) {
    // A number word mask() could not read as a number stays home.
    if (masked.unread)
        return false;
    // The placeholders must be exactly N1 ... Nk, in order, once each as
    // mask() wrote them; a typed "N7" would hide a digit.
    QString rest = masked.text;
    int expected = 1;
    QRegularExpressionMatchIterator it = placeholderPattern().globalMatch(masked.text);
    while (it.hasNext()) {
        if (it.next().captured(1) != QString::number(expected++))
            return false;
    }
    if (expected - 1 != masked.numbers.size())
        return false;
    rest.replace(placeholderPattern(), QStringLiteral(" "));
    // Units written with a digit hide no number of the user: "85 m2",
    // "85m2", "CO2". They go out as typed.
    static const QRegularExpression unitWithDigit(
        QStringLiteral("(?<![\\p{L}\\p{N}_])(?:m[23]|km2|[cmd]m[23]|co2)(?![\\p{L}\\p{N}_])"),
        QRegularExpression::UseUnicodePropertiesOption | QRegularExpression::CaseInsensitiveOption);
    rest.replace(unitWithDigit, QStringLiteral(" "));
    // Any number sign, not only a digit: "½", "⁶", "①", "Ⅻ" are the user's
    // numbers too and mask() does not read them, and so are those outside
    // the Basic Multilingual Plane ("𝟏", "🄂"), which take two UTF-16 units:
    // whole characters are tested. Only "²" and "³" right after a letter
    // stay, the exponents of everyday units ("85 m²", "20 cm³"); after a
    // number, a placeholder or a space they are a number ("10³", "²²³³").
    const auto hasDigit = [](QString s) {
        static const QRegularExpression unitExponent(QStringLiteral("(?<=\\p{L})[\\x{00B2}\\x{00B3}]"),
                                                     QRegularExpression::UseUnicodePropertiesOption);
        s.replace(unitExponent, QStringLiteral(" "));
        const QList<uint> characters = s.toUcs4();
        return std::any_of(characters.cbegin(), characters.cend(), [](uint c) { return QChar::isNumber(char32_t(c)); });
    };
    if (hasDigit(rest))
        return false;
    return std::none_of(names.cbegin(), names.cend(), hasDigit);
}

bool percentageNameDividedAgain(const QString &resolved) {
    // "(15 %) %", "(15 %) percent": the percentage taken as a percent again.
    static const QRegularExpression again(QStringLiteral("%\\s*\\)[\\s)]*(?:%|(?:percent|pct|prozent)\\b)"),
                                          QRegularExpression::CaseInsensitiveOption);
    return resolved.contains(again) || percentTwice(resolved);
}

QString unmask(const QString &expression, const QStringList &numbers, QString *error) {
    // The answer is one expression. A comment ("#", "//") would hide what
    // follows from the calculation (a placeholder there counts as used but
    // is not), and "Name = ..." would give the sentence a name that later
    // lines take, or change one they already use.
    if (expression.contains(QLatin1Char('#')) || expression.contains(QStringLiteral("//"))
        || expression.contains(QLatin1Char('='))) {
        if (error)
            *error = QStringLiteral("comment or name in the answer");
        return {};
    }
    // "N1% / 100" divides a percent twice: a known slip of small models
    // that gives a plausible but wrong number. Also further along the same
    // product ("N2 / 100 * N1% * N3 / 12"), spelled as a word ("N1 percent
    // / 100"), as "/ (100 + N1)" or as "* 100%".
    if (percentTwice(expression)) {
        if (error)
            *error = QStringLiteral("percent divided by 100 twice");
        return {};
    }
    // A placeholder comes back as it went out. "N01" would be put back as
    // N1 here, but every check that compares placeholders by their text
    // (the kept minus) would miss it.
    static const QRegularExpression padded(QStringLiteral("(?<![\\p{L}\\p{Nd}_])N0\\d"),
                                           QRegularExpression::UseUnicodePropertiesOption);
    if (expression.contains(padded)) {
        if (error)
            *error = QStringLiteral("placeholder not as sent");
        return {};
    }
    // Numbers the model adds itself may only be the constants the wording
    // implies (a dozen, an hour, percent); any other is a fact it made up
    // ("Einwohner von Berlin mal 2" -> 2 * 3700000) or a conversion factor
    // calc knows better.
    static const QSet<QString> constants{"0.5", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "12", "24",
                                         "30", "52", "60", "100", "365", "1000", "1024", "3600"};
    // The placeholders keep their place but read as a word ("N12" -> "Pxx"),
    // so positions stay comparable; log10 is a function, not a number.
    QString withoutPlaceholders = expression;
    QList<QPair<int, int>> tokens; // placeholders and numbers, by position
    QRegularExpressionMatchIterator ph = placeholderPattern().globalMatch(expression);
    while (ph.hasNext()) {
        const QRegularExpressionMatch m = ph.next();
        withoutPlaceholders.replace(m.capturedStart(), m.capturedLength(),
                                    QStringLiteral("P") + QString(m.capturedLength() - 1, QLatin1Char('x')));
        tokens << qMakePair(m.capturedStart(), m.capturedLength());
    }
    static const QRegularExpression functionDigits(QStringLiteral("\\blog10\\b"));
    withoutPlaceholders.replace(functionDigits, QStringLiteral("logxx"));
    // The model's own numbers read the way calc reads them ("4e6", "3,7",
    // ".37", "12,5" are each one number); each must be a constant.
    QString outside = withoutPlaceholders;
    for (const auto &span : FreeText::numberSpans(withoutPlaceholders)) {
        const QString n = withoutPlaceholders.mid(span.first, span.second);
        if (!constants.contains(n)) {
            if (error)
                *error = QStringLiteral("number %1 not from the line").arg(n);
            return {};
        }
        tokens << span;
        outside.replace(span.first, span.second, QString(span.second, QLatin1Char(' ')));
    }
    // Any other digit (glued to a word or a placeholder, another script)
    // is not calc's either: "N1.5", "x2", "１２".
    if (std::any_of(outside.cbegin(), outside.cend(), [](QChar c) { return c.isDigit(); })) {
        if (error)
            *error = QStringLiteral("digit not from the line");
        return {};
    }
    // Two numbers with nothing but space between them may read as one
    // ("N1 5", "3 7").
    std::sort(tokens.begin(), tokens.end());
    for (int i = 1; i < tokens.size(); ++i) {
        const int gapStart = tokens.at(i - 1).first + tokens.at(i - 1).second;
        if (expression.mid(gapStart, tokens.at(i).first - gapStart).trimmed().isEmpty()) {
            if (error)
                *error = QStringLiteral("numbers side by side");
            return {};
        }
    }
    // Money per year is still money: "N1 EUR * N2% / 1 year" (but
    // "N1 EUR/month * N2 year" is right and stays).
    if (moneyPerYear(expression)) {
        if (error)
            *error = QStringLiteral("divided by a time unit");
        return {};
    }
    QSet<int> used;
    QString out;
    int last = 0;
    QRegularExpressionMatchIterator it = placeholderPattern().globalMatch(expression);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        bool ok = false;
        const int n = m.captured(1).toInt(&ok);
        if (!ok || n < 1 || n > numbers.size()) {
            if (error)
                *error = QStringLiteral("unknown placeholder %1").arg(m.captured());
            return {};
        }
        used.insert(n);
        out += expression.mid(last, m.capturedStart() - last);
        // In parentheses only when needed later is not knowable here; a
        // typed number is one token, so it stands as it was typed.
        out += numbers.at(n - 1);
        last = m.capturedEnd();
    }
    out += expression.mid(last);
    for (int n = 1; n <= numbers.size(); ++n) {
        if (!used.contains(n)) {
            if (error)
                *error = QStringLiteral("placeholder N%1 not used").arg(n);
            return {};
        }
    }
    if (error)
        error->clear();
    return out.trimmed();
}

bool signsKept(const QString &maskedLine, const QString &written, const QStringList &names, QString *error) {
    const QString expression = symbolic(written);
    // Placeholders that a minus stands before in the line, with no operand
    // before the minus: "Kontostand -N1 Euro", "−N1 Grad". mask() leaves
    // the sign in the wording, so the model can drop it unseen.
    // discounts: percentages typed with a minus that subtracts.
    QSet<QString> negative, discounts;
    QHash<QString, QString> amounts; // a discount's amount, as typed before it
    QRegularExpressionMatchIterator it = placeholderPattern().globalMatch(maskedLine);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        int i = int(m.capturedStart()) - 1;
        while (i >= 0 && maskedLine.at(i).isSpace())
            --i;
        if (i < 0 || !isMinus(maskedLine.at(i)))
            continue;
        int j = i - 1;
        while (j >= 0 && maskedLine.at(j).isSpace())
            --j;
        // An operand before it makes the minus an operator or a range:
        // "N1 - N2", "N1-N2 Euro", "(N1 + N2) - N3", "N1% - N2", "Miete - N1"
        // with the name Miete, "N1 € - N2 %", "N1 Euro - N2 Euro" (an amount
        // with its unit). Any other word is wording, and the minus a sign.
        bool operand = false;
        if (j >= 0) {
            const QChar c = maskedLine.at(j);
            if (c.isDigit() || c == QLatin1Char(')') || c == QLatin1Char('%')) {
                operand = true;
            } else if (unitAfterAmount(maskedLine, j)) {
                operand = true;
            } else if (c.isLetter()) {
                const QString before = maskedLine.left(j + 1);
                operand = std::any_of(names.cbegin(), names.cend(), [&](const QString &name) {
                    if (!before.endsWith(name, Qt::CaseInsensitive))
                        return false;
                    const int at = int(before.size() - name.size()) - 1;
                    return at < 0 || !(before.at(at).isLetterOrNumber() || before.at(at) == QLatin1Char('_'));
                });
            }
        }
        // Between two amounts the spacing tells: a minus with space on both
        // sides or on neither subtracts ("N1 € - N2 %", "N1€-N2%", "N1-N2");
        // one with space on one side only is the sign of the next number
        // ("N1 Euro -N2 Euro", "Konto N1 -N2").
        if (operand) {
            const bool spaceBefore = i > 0 && maskedLine.at(i - 1).isSpace();
            const bool spaceAfter = i + 1 < maskedLine.size() && maskedLine.at(i + 1).isSpace();
            operand = spaceBefore == spaceAfter;
            // Only a discount is not: "Jacke N1 € −N2%", the minus right
            // before a percentage that is the last part or followed by a
            // separator, after money or a number. It subtracts.
            static const QRegularExpression lastPercentage(
                QStringLiteral("^\\s*(?:%|(?:prozent|percent)\\b)\\s*(?:$|[,;:.!?])"),
                QRegularExpression::CaseInsensitiveOption);
            if (spaceBefore && !spaceAfter && i + 1 == m.capturedStart()
                && maskedLine.mid(m.capturedEnd()).contains(lastPercentage)
                && (maskedLine.at(j).isDigit() || (unitAfterAmount(maskedLine, j) && moneyAt(maskedLine, j)))) {
                discounts.insert(m.captured(1));
                amounts.insert(m.captured(1), amountBefore(maskedLine, i));
                continue;
            }
        }
        if (!operand)
            negative.insert(m.captured(1));
    }
    if (negative.isEmpty() && discounts.isEmpty())
        return true;
    const auto fail = [error](const QString &n, const char *why) {
        if (error)
            *error = QStringLiteral("minus before N%1 %2").arg(n, QLatin1String(why));
        return false;
    };
    // The last place at or before at that is no space; -1 at the start.
    const auto before = [&expression](int at) {
        while (at >= 0 && expression.at(at).isSpace())
            --at;
        return at;
    };
    // A minus at k is an operator when an operand stands before it.
    const auto binary = [&expression](int k) { return binaryMinus(expression, k); };
    // A negative number the model writes itself ("-1 *", "* -1", "(-1)")
    // can take any sign back.
    for (int k = 0; k < expression.size(); ++k) {
        if (!isMinus(expression.at(k)) || binary(k))
            continue;
        int n = k + 1;
        while (n < expression.size() && (expression.at(n).isSpace() || expression.at(n) == QLatin1Char('(')))
            ++n;
        if (n < expression.size() && expression.at(n).isDigit())
            return fail(negative.isEmpty() ? *discounts.cbegin() : *negative.cbegin(), "taken back");
    }
    it = placeholderPattern().globalMatch(expression);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        if (discounts.contains(m.captured(1))
            && (!takenOff(expression, int(m.capturedStart()), int(m.capturedEnd()), negative)
                || !discountComesOff(expression, m.captured(1), amounts.value(m.captured(1)), names, negative)))
            return fail(m.captured(1), "lost");
    }
    if (rootOfEvenPower(expression, negative))
        return fail(*negative.cbegin(), "taken back");
    // Where abs() stands: from its "(" to the matching ")".
    QList<QPair<int, int>> absolute;
    static const QRegularExpression absCall(QStringLiteral("\\babs\\s*\\("), QRegularExpression::CaseInsensitiveOption);
    QRegularExpressionMatchIterator calls = absCall.globalMatch(expression);
    while (calls.hasNext()) {
        const QRegularExpressionMatch c = calls.next();
        int depth = 0, end = int(c.capturedEnd()) - 1;
        for (; end < expression.size(); ++end) {
            if (expression.at(end) == QLatin1Char('('))
                ++depth;
            else if (expression.at(end) == QLatin1Char(')') && --depth == 0)
                break;
        }
        absolute << qMakePair(int(c.capturedStart()), end);
    }
    // In the answer each of them stands, every time, as the number typed:
    // "-N1", after the start, "(" or an operator, maybe in parentheses
    // ("(-N1)", "-(N1)"). So "N2 - (-N1)" and "N2 * -N1" are kept; a minus
    // that subtracts ("N2 - N1") or none loses the sign, and "+-", "- +-",
    // "-(-N1)" or abs() around it take it back.
    it = placeholderPattern().globalMatch(expression);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        const QString n = m.captured(1);
        if (!negative.contains(n))
            continue;
        const int at = int(m.capturedStart());
        if (std::any_of(absolute.cbegin(), absolute.cend(), [at](const QPair<int, int> &a) { return a.first < at && at < a.second; }))
            return fail(n, "taken back");
        int i = at - 1;
        while (i >= 0 && (expression.at(i).isSpace() || expression.at(i) == QLatin1Char('(')))
            --i;
        if (i < 0 || !isMinus(expression.at(i)) || binary(i))
            return fail(n, "lost");
        const int j = before(i - 1);
        if (j < 0)
            continue;
        const QChar c = expression.at(j);
        if (c == QLatin1Char('*') || c == QLatin1Char('/') || c == QLatin1Char('^'))
            continue;
        if (isMinus(c)) {
            // "N2 - -N1" subtracts the number typed; "- -N1" negates it twice.
            if (!binary(j))
                return fail(n, "taken back");
            continue;
        }
        if (c == QLatin1Char('(')) {
            // "N2 - (-N1)", "N2 + (-N1)", "sqrt(-N1)"; "-(-N1)" negates it twice.
            int q = j;
            while (q >= 0 && (expression.at(q).isSpace() || expression.at(q) == QLatin1Char('(')))
                --q;
            if (q >= 0 && isMinus(expression.at(q)) && !binary(q))
                return fail(n, "taken back");
            continue;
        }
        return fail(n, "taken back"); // "+-N1", "- +-N1"
    }
    if (error)
        error->clear();
    return true;
}

bool namesKept(const QString &expression, const QStringList &sent, const QStringList &known, QString *error) {
    // The names are read as the notepad reads them: the longest first, so
    // "Miete Juni" is one name and not "Miete" and wording; a name is used
    // only where it stands on its own, not inside a longer one; and a
    // spelling that is one of calc's own words keeps calc's meaning (with
    // the name "E", "e" is Euler's number, with "M", "m" is a metre).
    QStringList byLength = known + sent;
    std::stable_sort(byLength.begin(), byLength.end(), [](const QString &a, const QString &b) { return a.size() > b.size(); });
    QString rest = expression;
    QSet<QString> used; // lower case
    for (const QString &name : std::as_const(byLength)) {
        if (name.trimmed().isEmpty() || used.contains(name.toLower()))
            continue;
        QList<QPair<qsizetype, qsizetype>> uses;
        QRegularExpressionMatchIterator it = namePattern(name).globalMatch(rest);
        while (it.hasNext()) {
            const QRegularExpressionMatch m = it.next();
            if (!FreeText::isReserved(m.captured()))
                uses << qMakePair(m.capturedStart(), m.capturedLength());
        }
        if (uses.isEmpty())
            continue;
        // Any other name of the notepad is an operand the line never had.
        if (!sent.contains(name, Qt::CaseInsensitive)) {
            if (error)
                *error = QStringLiteral("name %1 not sent").arg(name);
            return false;
        }
        used.insert(name.toLower());
        // From the right, so the places to the left stay where they are.
        for (auto u = uses.crbegin(); u != uses.crend(); ++u)
            rest.replace(u->first, u->second, QString(u->second, QLatin1Char(' ')));
    }
    // Every name sent was sent because the line uses it: an answer without
    // it has lost an operand ("Miete und Strom" -> "Miete * 12").
    for (const QString &name : sent) {
        if (!used.contains(name.toLower())) {
            if (error)
                *error = QStringLiteral("name %1 not used").arg(name);
            return false;
        }
    }
    if (error)
        error->clear();
    return true;
}

QString systemPrompt() {
    return QString::fromUtf8(R"PROMPT(You turn one line typed into a calculator notepad (German or English) into one expression the calculator computes. You never calculate anything yourself.

The numbers of the line are replaced by placeholders N1, N2, ... Use every placeholder at least once, unchanged. Never write the value of a placeholder. You may add only small constants the wording implies, such as 100, 12 for a dozen, 2 for half, 60 minutes per hour, 1000 g per kg. Never add a number you would have to know (a population, a price, a conversion factor): units and currencies are converted by the calculator with "to"; a line that needs a fact is not understood.

Expression syntax:
- Numbers with "." as decimal point, no thousands separators.
- Operators + - * / ^ and parentheses. Percent is postfix: "N1%" already is N1/100, so never divide it by 100 again. N1 percent of N2: "N2 * N1%". Add VAT: "N1 * (1 + N2%)". Remove VAT from a gross price: "N1 / (1 + N2%)". The VAT contained in a gross price: "N1 - N1 / (1 + N2%)". A discount: "N1 * (1 - N2%)".
- "How many percent" asks for the number of percent: (part / whole) * 100, (new - old) / old * 100 for an increase, (old - new) / old * 100 for a discount or decrease. Write "* 100", never "* 100%".
- A price per unit is money divided by that unit: "N1 kWh * N2 EUR/kWh", "N1 h * N2 EUR/h", "N1 m^2 * N2 EUR/m^2", so the result is money. When in doubt, leave units out and use plain numbers.
- A rate per year, per month or per hour is a plain number: never divide money by a time unit. Interest for one year: "N1 EUR * N2%"; for some months: "N1 EUR * N2% * N3 / 12".
- Currencies as ISO codes in capitals: EUR USD GBP CHF JPY CNY BTC PLN SEK NOK DKK CZK AUD CAD INR ... "€" is EUR, "$" is USD.
- Write each unit directly after the number it belongs to: "N1 km / (N2 min) to km/h", "N1 mi / (N2 mi/h) to h". Use "to <unit>" only for a quantity that has a unit of the same kind.
- Units: m km cm mm mi ft in yd g kg mg t lb oz s min h d week month year L mL gal m^2 km^2 ha km/h knot W kW (kW*h) J kcal °C °F K B kB MB GB TB bit.
- Conversion at the end: "<expression> to <unit or currency>", for example "N1 kg to lb", "N1 EUR to USD", "N1 min to h", "N1 °F to °C". When the line asks for a unit, always end with "to <unit>" so the result carries it; never convert with your own formula.
- Functions: sqrt(x) cbrt(x) round(x) abs(x) ln(x) log10(x) sin(x deg) cos(x deg) tan(x deg). Constants: pi, e.
- Names of earlier lines (listed with the line) stand for their values and may be used as they are.
- Not available: dates, weekdays, today, clock times, facts you would have to know or look up, statistics functions (write an average as a sum divided by the count), variables.

A line that only mentions an amount and asks nothing is not a calculation.

Answer only with JSON: {"understood": true, "expression": "..."}. When the line is not a calculation, or needs something that is not available, answer {"understood": false, "expression": ""}.

Examples:
"N1 Prozent Mehrwertsteuer auf N2 Euro" -> {"understood": true, "expression": "N2 EUR * N1%"}
"Fernseher N1 € brutto, was ist der Preis ohne N2% Steuer" -> {"understood": true, "expression": "N1 EUR / (1 + N2%)"}
"wie viel sind N1 Euro in Dollar" -> {"understood": true, "expression": "N1 EUR to USD"}
"how many minutes are N1 hours" -> {"understood": true, "expression": "N1 h to min"}
"Schnitt von N1, N2 und N3" -> {"understood": true, "expression": "(N1 + N2 + N3) / 3"}
"N1 € angelegt, N2 % Zinseszins, N3 Jahre" -> {"understood": true, "expression": "N1 EUR * (1 + N2%)^N3"}
"N1 Leute brauchen N2 Stunden, wie lange brauchen N3 Leute" -> {"understood": true, "expression": "N2 h * N1 / N3"}
"Miete für ein halbes Jahr" (names: Miete) -> {"understood": true, "expression": "Miete * 6"}
"Einkaufsliste für Samstag" -> {"understood": false, "expression": ""}
"N1 € für ein Eis finde ich teuer" -> {"understood": false, "expression": ""}
"wie viele Tage bis Ostern" -> {"understood": false, "expression": ""})PROMPT");
}

QString userMessage(const QString &maskedLine, const QStringList &names) {
    QString message = maskedLine;
    if (!names.isEmpty())
        message += QStringLiteral("\n(names: %1)").arg(names.join(QStringLiteral(", ")));
    return message;
}

QString systemPromptConvert() {
    return QString::fromUtf8(R"PROMPT(You turn one line typed into a calculator notepad (German or English) into a small form the calculator fills in and computes. You never calculate anything yourself.

The numbers of the line are replaced by placeholders N1, N2, ... Use every placeholder at least once, unchanged. Never write the value of a placeholder. You may add only small constants the wording implies, such as 100, 12 for a dozen, 2 for half, 24 hours per day, 60 minutes per hour, 1000 g per kg. Never add a number you would have to know (a population, a price, a conversion factor): units and currencies are converted by the calculator; a line that needs a fact is not understood.

The form has three fields:
- "expression": plain arithmetic without any unit or currency: placeholders, the small constants, + - * / ^, parentheses, percent, functions. Numbers with "." as decimal point.
- "from": the unit of the expression's result, as the numbers of the line are given, or "" when the result has no unit. Choose it from the list in the schema.
- "to": the unit or currency the line asks for, or "" when it asks for none or for the "from" unit itself. The calculator converts from "from" to "to".

Expression rules:
- Percent is postfix: "N1%" already is N1/100, so never divide it by 100 again. N1 percent of N2: "N2 * N1%". Add VAT: "N1 * (1 + N2%)". Remove VAT from a gross price: "N1 / (1 + N2%)". The VAT contained in a gross price: "N1 - N1 / (1 + N2%)". A discount: "N1 * (1 - N2%)".
- "How many percent" asks for the number of percent: (part / whole) * 100, (new - old) / old * 100 for an increase, (old - new) / old * 100 for a discount or decrease. Write "* 100", never "* 100%"; "from" is then "".
- Price times amount is money: N1 kWh at N2 EUR/kWh is "N1 * N2" from "EUR". Money divided by an amount is a price per unit: from "EUR/kg", "EUR/L", "EUR/m^2" and so on.
- A distance divided by a time is a speed: from "km/min", "m/s", "km/h", "mi/h". A distance divided by a speed is a time.
- Lengths multiplied are an area: from "m^2", "ft^2", "cm^2".
- A rate per year, per month or per hour is a plain number, never a unit. Interest for one year: "N1 * N2%" from "EUR"; for some months: "N1 * N2% * N3 / 12".
- When the numbers have different units of the same kind, bring them to the smaller unit with the small constants only: N1 days and N2 hours is "N1 * 24 + N2" from "h"; N1 feet N2 inches is "N1 * 12 + N2" from "in".
- Currencies are ISO codes in capitals: "€" is EUR, "$" is USD.
- Functions: sqrt(x) cbrt(x) round(x) abs(x) ln(x) log10(x) sin(x deg) cos(x deg) tan(x deg). Constants: pi, e.
- Names of earlier lines (listed with the line) stand for their values, with their own unit, and may be used as they are; "from" is then "".
- Not available: dates, weekdays, today, clock times, facts you would have to know or look up, statistics functions (write an average as a sum divided by the count), variables.

A line that only mentions an amount and asks nothing is not a calculation.

Answer only with JSON: {"understood": true, "expression": "...", "from": "...", "to": "..."}. When the line is not a calculation, or needs something that is not available, answer {"understood": false, "expression": "", "from": "", "to": ""}.

Examples:
"N1 Prozent Mehrwertsteuer auf N2 Euro" -> {"understood": true, "expression": "N2 * N1%", "from": "EUR", "to": ""}
"Fernseher N1 € brutto, was ist der Preis ohne N2% Steuer" -> {"understood": true, "expression": "N1 / (1 + N2%)", "from": "EUR", "to": ""}
"wie viel sind N1 Euro in Dollar" -> {"understood": true, "expression": "N1", "from": "EUR", "to": "USD"}
"how many minutes are N1 hours" -> {"understood": true, "expression": "N1", "from": "h", "to": "min"}
"N1 m in N2 Sekunden, wie viel km/h ist das" -> {"understood": true, "expression": "N1 / N2", "from": "m/s", "to": "km/h"}
"N1 liters cost N2 USD, price per liter" -> {"understood": true, "expression": "N2 / N1", "from": "USD/L", "to": ""}
"Schnitt von N1, N2 und N3" -> {"understood": true, "expression": "(N1 + N2 + N3) / 3", "from": "", "to": ""}
"N1 € angelegt, N2 % Zinseszins, N3 Jahre" -> {"understood": true, "expression": "N1 * (1 + N2%)^N3", "from": "EUR", "to": ""}
"N1 Leute brauchen N2 Stunden, wie lange brauchen N3 Leute" -> {"understood": true, "expression": "N2 * N1 / N3", "from": "h", "to": ""}
"Miete für ein halbes Jahr" (names: Miete) -> {"understood": true, "expression": "Miete * 6", "from": "", "to": ""}
"Einkaufsliste für Samstag" -> {"understood": false, "expression": "", "from": "", "to": ""}
"N1 € für ein Eis finde ich teuer" -> {"understood": false, "expression": "", "from": "", "to": ""}
"wie viele Tage bis Ostern" -> {"understood": false, "expression": "", "from": "", "to": ""})PROMPT");
}

QStringList convertUnits() {
    static const QStringList units = [] {
        QStringList u{
            // length, area, volume
            "mm", "cm", "m", "km", "in", "ft", "yd", "mi", "cm^2", "m^2", "km^2", "ha", "ft^2", "mL", "L", "m^3", "gal",
            // mass, time
            "mg", "g", "kg", "t", "oz", "lb", "s", "min", "h", "d", "week", "month", "year",
            // speed
            "m/s", "km/min", "km/h", "mi/h", "knot",
            // energy, power, temperature, data
            "J", "kcal", "W", "kW", "kWh", "°C", "°F", "K", "bit", "B", "kB", "MB", "GB", "TB",
        };
        // The currencies of calc's converter (src/converter.cpp) and Bitcoin.
        const QStringList currencies{"EUR", "USD", "GBP", "CHF", "JPY", "CNY", "AUD", "BGN", "BRL", "CAD", "CZK", "DKK",
                                     "HKD", "HUF", "IDR", "ILS", "INR", "ISK", "KRW", "MXN", "MYR", "NOK", "NZD", "PHP",
                                     "PLN", "RON", "SEK", "SGD", "THB", "TRY", "ZAR", "BTC"};
        u << currencies;
        // Prices per unit in the four currencies a German notepad meets most.
        for (const char *money : {"EUR", "USD", "GBP", "CHF"})
            for (const char *per : {"kg", "g", "L", "m", "m^2", "km", "h", "kWh"})
                u << QStringLiteral("%1/%2").arg(QLatin1String(money), QLatin1String(per));
        return u;
    }();
    return units;
}

QString assemble(const QString &expression, const QString &from, const QString &to, const QStringList &names,
                 QString *error) {
    const auto fail = [error](const QString &why) {
        if (error)
            *error = why;
        return QString();
    };
    const QString e = expression.trimmed();
    const QString f = from.trimmed(), t = to.trimmed();
    if (e.isEmpty())
        return fail(QStringLiteral("empty expression"));
    if (e.size() > 200 || e.contains(QLatin1Char('\n')))
        return fail(QStringLiteral("expression too long"));
    const QStringList units = convertUnits();
    if (!f.isEmpty() && !units.contains(f))
        return fail(QStringLiteral("unit not from the list: %1").arg(f));
    if (!t.isEmpty() && !units.contains(t))
        return fail(QStringLiteral("unit not from the list: %1").arg(t));
    // The expression is plain arithmetic: every word must be a placeholder,
    // a name, a function or a constant; a unit belongs in "from". Names go
    // first, the longest first, as they may hold spaces ("Miete Juni").
    QString words = e;
    QStringList byLength = names;
    std::sort(byLength.begin(), byLength.end(), [](const QString &a, const QString &b) { return a.size() > b.size(); });
    bool usesName = false;
    for (const QString &name : std::as_const(byLength)) {
        if (name.trimmed().isEmpty())
            continue;
        const QRegularExpression re(QStringLiteral("(?<![\\p{L}\\p{N}_])%1(?![\\p{L}\\p{N}_])")
                                        .arg(QRegularExpression::escape(name.trimmed())),
                                    QRegularExpression::UseUnicodePropertiesOption);
        if (words.contains(re)) {
            usesName = true;
            words.replace(re, QStringLiteral(" "));
        }
    }
    words.replace(placeholderPattern(), QStringLiteral(" "));
    static const QSet<QString> allowed{"sqrt", "cbrt", "round", "abs", "ln", "log10", "sin", "cos", "tan", "deg",
                                       "pi", "e"};
    static const QRegularExpression word(QStringLiteral("[\\p{L}_°$€£¥][\\p{L}\\p{N}_]*"),
                                         QRegularExpression::UseUnicodePropertiesOption);
    QRegularExpressionMatchIterator it = word.globalMatch(words);
    while (it.hasNext()) {
        const QString w = it.next().captured();
        if (!allowed.contains(w))
            return fail(QStringLiteral("unit in the expression: %1").arg(w));
    }
    // "to" converts the unit of the result; without "from" or a name
    // there is none ("N1" to USD would make a bare number money).
    if (!t.isEmpty() && f.isEmpty() && !usesName)
        return fail(QStringLiteral("\"to\" without a unit to convert"));
    QString line = e;
    if (!f.isEmpty()) {
        // One token stands as it is ("N1 EUR"); anything else in
        // parentheses, so the unit belongs to the whole result.
        static const QRegularExpression single(QStringLiteral("^(?:N\\d+|[\\p{L}_][\\p{L}\\p{N}_]*|\\d+(?:\\.\\d+)?)$"),
                                               QRegularExpression::UseUnicodePropertiesOption);
        line = (single.match(e).hasMatch() ? e : QStringLiteral("(%1)").arg(e)) + QLatin1Char(' ') + f;
    }
    if (!t.isEmpty() && t != f)
        line += QStringLiteral(" to ") + t;
    if (error)
        error->clear();
    return line;
}

QByteArray requestBody(const Options &options, const QString &maskedLine, const QStringList &names) {
    const bool convert = options.form == Options::Convert;
    QJsonObject properties{{"understood", QJsonObject{{"type", "boolean"}}},
                           {"expression", QJsonObject{{"type", "string"}}}};
    QJsonArray required{"understood", "expression"};
    if (convert) {
        // "" for no unit; strict schemas need every field, so it is always there.
        const QJsonObject unit{{"type", "string"},
                               {"enum", QJsonArray::fromStringList(QStringList{QString()} + convertUnits())}};
        properties["from"] = unit;
        properties["to"] = unit;
        required << "from" << "to";
    }
    const QJsonObject schema{
        {"type", "object"},
        {"properties", properties},
        {"required", required},
        {"additionalProperties", false},
    };
    QJsonObject body{
        {"model", options.model},
        {"messages", QJsonArray{QJsonObject{{"role", "system"}, {"content", convert ? systemPromptConvert() : systemPrompt()}},
                                QJsonObject{{"role", "user"}, {"content", userMessage(maskedLine, names)}}}},
        {"max_tokens", options.reasoning == Options::Low ? 1200 : convert ? 260 : 200},
        {"response_format",
         QJsonObject{{"type", "json_schema"},
                     {"json_schema", QJsonObject{{"name", convert ? "calc_form" : "calc_line"}, {"strict", true}, {"schema", schema}}}}},
        // Only the allowed providers, no fallback to others, and only those
        // that honour every parameter (the JSON form above).
        {"provider", QJsonObject{{"only", QJsonArray::fromStringList(options.providers)},
                                 {"allow_fallbacks", false},
                                 {"require_parameters", true}}},
        {"usage", QJsonObject{{"include", true}}},
    };
    if (options.temperature)
        body["temperature"] = 0;
    if (options.reasoning == Options::Low)
        body["reasoning"] = QJsonObject{{"effort", "low"}, {"exclude", true}};
    else if (options.reasoning == Options::Off)
        body["reasoning"] = QJsonObject{{"enabled", false}, {"exclude", true}};
    return QJsonDocument(body).toJson(QJsonDocument::Compact);
}

Parsed parseReply(const QByteArray &body, Options::Form form, const QStringList &names) {
    Parsed p;
    QJsonParseError error;
    const QJsonDocument doc = QJsonDocument::fromJson(body, &error);
    if (!doc.isObject()) {
        p.error = QStringLiteral("answer is not JSON");
        return p;
    }
    const QJsonObject root = doc.object();
    p.provider = root.value("provider").toString();
    const QJsonValue cost = root.value("usage").toObject().value("cost");
    if (cost.isDouble())
        p.cost = cost.toDouble();
    const QJsonArray choices = root.value("choices").toArray();
    if (choices.isEmpty()) {
        p.error = root.contains("error") ? withoutMarkup(root.value("error").toObject().value("message").toString())
                                         : QStringLiteral("no choices in answer");
        if (p.error.isEmpty())
            p.error = QStringLiteral("error without message");
        return p;
    }
    QString content = choices.first().toObject().value("message").toObject().value("content").toString().trimmed();
    // Some models wrap the JSON in a code fence despite the schema.
    static const QRegularExpression fence(QStringLiteral("^```(?:json)?\\s*([\\s\\S]*?)\\s*```$"));
    const QRegularExpressionMatch f = fence.match(content);
    if (f.hasMatch())
        content = f.captured(1);
    const QJsonDocument inner = QJsonDocument::fromJson(content.toUtf8(), &error);
    const QJsonObject o = inner.object();
    if (!inner.isObject() || !o.value("understood").isBool() || !o.value("expression").isString()
        || (form == Options::Convert && (!o.value("from").isString() || !o.value("to").isString()))) {
        p.error = QStringLiteral("answer not in the agreed form: %1").arg(withoutMarkup(content.left(120).simplified()));
        return p;
    }
    p.ok = true;
    p.understood = o.value("understood").toBool();
    p.expression = o.value("expression").toString().trimmed();
    if (p.understood && p.expression.isEmpty())
        p.understood = false;
    if (form == Options::Convert) {
        p.form = QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
        if (p.understood) {
            QString why;
            p.expression = assemble(p.expression, o.value("from").toString(), o.value("to").toString(), names, &why);
            if (p.expression.isEmpty()) {
                p.understood = false;
                p.error = why;
            }
        } else {
            p.expression.clear();
        }
    }
    // A calculator line is short; anything long is not one.
    if (p.expression.size() > 200 || p.expression.contains(QLatin1Char('\n'))) {
        p.ok = false;
        p.understood = false;
        p.error = QStringLiteral("answer too long");
    }
    return p;
}

Options optionsFor(const QString &model) {
    Options o;
    o.model = model;
    o.providers = allowedProviders();
    // As measured (tools/ai-bench/models-round3.txt, models-round4.txt).
    static const QStringList off{"google/gemma-4-26b-a4b-it",   "qwen/qwen3.5-9b",           "google/gemini-2.5-flash-lite",
                                 "openai/gpt-6-luna",           "anthropic/claude-haiku-5.5", "anthropic/claude-sonnet-5.5",
                                 "google/gemini-3.8-flash",     "openai/gpt-6.1-terra",       "deepseek/deepseek-v4-pro"};
    static const QStringList noTemperature{"openai/gpt-6-luna", "anthropic/claude-haiku-5.5", "anthropic/claude-sonnet-5.5",
                                           "openai/gpt-6.1-terra"};
    if (off.contains(model))
        o.reasoning = Options::Off;
    else if (model == QLatin1String("openai/gpt-oss-20b"))
        o.reasoning = Options::Low;
    o.temperature = !noTemperature.contains(model);
    return o;
}

QString defaultModel() {
    // the owner's choice of 17.11.2026 after round 4 (BEFUND-KI-MESSUNG.md):
    // the most accurate model, no wrong result in 346 requests.
    return QStringLiteral("openai/gpt-6.1-terra");
}

// No seat, parent company or servers in China; server locations published,
// or (Mistral) an EU company. Together left on 29.11.2026: US company, no
// server locations published (tools/ai-bench/providers.json).
QStringList allowedProviders() {
    return {QStringLiteral("mistral"),   QStringLiteral("google-vertex"),  QStringLiteral("google-ai-studio"),
            QStringLiteral("openai"),    QStringLiteral("azure"),          QStringLiteral("amazon-bedrock"),
            QStringLiteral("anthropic"), QStringLiteral("deepinfra"),      QStringLiteral("groq"),
            QStringLiteral("coreweave")};
}

} // namespace Ai

AiClient::AiClient(const QUrl &endpoint, QObject *parent)
    : QObject(parent),
      m_endpoint(endpoint.isEmpty() ? QUrl(QStringLiteral("https://openrouter.ai/api/v1/chat/completions"))
                                    : endpoint) {
    m_options.providers = Ai::allowedProviders();
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, [this] {
        m_timedOut = true;
        if (m_reply) {
            m_reply->abort(); // finish() reports the timeout
        } else {
            // Waiting to try again after "too many requests".
            Answer a;
            a.status = Timeout;
            a.detail = describe(Timeout);
            a.milliseconds = m_clock.elapsed();
            emit answered(m_asked, a);
        }
    });
}

bool AiClient::setKey(const QString &key) {
    if (key == m_key)
        return false;
    m_key = key;
    // The last request's header holds the old key.
    m_request = QNetworkRequest();
    // A request under way, or one waiting to be tried again after "too
    // many requests" (the timer runs from ask() to its answer), or a "no
    // key" answer still in the queue: the new key would make it stale.
    if (m_timer.isActive() || m_queued)
        ask(m_asked, m_names);
    return true;
}

void AiClient::cancel() {
    ++m_generation;
    m_queued = false;
    m_timer.stop();
    if (m_reply) {
        QNetworkReply *reply = m_reply;
        m_reply = nullptr;
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
}

void AiClient::ask(const QString &maskedLine, const QStringList &names) {
    cancel();
    m_asked = maskedLine;
    m_names = names;
    m_timedOut = false;
    if (m_key.isEmpty()) {
        Answer a;
        a.status = NoKey;
        a.detail = describe(NoKey);
        // Queued, so the caller sees the same order as with a real request.
        // An ask() taken back (cancel(), a newer ask()) never answers.
        m_queued = true;
        QMetaObject::invokeMethod(this, [this, maskedLine, a, generation = m_generation] {
            if (generation != m_generation)
                return;
            m_queued = false;
            emit answered(maskedLine, a);
        }, Qt::QueuedConnection);
        return;
    }
    if (m_options.providers.isEmpty()) {
        // Without the list any provider could answer, also one in China.
        Answer a;
        a.status = Failed;
        a.detail = QStringLiteral("no allowed providers");
        // An ask() taken back (cancel(), a newer ask()) never answers.
        m_queued = true;
        QMetaObject::invokeMethod(this, [this, maskedLine, a, generation = m_generation] {
            if (generation != m_generation)
                return;
            m_queued = false;
            emit answered(maskedLine, a);
        }, Qt::QueuedConnection);
        return;
    }
    if (!m_network) {
        m_network = new QNetworkAccessManager(this);
        // No cookies, ever.
        m_network->setCookieJar(nullptr);
    }
    QNetworkRequest request(m_endpoint);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("calc"));
    request.setRawHeader("Accept-Language", "en");
    request.setRawHeader("Authorization", "Bearer " + m_key.toUtf8());
    request.setRawHeader("X-Title", "calc");
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    m_request = request;
    m_body = Ai::requestBody(m_options, maskedLine, names);
    m_retried = false;
    m_clock.start();
    m_timer.start(m_timeoutMs);
    send();
}

void AiClient::send() {
    // Within the time limit of ask(), which has begun.
    if (!Tls::ready(m_request.url())) {
        Tls::whenReady(this, [this, generation = m_generation] {
            if (generation == m_generation && !m_timedOut && m_timer.isActive())
                send();
        });
        return;
    }
    // Checked at the last moment: nothing leaves the computer that the user
    // has taken back meanwhile.
    if (m_wanted && !m_wanted()) {
        cancel();
        // Queued like the other answers of ask(), and as easily taken back.
        m_queued = true;
        QMetaObject::invokeMethod(this, [this, generation = m_generation] {
            if (generation != m_generation)
                return;
            m_queued = false;
            emit dropped();
        }, Qt::QueuedConnection);
        return;
    }
    m_reply = m_network->post(m_request, m_body);
    QNetworkReply *reply = m_reply;
    m_tooLarge = false;
    // An answer is a line of JSON; one far larger is cut off and counts as
    // an error (release audit F-014).
    connect(reply, &QNetworkReply::downloadProgress, this, [this, reply](qint64 received, qint64 total) {
        if ((received > MaxAnswerBytes || total > MaxAnswerBytes) && reply == m_reply) {
            m_tooLarge = true;
            reply->abort();
        }
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply] { finish(reply); });
}

void AiClient::finish(QNetworkReply *reply) {
    if (reply != m_reply)
        return;
    m_reply = nullptr;
    reply->deleteLater();
    // "Too many requests": once more after a second, within the time limit.
    if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 429 && !m_retried && !m_timedOut
        && m_clock.elapsed() + 2000 < m_timeoutMs) {
        m_retried = true;
        const quint64 generation = m_generation;
        QTimer::singleShot(1000, this, [this, generation] {
            if (generation == m_generation && !m_timedOut && m_timer.isActive())
                send();
        });
        return;
    }
    m_timer.stop();

    Answer a;
    a.milliseconds = m_clock.elapsed();
    const int http = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QByteArray body = m_tooLarge ? QByteArray() : reply->readAll();
    if (m_timedOut) {
        a.status = Timeout;
    } else if (m_tooLarge) {
        a.status = Failed;
        a.detail = QStringLiteral("AI answer too large");
    } else if (http == 401) {
        a.status = BadKey;
    } else if (http == 402) {
        a.status = Limit;
    } else if (http == 0) {
        a.status = Offline;
    } else if (http != 200) {
        // OpenRouter says why ("No endpoints found that ...").
        const QString why = QJsonDocument::fromJson(body).object().value("error").toObject().value("message").toString();
        // 403 is no wrong key (that is 401): the key's own spending limit
        // is used up, or the text was refused.
        static const QRegularExpression limit(QStringLiteral("\\blimit\\b"), QRegularExpression::CaseInsensitiveOption);
        a.status = http == 403 && why.contains(limit) ? Limit : Failed;
        if (a.status == Failed) {
            a.detail = QStringLiteral("AI error %1").arg(http);
            if (!why.isEmpty())
                a.detail += QStringLiteral(": ") + why.left(160).simplified();
        }
    } else {
        const Ai::Parsed p = Ai::parseReply(body, m_options.form, m_names);
        a.provider = p.provider;
        a.cost = p.cost;
        a.form = p.form;
        if (!p.ok) {
            a.status = Failed;
            a.detail = p.error;
        } else if (!p.understood) {
            a.status = NotUnderstood;
            // A form calc refused says why ("unit in the expression: kg").
            a.detail = p.error;
        } else {
            a.status = Ok;
            a.expression = p.expression;
        }
    }
    if (a.detail.isEmpty())
        a.detail = describe(a.status);
    a.detail = Ai::withoutMarkup(a.detail);
    emit answered(m_asked, a);
}

QString AiClient::describe(Status status) {
    switch (status) {
    case Ok: return {};
    case NotUnderstood: return QStringLiteral("AI found no calculation");
    case NoKey: return QStringLiteral("no OpenRouter key");
    case Offline: return QStringLiteral("offline");
    case Limit: return QStringLiteral("OpenRouter limit reached");
    case BadKey: return QStringLiteral("OpenRouter key not accepted");
    case Timeout: return QStringLiteral("AI took too long");
    case Failed: return QStringLiteral("AI error");
    }
    return {};
}
