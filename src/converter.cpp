#include "converter.h"
#include "numbertext.h"

#include "qalc.h"
#include "ratetable.h"

#include <QCollator>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QRegularExpression>
#include <QSaveFile>

#include <algorithm>
#include <cmath>
#include <limits>

namespace {


QString englishDate(const QDate &date) {
    // The UI is English, so the date is too, in the "Nov 11, 2026" style the
    // Windows calculator uses for "Updated …".
    return RateTable::englishDate(date);
}

Real powerOfTen(int exponent) {
    return Real::parse(QStringLiteral("1e%1").arg(exponent));
}

} // namespace

// Unit tables. Names and abbreviations are the Windows Calculator's en-US
// resource strings; order and default pairs follow UnitConverterDataLoader
// for a region that uses SI units (Germany). Factors are exact definitions
// written as decimal products/quotients so nothing passes through double.
const QVector<Converter::CategoryDef> &Converter::definitions() {
#define U(name, abbreviation, factor) UnitDef{QT_TRANSLATE_NOOP("Converter", name), QT_TRANSLATE_NOOP("Converter", abbreviation), factor, false}
#define W(name, factor) UnitDef{QT_TRANSLATE_NOOP("Converter", name), QT_TRANSLATE_NOOP("Converter", name), factor, true}
    static const QVector<CategoryDef> table = {
        {QT_TRANSLATE_NOOP("Converter", "Currency"), {}, 0, 0, false},
        {QT_TRANSLATE_NOOP("Converter", "Volume"),
         {
             // Base unit: milliliter.
             U("Milliliters", "mL", "1"),
             U("Cubic centimeters", "cm³", "1"),
             U("Liters", "L", "1000"),
             U("Cubic meters", "m³", "1000000"),
             U("Teaspoons (US)", "tsp. (US)", "4.92892159375"),
             U("Tablespoons (US)", "tbsp. (US)", "14.78676478125"),
             U("Fluid ounces (US)", "fl oz (US)", "29.5735295625"),
             U("Cups (US)", "cup (US)", "236.5882365"),
             U("Pints (US)", "pt (US)", "473.176473"),
             U("Quarts (US)", "qt (US)", "946.352946"),
             U("Gallons (US)", "gal (US)", "3785.411784"),
             U("Cubic inches", "in³", "16.387064"),
             U("Cubic feet", "ft³", "28316.846592"),
             U("Cubic yards", "yd³", "764554.857984"),
             U("Teaspoons (UK)", "tsp. (UK)", "28.4130625/4.8"),
             U("Tablespoons (UK)", "tbsp. (UK)", "17.7581640625"),
             U("Fluid ounces (UK)", "fl oz (UK)", "28.4130625"),
             U("Pints (UK)", "pt (UK)", "568.26125"),
             U("Quarts (UK)", "qt (UK)", "1136.5225"),
             U("Gallons (UK)", "gal (UK)", "4546.09"),
             W("coffee cups", "236.5882"),
             W("bathtubs", "378541.2"),
             W("swimming pools", "3750000000"),
         },
         4, 0, false},
        {QT_TRANSLATE_NOOP("Converter", "Length"),
         {
             // Base unit: meter.
             U("Angstroms", "Å", "1e-10"),
             U("Nanometers", "nm", "1e-9"),
             U("Microns", "µm", "1e-6"),
             U("Millimeters", "mm", "0.001"),
             U("Centimeters", "cm", "0.01"),
             U("Meters", "m", "1"),
             U("Kilometers", "km", "1000"),
             U("Inches", "in", "0.0254"),
             U("Feet", "ft", "0.3048"),
             U("Yards", "yd", "0.9144"),
             U("Miles", "mi", "1609.344"),
             U("Nautical miles", "nmi", "1852"),
             W("paperclips", "0.035052"),
             W("hands", "0.18669"),
             W("jumbo jets", "76"),
         },
         7, 4, false},
        {QT_TRANSLATE_NOOP("Converter", "Weight and mass"),
         {
             // Base unit: kilogram.
             U("Carats", "ct", "0.0002"),
             U("Milligrams", "mg", "0.000001"),
             U("Centigrams", "cg", "0.00001"),
             U("Decigrams", "dg", "0.0001"),
             U("Grams", "g", "0.001"),
             U("Dekagrams", "dag", "0.01"),
             U("Hectograms", "hg", "0.1"),
             U("Kilograms", "kg", "1"),
             U("Metric tonnes", "t", "1000"),
             U("Ounces", "oz", "0.028349523125"),
             U("Pounds", "lb", "0.45359237"),
             U("Stone", "st", "6.35029318"),
             U("Short tons (US)", "ton (US)", "907.18474"),
             U("Long tons (UK)", "ton (UK)", "1016.0469088"),
             W("snowflakes", "0.000002"),
             W("soccer balls", "0.4325"),
             W("elephants", "4000"),
             W("whales", "90000"),
         },
         10, 7, false},
        {QT_TRANSLATE_NOOP("Converter", "Temperature"),
         {
             // Converted through Kelvin with offsets, see convertTemperature().
             U("Celsius", "°C", "1"),
             U("Fahrenheit", "°F", "1"),
             U("Kelvin", "K", "1"),
         },
         1, 0, true},
        {QT_TRANSLATE_NOOP("Converter", "Energy"),
         {
             // Base unit: joule. ft·lb = ft × lbf, BTU is the International Table BTU.
             U("Electron volts", "eV", "1.602176634e-19"),
             U("Joules", "J", "1"),
             U("Kilojoules", "kJ", "1000"),
             U("Thermal calories", "cal", "4.184"),
             U("Food calories", "kcal", "4184"),
             U("Foot-pounds", "ft•lb", "0.3048*4.4482216152605"),
             U("British thermal units", "BTU", "1055.05585262"),
             U("Kilowatt-hours", "kWh", "3600000"),
             W("batteries", "9000"),
             W("bananas", "439614"),
             W("slices of cake", "1046700"),
         },
         1, 4, false},
        {QT_TRANSLATE_NOOP("Converter", "Area"),
         {
             // Base unit: square meter.
             U("Square millimeters", "mm²", "0.000001"),
             U("Square centimeters", "cm²", "0.0001"),
             U("Square meters", "m²", "1"),
             U("Hectares", "ha", "10000"),
             U("Square kilometers", "km²", "1000000"),
             U("Square inches", "in²", "0.00064516"),
             U("Square feet", "ft²", "0.09290304"),
             U("Square yards", "yd²", "0.83612736"),
             U("Acres", "ac", "4046.8564224"),
             U("Square miles", "mi²", "2589988.110336"),
             W("hands", "0.012516104"),
             W("sheets of paper", "0.06032246"),
             W("soccer fields", "10869.66"),
             W("castles", "100000"),
         },
         6, 2, false},
        {QT_TRANSLATE_NOOP("Converter", "Speed"),
         {
             // Base unit: centimeter per second.
             U("Centimeters per second", "cm/s", "1"),
             U("Meters per second", "m/s", "100"),
             U("Kilometers per hour", "km/h", "100000/3600"),
             U("Feet per second", "ft/s", "30.48"),
             U("Miles per hour", "mph", "44.704"),
             U("Knots", "kn", "185200/3600"),
             U("Mach", "M", "34030"),
             W("turtles", "8.94"),
             W("horses", "2011.5"),
             W("jets", "24585"),
         },
         4, 2, false},
        {QT_TRANSLATE_NOOP("Converter", "Time"),
         {
             // Base unit: second; a year is the Julian year of 365.25 days.
             U("Microseconds", "µs", "0.000001"),
             U("Milliseconds", "ms", "0.001"),
             U("Seconds", "s", "1"),
             U("Minutes", "min", "60"),
             U("Hours", "hr", "3600"),
             U("Days", "d", "86400"),
             U("Weeks", "wk", "604800"),
             U("Years", "yr", "31557600"),
         },
         4, 3, false},
        {QT_TRANSLATE_NOOP("Converter", "Power"),
         {
             // Base unit: watt. Mechanical horsepower = 550 ft·lbf/s.
             U("Watts", "W", "1"),
             U("Kilowatts", "kW", "1000"),
             U("Horsepower (US)", "hp (US)", "550*0.3048*4.4482216152605"),
             U("Foot-pounds/minute", "ft•lb/min", "0.3048*4.4482216152605/60"),
             U("BTUs/minute", "BTU/min", "1055.05585262/60"),
             W("light bulbs", "60"),
             W("horses", "745.7"),
             W("train engines", "2982799.486329081"),
         },
         1, 2, false},
        {QT_TRANSLATE_NOOP("Converter", "Data"),
         {
             // Base unit: megabyte. Decimal prefixes are powers of 1000,
             // binary ones (KiB, MiB, …) powers of 1024, as in Windows.
             U("Bits", "b", "0.000000125"),
             U("Nibble", "nybl", "0.0000005"),
             U("Bytes", "B", "0.000001"),
             U("Kilobits", "Kb", "0.000125"),
             U("Kibibits", "Ki", "0.000128"),
             U("Kilobytes", "KB", "0.001"),
             U("Kibibytes", "KiB", "0.001024"),
             U("Megabits", "Mb", "0.125"),
             U("Mebibits", "Mi", "0.131072"),
             U("Megabytes", "MB", "1"),
             U("Mebibytes", "MiB", "1.048576"),
             U("Gigabits", "Gb", "125"),
             U("Gibibits", "Gi", "134.217728"),
             U("Gigabytes", "GB", "1000"),
             U("Gibibytes", "GiB", "1073.741824"),
             U("Terabits", "Tb", "125000"),
             U("Tebibits", "Ti", "137438.953472"),
             U("Terabytes", "TB", "1000000"),
             U("Tebibytes", "TiB", "1099511.627776"),
             U("Petabits", "Pb", "125000000"),
             U("Pebibits", "Pi", "140737488.355328"),
             U("Petabytes", "PB", "1000000000"),
             U("Pebibytes", "PiB", "1125899906.842624"),
             U("Exabits", "E", "125000000000"),
             U("Exbibits", "Ei", "144115188075.855872"),
             U("Exabytes", "EB", "1000000000000"),
             U("Exbibytes", "EiB", "1152921504606.846976"),
             U("Zetabits", "Z", "125000000000000"),
             U("Zebibits", "Zi", "147573952589676.412928"),
             U("Zetabytes", "ZB", "1000000000000000"),
             U("Zebibytes", "ZiB", "1180591620717411.303424"),
             U("Yottabits", "Y", "125000000000000000"),
             U("Yobibits", "Yi", "151115727451828646.838272"),
             U("Yottabytes", "YB", "1000000000000000000"),
             U("Yobibytes", "YiB", "1208925819614629174.706176"),
             W("floppy disks", "1.47456"),
             W("CDs", "700"),
             W("DVDs", "4700"),
         },
         13, 9, false},
        {QT_TRANSLATE_NOOP("Converter", "Pressure"),
         {
             // Base unit: pascal. psi = lbf / in². The millimetre of mercury is
             // the conventional one from NIST SP 811: 13.5951 g/cm³ × 9.80665
             // m/s² × 1 mm = 133.322387415 Pa exactly. It is not the torr
             // (101325/760 Pa), which differs from the 7th digit on, and this
             // converter shows up to 16 digits. Windows deliberately is not
             // followed here: its table (UnitConverterDataLoader.cs) gives
             // 0.0013155687145324 atm, i.e. 133.30 Pa, so 1 atm reads 760.1275
             // mmHg there, which matches neither the torr nor the mmHg.
             U("Atmospheres", "atm", "101325"),
             U("Bars", "bar", "100000"),
             U("Kilopascals", "kPa", "1000"),
             U("Millimeters of mercury", "mmHg", "133.322387415"),
             U("Pascals", "Pa", "1"),
             U("Pounds per square inch", "psi", "4.4482216152605/0.00064516"),
         },
         0, 1, false},
        {QT_TRANSLATE_NOOP("Converter", "Angle"),
         {
             // Base unit: degree.
             U("Degrees", "deg", "1"),
             U("Radians", "rad", "180/pi"),
             U("Gradians", "grad", "0.9"),
         },
         0, 1, false},
    };
#undef U
#undef W
    return table;
}

