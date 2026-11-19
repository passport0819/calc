#include "aihelper.h"

#include "freetext.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>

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

// A percent divided by 100 a second time in the same product.
bool percentTwice(const QString &expression) {
    // "100%" is 1: a model that writes it meant "* 100" ("(N2 - N1) / N1 * 100%").
    static const QRegularExpression hundredPercent(QStringLiteral("(?<![\\d.])100\\s*(?:%|(?:percent|pct|prozent)\\b)"),
                                                   QRegularExpression::CaseInsensitiveOption);
    if (expression.contains(hundredPercent))
        return true;
    static const QRegularExpression percent(QStringLiteral("%|\\b(?:percent|pct|prozent)\\b"),
                                            QRegularExpression::CaseInsensitiveOption);
    // "/ 100", "/ (100 + N1)", "* 0.01", "* .01". A unit after the 100 makes
    // it an amount, not a hundredth: "N2 EUR / 100 g" is a price per 100 g.
    static const QRegularExpression hundredth(
        QStringLiteral("/\\s*\\(?\\s*100(?![\\d.])(?!\\s*\\p{L})|\\*\\s*\\(?\\s*0?\\.01(?!\\d)"),
        QRegularExpression::UseUnicodePropertiesOption);
    const QStringList terms = topLevelTerms(expression);
    return std::any_of(terms.cbegin(), terms.cend(),
                       [](const QString &t) { return t.contains(percent) && t.contains(hundredth); });
}

// True when every word of a term is clearly not money and at least one is a
// unit: "N1 km", "N1 kWh * N2", but not "N1 EUR", "N1 Euro", "N1 eur",
// "N1 €", "N2 * N1%" (no unit: the money may be in the number) or
// "Kapital * N1%" (a name may hold money). Placeholders, numbers, functions,
// constants, percent and times say nothing either way.
bool clearlyNoMoney(QString term) {
    term.replace(placeholderPattern(), QStringLiteral(" "));
    static const QRegularExpression currencySign(QStringLiteral("\\p{Sc}"), QRegularExpression::UseUnicodePropertiesOption);
    if (term.contains(currencySign))
        return false;
    static const QSet<QString> neutral{"sqrt", "cbrt", "round", "abs", "ln", "log10", "sin", "cos", "tan", "pi", "e",
                                       "percent", "pct", "prozent", "per", "year", "years", "yr", "month", "months",
                                       "week", "weeks", "day", "days", "d", "h", "min", "s"};
    // Words that FreeText reads as a mass but a sentence may mean as money.
    static const QSet<QString> moneyToo{"pound", "pounds", "pfund", "pfd"};
    // The units calc writes for a word that are no money ("Kilometer" is
    // "km"); a currency, "cent" or an unknown word is not among them.
    static const QSet<QString> units{"km", "m", "cm", "mm", "mi", "ft", "in", "yd", "g", "kg", "mg", "t", "oz",
                                     "lb", "L", "mL", "gal", "ha", "W", "kW", "(kW*h)", "J", "kcal", "°C", "°F",
                                     "K", "B", "kB", "MB", "GB", "TB", "bit", "knot", "deg"};
    static const QRegularExpression word(QStringLiteral("[\\p{L}_°][\\p{L}\\p{N}_]*"),
                                         QRegularExpression::UseUnicodePropertiesOption);
    bool unit = false;
    QRegularExpressionMatchIterator it = word.globalMatch(term);
    while (it.hasNext()) {
        const QString w = it.next().captured();
        if (neutral.contains(w.toLower()))
            continue;
        if (moneyToo.contains(w.toLower()))
            return false;
        const FreeText::Translation t = FreeText::translate(QStringLiteral("1 ") + w);
        const QString english = t.english.trimmed();
        if (t.currency || !t.unknownWord.isEmpty() || !t.questions.isEmpty() || t.partial
            || !english.startsWith(QLatin1String("1 ")) || !units.contains(english.mid(2).trimmed()))
            return false;
        unit = true;
    }
    return unit;
}

// Money divided by a year that nothing takes back: "N1 EUR * N2% / 1 year"
// is money per year where the line asked for money. A time multiplied in
// the same product ("N1 EUR / 1 year * N2 month", "N1 EUR * N2% * N3 month
// / year") or a conversion to a rate the line asks for ("N1 EUR / 1 year
// to EUR/month") is right. How the money is spelled does not matter: only
// an amount that is clearly no money ("N1 km / 1 year") may be divided by
// a year (clearlyNoMoney).
bool moneyPerYear(const QString &expression) {
    static const QRegularExpression to(QStringLiteral("\\bto\\b"));
    QString calculated = expression, target;
    const QRegularExpressionMatch conversion = to.match(expression);
    if (conversion.hasMatch()) {
        calculated = expression.left(conversion.capturedStart());
        target = expression.mid(conversion.capturedEnd());
    }
    static const QRegularExpression perTime(QStringLiteral("/\\s*(?:years?|yr|months?|weeks?|days?|d|h|min|s)\\b"));
    if (target.contains(perTime))
        return false;
    static const QRegularExpression perYear(
        QStringLiteral("(?:/|\\bper\\b)\\s*\\(?\\s*(?:1\\s*)?(?:years?|yr)\\b"));
    // A time that multiplies, at the start of the product or after "*",
    // maybe inside parentheses: "* N3 month", "* (N3 month / 1 year)",
    // "N3 d * ...". After "/" it divides and takes nothing back.
    static const QRegularExpression timeTimes(QStringLiteral(
        "(?:^|\\*)\\s*\\(*\\s*(?:N\\d+|\\d+(?:\\.\\d+)?)?\\s*(?:years?|yr|months?|weeks?|days?|d|h|min|s)\\b"));
    for (const QString &term : topLevelTerms(calculated)) {
        QRegularExpressionMatchIterator it = perYear.globalMatch(term);
        while (it.hasNext()) {
            const QRegularExpressionMatch m = it.next();
            QString rest = term;
            rest.replace(m.capturedStart(), m.capturedLength(), QString(m.capturedLength(), QLatin1Char(' ')));
            if (rest.contains(timeTimes))
                continue;
            if (!clearlyNoMoney(rest))
                return true;
        }
    }
    return false;
}

} // namespace

