#include "freetext.h"

#include <algorithm>

#include <QHash>
#include <QRegularExpression>
#include <QSet>

namespace {

enum class Kind {
    Number,    // a number, already in English form
    Value,     // a constant or a notepad reference
    Unit,
    Function,
    Operator,  // + - * / ^ and the like, binary
    Postfix,   // % ! ^2
    Prefix,    // √
    Multiplier, // "Mio", "Tausend", "million": belongs to the number before it
    Open,
    Close,
    Convert,   // "to" once chosen
    Candidate, // a conversion word not yet decided ("nach", "in", "→")
    Currency,
    Unknown,
};

struct Entry {
    QString english;
    Kind kind;
    // A word calc reads only since the release after 0.6.4. A notepad
    // written before may use it as a name ("N = 12", "Bar = 200 €"), and
    // there the name keeps its meaning (see FreeText::isReserved).
    bool isNew = false;
};

using Dictionary = QHash<QString, Entry>;

// Marks the entries added after 0.6.4 where they are added.
constexpr bool New = true;

void add(Dictionary &d, const QStringList &words, const QString &english, Kind kind, bool isNew = false) {
    for (const QString &word : words)
        d.insert(word, {english, kind, isNew});
}

// Symbols that mean exactly one unit as written, upper and lower case
// counting ("m" is metre, "M" is nothing).
const Dictionary &symbols() {
    static const Dictionary d = [] {
        Dictionary d;
        const Kind U = Kind::Unit;
        for (const char *symbol : {"m", "km", "cm", "mm", "nm", "dm", "mi", "ft", "yd", "nmi", "g", "kg", "mg",
                                 "t", "lb", "oz", "s", "ms", "ns", "min", "h", "d", "L", "mL", "cL", "dL",
                                 "hL", "gal", "ha", "W", "kW", "MW", "GW", "mW", "J", "kJ",
                                 "MJ", "cal", "kcal", "Hz", "kHz", "MHz", "GHz", "V", "mV", "kV", "A", "mA", "Pa",
                                 "hPa", "kPa", "MPa", "bar", "mbar", "psi", "atm", "B", "kB", "MB", "GB", "TB",
                                 "KiB", "MiB", "GiB", "TiB", "bit", "kbit", "Mbit", "Gbit", "Tbit", "K", "rad",
                                 "mph", "PS", "°C", "°F"}) {
            const QString s = QString::fromUtf8(symbol);
            d.insert(s, {s, U});
        }
        // libqalculate knows watt-hours only as watt × hour.
        add(d, {"Wh"}, "(W*h)", U);
        add(d, {"kWh"}, "(kW*h)", U);
        add(d, {"MWh"}, "(MW*h)", U);
        add(d, {"µm", "um", "μm"}, "µm", U);
        add(d, {"µg", "ug", "μg"}, "µg", U);
        add(d, {"µs", "us", "μs"}, "µs", U);
        add(d, {"l"}, "L", U);
        add(d, {"ml"}, "mL", U);
        add(d, {"cl"}, "cL", U);
        add(d, {"dl"}, "dL", U);
        add(d, {"KB"}, "kB", U);
        add(d, {"lbs"}, "lb", U);
        add(d, {"°", "deg"}, "deg", U);
        add(d, {"kmh", "kph"}, "km/h", U);
        add(d, {"kn", "kt"}, "knot", U);
        add(d, {"oC", "°c"}, "°C", U);
        add(d, {"oF", "°f"}, "°F", U);
        // Powers typed without a raised digit, as on any keyboard ("m2"),
        // and the German "qm", "cbm" and "ccm".
        for (const QString &length : QStringList{"m", "km", "cm", "mm", "dm"}) {
            add(d, {length + QLatin1Char('2')}, length + QStringLiteral("^2"), U, New);
            add(d, {length + QLatin1Char('3')}, length + QStringLiteral("^3"), U, New);
        }
        add(d, {"qm", "sqm"}, "m^2", U, New);
        add(d, {"sqft"}, "ft^2", U, New);
        add(d, {"cbm"}, "m^3", U, New);
        add(d, {"ccm"}, "cm^3", U, New);
        add(d, {"N"}, "N", U, New);
        add(d, {"kN"}, "kN", U, New);
        add(d, {"Ah"}, "(A*h)", U, New);
        add(d, {"mAh"}, "(mA*h)", U, New);
        add(d, {"mmHg"}, "mmHg", U, New);
        add(d, {"ly"}, "ly", U, New);
        add(d, {"au"}, "au", U, New);
        add(d, {"hp"}, "hp", U, New);
        // The US kitchen measures, as calc's converter has them;
        // libqalculate's own "cup", "tbsp" and "tsp" are metric. With a
        // capital as in a recipe too; "CUP" is the Cuban peso.
        add(d, {"cup", "Cup"}, "cup_US", U, New);
        add(d, {"tbsp", "Tbsp"}, "tbsp_US", U, New);
        add(d, {"tsp", "Tsp"}, "tsp_US", U, New);
        add(d, {"floz"}, "fl_oz", U, New);
        add(d, {"qt"}, "liq_qt", U, New);
        add(d, {"DM"}, "DEM", Kind::Currency, New);
        // "billion" is 10^9 only in English; the German "Billion" is 10^12,
        // so only the lower-case word counts.
        add(d, {"billion", "billions"}, "1000000000", Kind::Multiplier, New);
        add(d, {"π"}, "pi", Kind::Value);
        add(d, {"e"}, "e", Kind::Value);
        return d;
    }();
    return d;
}

// Whole words, German and English, compared in lower case.
const Dictionary &words() {
    static const Dictionary d = [] {
        Dictionary d;
        const Kind U = Kind::Unit;
        // Length
        add(d, {"meter", "metern", "metre", "metres", "meters"}, "m", U);
        add(d, {"kilometer", "kilometern", "kilometre", "kilometres", "kilometers"}, "km", U);
        add(d, {"zentimeter", "zentimetern", "centimeter", "centimeters", "centimetre", "centimetres"}, "cm", U);
        add(d, {"millimeter", "millimetern", "millimeters", "millimetre", "millimetres"}, "mm", U);
        add(d, {"dezimeter", "dezimetern", "decimeter", "decimeters", "decimetre", "decimetres"}, "dm", U, New);
        add(d, {"mikrometer", "micrometer", "micrometers"}, "µm", U);
        add(d, {"zoll", "inch", "inches"}, "in", U);
        add(d, {"fuß", "fuss", "foot", "feet"}, "ft", U);
        add(d, {"yard", "yards"}, "yd", U);
        add(d, {"meile", "meilen", "mile", "miles"}, "mi", U);
        add(d, {"seemeile", "seemeilen", "nautical_mile"}, "nmi", U);
        add(d, {"lichtjahr", "lichtjahre", "lichtjahren", "lightyear", "lightyears"}, "ly", U, New);
        // Mass
        add(d, {"gramm", "gram", "grams", "gramme"}, "g", U);
        add(d, {"kilogramm", "kilogram", "kilograms", "kilo", "kilos"}, "kg", U);
        add(d, {"milligramm", "milligram", "milligrams"}, "mg", U);
        add(d, {"mikrogramm", "microgram", "micrograms"}, "µg", U, New);
        add(d, {"zentner"}, "zentner", U, New); // 50 kg
        add(d, {"stone", "stones"}, "stone", U, New);
        add(d, {"tonne", "tonnen", "tonnes"}, "t", U);
        add(d, {"unze", "unzen", "ounce", "ounces"}, "oz", U);
        add(d, {"pound", "pounds"}, "lb", U);
        // Time
        add(d, {"sekunde", "sekunden", "sek", "second", "seconds", "sec"}, "s", U);
        add(d, {"sek."}, "s", U, New);
        add(d, {"millisekunde", "millisekunden", "millisecond", "milliseconds"}, "ms", U);
        add(d, {"minute", "minuten", "minutes"}, "min", U);
        add(d, {"min."}, "min", U, New);
        add(d, {"stunde", "stunden", "std", "hour", "hours"}, "h", U);
        add(d, {"std."}, "h", U, New);
        add(d, {"tag", "tage", "tagen", "day", "days"}, "d", U);
        add(d, {"woche", "wochen", "week", "weeks"}, "week", U);
        add(d, {"monat", "monate", "monaten", "month", "months"}, "month", U);
        add(d, {"jahr", "jahre", "jahren", "year", "years"}, "year", U);
        // Volume and area
        add(d, {"liter", "litern", "litre", "litres", "liters"}, "L", U);
        add(d, {"ltr"}, "L", U, New);
        add(d, {"milliliter", "millilitre", "milliliters"}, "mL", U);
        add(d, {"zentiliter", "centiliter"}, "cL", U);
        add(d, {"deziliter", "deciliter"}, "dL", U);
        add(d, {"hektoliter", "hectoliter"}, "hL", U);
        add(d, {"kubikmeter"}, "m^3", U);
        add(d, {"kubikzentimeter"}, "cm^3", U);
        add(d, {"gallone", "gallonen", "gallon", "gallons"}, "gal", U);
        add(d, {"quadratmeter"}, "m^2", U);
        add(d, {"quadratkilometer"}, "km^2", U);
        add(d, {"quadratzentimeter"}, "cm^2", U);
        add(d, {"hektar", "hectare", "hectares"}, "ha", U);
        add(d, {"acre", "acres"}, "acre", U, New);
        add(d, {"cups"}, "cup_US", U, New);
        add(d, {"tablespoon", "tablespoons"}, "tbsp_US", U, New);
        add(d, {"teaspoon", "teaspoons"}, "tsp_US", U, New);
        add(d, {"pint", "pints"}, "liq_pt", U, New);
        add(d, {"quart", "quarts"}, "liq_qt", U, New);
        // Speed
        add(d, {"stundenkilometer"}, "km/h", U);
        add(d, {"knoten", "knot", "knots"}, "knot", U);
        // Energy, power, electricity, pressure
        add(d, {"watt"}, "W", U);
        add(d, {"kilowatt"}, "kW", U);
        add(d, {"megawatt"}, "MW", U, New);
        add(d, {"gigawatt"}, "GW", U, New);
        add(d, {"pferdestärke", "pferdestärken"}, "PS", U, New);
        add(d, {"horsepower"}, "hp", U, New);
        add(d, {"newton", "newtons"}, "N", U, New);
        add(d, {"kilowattstunde", "kilowattstunden", "kilowatthour", "kilowatthours"}, "(kW*h)", U);
        add(d, {"wattstunde", "wattstunden"}, "(W*h)", U);
        add(d, {"joule"}, "J", U);
        add(d, {"kilojoule"}, "kJ", U);
        add(d, {"kalorie", "kalorien", "calorie", "calories"}, "cal", U);
        add(d, {"kilokalorie", "kilokalorien", "kilocalorie", "kilocalories"}, "kcal", U);
        add(d, {"hertz"}, "Hz", U);
        add(d, {"volt"}, "V", U);
        add(d, {"ampere", "amp", "amps"}, "A", U);
        add(d, {"pascal"}, "Pa", U);
        add(d, {"hektopascal", "hectopascal"}, "hPa", U);
        add(d, {"bar"}, "bar", U, New); // "Bar" written as a German noun
        add(d, {"millibar"}, "mbar", U, New);
        // Data
        add(d, {"byte", "bytes"}, "B", U);
        add(d, {"kilobyte", "kilobytes"}, "kB", U);
        add(d, {"megabyte", "megabytes"}, "MB", U);
        add(d, {"gigabyte", "gigabytes"}, "GB", U);
        add(d, {"terabyte", "terabytes"}, "TB", U);
        add(d, {"kibibyte", "kibibytes"}, "KiB", U);
        add(d, {"mebibyte", "mebibytes"}, "MiB", U);
        add(d, {"gibibyte", "gibibytes"}, "GiB", U);
        add(d, {"bits"}, "bit", U);
        add(d, {"bit"}, "bit", U, New); // "Bit"; "bit" is a symbol of 0.6.4
        add(d, {"kilobit", "kilobits"}, "kbit", U);
        add(d, {"megabit", "megabits"}, "Mbit", U);
        add(d, {"gigabit", "gigabits"}, "Gbit", U);
        // Temperature and angles
        add(d, {"celsius"}, "°C", U);
        add(d, {"fahrenheit"}, "°F", U);
        add(d, {"kelvin"}, "K", U);
        add(d, {"grad", "degree", "degrees"}, "deg", U);
        add(d, {"radiant", "radian", "radians"}, "rad", U);
        // Functions
        const Kind F = Kind::Function;
        add(d, {"sqrt"}, "sqrt", F);
        add(d, {"cbrt", "kubikwurzel"}, "cbrt", F);
        for (const char *f : {"sin", "cos", "tan", "asin", "acos", "atan", "sinh", "cosh", "tanh", "ln",
                                 "abs", "exp", "round", "floor", "ceil"})
            add(d, {QString::fromLatin1(f)}, QString::fromLatin1(f), F);
        add(d, {"arcsin"}, "asin", F);
        add(d, {"arccos"}, "acos", F);
        add(d, {"arctan"}, "atan", F);
        add(d, {"log", "lg", "log10"}, "log10", F);
        add(d, {"log2", "ld", "lb2"}, "log2", F);
        add(d, {"betrag"}, "abs", F);
        add(d, {"runden", "gerundet"}, "round", F);
        // Constants
        add(d, {"pi"}, "pi", Kind::Value);
        // Common symbols typed in the wrong case.
        add(d, {"kg"}, "kg", U);
        add(d, {"km"}, "km", U);
        add(d, {"cm"}, "cm", U);
        add(d, {"mm"}, "mm", U);
        add(d, {"min"}, "min", U);
        add(d, {"kw"}, "kW", U);
        add(d, {"kwh"}, "(kW*h)", U);
        // Operator words
        add(d, {"plus", "und"}, "+", Kind::Operator);
        add(d, {"minus", "weniger"}, "-", Kind::Operator);
        add(d, {"mal", "times", "multipliziert"}, "*", Kind::Operator);
        add(d, {"durch", "geteilt", "dividiert"}, "/", Kind::Operator);
        add(d, {"hoch"}, "^", Kind::Operator);
        add(d, {"pro", "per"}, "/", Kind::Operator);
        add(d, {"prozent", "percent", "pct"}, "%", Kind::Postfix);
        add(d, {"promille", "permille"}, "‰", Kind::Postfix, New);
        add(d, {"mod", "modulo"}, "mod", Kind::Operator, New);
        add(d, {"divided"}, "/", Kind::Operator, New);
        add(d, {"multiplied"}, "*", Kind::Operator, New);
        add(d, {"squared"}, "^2", Kind::Postfix, New);
        add(d, {"cubed"}, "^3", Kind::Postfix, New);
        // Amounts in words after a number: "1,5 Mio", "3 Millionen".
        const Kind M = Kind::Multiplier;
        add(d, {"tsd", "tsd.", "tausend", "thousand", "thousands"}, "1000", M, New);
        add(d, {"mio", "mio.", "million", "millionen", "millions"}, "1000000", M, New);
        add(d, {"mrd", "mrd.", "milliarde", "milliarden"}, "1000000000", M, New);
        add(d, {"wurzel", "quadratwurzel"}, "√", Kind::Prefix);
        // Conversion words: which of them is the conversion is decided
        // from where they stand.
        for (const char *w : {"nach", "zu", "als", "to", "into", "as", "in"})
            add(d, {QString::fromLatin1(w)}, "to", Kind::Candidate);
        // Currencies, as libqalculate's codes. Only unambiguous names; a
        // code in lower case only where it is no word ("all", "top", "mad",
        // "try", "cup" stay unknown), in upper case every code works.
        const Kind C = Kind::Currency;
        add(d, {"euro", "euros", "eur"}, "EUR", C);
        add(d, {"cent", "cents", "ct", "eurocent", "eurocents", "euro-cent", "euro-cents"}, "eurocent", C);
        add(d, {"dollar", "dollars", "us-dollar", "us-dollars", "usd"}, "USD", C);
        add(d, {"franken", "schweizer franken", "chf"}, "CHF", C);
        add(d, {"pfund sterling", "sterling", "gbp"}, "GBP", C);
        add(d, {"yen", "jpy"}, "JPY", C);
        add(d, {"yuan", "renminbi", "cny"}, "CNY", C);
        add(d, {"bitcoin", "bitcoins", "btc"}, "BTC", C);
        add(d, {"rubel", "ruble", "rubles"}, "RUB", C);
        add(d, {"zloty", "złoty", "pln"}, "PLN", C);
        add(d, {"forint", "huf"}, "HUF", C);
        add(d, {"rupie", "rupien", "rupee", "rupees", "inr"}, "INR", C);
        // Not "sek": that is the German abbreviation of seconds.
        for (const char *code : {"nok", "dkk", "czk", "aud", "cad", "nzd", "sgd", "hkd", "krw", "zar",
                                    "mxn", "brl", "ils", "thb", "idr", "ron", "isk", "myr", "aed", "afn", "uah"})
            add(d, {QString::fromLatin1(code)}, QString::fromLatin1(code).toUpper(), C);
        return d;
    }();
    return d;
}

// Other ways to show a result, typed as the target of a conversion ("as
// fraction", "in hex", "als Dauer"), and what Qalc is asked for. They are in
// no dictionary: anywhere else the words are not understood, and they may
// name a line ("Dauer = 3 h").
const QHash<QString, QString> &shownForms() {
    static const QHash<QString, QString> forms = {
        {"bruch", "fraction"},     {"fraction", "fraction"}, {"hex", "hex"},          {"hexadezimal", "hex"},
        {"hexadecimal", "hex"},    {"binär", "bin"},         {"binary", "bin"},       {"bin", "bin"},
        {"dauer", "duration"},     {"duration", "duration"},
    };
    return forms;
}

struct Token {
    QString text;     // as typed
    QString english;  // what it becomes
    Kind kind = Kind::Unknown;
    bool space = false;
    // Where the token starts in the input; -1 for one calc added.
    int at = -1;
    // A character nobody sees (zero-width space, byte order mark, soft
    // hyphen), pasted from a web page: it separates like a space, but
    // counts as no space typed.
    bool invisible = false;
    // Read by a dictionary entry calc has only since after 0.6.4.
    bool newWord = false;
    // A number with an amount in words joined to it ("2 Mrd").
    bool multiplied = false;
    // A number whose thousands were grouped with spaces ("10 000").
    bool grouped = false;
    // A swallowed word whose text joins the word after it, not the one
    // before ("Grad" in "1 000 Grad Celsius" joins "Celsius").
    bool joinsNext = false;
    // The colon of a clock time ("1:30 h"), read as the hours or minutes
    // before it, where "/" may go on after the time ("4:30 min/km").
    bool clockRate = false;
};

// Every format character (zero-width space, byte order mark, the marks
// and isolates of right-to-left text) and the soft hyphen.
bool isInvisible(QChar c) {
    return c.category() == QChar::Other_Format || c.unicode() == 0x00AD;
}

// Abbreviations that may end in a full stop ("Std.", "Mio."); the stop is
// part of the word then, not a decimal point or a sentence's end. Not
// "SEK.": in capitals that is the Swedish krona at a sentence's end, never
// seconds.
bool takesFullStop(const QString &word) {
    static const QSet<QString> words = {"std", "min", "sek", "mio", "mrd", "tsd", "mwst", "ust"};
    if (word.toLower() == QLatin1String("sek"))
        return word == QLatin1String("sek") || word == QLatin1String("Sek");
    return words.contains(word.toLower());
}

bool isWordStart(QChar c) {
    return c.isLetter() || c == QChar(0x00B0) /* ° */ || c == QChar(0x00B5) /* µ */ || c == QLatin1Char('_');
}

// Letters, decimal digits and '_': "m²" is the word "m" and the power "²".
bool isWordChar(QChar c) {
    return c.isLetter() || c.isDigit() || c == QLatin1Char('_');
}

// The numbers as typed: digits with '.' or ',' between them, or a leading
// separator (",5"), and an optional exponent ("1e5", "2,5E-3", and
// "3e−20" with the minus sign calc itself prints).
const QRegularExpression &numberPattern() {
    static const QRegularExpression re(
        QStringLiteral("\\G(?:\\d+(?:[.,]\\d+)*|[.,]\\d+)(?:[eE][+\\-\\x{2212}]?\\d+)?"));
    return re;
}

QList<Token> tokenize(const QString &input) {
    QList<Token> tokens;
    int i = 0;
    while (i < input.size()) {
        const QChar c = input.at(i);
        const int at = i;
        if (c.isSpace()) {
            Token t;
            t.space = true;
            while (i < input.size() && input.at(i).isSpace())
                t.text += input.at(i++);
            t.at = at;
            tokens << t;
            continue;
        }
        if (isInvisible(c)) {
            Token t;
            t.space = true;
            t.invisible = true;
            while (i < input.size() && isInvisible(input.at(i)))
                t.text += input.at(i++);
            t.at = at;
            tokens << t;
            continue;
        }
        const QRegularExpressionMatch number = numberPattern().match(input, i);
        if (number.hasMatch() && (c.isDigit() || (i + 1 < input.size() && input.at(i + 1).isDigit()))) {
            Token t;
            t.text = number.captured();
            t.kind = Kind::Number;
            i += t.text.size();
            t.at = at;
            tokens << t;
            continue;
        }
        if (isWordStart(c)) {
            Token t;
            int end = i + 1;
            while (end < input.size() && isWordChar(input.at(end)))
                ++end;
            if (end < input.size() && input.at(end) == QLatin1Char('.') && takesFullStop(input.mid(i, end - i))
                && !(end + 1 < input.size() && input.at(end + 1).isDigit()))
                ++end;
            t.text = input.mid(i, end - i);
            i = end;
            t.at = at;
            tokens << t;
            continue;
        }
        Token t;
        // "**" typed together is the power, as in many programming
        // languages ("2**3" is 8); "* *" with a space stays two operators.
        if (input.mid(i, 2) == QLatin1String("->") || input.mid(i, 2) == QLatin1String("=>")
            || input.mid(i, 2) == QLatin1String("**")) {
            t.text = input.mid(i, 2);
            i += 2;
        } else if (c.isHighSurrogate() && i + 1 < input.size() && input.at(i + 1).isLowSurrogate()) {
            // An emoji or another character beyond the first 65536 is named
            // whole, never as half of it; a variation selector after it
            // belongs to it.
            int end = i + 2;
            if (end < input.size() && input.at(end) == QChar(0xFE0F))
                ++end;
            t.text = input.mid(i, end - i);
            i = end;
        } else {
            t.text = c;
            ++i;
        }
        t.at = at;
        tokens << t;
    }
    return tokens;
}

int nextSolid(const QList<Token> &tokens, int from) {
    for (int i = from; i < tokens.size(); ++i)
        if (!tokens.at(i).space)
            return i;
    return -1;
}

int previousSolid(const QList<Token> &tokens, int from) {
    for (int i = from; i >= 0; --i)
        if (!tokens.at(i).space)
            return i;
    return -1;
}

QString lower(const QString &s) { return s.toLower(); }

// Reads a typed number. Only one reading: returns it. A single separator
// before exactly three digits ("1,000", "12.500") is either a decimal point
// or a thousands separator; then the answer in choices decides, or a
// question is raised. Anything else malformed returns an empty string.
QString readNumber(const QString &typed, const QMap<QString, QString> &choices, FreeText::Translation &out) {
    static const QRegularExpression exponentPattern(QStringLiteral("[eE][+\\-\\x{2212}]?\\d+$"));
    QString mantissa = typed;
    QString exponent;
    const QRegularExpressionMatch e = exponentPattern.match(typed);
    if (e.hasMatch()) {
        exponent = e.captured().toLower();
        mantissa.chop(exponent.size());
        exponent.replace(QChar(0x2212), QLatin1Char('-'));
    }
    if (mantissa.startsWith(QLatin1Char('.')) || mantissa.startsWith(QLatin1Char(',')))
        mantissa.prepend(QLatin1Char('0'));

    const int commas = mantissa.count(QLatin1Char(','));
    const int dots = mantissa.count(QLatin1Char('.'));
    if (commas == 0 && dots == 0)
        return mantissa + exponent;

    auto groupsOfThree = [](const QStringList &parts) {
        if (parts.first().isEmpty() || parts.first().size() > 3)
            return false;
        // "0.000.001", "0,123.45": no group of thousands starts with 0
        // (as NumberText::plain has it).
        if (parts.size() > 1 && parts.first().startsWith(QLatin1Char('0')))
            return false;
        for (int i = 1; i < parts.size(); ++i)
            if (parts.at(i).size() != 3)
                return false;
        return true;
    };

    if (commas > 0 && dots > 0) {
        // The separator that comes last is the decimal one; the other
        // groups thousands and may appear only before it.
        const int lastComma = mantissa.lastIndexOf(QLatin1Char(','));
        const int lastDot = mantissa.lastIndexOf(QLatin1Char('.'));
        const QChar decimal = lastComma > lastDot ? QLatin1Char(',') : QLatin1Char('.');
        const QChar group = decimal == QLatin1Char(',') ? QLatin1Char('.') : QLatin1Char(',');
        if (mantissa.count(decimal) != 1)
            return {};
        const int point = mantissa.indexOf(decimal);
        const QString integer = mantissa.left(point);
        if (integer.contains(decimal) || !groupsOfThree(integer.split(group)))
            return {};
        return QString(integer).remove(group) + QLatin1Char('.') + mantissa.mid(point + 1) + exponent;
    }

    const QChar sep = commas > 0 ? QLatin1Char(',') : QLatin1Char('.');
    const QStringList parts = mantissa.split(sep);
    if (parts.size() > 2) {
        // "1.000.000" or "1,000,000": only thousands.
        if (!groupsOfThree(parts))
            return {};
        return parts.join(QString()) + exponent;
    }
    const QString integer = parts.at(0);
    const QString fraction = parts.at(1);
    const bool ambiguous = fraction.size() == 3 && integer.size() <= 3 && !integer.startsWith(QLatin1Char('0'));
    if (!ambiguous)
        return integer + QLatin1Char('.') + fraction + exponent;

    const QString key = sep == QLatin1Char(',') ? QStringLiteral("comma3") : QStringLiteral("dot3");
    const QString decimalReading = integer + QLatin1Char('.') + fraction;
    // The buttons show the two values plainly: "1" or "1000", "2.5" or "2500".
    QString shownDecimal = decimalReading;
    while (shownDecimal.endsWith(QLatin1Char('0')))
        shownDecimal.chop(1);
    if (shownDecimal.endsWith(QLatin1Char('.')))
        shownDecimal.chop(1);
    const QString thousandsReading = integer + fraction;
    const QString choice = choices.value(key);
    if (choice == QLatin1String("decimal") || choice == QLatin1String("thousands")) {
        if (!out.answered.contains(key))
            out.answered << key;
        return (choice == QLatin1String("decimal") ? decimalReading : thousandsReading) + exponent;
    }
    bool asked = false;
    for (const FreeTextQuestion &q : std::as_const(out.questions))
        asked = asked || q.key == key;
    if (!asked) {
        FreeTextQuestion q;
        q.key = key;
        q.subject = QStringLiteral("“%1”").arg(typed);
        q.options = {QStringLiteral("decimal"), QStringLiteral("thousands")};
        q.labels = {QStringLiteral("%1 (decimal %2)").arg(shownDecimal, sep == QLatin1Char(',') ? QStringLiteral("comma") : QStringLiteral("point")),
                    QStringLiteral("%1 (thousands)").arg(thousandsReading)};
        out.questions << q;
    }
    return decimalReading; // never calculated while the question is open
}

// Words that need an answer before they mean a unit.
bool ambiguousWord(const Token &t, const QMap<QString, QString> &choices, FreeText::Translation &out,
                   QString &english) {
    const QString w = lower(t.text);
    QString key;
    FreeTextQuestion q;
    if (w == QLatin1String("pfund") || w == QLatin1String("pfd")) {
        key = QStringLiteral("pfund");
        q.options = {QStringLiteral("lb"), QStringLiteral("pfund_de"), QStringLiteral("GBP")};
        q.labels = {QStringLiteral("pound (453.59 g)"), QStringLiteral("German Pfund (500 g)"),
                    QStringLiteral("pound sterling (GBP)")};
    } else if (QStringList{"kb", "mb", "gb", "tb"}.contains(w)
               && !QStringList{"kB", "KB", "MB", "GB", "TB"}.contains(t.text)) {
        key = QStringLiteral("bits:") + w;
        const QString prefix = w.at(0) == QLatin1Char('k') ? QStringLiteral("k") : QString(w.at(0).toUpper());
        q.options = {prefix + QLatin1Char('B'), prefix + QStringLiteral("bit")};
        q.labels = {QStringLiteral("%1 (bytes)").arg(prefix + QLatin1Char('B')),
                    QStringLiteral("%1 (bits)").arg(prefix + QStringLiteral("bit"))};
    } else {
        return false;
    }
    const QString choice = choices.value(key);
    if (q.options.contains(choice)) {
        if (!out.answered.contains(key))
            out.answered << key;
        english = choice;
        return true;
    }
    bool asked = false;
    for (const FreeTextQuestion &existing : std::as_const(out.questions))
        asked = asked || existing.key == key;
    if (!asked) {
        q.key = key;
        q.subject = QStringLiteral("“%1”").arg(t.text);
        out.questions << q;
    }
    english = q.options.first();
    return true;
}

const QSet<QString> &functionNames() {
    static const QSet<QString> names = [] {
        QSet<QString> set;
        for (auto it = words().cbegin(); it != words().cend(); ++it)
            if (it->kind == Kind::Function)
                set.insert(it->english);
        return set;
    }();
    return names;
}

QSet<QString> &currencyCodeSet() {
    static QSet<QString> codes;
    return codes;
}

QSet<QString> &dollarCodeSet() {
    static QSet<QString> codes;
    return codes;
}

std::function<double(const QString &, const QString &)> &unitRatio() {
    static std::function<double(const QString &, const QString &)> ratio;
    return ratio;
}

// Roots of units that come out as a plain amount ("m^2", "L" for a cube
// root), as Qalc answers.
std::function<bool(const QString &, int)> &plainRoot() {
    static std::function<bool(const QString &, int)> check;
    return check;
}

// A run of numbers with only spaces between them, from token first to the
// last number (*last). True when it is one number with its thousands
// grouped, as "10 000" and "1 234 567,50": one to three digits (no leading
// zero), then groups of exactly three, each after one space of the same kind
// (normal, no-break or narrow no-break). Three digits behind the comma or
// point ("10 000,500") could be one more group, so they are not read.
bool spaceGrouped(const QList<Token> &tokens, int first, int *last) {
    static const QRegularExpression start(QStringLiteral("^[1-9][0-9]{0,2}$"));
    static const QRegularExpression group(QStringLiteral("^[0-9]{3}$"));
    static const QRegularExpression lastGroup(QStringLiteral("^[0-9]{3}(?:[.,](?:[0-9]{1,2}|[0-9]{4,}))?$"));
    bool clean = start.match(tokens.at(first).text).hasMatch();
    QString separator;
    *last = first;
    while (true) {
        const int n = nextSolid(tokens, *last + 1);
        if (n < 0 || tokens.at(n).kind != Kind::Number)
            break;
        const QString between = n == *last + 2 ? tokens.at(*last + 1).text : QString();
        const bool space = between == QLatin1String(" ") || between == QChar(0x00A0) || between == QChar(0x202F);
        clean = clean && space && !tokens.at(*last + 1).invisible && (separator.isEmpty() || separator == between)
                && (*last == first || group.match(tokens.at(*last).text).hasMatch());
        separator = between;
        *last = n;
    }
    return clean && *last > first && lastGroup.match(tokens.at(*last).text).hasMatch();
}

// The name of a tax or a discount, as a label after a percentage: 1 for a
// tax, which is added ("100 € + 19 % MwSt"), 2 for the cash discount, which
// is taken off ("100 € - 2 % Skonto").
int percentLabel(const QString &word) {
    static const QSet<QString> taxes = {"mwst", "mwst.", "ust", "ust.", "mehrwertsteuer", "umsatzsteuer", "vat"};
    const QString w = lower(word);
    return taxes.contains(w) ? 1 : w == QLatin1String("skonto") ? 2 : 0;
}

// Two or three tokens that are one currency name ("US-Dollar", "Euro-Cent",
// "Pfund Sterling", "Schweizer Franken") become one token.
void joinCurrencyNames(QList<Token> &tokens) {
    for (int i = 0; i + 2 < tokens.size(); ++i) {
        const QString a = tokens.at(i).text.toLower();
        const QString b = tokens.at(i + 1).text;
        const QString c = tokens.at(i + 2).text.toLower();
        const bool usDollar = a == QLatin1String("us") && b == QLatin1String("-")
                              && (c == QLatin1String("dollar") || c == QLatin1String("dollars"));
        const bool euroCent = a == QLatin1String("euro") && b == QLatin1String("-")
                              && (c == QLatin1String("cent") || c == QLatin1String("cents"));
        const bool sterling = (a == QLatin1String("pfund") || a == QLatin1String("pfd")) && tokens.at(i + 1).space
                              && c == QLatin1String("sterling");
        const bool swiss = a == QLatin1String("schweizer") && tokens.at(i + 1).space && c == QLatin1String("franken");
        if (!usDollar && !euroCent && !sterling && !swiss)
            continue;
        tokens[i].text = usDollar || euroCent ? tokens.at(i).text + b + tokens.at(i + 2).text
                                  : tokens.at(i).text + QLatin1Char(' ') + tokens.at(i + 2).text;
        tokens.removeAt(i + 1);
        tokens.removeAt(i + 1);
    }
}

// A power word or sign after another power applies to the whole value
// before it, as spoken: "2 cubed squared" and "2³ squared" are (2³)² = 64,
// "2 squared hoch 3" (2²)³; libqalculate would read 2^3^2 as 2^(3^2).
// Powers typed with '^' only ("2^3^2") keep libqalculate's reading.
void groupPowers(QStringList &parts, QList<bool> &spaced) {
    auto isPower = [](const QString &p) { return p.size() > 1 && p.startsWith(QLatin1Char('^')); };
    auto isSign = [](const QString &p) { return p == QLatin1String("-") || p == QLatin1String("+"); };
    // Where the term that ends at part e starts.
    std::function<int(int)> termStart = [&](int e) -> int {
        if (parts.at(e) == QLatin1String(")")) {
            int depth = 0;
            for (int m = e; m >= 0; --m) {
                depth += parts.at(m) == QLatin1String(")") ? 1 : parts.at(m) == QLatin1String("(") ? -1 : 0;
                if (depth == 0)
                    return m > 0 && (functionNames().contains(parts.at(m - 1)) || parts.at(m - 1) == QStringLiteral("√"))
                               ? m - 1
                               : m;
            }
            return 0;
        }
        if ((isPower(parts.at(e)) || parts.at(e) == QLatin1String("!")) && e > 0)
            return termStart(e - 1);
        return e;
    };
    // The power before s, if any: where its base ends.
    auto baseBefore = [&](int s) {
        if (s >= 2 && parts.at(s - 1) == QLatin1String("^"))
            return s - 2;
        if (s >= 3 && isSign(parts.at(s - 1)) && parts.at(s - 2) == QLatin1String("^"))
            return s - 3;
        return -1;
    };
    for (int k = 1; k < parts.size(); ++k) {
        const bool afterPower = isPower(parts.at(k - 1)) || baseBefore(termStart(k - 1)) >= 0;
        if (!((isPower(parts.at(k)) && afterPower) || (parts.at(k) == QLatin1String("^") && isPower(parts.at(k - 1)))))
            continue;
        int start = termStart(k - 1);
        for (int base = baseBefore(start); base >= 0; base = baseBefore(start))
            start = termStart(base);
        parts.insert(k, QStringLiteral(")"));
        spaced.insert(k, false);
        parts.insert(start, QStringLiteral("("));
        spaced.insert(start, spaced.at(start));
        spaced[start + 1] = false;
        k += 2;
    }
}

} // namespace