// Evaluates "a", "a*b", "a/b*c", … left to right, where each term is a
// decimal number or "pi"; this keeps factors like 100000/3600 exact instead
// of writing them as a rounded decimal.
Real Converter::evaluateFactor(const char *expression) {
    const QString text = QString::fromLatin1(expression);
    Real result(1);
    QChar op = '*';
    QString term;
    auto apply = [&]() {
        const Real value = term == QLatin1String("pi") ? Real::pi() : Real::parse(term);
        result = op == '*' ? result * value : result / value;
        term.clear();
    };
    for (const QChar c : text) {
        if (c == '*' || c == '/') {
            apply();
            op = c;
        } else {
            term += c;
        }
    }
    apply();
    return result;
}

int Converter::currencyFractionDigits(const QString &code) {
    // ISO 4217 minor units, which is what Windows's CurrencyFormatter rounds
    // to; all currencies not listed here have two.
    static const QStringList none = {"BIF", "CLP", "DJF", "GNF", "ISK", "JPY", "KMF", "KRW", "PYG", "RWF",
                                     "UGX", "VND", "VUV", "XAF", "XOF", "XPF"};
    static const QStringList three = {"BHD", "IQD", "JOD", "KWD", "LYD", "OMR", "TND"};
    // No ISO minor unit: Bitcoin to the satoshi, precious metals (troy
    // ounces) to a millionth.
    static const QStringList metals = {"XAU", "XAG", "XPT", "XPD"};
    if (none.contains(code))
        return 0;
    if (three.contains(code))
        return 3;
    if (code == QLatin1String("BTC"))
        return 8;
    if (metals.contains(code))
        return 6;
    return 2;
}