Masked mask(const QString &line) {
    Masked m;
    m.text = line;
    const QList<QPair<int, int>> spans = FreeText::numberSpans(line);
    // From the back, so earlier positions stay valid; numbered from the front.
    for (int i = int(spans.size()) - 1; i >= 0; --i)
        m.text.replace(spans.at(i).first, spans.at(i).second, QStringLiteral("N%1").arg(i + 1));
    for (const auto &span : spans)
        m.numbers << line.mid(span.first, span.second);
    return m;
}

bool clean(const Masked &masked, const QStringList &names) {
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

bool signsKept(const QString &maskedLine, const QString &expression, const QStringList &names, QString *error) {
    // Placeholders that a minus stands before in the line, with no operand
    // before the minus: "Kontostand -N1 Euro", "−N1 Grad". mask() leaves
    // the sign in the wording, so the model can drop it unseen.
    QSet<QString> negative;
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
        if (!operand)
            negative.insert(m.captured(1));
    }
    if (negative.isEmpty())
        return true;
    // In the answer each of them is negated or subtracted: a minus right
    // before it, maybe with an opening parenthesis between ("-(N1)").
    it = placeholderPattern().globalMatch(expression);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        if (!negative.contains(m.captured(1)))
            continue;
        int i = int(m.capturedStart()) - 1;
        while (i >= 0 && (expression.at(i).isSpace() || expression.at(i) == QLatin1Char('(')))
            --i;
        if (i < 0 || !isMinus(expression.at(i))) {
            if (error)
                *error = QStringLiteral("minus before N%1 lost").arg(m.captured(1));
            return false;
        }
        // A second minus before it takes the sign back: "N2 - -N1",
        // "-(-N1) + N2", "N2 - (-N1)" all add the number the line made
        // negative.
        int k = i - 1;
        while (k >= 0 && (expression.at(k).isSpace() || expression.at(k) == QLatin1Char('(')))
            --k;
        if (k >= 0 && isMinus(expression.at(k))) {
            if (error)
                *error = QStringLiteral("minus before N%1 lost").arg(m.captured(1));
            return false;
        }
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
        p.error = root.contains("error") ? root.value("error").toObject().value("message").toString()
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
        p.error = QStringLiteral("answer not in the agreed form: %1").arg(content.left(120).simplified());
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

QStringList allowedProviders() {
    return {QStringLiteral("mistral"),   QStringLiteral("google-vertex"),  QStringLiteral("google-ai-studio"),
            QStringLiteral("openai"),    QStringLiteral("azure"),          QStringLiteral("amazon-bedrock"),
            QStringLiteral("anthropic"), QStringLiteral("deepinfra"),      QStringLiteral("groq"),
            QStringLiteral("together"),  QStringLiteral("coreweave")};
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

void AiClient::cancel() {
    ++m_generation;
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
        QMetaObject::invokeMethod(this, [this, maskedLine, a] { emit answered(maskedLine, a); },
                                  Qt::QueuedConnection);
        return;
    }
    if (m_options.providers.isEmpty()) {
        // Without the list any provider could answer, also one in China.
        Answer a;
        a.status = Failed;
        a.detail = QStringLiteral("no allowed providers");
        QMetaObject::invokeMethod(this, [this, maskedLine, a] { emit answered(maskedLine, a); },
                                  Qt::QueuedConnection);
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
    m_reply = m_network->post(m_request, m_body);
    QNetworkReply *reply = m_reply;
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
    const QByteArray body = reply->readAll();
    if (m_timedOut) {
        a.status = Timeout;
    } else if (http == 401 || http == 403) {
        a.status = BadKey;
    } else if (http == 402) {
        a.status = Limit;
    } else if (http == 0) {
        a.status = Offline;
    } else if (http != 200) {
        a.status = Failed;
        // OpenRouter says why ("No endpoints found that ...").
        QString why = QJsonDocument::fromJson(body).object().value("error").toObject().value("message").toString();
        a.detail = QStringLiteral("AI error %1").arg(http);
        if (!why.isEmpty())
            a.detail += QStringLiteral(": ") + why.left(160).simplified();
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