namespace {
int &readingGeneration() {
    static int generation = 0;
    return generation;
}
} // namespace

void FreeText::setCurrencyCodes(const QSet<QString> &codes) {
    currencyCodeSet() = codes;
    ++readingGeneration();
}

void FreeText::setDollarCodes(const QSet<QString> &codes) {
    dollarCodeSet() = codes;
    ++readingGeneration();
}

void FreeText::setUnitRatio(std::function<double(const QString &, const QString &)> ratio) {
    unitRatio() = std::move(ratio);
    ++readingGeneration();
}

void FreeText::setPlainRoot(std::function<bool(const QString &, int)> check) {
    plainRoot() = std::move(check);
    ++readingGeneration();
}

int FreeText::generation() {
    return readingGeneration();
}

bool FreeText::readsAsOwnWords(const QString &name) {
    const QString n = name.trimmed();
    if (!n.contains(QLatin1Char(' ')))
        return false;
    // All its words are calc's ("per day", "in cm", "km h"), they are one of
    // calc's phrases ("light year", "divided by"), or the name begins or
    // ends with a word that joins it to what stands beside it ("pro Kopf"
    // in "1000 € pro Kopf", "Kosten in").
    const QStringList parts = n.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (std::all_of(parts.cbegin(), parts.cend(), [](const QString &p) { return isReserved(p); }))
        return true;
    const Translation t = translate(n);
    if (t.unknownWord.isEmpty() && t.questions.isEmpty())
        return true;
    auto joins = [](const QString &word) {
        const QString w = lower(word);
        if (w == QLatin1String("x") || w == QLatin1String("von") || w == QLatin1String("of"))
            return true;
        const auto it = words().constFind(w);
        return it != words().cend() && !it->isNew
               && (it->kind == Kind::Operator || it->kind == Kind::Candidate || it->kind == Kind::Prefix);
    };
    return joins(parts.constFirst()) || joins(parts.constLast());
}