QString Converter::currencyName(const QString &code) {
    static const QHash<QString, const char *> names = {
        {"AUD", QT_TRANSLATE_NOOP("Converter", "Australian Dollar")},
        {"BGN", QT_TRANSLATE_NOOP("Converter", "Bulgarian Lev")},
        {"BRL", QT_TRANSLATE_NOOP("Converter", "Brazilian Real")},
        {"CAD", QT_TRANSLATE_NOOP("Converter", "Canadian Dollar")},
        {"CHF", QT_TRANSLATE_NOOP("Converter", "Swiss Franc")},
        {"CNY", QT_TRANSLATE_NOOP("Converter", "Chinese Yuan")},
        {"CZK", QT_TRANSLATE_NOOP("Converter", "Czech Koruna")},
        {"DKK", QT_TRANSLATE_NOOP("Converter", "Danish Krone")},
        {"EUR", QT_TRANSLATE_NOOP("Converter", "Euro")},
        {"GBP", QT_TRANSLATE_NOOP("Converter", "British Pound")},
        {"HKD", QT_TRANSLATE_NOOP("Converter", "Hong Kong Dollar")},
        {"HRK", QT_TRANSLATE_NOOP("Converter", "Croatian Kuna")},
        {"HUF", QT_TRANSLATE_NOOP("Converter", "Hungarian Forint")},
        {"IDR", QT_TRANSLATE_NOOP("Converter", "Indonesian Rupiah")},
        {"ILS", QT_TRANSLATE_NOOP("Converter", "Israeli New Shekel")},
        {"INR", QT_TRANSLATE_NOOP("Converter", "Indian Rupee")},
        {"ISK", QT_TRANSLATE_NOOP("Converter", "Icelandic Krona")},
        {"JPY", QT_TRANSLATE_NOOP("Converter", "Japanese Yen")},
        {"KRW", QT_TRANSLATE_NOOP("Converter", "South Korean Won")},
        {"MXN", QT_TRANSLATE_NOOP("Converter", "Mexican Peso")},
        {"MYR", QT_TRANSLATE_NOOP("Converter", "Malaysian Ringgit")},
        {"NOK", QT_TRANSLATE_NOOP("Converter", "Norwegian Krone")},
        {"NZD", QT_TRANSLATE_NOOP("Converter", "New Zealand Dollar")},
        {"PHP", QT_TRANSLATE_NOOP("Converter", "Philippine Peso")},
        {"PLN", QT_TRANSLATE_NOOP("Converter", "Polish Zloty")},
        {"RON", QT_TRANSLATE_NOOP("Converter", "Romanian Leu")},
        {"RUB", QT_TRANSLATE_NOOP("Converter", "Russian Ruble")},
        {"SEK", QT_TRANSLATE_NOOP("Converter", "Swedish Krona")},
        {"SGD", QT_TRANSLATE_NOOP("Converter", "Singapore Dollar")},
        {"THB", QT_TRANSLATE_NOOP("Converter", "Thai Baht")},
        {"TRY", QT_TRANSLATE_NOOP("Converter", "Turkish Lira")},
        {"USD", QT_TRANSLATE_NOOP("Converter", "US Dollar")},
        {"ZAR", QT_TRANSLATE_NOOP("Converter", "South African Rand")},
    };
    const auto it = names.constFind(code);
    // All others by libqalculate's English name ("Afghan Afghani").
    return it == names.constEnd() ? Qalc::instance().currencyTitle(code) : tr(it.value());
}

Converter::Converter(RateTable *rates, QObject *parent) : QObject(parent), m_rates(rates) {
    init();
}

Converter::Converter(const QString &cacheDir, const QUrl &ecbUrl, const QUrl &marketUrl, const QString &bundledDir,
                     QObject *parent)
    : QObject(parent), m_rates(new RateTable(cacheDir, ecbUrl, marketUrl, bundledDir, RateTable::StartNow, this)) {
    init();
}

void Converter::init() {
    const auto &defs = definitions();
    for (const CategoryDef &def : defs)
        m_unitChoice.append({def.defaultFrom, def.defaultTo});

    m_currencies.append({QStringLiteral("EUR"), currencyName(QStringLiteral("EUR")), Real(1)});
    applyRates();

    // Windows opens the converter on its first category, Currency.
    m_category = Currency;
    restoreUnits(m_category);
    recalculate();

    connect(m_rates, &RateTable::ratesChanged, this, &Converter::applyRates);
    connect(m_rates, &RateTable::statusChanged, this, &Converter::ratesChanged);
    // Past midnight rates can be "outdated" with nothing fetched and no
    // rate changed: the note under them is read again (reaudit F-021).
    connect(m_rates, &RateTable::dayChanged, this, &Converter::ratesChanged);
    m_rates->refreshIfStale();
}

Converter::~Converter() = default;

bool Converter::ratesLoading() const {
    return m_rates->loading();
}

QString Converter::cacheFile() const {
    return m_rates->cacheDir() + QStringLiteral("/rates.json");
}

QUrl Converter::ratesUrl() const {
    return m_rates->ecbUrl();
}

QStringList Converter::categories() const {
    QStringList names;
    for (const CategoryDef &def : definitions())
        names.append(tr(def.name));
    return names;
}

void Converter::setCategory(int category) {
    if (category < 0 || category >= CategoryCount || category == m_category)
        return;
    const int oldFrom = m_fromUnit;
    const int oldTo = m_toUnit;
    rememberUnits();
    m_category = category;
    restoreUnits(category);
    // Windows keeps the typed number across categories but drops a minus sign
    // where negative values make no sense (UnitConverter::SetCurrentCategory).
    // Only a minus pressed before the first digit waits there: it is the sign
    // of a number not typed yet, and comes back with Temperature.
    if (!definitions().at(category).supportsNegative && m_input.startsWith('-')) {
        m_pendingMinus = m_input == QLatin1String("-0");
        m_input.remove(0, 1);
    } else if (definitions().at(category).supportsNegative && m_pendingMinus) {
        m_pendingMinus = false;
        m_input.prepend('-');
    }
    // The active field's unit changed, so the next digit starts a new number.
    m_switched = true;
    emit categoryChanged();
    emit unitsChanged();
    if (m_fromUnit != oldFrom)
        emit fromUnitChanged();
    if (m_toUnit != oldTo)
        emit toUnitChanged();
    recalculate();
    // Windows reloads currency data whenever the Currency category is opened
    // (UnitConverter::SetCurrentCategory → LoadData), so a window left open
    // for days still gets the next day's rates.
    if (category == Currency)
        m_rates->refreshIfStale();
}

void Converter::setFromUnit(int index) {
    if (index < 0 || index >= unitCount(m_category) || index == m_fromUnit)
        return;
    m_fromUnit = index;
    if (m_category == Currency)
        m_currencyFrom = m_currencies.at(index).code;
    // Windows starts a new number after the unit of the field being typed in
    // changes (m_switchedActive in SetCurrentUnitTypes).
    if (m_activeField == 0)
        m_switched = true;
    rememberUnits();
    emit fromUnitChanged();
    recalculate();
}

void Converter::setToUnit(int index) {
    if (index < 0 || index >= unitCount(m_category) || index == m_toUnit)
        return;
    m_toUnit = index;
    if (m_category == Currency)
        m_currencyTo = m_currencies.at(index).code;
    if (m_activeField == 1)
        m_switched = true;
    rememberUnits();
    emit toUnitChanged();
    recalculate();
}

void Converter::setActiveField(int field) {
    if ((field != 0 && field != 1) || field == m_activeField)
        return;
    // Like UnitConverter::SwitchActive: the value shown in the newly active
    // field becomes the input, the old input stays visible unchanged in the
    // other field, and the next key (except negate) starts a new number.
    std::swap(m_input, m_output);
    m_pendingMinus = false;
    m_switched = true;
    m_activeField = field;
    emit activeFieldChanged();
    refresh();
}

bool Converter::negateEnabled() const {
    return definitions().at(m_category).supportsNegative;
}

namespace {
// The date of the older of the two rates shown (EUR has none of its own).
QDate pairDate(const RateTable &table, const QString &a, const QString &b) {
    QDate date;
    for (const QString &code : {a, b}) {
        const RateTable::Rate *rate = table.find(code);
        if (!rate || code == QLatin1String("EUR"))
            continue;
        const QDate d = table.date(rate->source);
        if (!date.isValid() || d < date)
            date = d;
    }
    return date.isValid() ? date : table.date(RateTable::Ecb);
}
} // namespace

QString Converter::ratesDate() const {
    const QDate date = pairDate(*m_rates, m_currencyFrom, m_currencyTo);
    if (!date.isValid() || m_currencies.size() < 2)
        return {};
    return tr("Updated %1").arg(englishDate(date));
}

QString Converter::ratesStatus() const {
    if (m_rates->loading())
        return tr("Updating…");
    if (m_currencies.size() < 2)
        return tr("No exchange rates yet — check the connection");
    const QString state = ratesState();
    if (state == QLatin1String("offline"))
        return tr("Offline — showing rates from %1").arg(englishDate(pairDate(*m_rates, m_currencyFrom, m_currencyTo)));
    if (state == QLatin1String("outdated"))
        return tr("Outdated — no newer rates since %1")
            .arg(englishDate(pairDate(*m_rates, m_currencyFrom, m_currencyTo)));
    return {};
}

QString Converter::ratesState() const {
    if (m_currencies.size() < 2)
        return {};
    // Only the two currencies shown count: fresh ECB rates are not
    // "offline" because the market source failed.
    if (m_rates->offline(m_currencyFrom) || m_rates->offline(m_currencyTo)
        || (m_currencyFrom == QLatin1String("EUR") && m_currencyTo == QLatin1String("EUR") && m_rates->offline()))
        return QStringLiteral("offline");
    // The source answers, but with rates that should have been renewed.
    if (const QDate date = pairDate(*m_rates, m_currencyFrom, m_currencyTo);
        m_currencyFrom != m_currencyTo && RateTable::outdated(date))
        return QStringLiteral("outdated");
    return {};
}

int Converter::unitCount(int category) const {
    if (category == Currency)
        return m_currencies.size();
    int count = 0;
    for (const UnitDef &unit : definitions().at(category).units)
        count += unit.whimsical ? 0 : 1;
    return count;
}

QVariantList Converter::units(int category) const {
    QVariantList list;
    if (category < 0 || category >= CategoryCount)
        return list;
    if (category == Currency) {
        for (const CurrencyRate &currency : m_currencies)
            list.append(QVariantMap{{QStringLiteral("name"), currency.name},
                                    {QStringLiteral("abbreviation"), currency.code}});
        return list;
    }
    for (const UnitDef &unit : definitions().at(category).units) {
        if (unit.whimsical)
            continue;
        list.append(QVariantMap{{QStringLiteral("name"), tr(unit.name)},
                                {QStringLiteral("abbreviation"), tr(unit.abbreviation)}});
    }
    return list;
}