bool FreeText::endsWithAmount(const QString &text) {
    const QList<Token> tokens = tokenize(text);
    // A number, with its units, currency or amount in words after it:
    // "50", "1000 €", "50 km", "2 Mio".
    auto amountWord = [](const Token &t) {
        if (QStringList{"€", "$", "£", "¥", "%", "‰", "²", "³"}.contains(t.text))
            return true;
        const Entry *entry = nullptr;
        if (const auto symbol = symbols().constFind(t.text); symbol != symbols().cend())
            entry = &*symbol;
        else if (const auto word = words().constFind(lower(t.text)); word != words().cend())
            entry = &*word;
        return entry
               && (entry->kind == Kind::Unit || entry->kind == Kind::Currency || entry->kind == Kind::Multiplier
                   || entry->kind == Kind::Postfix);
    };
    int last = previousSolid(tokens, int(tokens.size()) - 1);
    while (last >= 0 && tokens.at(last).kind != Kind::Number && amountWord(tokens.at(last)))
        last = previousSolid(tokens, last - 1);
    return last >= 0 && tokens.at(last).kind == Kind::Number;
}

bool FreeText::isReserved(const QString &name) {
    const QString n = name.trimmed();
    // A name of several words is a name, as in 0.6.4; readsAsOwnWords()
    // says where it could be calc's words instead.
    if (n.contains(QLatin1Char(' ')))
        return false;
    // "kb", "Pfund": words that ask what they mean, in any case. A word calc
    // reads only since after 0.6.4 may name a line, as it could then.
    static const QSet<QString> asking = {"kb", "mb", "gb", "tb", "pfund", "pfd"};
    const auto symbol = symbols().constFind(n);
    const auto word = words().constFind(lower(n));
    return (symbol != symbols().cend() && !symbol->isNew) || (word != words().cend() && !word->isNew)
           || asking.contains(lower(n))
           || lower(n) == QLatin1String("x") || lower(n) == QLatin1String("von") || lower(n) == QLatin1String("of");
}

QStringList FreeText::englishNames() {
    QSet<QString> names;
    for (const Dictionary *d : {&symbols(), &words()})
        for (auto it = d->cbegin(); it != d->cend(); ++it)
            if (it->kind == Kind::Unit || it->kind == Kind::Function || it->kind == Kind::Value)
                names.insert(it->english);
    names << QStringLiteral("pfund_de");
    QStringList list(names.cbegin(), names.cend());
    list.sort();
    return list;
}

QList<QPair<int, int>> FreeText::numberSpans(const QString &input) {
    QList<QPair<int, int>> spans;
    const QList<Token> tokens = tokenize(input);
    for (int i = 0; i < tokens.size(); ++i) {
        if (tokens.at(i).space || tokens.at(i).kind != Kind::Number)
            continue;
        // The numbers side by side: one with its thousands apart, or each.
        int last = i;
        const int end = spaceGrouped(tokens, i, &last) ? last : i;
        spans << qMakePair(tokens.at(i).at, tokens.at(end).at + int(tokens.at(end).text.size()) - tokens.at(i).at);
        for (int j = end + 1; j <= last; ++j)
            if (!tokens.at(j).space)
                spans << qMakePair(tokens.at(j).at, int(tokens.at(j).text.size()));
        i = last;
    }
    return spans;
}

bool FreeText::hasNumber(const QString &input) {
    int i = 0;
    while (i < input.size()) {
        if (isWordStart(input.at(i))) {
            do
                ++i;
            while (i < input.size() && isWordChar(input.at(i)));
        } else if (input.at(i).isDigit()) {
            return true;
        } else {
            ++i;
        }
    }
    return false;
}

FreeText::Translation FreeText::translate(const QString &input, const QMap<QString, QString> &choices,
                                          const Context &context) {
    Translation out;
    QList<Token> tokens = tokenize(input);
    joinCurrencyNames(tokens);
    static const QRegularExpression reference(QStringLiteral("^zzcalcref\\d+$"));

    // 1. Every token on its own.
    for (int i = 0; i < tokens.size(); ++i) {
        Token &t = tokens[i];
        if (t.space)
            continue;
        if (t.kind == Kind::Number) {
            t.english = readNumber(t.text, choices, out);
            if (t.english.isEmpty())
                t.kind = Kind::Unknown; // "1,2,3": meant as a number, not understood
            out.hasValue = true;
            continue;
        }
        const QChar c = t.text.at(0);
        if (isWordStart(c)) {
            QString english;
            if (reference.match(t.text).hasMatch()) {
                t.kind = Kind::Value;
                t.english = t.text;
            } else if (t.text.size() == 3 && t.text == t.text.toUpper() && currencyCodeSet().contains(t.text)) {
                // A currency code in upper case before any word: "SEK" is
                // the Swedish krona, only "sek" and "Sek." are seconds.
                t.kind = Kind::Currency;
                t.english = t.text;
            } else if (ambiguousWord(t, choices, out, english)) {
                t.kind = Kind::Unit;
                t.english = english;
            } else if (symbols().contains(t.text)) {
                const Entry &e = symbols().value(t.text);
                t.kind = e.kind;
                t.english = e.english;
                t.newWord = e.isNew;
            } else if (lower(t.text) == QLatin1String("mm") && t.text.at(0) == QLatin1Char('M')) {
                // "Mm" would be the megametre, a billion times "mm"; "MM"
                // could be either. Neither is read as millimetres.
                t.kind = Kind::Unknown;
            } else if (words().contains(lower(t.text))) {
                const Entry &e = words().value(lower(t.text));
                t.kind = e.kind;
                t.english = e.english;
                t.newWord = e.isNew;
            } else if (lower(t.text) == QLatin1String("x")) {
                t.kind = Kind::Operator; // checked below: only between values
                t.english = QStringLiteral("*");
            } else {
                t.kind = Kind::Unknown;
            }
            if (t.kind == Kind::Value)
                out.hasValue = true;
            if (lower(t.text) == QLatin1String("in")) {
                // "in" is also the inch; decided below.
                t.kind = Kind::Candidate;
            }
            continue;
        }
        static const QHash<QString, QPair<QString, Kind>> operators = {
            {"+", {"+", Kind::Operator}}, {"-", {"-", Kind::Operator}}, {"−", {"-", Kind::Operator}},
            {"–", {"-", Kind::Operator}}, {"*", {"*", Kind::Operator}}, {"×", {"*", Kind::Operator}},
            {"·", {"*", Kind::Operator}}, {"⋅", {"*", Kind::Operator}}, {"/", {"/", Kind::Operator}},
            {"÷", {"/", Kind::Operator}}, {":", {"/", Kind::Operator}}, {"^", {"^", Kind::Operator}},
            {"(", {"(", Kind::Open}},     {")", {")", Kind::Close}},     {"%", {"%", Kind::Postfix}},
            {"‰", {"‰", Kind::Postfix}},  {"**", {"^", Kind::Operator}},
            {"!", {"!", Kind::Postfix}},  {"²", {"^2", Kind::Postfix}},  {"³", {"^3", Kind::Postfix}},
            {"√", {"√", Kind::Prefix}},   {"→", {"to", Kind::Candidate}}, {"->", {"to", Kind::Candidate}},
            {"=>", {"to", Kind::Candidate}}, {"€", {"EUR", Kind::Currency}}, {"$", {"USD", Kind::Currency}},
            {"£", {"GBP", Kind::Currency}}, {"¥", {"JPY", Kind::Currency}},
        };
        const auto op = operators.constFind(t.text);
        if (op != operators.cend()) {
            t.english = op->first;
            t.kind = op->second;
        } else {
            t.kind = Kind::Unknown;
        }
    }

    // "1/2/2026", "31/12/2026", "2026-02-01" (since 0.10.0): written tight
    // like a date, with a day, a month and a year that exist, the line may
    // be two divisions or subtractions, as it was read until 0.9.0, or a
    // date, which the notepad does not calculate. Calc asks. Not where the
    // spelling goes on ("1/2/2026/2") or has spaces ("1 / 2 / 2026").
    for (int i = 0; i + 4 < tokens.size(); ++i) {
        auto digits = [&tokens](int at, int from, int to) {
            const Token &t = tokens.at(at);
            if (t.space || t.kind != Kind::Number || t.text.size() < from || t.text.size() > to)
                return -1;
            int value = 0;
            for (const QChar c : t.text) {
                if (c < QLatin1Char('0') || c > QLatin1Char('9'))
                    return -1;
                value = value * 10 + c.digitValue();
            }
            return value;
        };
        auto sign = [&tokens](int at, const char *typed) { return !tokens.at(at).space && tokens.at(at).text == QLatin1String(typed); };
        // Nothing glued on in front or behind.
        const bool begins = i == 0 || tokens.at(i - 1).space || tokens.at(i - 1).kind == Kind::Open;
        const bool ends = i + 5 >= tokens.size() || tokens.at(i + 5).space || tokens.at(i + 5).kind == Kind::Close;
        if (!begins || !ends)
            continue;
        auto year = [](int y) { return y >= 1900 && y <= 2100; };
        bool slashes = false, dashes = false;
        if (sign(i + 1, "/") && sign(i + 3, "/")) {
            const int a = digits(i, 1, 2), b = digits(i + 2, 1, 2), y = digits(i + 4, 4, 4);
            slashes = year(y) && a >= 1 && b >= 1 && ((a <= 31 && b <= 12) || (a <= 12 && b <= 31));
        } else if (sign(i + 1, "-") && sign(i + 3, "-")) {
            const int y = digits(i, 4, 4), m = digits(i + 2, 2, 2), d = digits(i + 4, 2, 2);
            dashes = year(y) && m >= 1 && m <= 12 && d >= 1 && d <= 31;
        }
        if (!slashes && !dashes)
            continue;
        QString typed;
        for (int j = i; j <= i + 4; ++j)
            typed += tokens.at(j).text;
        const QString key = QStringLiteral("date");
        const QString choice = choices.value(key);
        if (choice == QLatin1String("calculation") || choice == QLatin1String("date")) {
            if (!out.answered.contains(key))
                out.answered << key;
            if (choice == QLatin1String("date") && out.date.isEmpty())
                out.date = typed;
        } else {
            bool asked = false;
            for (const FreeTextQuestion &q : std::as_const(out.questions))
                asked = asked || q.key == key;
            if (!asked) {
                FreeTextQuestion q;
                q.key = key;
                q.subject = QStringLiteral("“%1”").arg(typed);
                q.options = {QStringLiteral("calculation"), QStringLiteral("date")};
                const QString between = slashes ? QStringLiteral(" ÷ ") : QStringLiteral(" − ");
                q.labels = {tokens.at(i).text + between + tokens.at(i + 2).text + between + tokens.at(i + 4).text,
                            QStringLiteral("a date")};
                out.questions << q;
            }
        }
        i += 4;
    }

    // A currency is a unit once calc has a rate for it; otherwise it stays
    // a currency and the line says that there is no rate.
    for (Token &t : tokens)
        if (!t.space && t.kind == Kind::Currency
            && (t.english == QLatin1String("eurocent") || currencyCodeSet().contains(t.english)))
            t.kind = Kind::Unit;

    // Cents next to dollars, or since 0.8.1 any currency but the euro
    // ("50 £ + 50 cents"): calc's cent is the euro's, and which one is meant
    // here calc does not know. The currency may be any of setDollarCodes
    // ("5 CAD", "5 GBP"), typed or behind a name of a line above
    // ("Preis = 5 $", "Preis + 50 ct").
    {
        static const QSet<QString> cents = {"cent", "cents", "ct"};
        bool dollar = false, cent = false;
        for (const Token &t : std::as_const(tokens)) {
            const bool money = t.kind == Kind::Unit || t.kind == Kind::Currency;
            dollar = dollar || (!t.space && t.english == QLatin1String("USD"))
                     || (!t.space && money && dollarCodeSet().contains(t.english))
                     // A currency without a rate is no euro either.
                     || (!t.space && t.kind == Kind::Currency && t.english != QLatin1String("EUR"))
                     || (!t.space && t.kind == Kind::Value && context.dollarReferences.contains(t.text));
            cent = cent || (!t.space && t.english == QLatin1String("eurocent") && cents.contains(lower(t.text)));
        }
        out.centsWithDollars = dollar && cent;
    }

    // "Bar 50 €", "- qm 20", "(Min. 5 €)", "Bar (50 €)": a word calc reads
    // as a unit only since after 0.6.4, before a number or a parenthesis
    // and not itself the unit of an amount, is a label there more likely
    // than a unit, so it stays not understood, as in 0.6.4. The old ones
    // keep their reading ("kg 5", "EUR 20"); within an amount the new ones
    // are units ("1 cup 2 tbsp", "3 qm (2)").
    for (int i = 0; i < tokens.size(); ++i) {
        Token &t = tokens[i];
        if (t.space || !t.newWord || !(t.kind == Kind::Unit || t.kind == Kind::Currency))
            continue;
        const int n = nextSolid(tokens, i + 1);
        const int p = previousSolid(tokens, i - 1);
        if (n >= 0 && (tokens.at(n).kind == Kind::Number || tokens.at(n).kind == Kind::Open)
            && (p < 0 || tokens.at(p).kind != Kind::Number))
            t.kind = Kind::Unknown;
    }

    // 2. Phrases of several words.
    for (int i = 0; i < tokens.size(); ++i) {
        Token &t = tokens[i];
        if (t.space)
            continue;
        const QString w = lower(t.text);
        const int n = nextSolid(tokens, i + 1);
        const QString next = n >= 0 ? lower(tokens.at(n).text) : QString();
        auto swallow = [&](int index) {
            tokens[index].kind = Kind::Operator;
            tokens[index].english.clear();
        };
        auto swallowNext = [&]() { swallow(n); };
        // The words after the next one, for phrases of three and four words.
        const int n2 = n >= 0 ? nextSolid(tokens, n + 1) : -1;
        const int n3 = n2 >= 0 ? nextSolid(tokens, n2 + 1) : -1;
        const QString next2 = n2 >= 0 ? lower(tokens.at(n2).text) : QString();
        const QString next3 = n3 >= 0 ? lower(tokens.at(n3).text) : QString();
        static const QHash<QString, QString> squareUnits = {
            {"ft", "ft^2"}, {"feet", "ft^2"}, {"foot", "ft^2"}, {"m", "m^2"}, {"km", "km^2"}, {"cm", "cm^2"},
            {"mi", "mi^2"}, {"yd", "yd^2"}, {"in", "in^2"}};
        if (w == QLatin1String("geteilt") && next == QLatin1String("durch")) {
            swallowNext();
        } else if (w == QLatin1String("multipliziert") && next == QLatin1String("mit")) {
            swallowNext();
        } else if (w == QLatin1String("dividiert") && next == QLatin1String("durch")) {
            swallowNext();
        } else if ((w == QLatin1String("divided") || w == QLatin1String("multiplied")) && next == QLatin1String("by")) {
            swallowNext();
        } else if ((w == QLatin1String("square") || w == QLatin1String("cube")) && t.kind == Kind::Unknown
                   && next == QLatin1String("root")) {
            // "square root of 16", "cube root of 27"
            if (w == QLatin1String("square")) {
                t.kind = Kind::Prefix;
                t.english = QStringLiteral("√");
            } else {
                t.kind = Kind::Function;
                t.english = QStringLiteral("cbrt");
            }
            swallowNext();
            if (next2 == QLatin1String("of"))
                swallow(n2);
        } else if (w == QLatin1String("to") && next == QLatin1String("the") && next2 == QLatin1String("power")
                   && next3 == QLatin1String("of")) {
            t.kind = Kind::Operator;
            t.english = QStringLiteral("^");
            swallowNext();
            swallow(n2);
            swallow(n3);
        } else if (w == QLatin1String("sq") && t.kind == Kind::Unknown && n >= 0
                   && squareUnits.contains(tokens.at(n).text)) {
            // "1 sq ft", "10 sq m"
            t.kind = Kind::Unit;
            t.english = squareUnits.value(tokens.at(n).text);
            swallowNext();
        } else if (w == QLatin1String("fl") && t.kind == Kind::Unknown && next == QLatin1String("oz")) {
            t.kind = Kind::Unit;
            t.english = QStringLiteral("fl_oz");
            swallowNext();
        } else if (w == QLatin1String("light") && t.kind == Kind::Unknown
                   && (next == QLatin1String("year") || next == QLatin1String("years"))) {
            t.kind = Kind::Unit;
            t.english = QStringLiteral("ly");
            swallowNext();
        } else if ((w == QLatin1String("wurzel") || w == QLatin1String("quadratwurzel")
                    || w == QLatin1String("kubikwurzel"))
                   && (next == QLatin1String("aus") || next == QLatin1String("von") || next == QLatin1String("of"))) {
            swallowNext();
        } else if ((w == QLatin1String("grad") || w == QLatin1String("degree") || w == QLatin1String("degrees"))
                   && (next == QLatin1String("celsius") || next == QLatin1String("fahrenheit")
                       || next == QLatin1String("kelvin"))) {
            // "100 Grad Celsius", "100 degrees Fahrenheit", "100 Grad
            // Kelvin": the scale alone. "Grad" belongs to the scale, so a
            // number before it stays a number ("1 000 Grad Celsius").
            t.kind = Kind::Operator;
            t.english.clear();
            t.joinsNext = true;
        } else if ((t.kind == Kind::Postfix && (t.english == QLatin1String("%") || t.english == QStringLiteral("‰")))
                   && (next == QLatin1String("von") || next == QLatin1String("vom") || next == QLatin1String("of"))) {
            // "19 % von 340": the share of 340; "0,5 Promille von 1000" too.
            tokens[n].kind = Kind::Operator;
            tokens[n].english = QStringLiteral("*");
        } else if ((w == QLatin1String("im") || w == QLatin1String("zum")) && next == QLatin1String("quadrat")) {
            t.kind = Kind::Postfix;
            t.english = QStringLiteral("^2");
            swallowNext();
        } else if (w == QLatin1String("quadrat") && t.kind == Kind::Unknown) {
            // "20 Quadrat Meter" is Quadratmeter written as two words. Before
            // any other unit the word stays not understood; behind a unit
            // ("5 m Quadrat") or a number ("5 Quadrat") it is the power.
            const int p = previousSolid(tokens, i - 1);
            const bool unitNext = n >= 0 && tokens.at(n).kind == Kind::Unit
                                  && !(p >= 0 && tokens.at(p).kind == Kind::Unit);
            if (!unitNext) {
                t.kind = Kind::Postfix;
                t.english = QStringLiteral("^2");
            } else if (QStringList{"m", "km", "dm", "cm", "mm", "mi", "yd", "ft", "in"}.contains(tokens.at(n).english)) {
                t.kind = Kind::Unit;
                t.english = tokens.at(n).english + QStringLiteral("^2");
                swallowNext();
            }
        }
    }

    // Operators that were swallowed into a phrase vanish; their text joins
    // the word before them, so a message names the phrase as typed
    // ("im Quadrat 3").
    for (int i = tokens.size() - 1; i >= 0; --i) {
        if (tokens.at(i).space || tokens.at(i).kind != Kind::Operator || !tokens.at(i).english.isEmpty())
            continue;
        const int after = tokens.at(i).joinsNext ? nextSolid(tokens, i + 1) : -1;
        if (after >= 0) {
            QString text;
            for (int j = i; j < after; ++j)
                if (!tokens.at(j).invisible)
                    text += tokens.at(j).text;
            tokens[after].text.prepend(text);
            tokens[after].at = tokens.at(i).at;
            tokens.erase(tokens.begin() + i, tokens.begin() + after);
            continue;
        }
        const int p = previousSolid(tokens, i - 1);
        if (p < 0) {
            tokens.removeAt(i);
            continue;
        }
        for (int j = p + 1; j <= i; ++j)
            if (!tokens.at(j).invisible)
                tokens[p].text += tokens.at(j).text;
        tokens.erase(tokens.begin() + p + 1, tokens.begin() + i + 1);
        i = p + 1;
    }

    // "10 000", "1 234 567,50 €": thousands grouped with spaces are one
    // number. Not beside a name, a parenthesis or an amount it could be
    // multiplied with or belong to ("a 10 000", "(2) 10 000", "5 € 10 000"):
    // there it stays two numbers next to each other, not understood.
    for (int i = 0; i < tokens.size(); ++i) {
        if (tokens.at(i).space || tokens.at(i).kind != Kind::Number)
            continue;
        int last = i;
        const bool clean = spaceGrouped(tokens, i, &last);
        const int p = previousSolid(tokens, i - 1);
        const int n = nextSolid(tokens, last + 1);
        auto begins = [&tokens](int at) {
            return at < 0 || tokens.at(at).kind == Kind::Operator || tokens.at(at).kind == Kind::Open
                   || tokens.at(at).kind == Kind::Unknown;
        };
        // "€ 10 000": a unit or currency before its number.
        const bool unitBefore = p >= 0 && (tokens.at(p).kind == Kind::Unit || tokens.at(p).kind == Kind::Currency)
                                && begins(previousSolid(tokens, p - 1));
        const bool before = begins(p) || unitBefore || tokens.at(p).kind == Kind::Function
                            || tokens.at(p).kind == Kind::Prefix;
        const bool after = n < 0
                           || QList<Kind>{Kind::Operator, Kind::Close, Kind::Unit, Kind::Currency, Kind::Postfix,
                                          Kind::Candidate, Kind::Multiplier, Kind::Unknown}
                                  .contains(tokens.at(n).kind);
        if (!clean || !before || !after) {
            i = last;
            continue;
        }
        Token &number = tokens[i];
        for (int j = i + 1; j <= last; ++j) {
            number.text += tokens.at(j).text;
            number.english += tokens.at(j).english;
        }
        number.grouped = true;
        tokens.erase(tokens.begin() + i + 1, tokens.begin() + last + 1);
    }

    // "1,5 Mio", "3 Tausend": the amount in words belongs to the number
    // right before it, as one value, so "2 Mrd / 80 Mio" is 25. Anywhere
    // else ("Mio Euro", the exponent in "10 ^ 2 Mio" or "2^-1 Tsd") it is
    // not understood. After a division only when what is divided is an
    // amount in words too: "1/2 Mio" may be half a million or one two-
    // millionth, "100 / 2 Mio" fifty million or 0.00005.
    for (int i = 0; i < tokens.size(); ++i) {
        if (tokens.at(i).space || tokens.at(i).kind != Kind::Multiplier)
            continue;
        const int p = previousSolid(tokens, i - 1);
        int before = p >= 0 ? previousSolid(tokens, p - 1) : -1;
        auto isOperator = [&tokens](int at, const char *english) {
            return at >= 0 && tokens.at(at).kind == Kind::Operator && tokens.at(at).english == QLatin1String(english);
        };
        // A sign belongs to the number: "2 ^ -1 Mio" is still an exponent.
        if (isOperator(before, "-") || isOperator(before, "+")) {
            const int sign = before;
            const int operand = previousSolid(tokens, sign - 1);
            if (operand >= 0 && tokens.at(operand).kind == Kind::Operator)
                before = operand;
        }
        const bool exponent = isOperator(before, "^");
        const int dividend = isOperator(before, "/") ? previousSolid(tokens, before - 1) : -1;
        const bool divisor = isOperator(before, "/") && !(dividend >= 0 && tokens.at(dividend).multiplied);
        if (p < 0 || tokens.at(p).kind != Kind::Number || exponent || divisor) {
            tokens[i].kind = Kind::Unknown;
            continue;
        }
        tokens[p].multiplied = true;
        tokens[p].english = QStringLiteral("(%1*%2)").arg(tokens.at(p).english, tokens.at(i).english);
        // One token from here on, with the text as typed ("1,5 Mio").
        for (int j = p + 1; j <= i; ++j)
            tokens[p].text += tokens.at(j).text;
        tokens.erase(tokens.begin() + p + 1, tokens.begin() + i + 1);
        i = p;
    }

    // "100 € + 19 % MwSt", "100 € - 2 % Skonto": the tax's or discount's name
    // is only a label after a percentage added to or taken off what stands
    // before it, where a sum goes on or ends. A tax is only ever added: "119
    // € - 19 %" is not the net price. A cash discount is only ever taken
    // off: "100 € + 2 % Skonto" is no price. Anywhere else, and without a
    // percentage, the word is not understood.
    for (int i = 0; i < tokens.size(); ++i) {
        const int label = tokens.at(i).space || tokens.at(i).kind != Kind::Unknown ? 0 : percentLabel(tokens.at(i).text);
        if (!label)
            continue;
        const int percent = previousSolid(tokens, i - 1);
        const int number = percent >= 0 ? previousSolid(tokens, percent - 1) : -1;
        const int sign = number >= 0 ? previousSolid(tokens, number - 1) : -1;
        const int base = sign >= 0 ? previousSolid(tokens, sign - 1) : -1;
        const int next = nextSolid(tokens, i + 1);
        auto isSign = [&tokens](int at, const char *english) {
            return tokens.at(at).kind == Kind::Operator && tokens.at(at).english == QLatin1String(english);
        };
        if (base < 0 || tokens.at(percent).kind != Kind::Postfix || tokens.at(percent).english != QLatin1String("%")
            || tokens.at(number).kind != Kind::Number
            || !isSign(sign, label == 1 ? "+" : "-")
            || !QList<Kind>{Kind::Number, Kind::Value, Kind::Unit, Kind::Currency, Kind::Close, Kind::Postfix}
                    .contains(tokens.at(base).kind)
            || !(next < 0 || tokens.at(next).kind == Kind::Close || tokens.at(next).kind == Kind::Candidate
                 || isSign(next, "+") || isSign(next, "-")))
            continue;
        for (int j = percent + 1; j <= i; ++j)
            if (!tokens.at(j).invisible)
                tokens[percent].text += tokens.at(j).text;
        tokens.erase(tokens.begin() + percent + 1, tokens.begin() + i + 1);
        i = percent;
    }

    // 3. "x" multiplies only between two values.
    auto valueLike = [](Kind k) { return k == Kind::Number || k == Kind::Value || k == Kind::Unit; };
    for (int i = 0; i < tokens.size(); ++i) {
        Token &t = tokens[i];
        if (t.space || lower(t.text) != QLatin1String("x") || t.kind != Kind::Operator)
            continue;
        const int p = previousSolid(tokens, i - 1);
        int n = nextSolid(tokens, i + 1);
        // "12 in x 8 in": the "in" right after a number is the inch here
        // (step 4 decides so); with a unit behind the x ("12 in x cm") it
        // could be a conversion.
        const int number = p >= 0 ? previousSolid(tokens, p - 1) : -1;
        const bool inch = p >= 0 && tokens.at(p).kind == Kind::Candidate && lower(tokens.at(p).text) == QLatin1String("in")
                          && number >= 0 && tokens.at(number).kind == Kind::Number
                          && !(n >= 0 && tokens.at(n).kind == Kind::Unit);
        // "5 x -3": the sign of the number behind it, written right at it.
        // Any other spacing ("5x - 3", "5 x - 3") could take 3 from 5x.
        if (p >= 0 && n >= 0 && tokens.at(n).kind == Kind::Operator
            && (tokens.at(n).english == QLatin1String("-") || tokens.at(n).english == QLatin1String("+"))
            && tokens.at(i - 1).space && tokens.at(i + 1).space) {
            const int value = nextSolid(tokens, n + 1);
            if (value < 0 || value == n + 1) // at the end it is still being typed
                n = value;
        }
        const bool before = p >= 0 && (valueLike(tokens.at(p).kind) || tokens.at(p).kind == Kind::Close
                                       || tokens.at(p).kind == Kind::Postfix || inch);
        const bool after = n >= 0 && (valueLike(tokens.at(n).kind) || tokens.at(n).kind == Kind::Open
                                      || tokens.at(n).kind == Kind::Prefix || tokens.at(n).kind == Kind::Function);
        // "5 x" at the end: the multiplication is still being typed.
        if (!before || (!after && n >= 0))
            t.kind = Kind::Unknown;
    }

    // 4. The conversion: the last conversion word that is followed by
    // nothing but units. Any other "in" after a number is the inch.
    int conversion = -1;
    // "in %" is looked for first, so a conversion after it ("0,5 in % in
    // m") cannot hide it.
    bool percentTarget = false;
    for (int pass = 0; pass < 2 && conversion < 0 && !percentTarget; ++pass) {
        for (int i = tokens.size() - 1; i >= 0 && conversion < 0; --i) {
            if (tokens.at(i).space || tokens.at(i).kind != Kind::Candidate)
                continue;
            if (previousSolid(tokens, i - 1) < 0)
                continue;
            // "0,25 in %", "3/4 as percent": the value shown in percent, never
            // the inch. Qalc refuses it for a value with a unit. Around the
            // whole line, parentheses change nothing ("(1/4 in %)"); anything
            // else after it ("0,5 in % * 2", "1/4 in % von 200", "0,5 in % in
            // m") has no reading calc could be sure of.
            const int target = nextSolid(tokens, i + 1);
            const bool percent = target >= 0 && tokens.at(target).kind == Kind::Postfix
                                 && tokens.at(target).english == QLatin1String("%");
            // "0,5 in ‰": no conversion calc has, and never the inch.
            if (pass == 0 && target >= 0 && tokens.at(target).kind == Kind::Postfix
                && tokens.at(target).english == QStringLiteral("‰")) {
                QString typed;
                for (int j = i; j <= target; ++j)
                    if (!tokens.at(j).invisible)
                        typed += tokens.at(j).text;
                if (out.unknownWord.isEmpty())
                    out.unknownWord = typed.trimmed();
                tokens[i].kind = Kind::Unknown;
                break;
            }
            // "0,75 as fraction", "255 in hex", "1,5 h als Dauer" (since
            // 0.10.0): another way to show the result. Only as the whole
            // target at the very end of the line, and never the inch; Qalc
            // works it out. Anywhere else the word stays not understood.
            if (pass == 0 && target >= 0 && tokens.at(target).kind == Kind::Unknown
                && nextSolid(tokens, target + 1) < 0 && shownForms().contains(lower(tokens.at(target).text))) {
                tokens[target].kind = Kind::Unit;
                tokens[target].english = shownForms().value(lower(tokens.at(target).text));
                conversion = i;
                break;
            }
            if (pass == 0 && !percent)
                continue;
            if (percent) {
                percentTarget = true;
                QList<int> closes, opens;
                bool other = false;
                for (int j = nextSolid(tokens, target + 1); j >= 0; j = nextSolid(tokens, j + 1)) {
                    if (tokens.at(j).kind == Kind::Close)
                        closes << j;
                    else
                        other = true;
                }
                for (int j = nextSolid(tokens, 0); j >= 0 && opens.size() < closes.size();
                     j = nextSolid(tokens, j + 1)) {
                    if (tokens.at(j).kind != Kind::Open)
                        break;
                    opens << j;
                }
                // The leading parentheses must be the ones the trailing close.
                int depth = 0;
                bool enclosing = !other && opens.size() == closes.size();
                for (int j = opens.isEmpty() ? i : opens.last() + 1; enclosing && j < i; ++j) {
                    if (tokens.at(j).space)
                        continue;
                    depth += tokens.at(j).kind == Kind::Open ? 1 : tokens.at(j).kind == Kind::Close ? -1 : 0;
                    enclosing = depth >= 0;
                }
                if (enclosing && depth == 0) {
                    for (int k = closes.size() - 1; k >= 0; --k)
                        tokens.removeAt(closes.at(k));
                    for (int k = opens.size() - 1; k >= 0; --k)
                        tokens.removeAt(opens.at(k));
                    conversion = i - int(opens.size());
                    tokens[target - opens.size()].kind = Kind::Unit;
                } else {
                    QString typed;
                    for (int j = i; j <= target; ++j)
                        if (!tokens.at(j).invisible)
                            typed += tokens.at(j).text;
                    if (out.unknownWord.isEmpty())
                        out.unknownWord = typed.trimmed();
                    tokens[i].kind = Kind::Unknown;
                }
                break;
            }
            bool unit = false;
            bool onlyUnits = true;
            int depth = 0;
            for (int j = i + 1; j < tokens.size(); ++j) {
                const Token &u = tokens.at(j);
                if (u.space)
                    continue;
                if (u.kind == Kind::Unit || (u.kind == Kind::Candidate && lower(u.text) == QLatin1String("in"))) {
                    unit = true;
                } else if (u.kind == Kind::Operator && (u.english == "/" || u.english == "*" || u.english == "^")) {
                } else if (u.kind == Kind::Number && j > 0 && previousSolid(tokens, j - 1) >= 0
                           && tokens.at(previousSolid(tokens, j - 1)).english == QLatin1String("^")) {
                } else if (u.kind == Kind::Postfix && u.english.startsWith(QLatin1Char('^'))) {
                } else if (u.kind == Kind::Open) {
                    ++depth;
                } else if (u.kind == Kind::Close && depth > 0) {
                    --depth;
                } else {
                    onlyUnits = false;
                }
            }
            if (unit && onlyUnits)
                conversion = i;
        }
    }
    for (int i = 0; i < tokens.size(); ++i) {
        Token &t = tokens[i];
        if (t.space || t.kind != Kind::Candidate)
            continue;
        if (i == conversion) {
            t.kind = Kind::Convert;
            t.english = QStringLiteral("to");
            out.conversionAt = t.at;
            continue;
        }
        if (conversion >= 0 && i > conversion) {
            // Part of the target: "5 cm in in" converts to inches.
            t.kind = lower(t.text) == QLatin1String("in") ? Kind::Unit : Kind::Unknown;
            t.english = QStringLiteral("in");
            continue;
        }
        const int p = previousSolid(tokens, i - 1);
        const int n = nextSolid(tokens, i + 1);
        // Only right after a typed number: "a in" after a name is a
        // conversion still being typed, not inches.
        const bool afterNumber = p >= 0 && tokens.at(p).kind == Kind::Number;
        if (lower(t.text) == QLatin1String("in") && afterNumber) {
            t.kind = Kind::Unit; // 5 in, 5 in + 3 cm
            t.english = QStringLiteral("in");
        } else if (n < 0 && p >= 0 && conversion < 0) {
            // "5 kg in", "5 kg nach": the target is still to come.
            t.kind = Kind::Convert;
            t.english = QStringLiteral("to");
            out.conversionAt = t.at;
        } else {
            t.kind = Kind::Unknown;
        }
    }

    // "5 in cm", "12 in mm" (since 0.10.0): one typed number, "in", one unit
    // of length and nothing else. The number has no unit, so until 0.9.0 the
    // line was refused; "in" may as well be the inch (5 in = 12.7 cm). Calc
    // asks. A name is no typed number ("a in cm"), and any other conversion
    // word is none of the inch ("5 to cm").
    if (conversion >= 0 && lower(tokens.at(conversion).text) == QLatin1String("in") && unitRatio()) {
        const int number = previousSolid(tokens, conversion - 1);
        const int target = nextSolid(tokens, conversion + 1);
        if (number >= 0 && tokens.at(number).kind == Kind::Number && !tokens.at(number).english.isEmpty()
            && previousSolid(tokens, number - 1) < 0 && target >= 0 && tokens.at(target).kind == Kind::Unit
            && nextSolid(tokens, target + 1) < 0
            // "5 in in" is no question of which "in": refused as before.
            && tokens.at(target).english != QLatin1String("in")
            && unitRatio()(QStringLiteral("in"), tokens.at(target).english) > 0) {
            const QString key = QStringLiteral("inch");
            const QString choice = choices.value(key);
            if (choice == QLatin1String("inches") || choice == QLatin1String("number")) {
                if (!out.answered.contains(key))
                    out.answered << key;
                // As "5 in in cm" typed in its place.
                if (choice == QLatin1String("inches")) {
                    tokens[number].english += QStringLiteral(" in");
                    out.conversionBaseEnd = tokens.at(conversion).at + int(tokens.at(conversion).text.size());
                }
            } else {
                bool asked = false;
                for (const FreeTextQuestion &q : std::as_const(out.questions))
                    asked = asked || q.key == key;
                if (!asked) {
                    FreeTextQuestion q;
                    q.key = key;
                    q.subject = QStringLiteral("“%1 in”").arg(tokens.at(number).text);
                    q.options = {QStringLiteral("inches"), QStringLiteral("number")};
                    q.labels = {QStringLiteral("%1 inches").arg(tokens.at(number).text),
                                QStringLiteral("%1 without a unit").arg(tokens.at(number).text)};
                    out.questions << q;
                }
            }
        }
    }

    // The text from one token to another as typed, for a message.
    auto typed = [&tokens](int from, int to) {
        QString s;
        for (int j = from; j <= to; ++j)
            if (!tokens.at(j).invisible)
                s += tokens.at(j).text;
        return s.trimmed();
    };
    auto refuse = [&out](const QString &what) {
        if (out.unknownWord.isEmpty())
            out.unknownWord = what;
    };

    // Amounts next to each other with nothing between them. Of one kind,
    // each unit smaller than the one before, they are one amount and added
    // up, as spoken: "2 kg 500 g" is 2.5 kg, "1 h 30 min" 90 min
    // (libqalculate itself would add only some pairs and multiply the
    // rest: 2 kg × 500 g). The sum is one value in parentheses, so
    // "1 h 30 min * 2" doubles all of it. Amounts of two kinds ("2 kg 3 m"),
    // the same or a larger unit again ("4 m 5 m" may be a room of 4 by 5,
    // "30 min 1 h"), a temperature ("100 °C 5 K") and a bare number after
    // an amount ("5 Euro 500", "1 m 80") have no reading calc could be sure
    // of: not understood. Each amount is a plain number and its unit; only
    // the first number may be a power or a fraction, and the amounts stand
    // where a value begins (see below).
    auto isOperator = [&tokens](int at, const char *english) {
        return at >= 0 && tokens.at(at).kind == Kind::Operator && tokens.at(at).english == QLatin1String(english);
    };
    auto isPercent = [&tokens](int at) {
        return tokens.at(at).kind == Kind::Postfix
               && (tokens.at(at).english == QLatin1String("%") || tokens.at(at).english == QStringLiteral("‰"));
    };
    // Where the term that ends at token at begins: a number, a name, or a
    // whole parenthesis; -1 for anything else.
    auto termStart = [&tokens](int at) {
        if (at < 0)
            return -1;
        if (tokens.at(at).kind == Kind::Number || tokens.at(at).kind == Kind::Value)
            return at;
        if (tokens.at(at).kind != Kind::Close)
            return -1;
        int depth = 0;
        for (int j = at; j >= 0; --j) {
            depth += tokens.at(j).kind == Kind::Close ? 1 : tokens.at(j).kind == Kind::Open ? -1 : 0;
            if (depth == 0)
                return j;
        }
        return -1;
    };
    auto isAngle = [&tokens](int at) {
        return tokens.at(at).kind == Kind::Unit
               && (tokens.at(at).english == QLatin1String("deg") || tokens.at(at).english == QLatin1String("rad"));
    };
    auto isRoot = [&tokens](int at) {
        return at >= 0
               && ((tokens.at(at).kind == Kind::Prefix && tokens.at(at).english == QStringLiteral("√"))
                   || (tokens.at(at).kind == Kind::Function
                       && (tokens.at(at).english == QLatin1String("sqrt")
                           || tokens.at(at).english == QLatin1String("cbrt"))));
    };
    auto temperature = [&tokens](int at) {
        return QStringList{"°C", "°F", "K"}.contains(tokens.at(at).english);
    };
    // Where an amount of two numbers may begin: at the start, after an
    // opening parenthesis or an operator that does not bind its first number
    // tighter than the rest of the amount, as "2^5 € 50" and "10/1:30 h" do.
    auto amountMayBegin = [&](int at) {
        const int before = previousSolid(tokens, at - 1);
        if (before < 0 || tokens.at(before).kind == Kind::Open || tokens.at(before).kind == Kind::Unknown)
            return true;
        if (isOperator(before, "+") || isOperator(before, "-"))
            return !isOperator(previousSolid(tokens, before - 1), "^");
        return isOperator(before, "*") || (isOperator(before, "/") && before != at - 1);
    };
    // "1:30 h", "1:30 min": a colon between a whole number and two digits
    // below 60, right before hours or minutes, is a clock time: one hour and
    // thirty minutes, as "1 h 30 min" typed in its place, and refused where
    // that would be. Anything else with a colon right before hours or minutes
    // ("1:75 h", "1:5 h", "1:30:15 h") is neither a time nor surely a
    // division; with spaces around the colon ("90 : 30 h") it divides.
    for (int i = 0; i < tokens.size(); ++i) {
        if (tokens.at(i).text != QLatin1String(":") || tokens.at(i).kind != Kind::Operator)
            continue;
        const int p = previousSolid(tokens, i - 1);
        const int n = nextSolid(tokens, i + 1);
        const int u = n >= 0 ? nextSolid(tokens, n + 1) : -1;
        if (p < 0 || u < 0 || tokens.at(p).kind != Kind::Number || tokens.at(n).kind != Kind::Number
            || tokens.at(u).kind != Kind::Unit
            || !(tokens.at(u).english == QLatin1String("h") || tokens.at(u).english == QLatin1String("min")))
            continue;
        if (p != i - 1 && n != i + 1)
            continue;
        static const QRegularExpression whole(QStringLiteral("^[0-9]+$"));
        static const QRegularExpression sixtieths(QStringLiteral("^[0-5][0-9]$"));
        const int before = previousSolid(tokens, p - 1);
        const int after = nextSolid(tokens, u + 1);
        const bool stands = amountMayBegin(p) || tokens.at(before).kind == Kind::Unit; // "1 d 1:30 h"
        const bool ends = after < 0
                          || (tokens.at(after).kind == Kind::Operator && !isOperator(after, "^") && !isOperator(after, "mod"))
                          || QList<Kind>{Kind::Close, Kind::Convert, Kind::Number, Kind::Unknown}.contains(tokens.at(after).kind);
        if (p != i - 1 || n != i + 1 || !whole.match(tokens.at(p).text).hasMatch()
            || !sixtieths.match(tokens.at(n).text).hasMatch() || !stands || !ends) {
            refuse(typed(p, u));
            continue;
        }
        tokens[i].kind = Kind::Unit;
        tokens[i].english = tokens.at(u).english;
        out.clockHours = out.clockHours || tokens.at(u).english == QLatin1String("h");
        tokens[u].english = tokens.at(u).english == QLatin1String("h") ? QStringLiteral("min") : QStringLiteral("s");
        // "4:30 min/km": the rate belongs to the whole time. Not after a
        // division ("90 km / 4:30 min/km"), where it could be either.
        const bool sign = isOperator(before, "+") || isOperator(before, "-");
        tokens[i].clockRate = before < 0 || tokens.at(before).kind == Kind::Open || isOperator(before, "*")
                              || (sign && !isOperator(previousSolid(tokens, before - 1), "/"));
    }
    // "5 Euro 50", "5 € 50 + 2 €": a whole number of euros and exactly two
    // digits after the euro are euros and cents. Only where nothing that
    // could belong to the two digits follows them; an operator typed right at
    // them ("5 € 50/2", "5 € 50x70 cm") could. Only the euro: what "5 $ 50"
    // means for other currencies nobody decided, so they stay refused.
    for (int a = 0; a < tokens.size(); ++a) {
        if (tokens.at(a).space || tokens.at(a).kind != Kind::Number)
            continue;
        static const QRegularExpression whole(QStringLiteral("^[0-9]+$"));
        static const QRegularExpression cents(QStringLiteral("^[0-9]{2}$"));
        const int b = nextSolid(tokens, a + 1);
        const int c = b >= 0 ? nextSolid(tokens, b + 1) : -1;
        if (c < 0 || tokens.at(b).kind != Kind::Unit || tokens.at(b).english != QLatin1String("EUR")
            || tokens.at(c).kind != Kind::Number || !cents.match(tokens.at(c).text).hasMatch()
            || !(whole.match(tokens.at(a).text).hasMatch()
                 || (tokens.at(a).grouped && whole.match(tokens.at(a).english).hasMatch()))
            || !amountMayBegin(a))
            continue;
        const int n = nextSolid(tokens, c + 1);
        const bool spacedOperator = n > c + 1
                                    && (isOperator(n, "+") || isOperator(n, "-") || isOperator(n, "*") || isOperator(n, "/"));
        if (!(n < 0 || spacedOperator || tokens.at(n).kind == Kind::Close || tokens.at(n).kind == Kind::Convert
              || tokens.at(n).kind == Kind::Unknown))
            continue;
        tokens[a].english += QLatin1Char('.') + tokens.at(c).text;
        for (int j = b + 1; j <= c; ++j)
            if (!tokens.at(j).invisible)
                tokens[b].text += tokens.at(j).text;
        tokens.erase(tokens.begin() + b + 1, tokens.begin() + c + 1);
    }
    for (int a = 0; a < tokens.size(); ++a) {
        if (tokens.at(a).space)
            continue;
        if (tokens.at(a).kind == Kind::Close) {
            // "(2) kg 500 g": libqalculate would add some of these and
            // multiply the others; no compound amount after a parenthesis.
            const int u = nextSolid(tokens, a + 1);
            const int n = u >= 0 && tokens.at(u).kind == Kind::Unit ? nextSolid(tokens, u + 1) : -1;
            const int v = n >= 0 && tokens.at(n).kind == Kind::Number ? nextSolid(tokens, n + 1) : -1;
            if (v >= 0 && tokens.at(v).kind == Kind::Unit && termStart(a) >= 0) {
                const int function = previousSolid(tokens, termStart(a) - 1);
                const bool call = function >= 0 && (tokens.at(function).kind == Kind::Function || isRoot(function));
                refuse(typed(call ? function : termStart(a), v));
                a = v;
            }
            continue;
        }
        // A name may be the first number ("n kg 500 g"). Its value is not
        // known here, so a second amount of another kind stays a factor
        // ("n h 20 €/h").
        const bool named = tokens.at(a).kind == Kind::Value;
        if (tokens.at(a).kind != Kind::Number && !named)
            continue;
        // "2² m 50 cm": the power belongs to the number.
        int b = nextSolid(tokens, a + 1);
        while (b >= 0 && tokens.at(b).kind == Kind::Postfix && tokens.at(b).english.startsWith(QLatin1Char('^')))
            b = nextSolid(tokens, b + 1);
        if (b < 0 || tokens.at(b).kind != Kind::Unit)
            continue;
        const int c = nextSolid(tokens, b + 1);
        if (c < 0 || tokens.at(c).kind != Kind::Number)
            continue;
        QList<int> pluses; // a '+' after each of these units
        int unit = b, number = c, end = -1;
        bool refused = false;
        while (true) {
            const int d = nextSolid(tokens, number + 1);
            if (d < 0 || tokens.at(d).kind != Kind::Unit) {
                refuse(typed(unit, number));
                refused = true;
                break;
            }
            // "500 g/m", "80 cm²": the second amount goes on into another
            // unit. "4:30 min/km" may: there the time is one amount.
            const bool rate = unit == b && tokens.at(b).clockRate && d + 1 < tokens.size()
                              && tokens.at(d + 1).text == QLatin1String("/");
            const bool goesOn = d + 1 < tokens.size() && !tokens.at(d + 1).space && !rate
                                && ((tokens.at(d + 1).kind == Kind::Operator
                                     && (tokens.at(d + 1).english == QLatin1String("/")
                                         || tokens.at(d + 1).english == QLatin1String("^")))
                                    || (tokens.at(d + 1).kind == Kind::Postfix
                                        && tokens.at(d + 1).english.startsWith(QLatin1Char('^'))));
            if (named && unit == b
                && (!unitRatio() || !(unitRatio()(tokens.at(unit).english, tokens.at(d).english) > 0))) {
                number = a; // the second amount may begin one of its own
                refused = true;
                break;
            }
            // "100 °C 5 K": a temperature and a difference, or two readings.
            if (goesOn || temperature(unit) || temperature(d) || !unitRatio()
                || !(unitRatio()(tokens.at(unit).english, tokens.at(d).english) > 1)) {
                refuse(typed(a, d));
                refused = true;
                break;
            }
            pluses << unit;
            end = d;
            const int more = nextSolid(tokens, d + 1);
            if (more < 0 || tokens.at(more).kind != Kind::Number)
                break;
            unit = d;
            number = more;
        }
        if (refused) {
            a = number;
            continue;
        }
        // The first number may be a power or an unspaced fraction of plain
        // numbers, as in "2^2 m" or "1/2 kg" alone: "3^2 m 20 cm" is 9.2 m,
        // "1/2 kg 500 g" 1 kg. The sum then starts with the whole power or
        // fraction, never in its exponent or denominator.
        int start = a;
        int before = previousSolid(tokens, start - 1);
        int exponentSign = -1; // "2^-1 h 15 min"
        if ((isOperator(before, "-") || isOperator(before, "+")) && isOperator(previousSolid(tokens, before - 1), "^")) {
            exponentSign = before;
            before = previousSolid(tokens, before - 1);
        }
        // (A name has spaces around it here, so for "1/n kg 500 g" only the
        // left side of the slash tells that it was typed without.)
        const bool tight = isOperator(before, "/")
                           && (named ? before > 0 && !tokens.at(before - 1).space : before == start - 1);
        if (isOperator(before, "^") || (tight && exponentSign < 0)) {
            const int base = previousSolid(tokens, before - 1);
            const bool plain = base >= 0 && tokens.at(base).kind == Kind::Number
                               && (isOperator(before, "^") || (base == before - 1 && !named));
            if (!plain) {
                // "(1+2)/2 h 15 min": the amount would be a denominator.
                const bool term = termStart(base) >= 0 && tokens.at(base).kind != Kind::Value;
                refuse(typed(term ? termStart(base) : before, end));
                a = end;
                continue;
            }
            start = base;
            before = previousSolid(tokens, start - 1);
            // "1/2^2 kg 500 g", "1/2/2 kg 500 g": a fraction or power in
            // front of the fraction or power. The amounts would become its
            // denominator or exponent.
            if (isOperator(before, "^") || (isOperator(before, "/") && before == start - 1)) {
                refuse(typed(termStart(before - 1) >= 0 ? termStart(before - 1) : before, end));
                a = end;
                continue;
            }
        }
        // Where it stands: at the start, after an operator or an opening
        // parenthesis; a root takes the first number ("Wurzel aus 2 m 50
        // cm") and stands there itself. After any other function ("log 100
        // m 50 cm") the function takes its number and the amounts stay as
        // 0.6.4 read them; a number before them ("1 1/2 h 15 min") is
        // refused below, as in 0.6.4, and a word that is not understood is
        // named. Anything else before them ("2 √4 m 50 cm", "2^3^2 m 5 cm",
        // a name) leaves no reading calc could be sure of.
        bool rooted = false;
        while (isRoot(before)) {
            start = before;
            before = previousSolid(tokens, start - 1);
            rooted = true;
        }
        const bool afterOperator = before >= 0 && tokens.at(before).kind == Kind::Operator
                                   && QStringList{"+", "-", "*", "/"}.contains(tokens.at(before).english);
        if (!(before < 0 || afterOperator || tokens.at(before).kind == Kind::Open)) {
            const Kind k = tokens.at(before).kind;
            if (k == Kind::Function || k == Kind::Unknown || (k == Kind::Number && !rooted && !named)) {
                a = end;
                continue;
            }
            int from = before;
            if (k == Kind::Value)
                from = start;
            else if (k == Kind::Close && termStart(before) >= 0)
                from = termStart(before);
            else if (isOperator(before, "^") && termStart(previousSolid(tokens, before - 1)) >= 0)
                from = termStart(previousSolid(tokens, before - 1));
            refuse(typed(from, end));
            a = end;
            continue;
        }
        Token open, close, plus;
        open.kind = Kind::Open;
        open.english = QStringLiteral("(");
        close.kind = Kind::Close;
        close.english = QStringLiteral(")");
        plus.kind = Kind::Operator;
        plus.english = QStringLiteral("+");
        tokens.insert(end + 1, close);
        for (int k = pluses.size() - 1; k >= 0; --k)
            tokens.insert(pluses.at(k) + 1, plus);
        tokens.insert(start, open);
        a = end + int(pluses.size()) + 2;
    }

    // 5. What is not understood.
    {
        int depth = 0;
        int previous = -1;
        for (int i = 0; i < tokens.size(); ++i) {
            const Token &t = tokens.at(i);
            if (t.space)
                continue;
            QString bad;
            if (t.kind == Kind::Open)
                ++depth;
            if (t.kind == Kind::Close && --depth < 0)
                bad = t.text; // libqalculate would close everything before it
            // Two numbers with only a space between them: libqalculate joins
            // them ("5 3" -> 53), the user meant something else.
            if (previous >= 0 && t.kind == Kind::Number && tokens.at(previous).kind == Kind::Number)
                bad = tokens.at(previous).text + QLatin1Char(' ') + t.text;
            // '%' before a value is libqalculate's remainder ("5 % 3" -> 2),
            // not a percentage, and so is '%' before another one ("10 %%"
            // -> 0, the key pressed twice).
            if (previous >= 0 && isPercent(previous)
                && (t.kind == Kind::Number || t.kind == Kind::Value || t.kind == Kind::Open || t.kind == Kind::Prefix
                    || t.kind == Kind::Function || isPercent(i)))
                bad = tokens.at(previous).text;
            // '%' or '‰' with no value before it ("5 + %", "(%) * 3", "200 €
            // − % von 200 €" after the 15 was deleted, "% von 340" at the
            // start of a line, "√%", "sqrt %"): libqalculate would read it as
            // 0.01 or 0.001.
            if (isPercent(i)
                && (previous < 0 || tokens.at(previous).kind == Kind::Operator
                    || tokens.at(previous).kind == Kind::Open || tokens.at(previous).kind == Kind::Prefix
                    || tokens.at(previous).kind == Kind::Function))
                bad = t.text;
            // A number right after a power or factorial: libqalculate would
            // make "7²3" 7^23. Nobody means that.
            if (previous >= 0 && t.kind == Kind::Number && tokens.at(previous).kind == Kind::Postfix
                && (tokens.at(previous).english.startsWith(QLatin1Char('^')) || tokens.at(previous).english == QLatin1String("!")))
                bad = typed(previous, i);
            // The same after a unit whose power is in its name ("qm 20",
            // "Quadratmeter 20"): libqalculate would make it m^220.
            static const QRegularExpression poweredUnit(QStringLiteral("\\^\\d$"));
            if (previous >= 0 && t.kind == Kind::Number && tokens.at(previous).kind == Kind::Unit
                && poweredUnit.match(tokens.at(previous).english).hasMatch())
                bad = typed(previous, i);
            // Raised digits written together are one exponent ("10²³" is
            // 10^23, as pasted from a text), which calc does not read: not
            // understood, as "10¹²" is.
            auto superscript = [](const Token &s) {
                return s.kind == Kind::Postfix && (s.text == QStringLiteral("²") || s.text == QStringLiteral("³"));
            };
            if (previous >= 0 && previous == i - 1 && superscript(t) && superscript(tokens.at(previous)))
                bad = tokens.at(previous).text + t.text;
            // A raised digit behind a gap, whatever space it is, after
            // another power ("2² ³", "2^3 ²"): (2²)³, 2^(2³) or a typing
            // slip, not understood. "2^3²" without a gap, "(2^3) ²" and the
            // words ("2² squared") have one reading.
            if (previous >= 0 && previous < i - 1 && superscript(t)) {
                int end = previous;
                while (end > 0 && tokens.at(end).kind == Kind::Postfix && !superscript(tokens.at(end)))
                    end = previousSolid(tokens, end - 1);
                if (end >= 0 && superscript(tokens.at(end))) {
                    bad = typed(end, i);
                } else if (end >= 0) {
                    int s = termStart(end);
                    int b = s >= 0 ? previousSolid(tokens, s - 1) : -1;
                    while (b >= 0 && (isRoot(b) || tokens.at(b).kind == Kind::Function))
                        b = previousSolid(tokens, b - 1);
                    if (isOperator(b, "-") || isOperator(b, "+"))
                        b = previousSolid(tokens, b - 1);
                    if (s >= 0 && isOperator(b, "^")) {
                        const int base = previousSolid(tokens, b - 1);
                        bad = typed(termStart(base) >= 0 ? termStart(base) : qMax(base, 0), i);
                    }
                }
            }
            // Two operators where one is meant: "5 / / 2" would be
            // libqalculate's integer division, "5 * * 2" a power. Only a
            // sign may follow an operator ("2 * -3").
            static const QStringList binary = {"*", "/", "^", "mod"};
            if (previous >= 0 && t.kind == Kind::Operator && binary.contains(t.english)
                && tokens.at(previous).kind == Kind::Operator)
                bad = t.text;
            if (!bad.isEmpty() && out.unknownWord.isEmpty())
                out.unknownWord = bad;
            previous = i;
        }
    }
    // "2^3²": a raised digit right after a typed exponent is that
    // exponent's power, 2^(3²) = 512, as libqalculate and 0.6.4 read it; the
    // parentheses keep step 6 from taking it as a power of the whole power.
    // A percent sign belongs to the exponent before it in the same way:
    // "100^50 %" is 100^(50 %) = 10, which libqalculate reads as 100^50 %.
    for (int i = 1; i < tokens.size(); ++i) {
        const Token &t = tokens.at(i);
        const bool raised = t.kind == Kind::Postfix && !tokens.at(i - 1).space
                            && (t.text == QStringLiteral("²") || t.text == QStringLiteral("³"));
        if (!raised && !isPercent(i))
            continue;
        const int s = termStart(previousSolid(tokens, i - 1));
        if (s < 0 || isRoot(previousSolid(tokens, s - 1))
            || (previousSolid(tokens, s - 1) >= 0 && tokens.at(previousSolid(tokens, s - 1)).kind == Kind::Function))
            continue;
        int b = previousSolid(tokens, s - 1);
        // "2^+3²": libqalculate reads no "2^+(3²)", so a plus sign goes
        // inside the parentheses; "2^-3²" stays 2^-(3²).
        int openAt = s;
        if (isOperator(b, "-") || isOperator(b, "+")) {
            if (isOperator(b, "+"))
                openAt = b;
            b = previousSolid(tokens, b - 1);
        }
        if (!isOperator(b, "^"))
            continue;
        Token open, close;
        open.kind = Kind::Open;
        open.english = QStringLiteral("(");
        close.kind = Kind::Close;
        close.english = QStringLiteral(")");
        tokens.insert(i + 1, close);
        tokens.insert(openAt, open);
        i += 2;
    }
    // The word to name: a currency without a rate first, then an unknown
    // word, and only then a conversion word that is left over because what
    // follows it is not understood ("100 € in ZWL" names "ZWL", not "in").
    {
        static const QStringList conversionWords = {"nach", "zu", "als", "to", "into", "as", "in", "→", "->", "=>"};
        QString currencyWord, unknown, conversion;
        for (const Token &t : std::as_const(tokens)) {
            if (t.space)
                continue;
            if (t.kind == Kind::Currency) {
                if (currencyWord.isEmpty())
                    currencyWord = t.text;
            } else if (t.kind == Kind::Unknown) {
                QString &slot = conversionWords.contains(t.text.toLower()) ? conversion : unknown;
                if (slot.isEmpty())
                    slot = t.text;
            }
        }
        if (out.unknownWord.isEmpty())
            out.unknownWord = !currencyWord.isEmpty() ? currencyWord : !unknown.isEmpty() ? unknown : conversion;
        // The line is refused for the missing rate only when that is the word named.
        out.currency = !currencyWord.isEmpty() && out.unknownWord == currencyWord;
    }

    // Money and a unit next to each other ("45 € Bar", "Monat 50 €"): no
    // product anybody means (see Translation::moneyUnit).
    auto isMoney = [&](int at) {
        const Token &t = tokens.at(at);
        return (t.kind == Kind::Unit
                && (t.english == QLatin1String("eurocent") || t.english == QLatin1String("EUR")
                    || t.english == QLatin1String("GBP") || currencyCodeSet().contains(t.english)))
               || (t.kind == Kind::Value && context.moneyReferences.contains(t.text));
    };
    auto isPlainUnit = [&](int at) { return tokens.at(at).kind == Kind::Unit && !isMoney(at); };
    // Number: a plain number between money and a unit ("(1/2)", "√4"),
    // which changes nothing about them.
    enum class Side { Other, Money, Unit, Number };
    // A parenthesis from open to close: money or units in it, not both, and
    // none of them divided by ("(10 € / 5 €) h" is 2 h). Money divided by
    // alone is still money ("(10 / 2 €) h" is 5 h/€), and only numbers in
    // it are a plain number. The compound amounts above are parentheses too.
    // A fraction line ends at a plus or minus between terms, or at the
    // close of the parenthesis it is in: "(10 € / 2 + 5 €) h" is money
    // beside a unit (re-audit F-017). A constant ("pi") is a plain number.
    auto isConstant = [&](int at) {
        return tokens.at(at).kind == Kind::Value && !reference.match(tokens.at(at).text).hasMatch();
    };
    auto group = [&](int open, int close) {
        bool money = false, unit = false, divided = false, moneyBelow = false, plain = true;
        QList<bool> outer; // divided outside each inner parenthesis open
        for (int j = open + 1; j < close; ++j) {
            const Token &t = tokens.at(j);
            if (t.space)
                continue;
            if (t.kind == Kind::Open) {
                outer.append(divided);
            } else if (t.kind == Kind::Close && !outer.isEmpty()) {
                divided = outer.takeLast();
            } else if (isOperator(j, "+") || isOperator(j, "-")) {
                // A sign ("/ −2 €") belongs to what follows it.
                const int p = previousSolid(tokens, j - 1);
                const bool sign = p <= open || tokens.at(p).kind == Kind::Operator || tokens.at(p).kind == Kind::Open;
                if (!sign)
                    divided = outer.isEmpty() ? false : outer.last();
            }
            if (isOperator(j, "/"))
                divided = true;
            const bool m = isMoney(j), u = isPlainUnit(j);
            if ((m || u) && divided) {
                if (u || money || unit)
                    return Side::Other;
                moneyBelow = true;
                continue;
            }
            money = money || m;
            unit = unit || u;
            plain = plain
                    && (t.kind == Kind::Number || t.kind == Kind::Operator || t.kind == Kind::Open
                        || t.kind == Kind::Close || t.kind == Kind::Prefix || t.kind == Kind::Function
                        || t.kind == Kind::Postfix || t.kind == Kind::Multiplier || isConstant(j));
        }
        if (moneyBelow)
            return Side::Money;
        if (!money && !unit)
            return plain ? Side::Number : Side::Other;
        return money == unit ? Side::Other : money ? Side::Money : Side::Unit;
    };
    // The close of the parenthesis that opens at token open (the last
    // token when it is not closed).
    auto closing = [&](int open) {
        int depth = 0;
        for (int j = open; j < tokens.size(); ++j) {
            depth += tokens.at(j).kind == Kind::Open ? 1 : tokens.at(j).kind == Kind::Close ? -1 : 0;
            if (depth == 0)
                return j;
        }
        return int(tokens.size()) - 1;
    };
    // What tokens from one to another become, for libqalculate.
    auto englishOf = [&tokens](int from, int to) {
        QString s;
        for (int j = from; j <= to; ++j) {
            const Token &t = tokens.at(j);
            if (t.space || t.english.isEmpty())
                continue;
            // "m²" is "m^2", the power written to its unit.
            if (!s.isEmpty() && t.kind != Kind::Postfix)
                s += QLatin1Char(' ');
            s += t.english;
        }
        return s;
    };
    // What ends at token end, and where it starts.
    auto endingAt = [&](int end, int &start) {
        start = end;
        if (isMoney(end) || isPlainUnit(end)) {
            const int n = previousSolid(tokens, end - 1);
            if (tokens.at(end).kind == Kind::Unit && n >= 0 && tokens.at(n).kind == Kind::Number)
                start = n;
            return isMoney(end) ? Side::Money : Side::Unit;
        }
        if (tokens.at(end).kind == Kind::Close && termStart(end) >= 0) {
            start = termStart(end);
            return group(start, end);
        }
        // "€ 20": the currency before its number.
        if (tokens.at(end).kind == Kind::Number) {
            const int p = previousSolid(tokens, end - 1);
            if (p >= 0 && isMoney(p) && tokens.at(p).kind == Kind::Unit) {
                const int n = previousSolid(tokens, p - 1);
                if (n >= 0 && tokens.at(n).kind == Kind::Number)
                    return Side::Other;
                start = p;
                return Side::Money;
            }
        }
        // "m²", "m^2"
        int base = -1;
        if (tokens.at(end).kind == Kind::Postfix && tokens.at(end).english.startsWith(QLatin1Char('^')))
            base = previousSolid(tokens, end - 1);
        else if (tokens.at(end).kind == Kind::Number && isOperator(previousSolid(tokens, end - 1), "^"))
            base = previousSolid(tokens, previousSolid(tokens, end - 1) - 1);
        if (base >= 0 && isPlainUnit(base)) {
            const int n = previousSolid(tokens, base - 1);
            start = n >= 0 && tokens.at(n).kind == Kind::Number ? n : base;
            return Side::Unit;
        }
        return Side::Other;
    };
    // What starts at token start, and where it ends. A name is a value like
    // a number and multiplies what is before it, as always ("3 h Lohn").
    auto startingAt = [&](int start, int &end) {
        end = start;
        if (tokens.at(start).kind == Kind::Open) {
            end = closing(start);
            return group(start, tokens.at(end).kind == Kind::Close ? end : int(tokens.size()));
        }
        // "√4", "sqrt(4)": a root or a function of a plain number.
        if (tokens.at(start).kind == Kind::Prefix || tokens.at(start).kind == Kind::Function) {
            const int a = nextSolid(tokens, start + 1);
            if (a >= 0 && tokens.at(a).kind == Kind::Number) {
                end = a;
                return Side::Number;
            }
            if (a >= 0 && tokens.at(a).kind == Kind::Open) {
                const int close = closing(a);
                if (tokens.at(close).kind == Kind::Close && group(a, close) == Side::Number) {
                    end = close;
                    return Side::Number;
                }
            }
            return Side::Other;
        }
        // "20 € pi h": a constant is a plain number, unlike a name.
        if (isConstant(start))
            return Side::Number;
        if (tokens.at(start).kind == Kind::Number) {
            const int u = nextSolid(tokens, start + 1);
            if (u < 0 || tokens.at(u).kind != Kind::Unit)
                return Side::Other;
            end = u;
            return isMoney(u) ? Side::Money : Side::Unit;
        }
        if (tokens.at(start).kind != Kind::Unit)
            return Side::Other;
        return isMoney(start) ? Side::Money : Side::Unit;
    };
    if (out.unknownWord.isEmpty()) {
        for (int i = nextSolid(tokens, 0); i >= 0 && out.moneyUnit.isEmpty(); i = nextSolid(tokens, i + 1)) {
            const int n = nextSolid(tokens, i + 1);
            if (n < 0)
                break;
            int from = i, to = n;
            const Side left = endingAt(i, from);
            if (left != Side::Money && left != Side::Unit)
                continue;
            // A plain number between them changes nothing: "20 € (1/2) h",
            // "20 € √4 h" is still money beside a unit.
            Side right = startingAt(n, to);
            while (right == Side::Number) {
                const int next = nextSolid(tokens, to + 1);
                if (next < 0)
                    break;
                right = startingAt(next, to);
            }
            if ((right != Side::Money && right != Side::Unit) || left == right)
                continue;
            // "(2 h) 20 €/h": an amount times its price is money. Money
            // divided by a plain number is no price ("Monat 50 € / 2"), nor
            // is money per a unit of another kind than the one before it
            // ("kg 50 € / h" is kg·€/h, re-audit F-017), or per a unit of
            // another power ("(2 m²) 20 €/m" is m·€, CodeRabbit): the amount
            // divided by the unit it is priced per must be a plain number.
            // Its size: a negative amount is one of its kind too.
            if (right == Side::Money) {
                const int slash = nextSolid(tokens, to + 1);
                const int per = isOperator(slash, "/") ? nextSolid(tokens, slash + 1) : -1;
                int perEnd = per;
                bool perUnit = per >= 0 && startingAt(per, perEnd) == Side::Unit;
                // With its power: "€/m²", "€/m^2", "€/m^(2)". Any other
                // power is no price per unit.
                const int power = perUnit ? nextSolid(tokens, perEnd + 1) : -1;
                if (power >= 0 && tokens.at(power).kind == Kind::Postfix
                    && tokens.at(power).english.startsWith(QLatin1Char('^'))) {
                    perEnd = power;
                } else if (isOperator(power, "^")) {
                    const int k = nextSolid(tokens, power + 1);
                    const bool open = k >= 0 && tokens.at(k).kind == Kind::Open;
                    const int e = open ? nextSolid(tokens, k + 1) : k;
                    const int close = open && e >= 0 ? nextSolid(tokens, e + 1) : e;
                    perUnit = e >= 0 && tokens.at(e).kind == Kind::Number && close >= 0
                              && (!open || tokens.at(close).kind == Kind::Close);
                    perEnd = close;
                }
                if (perUnit && unitRatio()
                    && unitRatio()(QStringLiteral("abs(%1)").arg(englishOf(from, i)), englishOf(per, perEnd)) > 0)
                    continue;
            }
            out.moneyUnit = typed(from, to);
        }
    }

    // A word a line above tried to use as a name, used bare (see
    // Context::refusedNames).
    int unitParenthesis = 0; // the depth inside "g/(m² h)", a unit in parentheses
    bool converting = false;
    for (int i = 0; i < tokens.size() && !context.refusedNames.isEmpty() && out.refusedName.isEmpty(); ++i) {
        const Token &t = tokens.at(i);
        if (t.space)
            continue;
        converting = converting || t.kind == Kind::Convert;
        const int p = previousSolid(tokens, i - 1);
        // "20 €/h", "m²/s": written together behind a unit.
        auto unitSlash = [&](int at) {
            const int before = at >= 1 ? at - 1 : -1;
            return at >= 0 && tokens.at(at).text == QLatin1String("/") && before >= 0
                   && (tokens.at(before).kind == Kind::Unit
                       || (tokens.at(before).kind == Kind::Postfix
                           && tokens.at(before).english.startsWith(QLatin1Char('^'))));
        };
        if (t.kind == Kind::Open)
            unitParenthesis += unitParenthesis > 0 || (p == i - 1 && unitSlash(p)) ? 1 : 0;
        else if (t.kind == Kind::Close)
            unitParenthesis -= unitParenthesis > 0 ? 1 : 0;
        const bool constant = t.kind == Kind::Value && !reference.match(t.text).hasMatch();
        if (converting || unitParenthesis > 0 || !(t.kind == Kind::Unit || constant))
            continue;
        QString word = lower(t.text);
        if (word.endsWith(QLatin1Char('.')))
            word.chop(1);
        if (!context.refusedNames.contains(word))
            continue;
        const int n = nextSolid(tokens, i + 1);
        if (n >= 0 && (tokens.at(n).kind == Kind::Number || tokens.at(n).kind == Kind::Unknown))
            continue;
        if (p >= 0) {
            const Token &before = tokens.at(p);
            const bool per = before.kind == Kind::Operator
                             && (lower(before.text) == QLatin1String("pro") || lower(before.text) == QLatin1String("per"));
            const bool operand = before.kind == Kind::Operator || before.kind == Kind::Open
                                 || before.kind == Kind::Prefix || before.kind == Kind::Function;
            if (per || !operand || (p == i - 1 && unitSlash(p)))
                continue;
        }
        out.refusedName = t.text;
        out.refusedEnglish = t.english;
        out.refusedConstant = constant;
    }

    // Where what ends at token at ends with its powers and its factorial:
    // a number, a name, a parenthesis or a unit.
    auto withPowers = [&](int at) {
        while (true) {
            const int p = nextSolid(tokens, at + 1);
            if (p < 0)
                return at;
            if (tokens.at(p).kind == Kind::Postfix && !isPercent(p)) {
                at = p;
                continue;
            }
            int e = isOperator(p, "^") ? nextSolid(tokens, p + 1) : -1;
            if (isOperator(e, "-") || isOperator(e, "+"))
                e = nextSolid(tokens, e + 1);
            if (e >= 0 && tokens.at(e).kind == Kind::Open)
                e = closing(e);
            if (e < 0 || !QList<Kind>{Kind::Number, Kind::Value, Kind::Close}.contains(tokens.at(e).kind))
                return at;
            at = e;
        }
    };
    // "€1200/€400", "kg 5/kg 2": a currency or unit typed before its number
    // goes behind it. libqalculate takes "1200 EUR/400 EUR" as two amounts,
    // but "EUR 1200/EUR 400" from left to right, as 1200 × 400. Only where
    // the number ends there, and not where the unit belongs to a rate before
    // it ("5 kg/m 3", "100 km/€ 5"): behind a slash a unit goes with the
    // number after it only when the amount above the slash is written like
    // that too, a currency nearly always.
    for (int unit = 0, moved = -1; unit < tokens.size(); ++unit) {
        if (tokens.at(unit).kind != Kind::Unit)
            continue;
        const int number = nextSolid(tokens, unit + 1);
        if (number < 0)
            break;
        const int before = previousSolid(tokens, unit - 1);
        const bool money = isMoney(unit);
        const bool open = tokens.at(number).kind == Kind::Open; // "€(5+3)"
        const int numberEnd = open ? closing(number) : number;
        const bool value = tokens.at(number).kind == Kind::Number
                           || (money && tokens.at(number).kind == Kind::Value && !isMoney(number))
                           || (open && tokens.at(numberEnd).kind == Kind::Close && group(number, numberEnd) == Side::Number);
        if (!value || isOperator(before, "^")
            || !(before < 0 || tokens.at(before).kind == Kind::Operator || tokens.at(before).kind == Kind::Open))
            continue;
        const int sign = isOperator(before, "-") || isOperator(before, "+") ? previousSolid(tokens, before - 1) : -1;
        if (sign >= 0 && (tokens.at(sign).kind == Kind::Function || tokens.at(sign).kind == Kind::Prefix))
            continue; // "cos -€5"
        if (isOperator(before, "/")) {
            const int above = previousSolid(tokens, before - 1);
            int base = above;
            while (base >= 0 && tokens.at(base).kind == Kind::Postfix)
                base = previousSolid(tokens, base - 1);
            const bool rate = before == unit - 1 && above == before - 1 && number != unit + 1 && base >= 0
                              && isPlainUnit(base);
            if (money ? rate : above < 0 || above != moved)
                continue;
        }
        const int last = withPowers(numberEnd);
        const int after = nextSolid(tokens, last + 1);
        if (after >= 0
            && (isOperator(after, "^")
                || !QList<Kind>{Kind::Operator, Kind::Close, Kind::Convert}.contains(tokens.at(after).kind)))
            continue;
        const Token t = tokens.at(unit);
        tokens.insert(last + 1, t);
        tokens.remove(unit, number - unit); // with the spaces after it
        moved = last + 1 - (number - unit);
        unit = moved;
    }
    // "2pi/3 rad", "2 pi/3 m": two thirds of pi, as "2*pi/3 rad"; without
    // the '*' libqalculate reads (2 pi)/(3 rad), as in "2 kg/3 m". Not where
    // the number is a divisor or an exponent itself ("1 / 2pi").
    for (int i = 0; i < tokens.size(); ++i) {
        if (!isConstant(i))
            continue;
        const int slash = withPowers(i) + 1;
        if (slash + 1 >= tokens.size() || !isOperator(slash, "/") || tokens.at(slash + 1).kind != Kind::Number)
            continue;
        const int unit = nextSolid(tokens, withPowers(slash + 1) + 1);
        if (unit < 0 || tokens.at(unit).kind != Kind::Unit)
            continue;
        QList<int> factors; // each stands right after what it multiplies
        int first = i;
        for (int p = previousSolid(tokens, i - 1); p >= 0; p = previousSolid(tokens, first - 1)) {
            while (p > 0 && tokens.at(p).kind == Kind::Postfix && !isPercent(p))
                p = previousSolid(tokens, p - 1);
            if (p < 0 || !(tokens.at(p).kind == Kind::Number || isConstant(p)))
                break;
            factors << first;
            first = p;
        }
        int before = previousSolid(tokens, first - 1);
        while (before >= 0
               && (tokens.at(before).kind == Kind::Prefix || tokens.at(before).kind == Kind::Function
                   || isOperator(before, "-") || isOperator(before, "+")))
            before = previousSolid(tokens, before - 1);
        if (isOperator(before, "/") || isOperator(before, "^"))
            continue;
        Token times;
        times.kind = Kind::Operator;
        times.english = QStringLiteral("*");
        for (int at : std::as_const(factors)) {
            tokens.insert(at, times);
            for (++i; tokens.at(at - 1).space; --i)
                tokens.removeAt(--at);
        }
    }
    // "200 € * 1/2 %", "20 €/h * 1/2 h": an unspaced fraction after a spaced
    // "×" is one number, as it is alone ("1/2 h"). Behind an amount with a
    // unit libqalculate would divide by the "2 %" and the "2 h".
    for (int s = 1; s + 2 < tokens.size(); ++s) {
        if (!isOperator(s, "*") || !tokens.at(s - 1).space || !tokens.at(s + 1).space)
            continue;
        const int first = nextSolid(tokens, s + 1);
        const int slash = first >= 0 && tokens.at(first).kind == Kind::Number ? first + 1 : -1;
        if (slash < 0 || slash + 1 >= tokens.size() || !isOperator(slash, "/") || tokens.at(slash + 1).kind != Kind::Number)
            continue;
        const int next = nextSolid(tokens, slash + 2);
        if (next < 0 || !(tokens.at(next).kind == Kind::Unit || isPercent(next)))
            continue;
        Token open, close;
        open.kind = Kind::Open;
        open.english = QStringLiteral("(");
        close.kind = Kind::Close;
        close.english = QStringLiteral(")");
        tokens.insert(slash + 2, close);
        tokens.insert(first, open);
    }
    // "90 € / 0,30 €/kWh": a price or rate after a division is one amount,
    // as "100 km / 50 km/h" is. libqalculate takes only "number unit/unit"
    // as one, not where a unit is a product ("(kW*h)"), where the rate has
    // more parts ("15 kg/m²/h"), nor with "pro"; there it gets parentheses.
    // A rate of several parts only where the spaces show which division is
    // meant, and so for one per a number of units ("60 L / 6 L/100 km").
    // "1/2 kWh/m²" is no division by a rate but one rate, of a half.
    auto parenthesised = [&tokens](int from, int to) {
        Token open, close;
        open.kind = Kind::Open;
        open.english = QStringLiteral("(");
        close.kind = Kind::Close;
        close.english = QStringLiteral(")");
        tokens.insert(to + 1, close);
        tokens.insert(from, open);
    };
    for (int s = 0; s < tokens.size(); ++s) {
        if (!isOperator(s, "/"))
            continue;
        const int first = nextSolid(tokens, s + 1);
        int above = s - 1;
        while (above > 0 && tokens.at(above).kind == Kind::Postfix && !isPercent(above))
            --above;
        if (first == s + 1 && above >= 0
            && (tokens.at(above).kind == Kind::Number || isConstant(above)
                || (tokens.at(above).kind == Kind::Close && termStart(above) >= 0
                    && group(termStart(above), above) == Side::Number))) {
            // "1/2 L/100 km": per 100 km, not per 100 and times km.
            const int of = first >= 0 && tokens.at(first).kind == Kind::Number ? nextSolid(tokens, first + 1) : -1;
            const int below = of >= 0 && tokens.at(of).kind == Kind::Unit ? withPowers(of) + 2 : -1;
            if (below > 0 && below < tokens.size() && isOperator(below - 1, "/") && tokens.at(below).kind == Kind::Number) {
                const int per = nextSolid(tokens, below + 1);
                if (per >= 0 && tokens.at(per).kind == Kind::Unit)
                    parenthesised(below, withPowers(per));
            }
            continue;
        }
        int value = first;
        while (value >= 0
               && (isOperator(value, "-") || isOperator(value, "+") || tokens.at(value).kind == Kind::Prefix
                   || tokens.at(value).kind == Kind::Function))
            value = nextSolid(tokens, value + 1);
        if (value < 0)
            break;
        if (tokens.at(value).kind == Kind::Open)
            value = closing(value);
        else if (tokens.at(value).kind != Kind::Number && tokens.at(value).kind != Kind::Value)
            continue;
        const int unit = nextSolid(tokens, withPowers(value) + 1);
        if (unit < 0 || tokens.at(unit).kind != Kind::Unit)
            continue;
        const bool spacedSlash = s > 0 && tokens.at(s - 1).space && first != s + 1;
        bool product = tokens.at(unit).english.startsWith(QLatin1Char('('));
        bool word = false, several = false, whole = true;
        int end = withPowers(unit), parts = 0;
        while (whole) {
            const int slash = nextSolid(tokens, end + 1);
            if (!isOperator(slash, "/"))
                break;
            const bool per = lower(tokens.at(slash).text) == QLatin1String("pro")
                             || lower(tokens.at(slash).text) == QLatin1String("per");
            const int below = nextSolid(tokens, slash + 1);
            if (!per && (slash != end + 1 || below != slash + 1))
                break;
            several = several || parts > 0;
            if (below >= 0 && tokens.at(below).kind == Kind::Open && !several) {
                product = true; // "€/(m² h)", but not "2 €/(3 m)"
                end = closing(below);
                whole = tokens.at(end).kind == Kind::Close && group(below, end) == Side::Unit;
                for (int j = below; j < end; ++j)
                    whole = whole && tokens.at(j).kind != Kind::Number && tokens.at(j).kind != Kind::Value;
            } else if (below >= 0 && tokens.at(below).kind == Kind::Number && !several) {
                // "6 L/100 km", but not "5 €/2"; nothing more behind it.
                const int of = nextSolid(tokens, below + 1);
                whole = spacedSlash && of >= 0 && tokens.at(of).kind == Kind::Unit;
                if (!whole)
                    break;
                product = true;
                end = withPowers(of);
                whole = !(end + 1 < tokens.size() && isOperator(end + 1, "/"));
                word = word || per;
                ++parts;
                break;
            } else {
                whole = below >= 0 && tokens.at(below).kind == Kind::Unit && (!several || spacedSlash);
                if (!whole)
                    break;
                product = product || tokens.at(below).english.startsWith(QLatin1Char('('));
                end = withPowers(below);
            }
            word = word || per;
            ++parts;
        }
        if (!whole || parts == 0 || !(product || word || several) || isOperator(nextSolid(tokens, end + 1), "^"))
            continue;
        // With "pro" only when what is divided is of the rate's kind: "100 km
        // / 2 h pro Tag" may as well be a speed per day.
        const int over = previousSolid(tokens, s - 1);
        if (word
            && !(over >= 0
                 && ((isMoney(over) && isMoney(unit))
                     || (tokens.at(over).kind == Kind::Unit && unitRatio()
                         && unitRatio()(tokens.at(over).english, tokens.at(unit).english) > 0))))
            continue;
        parenthesised(first, end);
    }
    // 6. The English text. A function followed directly by a number, a name
    // or a constant takes it with its sign as its argument ("sin 30" ->
    // "sin(30)", "cos -pi rad" -> "cos(-pi rad)").
    QStringList parts;
    // Whether a space was typed before each part: "50 km/h" must stay tight,
    // libqalculate reads "50 km / h" as (50 km) / h.
    QList<bool> spaced;
    int depth = 0;
    bool spaceBefore = false;
    for (int i = 0; i < tokens.size(); ++i) {
        const Token &t = tokens.at(i);
        if (t.space) {
            spaceBefore = spaceBefore || !t.invisible;
            continue;
        }
        // "1/2kWh", "(5+3)€/2€": a unit typed right at its amount is read as
        // with a space between them, as "1/2kg" is below. (Not in "€/m²kWh":
        // units joined behind a slash; nor in "sin -(30)°", where the angle
        // belongs to the parenthesis.)
        if (t.kind == Kind::Unit && !spaceBefore) {
            int p = previousSolid(tokens, i - 1);
            while (p >= 0 && tokens.at(p).kind == Kind::Postfix)
                p = previousSolid(tokens, p - 1);
            spaceBefore = p >= 0
                          && (tokens.at(p).kind == Kind::Number || isConstant(p)
                              || (tokens.at(p).kind == Kind::Close && !isAngle(i) && termStart(p) >= 0
                                  && group(termStart(p), p) == Side::Number));
        }
        spaced << spaceBefore;
        spaceBefore = false;
        const bool root = (t.kind == Kind::Function && (t.english == QLatin1String("sqrt") || t.english == QLatin1String("cbrt")))
                          || (t.kind == Kind::Prefix && t.english == QStringLiteral("√"));
        if (t.kind == Kind::Function || root) {
            int n = nextSolid(tokens, i + 1);
            QString minus;
            if (isOperator(n, "-") || isOperator(n, "+")) {
                minus = isOperator(n, "-") ? QStringLiteral("-") : QString();
                n = nextSolid(tokens, n + 1);
            }
            // "exp -5 %", "round -5 %": as typed, libqalculate takes the
            // percentage with the sign.
            const int percent = n != nextSolid(tokens, i + 1) && n >= 0 ? nextSolid(tokens, withPowers(n) + 1) : -1;
            const bool signedPercent = percent >= 0 && isPercent(percent)
                                       && !(root && tokens.at(percent).english == QLatin1String("%"));
            if (n >= 0 && !signedPercent && (tokens.at(n).kind == Kind::Number || tokens.at(n).kind == Kind::Value)) {
                // The argument is the number with the powers and factorial
                // right after it, as in written maths ("log 10^3" and
                // "log 10^(1+2)" are 3, "sqrt 3!" the root of 6). Any other
                // function takes an angle unit with the number. A root takes
                // the unit after the number only when it is one unit, where
                // the unit ends, whose root is a plain unit again: "Wurzel aus
                // 16 m²" is 4 m, "Wurzel aus 25 %" 0.5; otherwise the unit
                // follows the root of the number, as in 0.6.4 ("√16 km/h" is
                // 4 km/h, "√9 m" 3 m, "√16 m²/s²" 4 m²/s²).
                int end = n;
                bool angled = false;
                QStringList argument{tokens.at(n).english};
                QList<bool> argumentSpaced{false};
                while (true) {
                    const int j = nextSolid(tokens, end + 1);
                    if (j < 0)
                        break;
                    const Token &u = tokens.at(j);
                    if (u.kind == Kind::Postfix && (u.english.startsWith(QLatin1Char('^')) || u.english == QLatin1String("!"))) {
                        argument << u.english;
                        argumentSpaced << false;
                        end = j;
                        continue;
                    }
                    if (u.kind == Kind::Operator && u.english == QLatin1String("^")) {
                        int k = nextSolid(tokens, j + 1);
                        QString sign;
                        if (k >= 0 && tokens.at(k).kind == Kind::Operator
                            && (tokens.at(k).english == QLatin1String("-") || tokens.at(k).english == QLatin1String("+"))) {
                            sign = tokens.at(k).english;
                            k = nextSolid(tokens, k + 1);
                        }
                        if (k < 0)
                            break; // "log 10^": still being typed
                        QString exponent;
                        if (tokens.at(k).kind == Kind::Number || tokens.at(k).kind == Kind::Value) {
                            exponent = tokens.at(k).english;
                        } else if (tokens.at(k).kind == Kind::Open) {
                            // "log 10^(1+2)": the parenthesis whole, when it
                            // holds plain arithmetic only.
                            int level = 0;
                            int close = -1;
                            bool plain = true;
                            QStringList group;
                            for (int m = k; m < tokens.size() && close < 0; ++m) {
                                const Token &g = tokens.at(m);
                                if (g.space)
                                    continue;
                                if (g.kind == Kind::Open)
                                    ++level;
                                else if (g.kind == Kind::Close && --level == 0)
                                    close = m;
                                else if (!(g.kind == Kind::Number || g.kind == Kind::Value || g.kind == Kind::Close
                                           || (g.kind == Kind::Operator && !g.english.isEmpty())
                                           || (g.kind == Kind::Postfix && (g.english.startsWith(QLatin1Char('^')) || isPercent(m)))))
                                    plain = false;
                                group << g.english;
                            }
                            exponent = group.join(QLatin1Char(' '));
                            if (close < 0)
                                break; // still being typed: libqalculate closes it
                            if (!plain) {
                                refuse(typed(i, close));
                                break;
                            }
                            k = close;
                        } else {
                            // "f(n)^…" would be the power of the function's
                            // value, not of its argument.
                            refuse(typed(i, k));
                            break;
                        }
                        argument << QStringLiteral("^") << sign + exponent;
                        argumentSpaced << false << false;
                        end = k;
                        continue;
                    }
                    if (root && u.kind == Kind::Unit) {
                        // One unit with its power as written: "m²", "m^2",
                        // "m hoch 2", "m im Quadrat", "qm", "Liter".
                        QString unit = u.english;
                        int last = j;
                        const int power = nextSolid(tokens, last + 1);
                        if (power >= 0 && tokens.at(power).kind == Kind::Postfix
                            && tokens.at(power).english.startsWith(QLatin1Char('^'))) {
                            unit += tokens.at(power).english;
                            last = power;
                        } else if (power >= 0 && tokens.at(power).kind == Kind::Operator
                                   && tokens.at(power).english == QLatin1String("^")) {
                            // "m^2", "m hoch 2", "m^(2)"
                            const int k = nextSolid(tokens, power + 1);
                            const bool open = k >= 0 && tokens.at(k).kind == Kind::Open;
                            const int e = open ? nextSolid(tokens, k + 1) : k;
                            const int close = open && e >= 0 ? nextSolid(tokens, e + 1) : e;
                            if (e >= 0 && tokens.at(e).kind == Kind::Number && close >= 0
                                && (!open || tokens.at(close).kind == Kind::Close)) {
                                unit += QLatin1Char('^') + tokens.at(e).english;
                                last = close;
                            }
                        }
                        // The unit must end there: a unit that goes on
                        // ("√16 m²/s²", "√16 m² pro Monat", "√4 m² kg")
                        // keeps 0.6.4's reading.
                        const int after = nextSolid(tokens, last + 1);
                        const bool ends = after < 0 || tokens.at(after).kind == Kind::Close
                                          || tokens.at(after).kind == Kind::Convert
                                          || (tokens.at(after).kind == Kind::Operator
                                              && (tokens.at(after).english == QLatin1String("+")
                                                  || tokens.at(after).english == QLatin1String("-")));
                        if (ends && plainRoot() && plainRoot()(unit, t.english == QLatin1String("cbrt") ? 3 : 2)) {
                            argument << unit;
                            argumentSpaced << true;
                            end = last;
                        }
                        break;
                    }
                    if (!root && isAngle(j)) {
                        argument << u.english;
                        argumentSpaced << true;
                        end = j;
                        angled = true;
                        break;
                    }
                    if (root && u.kind == Kind::Postfix && u.english == QLatin1String("%")) {
                        argument << u.english;
                        argumentSpaced << false;
                        end = j;
                    }
                    break;
                }
                // "sin pi/6 rad", "cos 2pi rad": the angle unit behind the
                // number the function takes. A sine has no unit, and whether
                // it is the sine of all of it, calc does not know. (A factor
                // of its own may have one: "sin 30 * 5°".)
                static const QStringList ofAngles = {"sin", "cos", "tan", "sinh", "cosh", "tanh"};
                for (int j = nextSolid(tokens, end + 1); j >= 0 && !angled && ofAngles.contains(t.english);
                     j = nextSolid(tokens, j + 1)) {
                    if (isAngle(j)) {
                        refuse(typed(i, j));
                        break;
                    }
                    const bool tightTimes = isOperator(j, "*") && !tokens.at(j - 1).space && j + 1 < tokens.size()
                                            && !tokens.at(j + 1).space;
                    if (!(tokens.at(j).kind == Kind::Number || tokens.at(j).kind == Kind::Value || isOperator(j, "/")
                          || tightTimes || (tokens.at(j).kind == Kind::Postfix && !isPercent(j))))
                        break;
                }
                groupPowers(argument, argumentSpaced);
                QString joined = minus;
                for (int a = 0; a < argument.size(); ++a)
                    joined += (argumentSpaced.at(a) ? QStringLiteral(" ") : QString()) + argument.at(a);
                parts << (root ? (t.english == QLatin1String("cbrt") ? QStringLiteral("cbrt") : QStringLiteral("sqrt"))
                               : t.english)
                             + QLatin1Char('(') + joined + QLatin1Char(')');
                i = end;
                continue;
            }
            parts << t.english;
            continue;
        }
        // A power right after a percent squares the percentage: "10 %²" is
        // (10 %)² = 0.01, not 10 × (1 %)².
        if (t.kind == Kind::Number) {
            const int p = nextSolid(tokens, i + 1);
            const int q = p >= 0 ? nextSolid(tokens, p + 1) : -1;
            if (p >= 0 && q >= 0 && tokens.at(p).kind == Kind::Postfix && tokens.at(p).english == QLatin1String("%")
                && ((tokens.at(q).kind == Kind::Postfix && tokens.at(q).english.startsWith(QLatin1Char('^')))
                    || (tokens.at(q).kind == Kind::Operator && tokens.at(q).english == QLatin1String("^")))) {
                parts << QStringLiteral("(%1%)").arg(t.english);
                i = p;
                continue;
            }
        }
        if (t.kind == Kind::Open)
            ++depth;
        if (t.kind == Kind::Close)
            --depth;
        parts << t.english;
    }
    Q_ASSERT(parts.size() == spaced.size());
    groupPowers(parts, spaced);

    // 7. A line that stops half-way: the complete part is calculated and
    // shown pale.
    auto trailing = [](const QString &s) {
        return s == QLatin1String("+") || s == QLatin1String("-") || s == QLatin1String("*")
               || s == QLatin1String("/") || s == QLatin1String("^") || s == QLatin1String("to") || s == QLatin1String("mod")
               || s == QStringLiteral("√") || s == QLatin1String("(");
    };
    while (!parts.isEmpty() && (trailing(parts.last()) || functionNames().contains(parts.last()))) {
        if (parts.last() == QLatin1String("("))
            --depth;
        parts.removeLast();
        spaced.removeLast();
        out.partial = true;
    }
    if (depth > 0) {
        out.partial = true;
        for (int i = 0; i < depth; ++i) {
            parts << QStringLiteral(")");
            spaced << false;
        }
    }
    // Parts are joined as typed; two words or numbers that touch get a space
    // ("5kg→lb" -> "5kg to lb"), and so does a root before a word or another
    // root ("√sin 30", "√√16"), which libqalculate does not read without.
    auto wordy = [](QChar c) { return c.isLetterOrNumber() || c == QLatin1Char('_') || c == QChar(0x00B0); };
    QString english;
    for (int i = 0; i < parts.size(); ++i) {
        const QString &part = parts.at(i);
        if (i > 0 && !part.isEmpty() && !english.isEmpty()
            && (spaced.at(i) || (wordy(english.back()) && wordy(part.front())) || part == QLatin1String("to")
                || parts.at(i - 1) == QLatin1String("to")
                || (parts.at(i - 1) == QStringLiteral("√") && (part.front().isLetter() || part == QStringLiteral("√")))))
            english += QLatin1Char(' ');
        english += part;
    }
    out.english = english;
    return out;
}