Real Converter::convertLinear(const Real &value, const Real &fromFactor, const Real &toFactor) const {
    // Multiply before dividing so exact factors stay exact as long as possible.
    return value * fromFactor / toFactor;
}

Real Converter::convertTemperature(const Real &value, int from, int to) const {
    if (from == to)
        return value;
    const Real nine(9), five(5);
    const Real celsiusOffset = Real::parse(QStringLiteral("273.15"));
    const Real fahrenheitOffset = Real::parse(QStringLiteral("459.67"));
    Real kelvin;
    switch (from) {
    case 0: kelvin = value + celsiusOffset; break;
    case 1: kelvin = (value + fahrenheitOffset) * five / nine; break;
    default: kelvin = value; break;
    }
    Real result;
    switch (to) {
    case 0: result = kelvin - celsiusOffset; break;
    case 1: result = kelvin * nine / five - fahrenheitOffset; break;
    default: result = kelvin; break;
    }
    // The offsets are not binary fractions, so −40 °C → °F leaves noise far
    // below the display next to the offsets; snap it so 0 shows as 0.
    return result.snapped(value.abs() + Real(1000));
}

Real Converter::convert(const Real &value, int from, int to) const {
    if (from == to)
        return value;
    if (m_category == Currency)
        return value / m_currencies.at(from).rate * m_currencies.at(to).rate;
    if (m_category == Temperature)
        return convertTemperature(value, from, to);

    // Factors are parsed once; the table never changes at run time.
    static const QVector<QVector<Real>> factors = [] {
        QVector<QVector<Real>> all;
        for (const CategoryDef &def : definitions()) {
            QVector<Real> list;
            for (const UnitDef &unit : def.units)
                list.append(evaluateFactor(unit.factor));
            all.append(list);
        }
        return all;
    }();
    return convertLinear(value, factors.at(m_category).at(from), factors.at(m_category).at(to));
}

// ---- Formatting ----

QString Converter::group(const QString &plain) {
    // Digit grouping for the integer part only; scientific text keeps its
    // single-digit mantissa ungrouped.
    if (plain.contains('e'))
        return plain;
    QString sign;
    QString body = plain;
    if (body.startsWith('-')) {
        sign = QStringLiteral("-");
        body.remove(0, 1);
    }
    const int dot = body.indexOf('.');
    QString integer = dot < 0 ? body : body.left(dot);
    const QString rest = dot < 0 ? QString() : body.mid(dot);
    for (int i = integer.size() - 3; i > 0; i -= 3)
        integer.insert(i, ',');
    return sign + integer + rest;
}

QString Converter::plainText(const Real &value, int significantDigits) {
    // Real::format(n, true) rounds once to n digits and gives "d.ddde±x";
    // the digits are then placed around the point without an exponent.
    if (value.isZero())
        return QStringLiteral("0");
    const QString scientific = value.format(significantDigits, true);
    const int e = scientific.indexOf('e');
    QString mantissa = scientific.left(e);
    const int exponent = scientific.mid(e + 1).toInt();
    const bool negative = mantissa.startsWith('-');
    mantissa.remove('-');
    mantissa.remove('.');
    QString integer, fraction;
    if (exponent >= 0) {
        if (mantissa.size() <= exponent + 1) {
            integer = mantissa + QString(exponent + 1 - mantissa.size(), '0');
        } else {
            integer = mantissa.left(exponent + 1);
            fraction = mantissa.mid(exponent + 1);
        }
    } else {
        integer = QStringLiteral("0");
        fraction = QString(-exponent - 1, '0') + mantissa;
    }
    while (fraction.endsWith('0'))
        fraction.chop(1);
    QString text = integer;
    if (!fraction.isEmpty())
        text += '.' + fraction;
    return (negative ? QStringLiteral("-") : QString()) + text;
}

QString Converter::formatResult(const Real &value) {
    // Up to 16 significant digits, like the Standard calculator. This is an
    // intentional deviation from Windows, decided by the project owner: the
    // Windows converter (UnitConverter::Calculate) rounds a result to
    // max(7, typed digits) significant digits, so 1 kn shows 0.514444 m/s
    // there, while here exact values such as 1 lb = 0.45359237 kg survive in
    // full. What is kept from Windows is where scientific notation starts:
    // from 1e15 on (more than 15 integer digits) and below 1e-14. Values in
    // between are written out in full, so 1 mm shows 0.000001 km, not 1e-6.
    if (!value.isFinite())
        return QStringLiteral("0");
    if (value.isZero())
        return QStringLiteral("0");
    static const Real huge = Real::parse(QStringLiteral("1e15"));
    static const Real tiny = Real::parse(QStringLiteral("1e-14"));
    const Real magnitude = value.roundedToSignificant(16).abs();
    if (magnitude >= huge || magnitude < tiny)
        return scientificText(value);
    return plainText(value, 16);
}

QString Converter::scientificText(const Real &value) {
    // Forced scientific notation always writes a point ("1.e+15", the F-E
    // style of the calculator); a converter result has no reason for a point
    // without digits after it, so it reads "1e+15" and "1.5e+15".
    QString text = value.format(16, true);
    text.replace(QStringLiteral(".e"), QStringLiteral("e"));
    return text;
}

QString Converter::formatFixed(const Real &value, int decimals) {
    // Rounds to a fixed number of decimals (half away from zero) and drops
    // trailing zeros, like RoundSignificantDigits + TrimTrailingZeros.
    // Rounding to 40 digits first removes binary noise below the decimal
    // input, so an exact half like 0.125 is treated as a half.
    const Real scale = powerOfTen(decimals);
    const Real rounded = (value * scale).roundedToSignificant(40).round() / scale;
    if (rounded.isZero())
        return QStringLiteral("0");
    static const Real huge = Real::parse(QStringLiteral("1e30"));
    if (rounded.abs() >= huge)
        return rounded.format(32);
    return plainText(rounded, 34);
}

QString Converter::formatCurrency(const Real &value, int toIndex) const {
    return currencyAmount(value, m_currencies.at(toIndex).code, false);
}

QString Converter::formatAmount(const Real &value, const QString &code) {
    // Commercial rounding (half away from zero, 0.125 € → 0.13 €), and an
    // amount that is not zero never shows as zero: then it is empty.
    const QString text = currencyAmount(value, code, true);
    if (!value.isZero() && text.count(QRegularExpression(QStringLiteral("[1-9]"))) == 0)
        return {};
    return group(text);
}

QString Converter::currencyAmount(const Real &value, const QString &code, bool commercial) {
    // Windows formats currency results with the currency's minor units
    // (2 decimals, 0 for JPY) but shows whole amounts without a point.
    const int digits = currencyFractionDigits(code);
    if (!formatFixed(value, 15).contains('.'))
        return formatFixed(value, 0);
    const Real scale = powerOfTen(digits);
    const Real half = Real::parse(QStringLiteral("0.5"));
    const Real scaled = (value * scale).roundedToSignificant(40);
    // CurrencyFormatter uses RoundHalfDown: halfway cases go toward negative
    // infinity, so 162.5 JPY shows 162. The notepad rounds commercially.
    const Real rounded = commercial ? (value.isNegative() ? -((scaled.abs() + half).floor()) : (scaled + half).floor()) / scale
                                    : (scaled - half).ceil() / scale;
    if (digits == 0)
        return formatFixed(rounded, 0);
    QString text = formatFixed(rounded, digits);
    // From 1e30 on formatFixed() writes e-notation: no decimals to pad, and
    // a zero after "e+35" would change the number (F-010).
    if (text.contains(QLatin1Char('e'), Qt::CaseInsensitive))
        return text;
    int dot = text.indexOf('.');
    if (dot < 0) {
        text += '.';
        dot = text.size() - 1;
    }
    const int have = text.size() - dot - 1;
    return digits > have ? text + QString(digits - have, '0') : text;
}

QString Converter::computeCurrencyRatio() const {
    // CurrencyDataLoader::GetCurrencyRatioEquality: "1 EUR = 1.08 USD", the
    // rate rounded to 4 decimals, or to 4 significant decimals for rates
    // below 1 (0.006159), and padded to at least 2 decimals.
    // Without rates only EUR exists, and "1 EUR = 1.00 EUR" would only look
    // like information; the status line explains the situation instead.
    if (m_category != Currency || m_currencies.size() < 2)
        return {};
    const CurrencyRate &from = m_currencies.at(activeUnit());
    const CurrencyRate &to = m_currencies.at(otherUnit());
    const Real ratio = to.rate / from.rate;
    int decimals = 4;
    if (ratio < Real(1))
        decimals = std::max(4, int(-std::log10(ratio.toDouble())) + 4);
    QString text = formatFixed(ratio, decimals);
    const int dot = text.indexOf('.');
    if (text.contains(QLatin1Char('e'), Qt::CaseInsensitive))
        ; // e-notation (a ratio from 1e30 on) gets no padding (F-010)
    else if (dot < 0)
        text += QStringLiteral(".00");
    else if (text.size() - dot - 1 < 2)
        text += '0';
    return tr("1 %1 = %2 %3").arg(from.code, group(text), to.code);
}

void Converter::fitInputToCurrency() {
    // Windows re-enters the typed amount through its paste path whenever the
    // currency changes, which truncates decimals the new currency does not
    // have (UnitConverterViewModel::TryPrepareCurrencyInputForPaste). The
    // same path skips scientific values, so those stay as they are.
    if (m_category != Currency || m_input.contains('e'))
        return;
    const int dot = m_input.indexOf('.');
    if (dot < 0)
        return;
    const int digits = currencyFractionDigits(m_currencies.at(activeUnit()).code);
    m_input.truncate(digits == 0 ? dot : std::min<int>(m_input.size(), dot + 1 + digits));
    if (m_input.isEmpty() || m_input == QLatin1String("-"))
        m_input = QStringLiteral("0");
}

// ---- Input ----

void Converter::startNumber() {
    if (!m_switched)
        return;
    // "-0" is ± pressed before the first digit: its minus belongs to the new
    // number.
    if (m_input != QLatin1String("-0"))
        m_input = QStringLiteral("0");
    m_switched = false;
}

void Converter::appendDigit(QChar digit) {
    startNumber();
    const bool negative = m_input.startsWith('-');
    const QString body = negative ? m_input.mid(1) : m_input;
    if (body == QLatin1String("0")) {
        // A leading zero is replaced, so "0" then "5" is "5" (and "-0" is "-5").
        m_input = (negative ? QStringLiteral("-") : QString()) + digit;
        return;
    }
    int digits = 0;
    for (const QChar c : body)
        digits += c.isDigit() ? 1 : 0;
    if (digits >= MaxDigits)
        return;
    if (m_category == Currency) {
        // Windows blocks typing beyond the currency's minor units
        // (UnitConverterViewModel::UpdateInputBlocked).
        const int dot = body.indexOf('.');
        if (dot >= 0 && body.size() - dot - 1 >= currencyFractionDigits(m_currencies.at(activeUnit()).code))
            return;
    }
    m_input += digit;
}

void Converter::press(const QString &command) {
    if (command.size() == 1 && command.at(0).isDigit()) {
        appendDigit(command.at(0));
    } else if (command == QLatin1String(".")) {
        if (computeDisabledCommands().contains(command))
            return;
        startNumber();
        if (!m_input.contains('.'))
            m_input += '.';
    } else if (command == QLatin1String("back")) {
        if (m_switched) {
            // Windows clears the switched value first, then deletes from "0".
            m_input = QStringLiteral("0");
            m_switched = false;
        } else if ((!m_input.startsWith('-') && m_input.size() > 1) || m_input.size() > 2) {
            m_input.chop(1);
        } else {
            m_input = QStringLiteral("0");
        }
    } else if (command == QLatin1String("CE") || command == QLatin1String("C")) {
        m_input = QStringLiteral("0");
        m_switched = false;
    } else if (command == QLatin1String("negate")) {
        if (!negateEnabled())
            return;
        // Negate does not end a switched value: it flips the shown number.
        if (m_input.startsWith('-'))
            m_input.remove(0, 1);
        else
            m_input.prepend('-');
    } else {
        return;
    }
    m_pendingMinus = false;
    recalculate();
}

void Converter::swap() {
    const int oldFrom = m_fromUnit;
    const int oldTo = m_toUnit;
    if (m_category == Currency) {
        std::swap(m_currencyFrom, m_currencyTo);
        restoreUnits(Currency);
    } else {
        std::swap(m_fromUnit, m_toUnit);
        rememberUnits();
    }
    if (m_fromUnit != oldFrom)
        emit fromUnitChanged();
    if (m_toUnit != oldTo)
        emit toUnitChanged();
    recalculate();
}

bool Converter::handleKey(int key, const QString &text, int modifiers) {
    // Ctrl/Alt/Meta combinations belong to the window (Alt+1, Ctrl+C, …).
    if (modifiers & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))
        return false;
    if (key >= Qt::Key_0 && key <= Qt::Key_9) {
        press(QString(QChar('0' + (key - Qt::Key_0))));
        return true;
    }
    if (key == Qt::Key_Period || key == Qt::Key_Comma || text == QLatin1String(".") || text == QLatin1String(",")) {
        press(QStringLiteral("."));
        return true;
    }
    switch (key) {
    case Qt::Key_Backspace:
        press(QStringLiteral("back"));
        return true;
    case Qt::Key_Delete:
    case Qt::Key_Escape:
        press(QStringLiteral("CE"));
        return true;
    case Qt::Key_F9:
        if (!negateEnabled())
            return false;
        press(QStringLiteral("negate"));
        return true;
    default:
        break;
    }
    // Some layouts deliver digits only as text (e.g. with Shift on AZERTY).
    if (text.size() == 1 && text.at(0) >= '0' && text.at(0) <= '9') {
        press(text);
        return true;
    }
    return false;
}

QString Converter::copyText() const {
    QString text = m_input;
    if (text.endsWith('.'))
        text.chop(1);
    return text;
}

// Without grouping, like copyText(): "1,234" pasted back could be read as
// 1.234 where a decimal comma is the rule.
QString Converter::copyConverted() const {
    QString text = m_activeField == 0 ? m_toValue : m_fromValue;
    text.remove(QLatin1Char(','));
    return text;
}

bool Converter::paste(const QString &text) {
    // The text is read with the rule Scientific and the notepad share
    // (NumberText::plain), so "1.234,56" and "1,234.56" are both 1234.56 and
    // a pattern that rule cannot place is refused rather than guessed.
    //
    // That rule drops a currency sign, which is right where no unit exists.
    // Here the sign names a currency, and dropping it would take "$100" as
    // 100 of whatever the field shows. So a sign is kept only in Currency and
    // only when it names the active field's currency; $ and ¥ stand for
    // several currencies and are read as USD and JPY alone. Anywhere else a
    // sign is refused, as before plain() was shared ("€5" is no length).
    static const QString signs = QStringLiteral("€$£¥");
    static const QString signCodes[] = {QStringLiteral("EUR"), QStringLiteral("USD"), QStringLiteral("GBP"),
                                        QStringLiteral("JPY")};
    for (const QChar ch : text) {
        const int sign = signs.indexOf(ch);
        if (sign < 0)
            continue;
        if (m_category != Currency || m_currencies.at(activeUnit()).code != signCodes[sign])
            return false;
    }
    const QString t = NumberText::plain(text);
    static const QRegularExpression number(QStringLiteral("^(-?)(\\d*)(\\.?)(\\d*)(?:e([-+]?\\d+))?$"));
    const QRegularExpressionMatch m = number.match(t);
    if (t.isEmpty() || !m.hasMatch())
        return false;
    if (!m.captured(1).isEmpty() && !negateEnabled())
        return false;
    QString integer = m.captured(2);
    QString point = m.captured(3);
    QString fraction = m.captured(4);
    if (m.capturedLength(5) > 0) {
        // The input field has no exponent; an exponent is written out by
        // moving the point, which is exact, and the digit limit below then
        // decides (1.5e3 is 1500, 1e20 is refused). A shift far beyond any
        // limit is refused before it builds a long string.
        bool ok = false;
        const int exponent = m.captured(5).toInt(&ok);
        if (!ok || std::abs(exponent) > MaxDigits * 2)
            return false;
        QString digits = integer + fraction;
        int pointAt = integer.size() + exponent;
        if (pointAt > digits.size())
            digits += QString(pointAt - digits.size(), '0');
        if (pointAt < 0) {
            digits.prepend(QString(-pointAt, '0'));
            pointAt = 0;
        }
        integer = digits.left(pointAt);
        fraction = digits.mid(pointAt);
        while (fraction.endsWith('0'))
            fraction.chop(1);
        point = fraction.isEmpty() ? QString() : QStringLiteral(".");
    }
    // A currency without decimals ("¥1,500", 15.000 won): a separator before
    // three digits can only group thousands there; read as the decimal sign
    // it would leave 1 yen.
    if (m_category == Currency && m.capturedLength(5) <= 0 && fraction.size() == 3 && integer.size() <= 3
        && !integer.startsWith('0') && !integer.isEmpty()
        && currencyFractionDigits(m_currencies.at(activeUnit()).code) == 0) {
        integer += fraction;
        point.clear();
        fraction.clear();
    }
    while (integer.size() > 1 && integer.startsWith('0'))
        integer.remove(0, 1);
    if (integer.isEmpty())
        integer = QStringLiteral("0");
    if (integer.size() + fraction.size() > MaxDigits)
        return false;
    m_input = m.captured(1) + integer + point + fraction;
    m_pendingMinus = false;
    m_switched = false;
    recalculate();
    return true;
}

// ---- State ----

void Converter::rememberUnits() {
    // Currencies are remembered by code, and only when the user picks one:
    // EUR standing in for a not-yet-loaded USD must not replace the wish.
    if (m_category != Currency)
        m_unitChoice[m_category] = {m_fromUnit, m_toUnit};
}

void Converter::restoreUnits(int category) {
    if (category == Currency) {
        // Currencies are remembered by code, because the list grows once
        // rates arrive; EUR stands in until the wanted currency exists.
        const int eur = currencyIndex(QStringLiteral("EUR"));
        const int from = currencyIndex(m_currencyFrom);
        const int to = currencyIndex(m_currencyTo);
        m_fromUnit = from >= 0 ? from : eur;
        m_toUnit = to >= 0 ? to : eur;
        return;
    }
    m_fromUnit = m_unitChoice.at(category).first;
    m_toUnit = m_unitChoice.at(category).second;
}

int Converter::currencyIndex(const QString &code) const {
    for (int i = 0; i < m_currencies.size(); ++i)
        if (m_currencies.at(i).code == code)
            return i;
    return -1;
}

void Converter::recalculate() {
    fitInputToCurrency();
    bool ok = false;
    Real value = Real::parse(m_input, &ok);
    if (!ok)
        value = Real();
    const Real converted = convert(value, activeUnit(), otherUnit());
    m_output = m_category == Currency ? formatCurrency(converted, otherUnit()) : formatResult(converted);
    refresh();
}

void Converter::refresh() {
    const QString top = group(m_activeField == 0 ? m_input : m_output);
    const QString bottom = group(m_activeField == 0 ? m_output : m_input);
    if (top != m_fromValue) {
        m_fromValue = top;
        emit fromValueChanged();
    }
    if (bottom != m_toValue) {
        m_toValue = bottom;
        emit toValueChanged();
    }
    const QVariantList suggestions = computeSuggestions();
    if (suggestions != m_suggestions) {
        m_suggestions = suggestions;
        emit suggestionsChanged();
    }
    const QStringList disabled = computeDisabledCommands();
    if (disabled != m_disabledCommands) {
        m_disabledCommands = disabled;
        emit disabledCommandsChanged();
    }
    const QString ratio = computeCurrencyRatio();
    if (ratio != m_currencyRatio) {
        m_currencyRatio = ratio;
        emit currencyRatioChanged();
        // The rates date belongs to the pair of currencies shown.
        emit ratesChanged();
    }
}

QStringList Converter::computeDisabledCommands() const {
    QStringList disabled;
    if (!negateEnabled())
        disabled.append(QStringLiteral("negate"));
    if (m_category == Currency && currencyFractionDigits(m_currencies.at(activeUnit()).code) == 0)
        disabled.append(QStringLiteral("."));
    return disabled;
}

QVariantList Converter::computeSuggestions() const {
    // UnitConverter::CalculateSuggested: convert the input into every other
    // unit, sort by how close the result is to 1 (|log10|, ties favour the
    // larger value), round to 2 decimals below 100, 1 below 1000, else 0,
    // and drop results that round to 0 (except where negatives are allowed).
    // Windows lists all of them plus the best "whimsical" one (jumbo jets…)
    // and lets the layout cut the row; we keep the two best regular units and
    // the whimsical one, or the three best regular units when there is none.
    if (m_category == Currency)
        return {};
    bool ok = false;
    Real value = Real::parse(m_input, &ok);
    if (!ok)
        value = Real();
    const CategoryDef &def = definitions().at(m_category);

    struct Candidate {
        double magnitude;
        QString text;
        bool whimsical;
    };
    QVector<Candidate> candidates;
    for (int i = 0; i < def.units.size(); ++i) {
        if (i == activeUnit() || i == otherUnit())
            continue;
        const Real converted = convert(value, activeUnit(), i);
        // The magnitude only orders the list, so double precision is fine.
        const double magnitude = converted.isZero() ? std::numeric_limits<double>::infinity()
                                                    : std::log10(converted.abs().toDouble());
        const Real absolute = converted.abs();
        const int decimals = absolute < Real(100) ? 2 : (absolute < Real(1000) ? 1 : 0);
        // From 1e15 on, whole numbers would run past the 16 significant
        // digits the result field keeps (1 J showed 22 digits of eV); such
        // values are written the way the result field writes them.
        static const Real huge = Real::parse(QStringLiteral("1e15"));
        const QString rounded = absolute.roundedToSignificant(16) >= huge ? formatResult(converted)
                                                                          : formatFixed(converted, decimals);
        if (rounded == QLatin1String("0") && (!def.supportsNegative || def.units.at(i).whimsical))
            continue;
        const UnitDef &unit = def.units.at(i);
        candidates.append({magnitude, group(rounded) + ' ' + tr(unit.abbreviation), unit.whimsical});
    }
    std::stable_sort(candidates.begin(), candidates.end(), [](const Candidate &a, const Candidate &b) {
        if (std::abs(a.magnitude) == std::abs(b.magnitude))
            return a.magnitude > b.magnitude;
        return std::abs(a.magnitude) < std::abs(b.magnitude);
    });

    QStringList regular;
    QString whimsical;
    for (const Candidate &c : candidates) {
        if (c.whimsical) {
            if (whimsical.isEmpty())
                whimsical = c.text;
        } else {
            regular.append(c.text);
        }
    }
    QVariantList result;
    const int regularCount = whimsical.isEmpty() ? 3 : 2;
    for (int i = 0; i < regular.size() && i < regularCount; ++i)
        result.append(regular.at(i));
    if (!whimsical.isEmpty())
        result.append(whimsical);
    return result;
}

// ---- Currency rates ----

void Converter::applyRates() {
    QVector<CurrencyRate> list;
    for (const RateTable::Rate &rate : m_rates->rates()) {
        const QString name = currencyName(rate.code);
        // Old currencies are for the notepad ("100 BYR"), not for the list.
        if (name.contains(QLatin1String("(obsolete)")))
            continue;
        list.append({rate.code, name, rate.perEuro});
    }
    // Like a dictionary: "São Tomé" between "Samoan" and "Saudi".
    QCollator collator{QLocale(QLocale::English, QLocale::UnitedStates)};
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    std::sort(list.begin(), list.end(), [&collator](const CurrencyRate &a, const CurrencyRate &b) {
        return collator.compare(a.name, b.name) < 0;
    });

    const int oldFrom = m_fromUnit;
    const int oldTo = m_toUnit;
    m_currencies = list;
    if (m_category == Currency) {
        restoreUnits(Currency);
        emit unitsChanged();
        if (m_fromUnit != oldFrom)
            emit fromUnitChanged();
        if (m_toUnit != oldTo)
            emit toUnitChanged();
        recalculate();
    }
    emit ratesChanged();
}

void Converter::refreshRates() {
    m_rates->refresh();
}
