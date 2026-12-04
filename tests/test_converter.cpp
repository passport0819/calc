#include <QtTest>

#include <QCollator>

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>

#include "converter.h"
#include "ratetable.h"
#include "real.h"
#include "testregistry.h"

// Pins the converter to the Windows 11 Calculator's behaviour with concrete
// key sequences. No test touches the network: every Converter gets a temp
// cache directory and a file:// rates URL.
class ConverterTests : public QObject {
    Q_OBJECT

    static QByteArray ratesJson(const QString &date, const QDateTime &fetched, const QJsonObject &rates) {
        QJsonObject root{{"amount", 1.0}, {"base", "EUR"}, {"date", date}, {"rates", rates}};
        if (fetched.isValid())
            root.insert("fetched", fetched.toString(Qt::ISODate));
        return QJsonDocument(root).toJson();
    }

    static QJsonObject fakeRates() {
        return QJsonObject{{"USD", 1.08}, {"CHF", 0.94}, {"JPY", 162.37}};
    }

    // The market source (libqalculate's): lower-case codes under "eur".
    static QByteArray marketJson(const QString &date, const QDateTime &fetched, const QJsonObject &eur) {
        QJsonObject root{{"date", date}, {"eur", eur}};
        if (fetched.isValid())
            root.insert("fetched", fetched.toString(Qt::ISODate));
        return QJsonDocument(root).toJson();
    }

    // USD from the market differs from the ECB's on purpose: the ECB wins.
    // DEM is a fixed euro currency and stays libqalculate's; "zzq" and
    // "1inch" are unknown to libqalculate and never show up.
    static QJsonObject fakeMarket() {
        return QJsonObject{{"afn", 80.5}, {"kwd", 0.34}, {"btc", 0.0000162}, {"xau", 0.00028},
                           {"usd", 9.99}, {"dem", 1.9}, {"zzq", 1.0}, {"1inch", 5.0}};
    }

    static void writeFile(const QString &path, const QByteArray &data) {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(data);
    }

    // A converter of its own table that can reach nothing: both sources are
    // missing files, libqalculate's shipped rates are left out.
    static Converter *make(const QString &dir, const QString &ecbFile = {}, const QString &marketFile = {}) {
        return new Converter(dir, QUrl::fromLocalFile(ecbFile.isEmpty() ? dir + "/unreachable.json" : ecbFile),
                             QUrl::fromLocalFile(marketFile.isEmpty() ? dir + "/unreachable-market.json" : marketFile),
                             QString());
    }

    static void writeFreshCaches(const QString &dir) {
        writeFile(dir + "/rates.json", ratesJson("2026-11-11", QDateTime::currentDateTimeUtc(), fakeRates()));
        writeFile(dir + "/rates-market.json",
                  marketJson("2026-11-12", QDateTime::currentDateTimeUtc(), fakeMarket()));
    }

    // A converter with fresh caches of both sources, so it never tries to fetch.
    static Converter *freshConverter(QTemporaryDir &dir) {
        writeFreshCaches(dir.path());
        return make(dir.path());
    }

    static int unitIndex(const Converter &c, int category, const QString &abbreviation) {
        const QVariantList units = c.units(category);
        for (int i = 0; i < units.size(); ++i)
            if (units.at(i).toMap().value("abbreviation").toString() == abbreviation)
                return i;
        return -1;
    }

    static void select(Converter &c, int category, const QString &from, const QString &to) {
        c.setCategory(category);
        const int f = unitIndex(c, category, from);
        const int t = unitIndex(c, category, to);
        QVERIFY2(f >= 0, qPrintable("unknown unit " + from));
        QVERIFY2(t >= 0, qPrintable("unknown unit " + to));
        c.setFromUnit(f);
        c.setToUnit(t);
        QCOMPARE(c.fromUnit(), f);
        QCOMPARE(c.toUnit(), t);
    }

    // Presses a space-separated key sequence, e.g. "4 0 negate".
    static void keys(Converter &c, const QString &sequence) {
        for (const QString &key : sequence.split(' ', Qt::SkipEmptyParts))
            c.press(key);
    }

    static QString fromAbbreviation(const Converter &c) {
        return c.currentUnits().at(c.fromUnit()).toMap().value("abbreviation").toString();
    }
    static QString toAbbreviation(const Converter &c) {
        return c.currentUnits().at(c.toUnit()).toMap().value("abbreviation").toString();
    }

private slots:
    void categoriesInWindowsOrder() {
        QTemporaryDir dir;
        QScopedPointer<Converter> c(freshConverter(dir));
        QCOMPARE(c->categories(),
                 QStringList({"Currency", "Volume", "Length", "Weight and mass", "Temperature", "Energy", "Area",
                              "Speed", "Time", "Power", "Data", "Pressure", "Angle"}));
        QCOMPARE(c->category(), int(Converter::Currency));
    }

    void unitListsHaveNamesAndAbbreviations() {
        QTemporaryDir dir;
        QScopedPointer<Converter> c(freshConverter(dir));
        const QVariantList length = c->units(Converter::Length);
        QCOMPARE(length.size(), 12);
        QCOMPARE(length.first().toMap().value("name").toString(), QString("Angstroms"));
        QCOMPARE(length.at(7).toMap().value("name").toString(), QString("Inches"));
        QCOMPARE(length.at(7).toMap().value("abbreviation").toString(), QString("in"));
        // Whimsical units (jumbo jets, …) are only for "About equal to".
        for (const QVariant &unit : length)
            QVERIFY(unit.toMap().value("name").toString() != "jumbo jets");
        QCOMPARE(c->units(Converter::Data).size(), 35);
        QCOMPARE(c->units(Converter::Temperature).size(), 3);
        QCOMPARE(c->units(Converter::Volume).size(), 20);
        QCOMPARE(c->units(Converter::Weight).size(), 14);
        QCOMPARE(c->units(Converter::Energy).size(), 8);
        QCOMPARE(c->units(Converter::Area).size(), 10);
        QCOMPARE(c->units(Converter::Speed).size(), 7);
        QCOMPARE(c->units(Converter::Time).size(), 8);
        QCOMPARE(c->units(Converter::Power).size(), 5);
        QCOMPARE(c->units(Converter::Pressure).size(), 6);
        QCOMPARE(c->units(Converter::Angle).size(), 3);
        QVERIFY(c->units(-1).isEmpty());
        QVERIFY(c->units(Converter::CategoryCount).isEmpty());
    }

    void defaultPairs_data() {
        QTest::addColumn<int>("category");
        QTest::addColumn<QString>("from");
        QTest::addColumn<QString>("to");
        // UnitConverterDataLoader's source/target flags for an SI region,
        // DefaultFromToCurrency.json's de-DE pair for currency.
        QTest::newRow("currency") << int(Converter::Currency) << "EUR" << "USD";
        QTest::newRow("volume") << int(Converter::Volume) << "tsp. (US)" << "mL";
        QTest::newRow("length") << int(Converter::Length) << "in" << "cm";
        QTest::newRow("weight") << int(Converter::Weight) << "lb" << "kg";
        QTest::newRow("temperature") << int(Converter::Temperature) << "°F" << "°C";
        QTest::newRow("energy") << int(Converter::Energy) << "J" << "kcal";
        QTest::newRow("area") << int(Converter::Area) << "ft²" << "m²";
        QTest::newRow("speed") << int(Converter::Speed) << "mph" << "km/h";
        QTest::newRow("time") << int(Converter::Time) << "hr" << "min";
        QTest::newRow("power") << int(Converter::Power) << "kW" << "hp (US)";
        QTest::newRow("data") << int(Converter::Data) << "GB" << "MB";
        QTest::newRow("pressure") << int(Converter::Pressure) << "atm" << "bar";
        QTest::newRow("angle") << int(Converter::Angle) << "deg" << "rad";
    }

    void defaultPairs() {
        QFETCH(int, category);
        QFETCH(QString, from);
        QFETCH(QString, to);
        QTemporaryDir dir;
        QScopedPointer<Converter> c(freshConverter(dir));
        c->setCategory(category == Converter::Currency ? Converter::Length : category);
        c->setCategory(category);
        QCOMPARE(fromAbbreviation(*c), from);
        QCOMPARE(toAbbreviation(*c), to);
        QCOMPARE(c->fromValue(), QString("0"));
        // 0 °F is not 0 °C; everywhere else 0 converts to 0.
        QCOMPARE(c->toValue(), category == Converter::Temperature ? QString("-17.77777777777778") : QString("0"));
    }

    void conversions_data() {
        QTest::addColumn<int>("category");
        QTest::addColumn<QString>("from");
        QTest::addColumn<QString>("to");
        QTest::addColumn<QString>("keys");
        QTest::addColumn<QString>("expected");
        const int L = Converter::Length, T = Converter::Temperature, W = Converter::Weight, V = Converter::Volume,
                  D = Converter::Data, A = Converter::Angle, Ti = Converter::Time, E = Converter::Energy,
                  S = Converter::Speed, P = Converter::Pressure, Ar = Converter::Area, Pw = Converter::Power;
        QTest::newRow("1 in = 2.54 cm") << L << "in" << "cm" << "1" << "2.54";
        QTest::newRow("1 mi = 1.609344 km") << L << "mi" << "km" << "1" << "1.609344";
        QTest::newRow("1 mm = 0.000001 km (plain like Windows)") << L << "mm" << "km" << "1" << "0.000001";
        QTest::newRow("1 nmi = 1852 m") << L << "nmi" << "m" << "1" << "1,852";
        QTest::newRow("1 cm = 1/2.54 in") << L << "cm" << "in" << "1" << "0.3937007874015748";
        QTest::newRow("100 C = 212 F") << T << "°C" << "°F" << "1 0 0" << "212";
        QTest::newRow("-40 C = -40 F") << T << "°C" << "°F" << "4 0 negate" << "-40";
        QTest::newRow("0 K = -273.15 C") << T << "K" << "°C" << "0" << "-273.15";
        QTest::newRow("-273.15 C = 0 K") << T << "°C" << "K" << "2 7 3 . 1 5 negate" << "0";
        QTest::newRow("98.6 F = 37 C") << T << "°F" << "°C" << "9 8 . 6" << "37";
        QTest::newRow("0 F = -17.78 C") << T << "°F" << "°C" << "0" << "-17.77777777777778";
        QTest::newRow("32 F = 273.15 K") << T << "°F" << "K" << "3 2" << "273.15";
        QTest::newRow("1 lb = 0.45359237 kg") << W << "lb" << "kg" << "1" << "0.45359237";
        QTest::newRow("1 st = 14 lb") << W << "st" << "lb" << "1" << "14";
        QTest::newRow("1 oz = 28.349523125 g") << W << "oz" << "g" << "1" << "28.349523125";
        QTest::newRow("1 US gal = 3.785411784 L") << V << "gal (US)" << "L" << "1" << "3.785411784";
        QTest::newRow("1 cup (US) = 236.5882365 mL") << V << "cup (US)" << "mL" << "1" << "236.5882365";
        QTest::newRow("1 UK gal = 160 UK fl oz") << V << "gal (UK)" << "fl oz (UK)" << "1" << "160";
        QTest::newRow("1 UK tbsp = 3 UK tsp") << V << "tbsp. (UK)" << "tsp. (UK)" << "1" << "3";
        QTest::newRow("1 GB = 1000 MB") << D << "GB" << "MB" << "1" << "1,000";
        QTest::newRow("1 GiB = 1024 MiB") << D << "GiB" << "MiB" << "1" << "1,024";
        QTest::newRow("1 GiB = 1.073741824 GB") << D << "GiB" << "GB" << "1" << "1.073741824";
        QTest::newRow("1 B = 8 b") << D << "B" << "b" << "1" << "8";
        QTest::newRow("1 YB = 1e+24 B") << D << "YB" << "B" << "1" << "1e+24";
        QTest::newRow("180 deg = pi rad") << A << "deg" << "rad" << "1 8 0" << "3.141592653589793";
        QTest::newRow("1 rad = 57.29577951308232 deg") << A << "rad" << "deg" << "1" << "57.29577951308232";
        QTest::newRow("90 deg = 100 grad") << A << "deg" << "grad" << "9 0" << "100";
        QTest::newRow("1 h = 3600 s") << Ti << "hr" << "s" << "1" << "3,600";
        QTest::newRow("1 yr = 365.25 d") << Ti << "yr" << "d" << "1" << "365.25";
        QTest::newRow("1 kWh = 3600000 J") << E << "kWh" << "J" << "1" << "3,600,000";
        QTest::newRow("1 eV in J") << E << "eV" << "J" << "1" << "1.602176634e-19";
        QTest::newRow("1 kcal = 4184 J") << E << "kcal" << "J" << "1" << "4,184";
        QTest::newRow("1 mph = 1.609344 km/h") << S << "mph" << "km/h" << "1" << "1.609344";
        QTest::newRow("1 kn = 1.852 km/h") << S << "kn" << "km/h" << "1" << "1.852";
        QTest::newRow("36 km/h = 10 m/s") << S << "km/h" << "m/s" << "3 6" << "10";
        QTest::newRow("1 atm = 1.01325 bar") << P << "atm" << "bar" << "1" << "1.01325";
        QTest::newRow("1 psi = 6894.757293168361 Pa") << P << "psi" << "Pa" << "1" << "6,894.757293168361";
        QTest::newRow("1 ac = 4046.8564224 m2") << Ar << "ac" << "m²" << "1" << "4,046.8564224";
        QTest::newRow("1 hp = 0.7456998715822702 kW") << Pw << "hp (US)" << "kW" << "1" << "0.7456998715822702";
        // Windows writes up to 15 integer digits out and switches to
        // scientific notation from 16 on, and below 1e-14.
        QTest::newRow("100 TB = 1e14 B stays plain") << D << "TB" << "B" << "1 0 0" << "100,000,000,000,000";
        QTest::newRow("1000 TB = 1e15 B is scientific") << D << "TB" << "B" << "1 0 0 0" << "1e+15";
        QTest::newRow("1.5 PB = 1.5e15 B") << D << "PB" << "B" << "1 . 5" << "1.5e+15";
        QTest::newRow("0.1 A = 1e-14 km stays plain") << L << "Å" << "km" << "0 . 1" << "0.00000000000001";
        QTest::newRow("0.01 A = 1e-15 km is scientific") << L << "Å" << "km" << "0 . 0 1" << "1e-15";
        QTest::newRow("1 Mb = 0.125 MB") << D << "Mb" << "MB" << "1" << "0.125";
        QTest::newRow("1 nybl = 4 b") << D << "nybl" << "b" << "1" << "4";
        QTest::newRow("1 t = 1000 kg") << W << "t" << "kg" << "1" << "1,000";
        QTest::newRow("1 ct = 200 mg") << W << "ct" << "mg" << "1" << "200";
        QTest::newRow("1 m3 = 1000 L") << V << "m³" << "L" << "1" << "1,000";
        QTest::newRow("1 ft3 = 1728 in3") << V << "ft³" << "in³" << "1" << "1,728";
        QTest::newRow("1 ha = 10000 m2") << Ar << "ha" << "m²" << "1" << "10,000";
        QTest::newRow("1 mi2 = 640 ac") << Ar << "mi²" << "ac" << "1" << "640";
        QTest::newRow("1 wk = 168 hr") << Ti << "wk" << "hr" << "1" << "168";
        QTest::newRow("1 ms = 1000 us") << Ti << "ms" << "µs" << "1" << "1,000";
        QTest::newRow("1 kW = 1000 W") << Pw << "kW" << "W" << "1" << "1,000";
        QTest::newRow("1 kPa = 1000 Pa") << P << "kPa" << "Pa" << "1" << "1,000";
        // The conventional millimetre of mercury (NIST SP 811) is exactly
        // 13.5951 g/cm³ × 9.80665 m/s² × 1 mm = 133.322387415 Pa. It is not
        // the torr (1/760 atm), so 1 atm is a hair under 760 mmHg.
        QTest::newRow("1 mmHg = 133.322387415 Pa") << P << "mmHg" << "Pa" << "1" << "133.322387415";
        QTest::newRow("1 atm = 759.9998917256113 mmHg") << P << "atm" << "mmHg" << "1" << "759.9998917256113";
        QTest::newRow("760 mmHg = 101325.0144354 Pa") << P << "mmHg" << "Pa" << "7 6 0" << "101,325.0144354";
        QTest::newRow("1 grad = 0.9 deg") << A << "grad" << "deg" << "1" << "0.9";
        QTest::newRow("1 ft/s = 30.48 cm/s") << S << "ft/s" << "cm/s" << "1" << "30.48";
        QTest::newRow("1 M = 340.3 m/s") << S << "M" << "m/s" << "1" << "340.3";
        QTest::newRow("1 BTU = 1055.05585262 J") << E << "BTU" << "J" << "1" << "1,055.05585262";
        QTest::newRow("1 kJ = 1000 J") << E << "kJ" << "J" << "1" << "1,000";
        QTest::newRow("200 K = -99.67 F") << T << "K" << "°F" << "2 0 0" << "-99.67";
        QTest::newRow("grouped input 1234567 mm = 1234.567 m") << L << "mm" << "m" << "1 2 3 4 5 6 7" << "1,234.567";
    }

    void conversions() {
        QFETCH(int, category);
        QFETCH(QString, from);
        QFETCH(QString, to);
        QFETCH(QString, keys);
        QFETCH(QString, expected);
        QTemporaryDir dir;
        QScopedPointer<Converter> c(freshConverter(dir));
        select(*c, category, from, to);
        ConverterTests::keys(*c, keys);
        QCOMPARE(c->toValue(), expected);
    }

    void typingRules_data() {
        QTest::addColumn<QString>("keys");
        QTest::addColumn<QString>("expected");
        QTest::newRow("leading zeros replaced") << "0 0 5" << "5";
        QTest::newRow("point once") << "1 . . 5" << "1.5";
        QTest::newRow("point first gives 0.") << "." << "0.";
        QTest::newRow("trailing zeros stay while typing") << "1 . 5 0" << "1.50";
        QTest::newRow("grouping") << "1 2 3 4 5 6 7" << "1,234,567";
        QTest::newRow("15 digit limit") << "9 9 9 9 9 9 9 9 9 9 9 9 9 9 9 9 9 9 9 9" << "999,999,999,999,999";
        QTest::newRow("15 digit limit counts a leading 0") << "0 . 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6" << "0.12345678901234";
        QTest::newRow("point does not count as a digit") << "1 2 3 4 5 6 7 8 9 0 1 2 3 4 . 5 6" << "12,345,678,901,234.5";
        QTest::newRow("15 digit limit with decimals") << "1 . 2 2 2 2 2 2 2 2 2 2 2 2 2 2 2 2 2 2" << "1.22222222222222";
        QTest::newRow("backspace") << "1 2 back" << "1";
        QTest::newRow("backspace last digit gives 0") << "5 back" << "0";
        QTest::newRow("backspace removes point") << "5 . back 3" << "53";
        QTest::newRow("CE") << "1 2 CE" << "0";
        QTest::newRow("C acts as CE") << "1 2 C 3" << "3";
        QTest::newRow("negate ignored in Length") << "5 negate" << "5";
        QTest::newRow("unknown command ignored") << "5 sqrt 6" << "56";
    }

    void typingRules() {
        QFETCH(QString, keys);
        QFETCH(QString, expected);
        QTemporaryDir dir;
        QScopedPointer<Converter> c(freshConverter(dir));
        select(*c, Converter::Length, "in", "cm");
        ConverterTests::keys(*c, keys);
        QCOMPARE(c->fromValue(), expected);
    }

    void trailingZerosConvertCorrectly() {
        QTemporaryDir dir;
        QScopedPointer<Converter> c(freshConverter(dir));
        select(*c, Converter::Length, "in", "cm");
        keys(*c, "1 . 5 0");
        QCOMPARE(c->toValue(), QString("3.81"));
        keys(*c, "back back");
        QCOMPARE(c->fromValue(), QString("1."));
        QCOMPARE(c->toValue(), QString("2.54"));
    }

    void negateOnlyInTemperature() {
        QTemporaryDir dir;
        QScopedPointer<Converter> c(freshConverter(dir));
        for (int category = 0; category < Converter::CategoryCount; ++category) {
            c->setCategory(category);
            const bool expected = category == Converter::Temperature;
            QCOMPARE(c->negateEnabled(), expected);
            QCOMPARE(c->disabledCommands().contains("negate"), !expected);
        }

        select(*c, Converter::Length, "in", "cm");
        keys(*c, "CE 5 negate");
        QCOMPARE(c->fromValue(), QString("5"));
        QVERIFY(!c->handleKey(Qt::Key_F9, QString(), 0));
        QCOMPARE(c->fromValue(), QString("5"));

        select(*c, Converter::Temperature, "°C", "°F");
        keys(*c, "CE 5 negate");
        QCOMPARE(c->fromValue(), QString("-5"));
        QCOMPARE(c->toValue(), QString("23"));
        keys(*c, "negate");
        QCOMPARE(c->fromValue(), QString("5"));
        // Like Windows, negate on 0 gives -0, and the next digit replaces the 0.
        keys(*c, "CE negate");
        QCOMPARE(c->fromValue(), QString("-0"));
        keys(*c, "7");
        QCOMPARE(c->fromValue(), QString("-7"));
        // Backspace on "-7" leaves 0, as in Windows.
        keys(*c, "back");
        QCOMPARE(c->fromValue(), QString("0"));
        QVERIFY(c->handleKey(Qt::Key_F9, QString(), 0));
        QCOMPARE(c->fromValue(), QString("-0"));

        // Leaving Temperature drops the sign (UnitConverter::SetCurrentCategory).
        keys(*c, "4");
        QCOMPARE(c->fromValue(), QString("-4"));
        c->setCategory(Converter::Length);
        QCOMPARE(c->fromValue(), QString("4"));
    }

    // ± pressed before the first digit is the sign of the number about to be
    // typed; changing the category does not lose it.
    void minusBeforeTheFirstDigitStays() {
        QTemporaryDir dir;
        QScopedPointer<Converter> c(freshConverter(dir));
        select(*c, Converter::Temperature, "°C", "°F");

        // To other categories and back.
        keys(*c, "CE negate");
        QCOMPARE(c->fromValue(), QString("-0"));
        c->setCategory(Converter::Length);
        QCOMPARE(c->fromValue(), QString("0")); // no minus sign for a length
        c->setCategory(Converter::Volume);
        c->setCategory(Converter::Temperature);
        QCOMPARE(c->fromValue(), QString("-0"));
        keys(*c, "5");
        QCOMPARE(c->fromValue(), QString("-5"));
        QCOMPARE(c->toValue(), QString("23"));

        // Pressed right after the category changed, when the next digit
        // starts a new number; a decimal point is a first key too.
        for (const char *first : {"4", ". 4"}) {
            c->setCategory(Converter::Length);
            keys(*c, "CE");
            c->setCategory(Converter::Temperature);
            keys(*c, "negate");
            keys(*c, first);
            QCOMPARE(c->fromValue(), QString(first) == "4" ? QString("-4") : QString("-0.4"));
        }

        // A second ± takes it back.
        c->setCategory(Converter::Length);
        keys(*c, "CE");
        c->setCategory(Converter::Temperature);
        keys(*c, "negate negate 4");
        QCOMPARE(c->fromValue(), QString("4"));

        // What is typed, cleared or pasted in between replaces it.
        for (const char *between : {"7", "CE", "back", "paste"}) {
            keys(*c, "CE negate");
            c->setCategory(Converter::Length);
            if (QString(between) == "paste")
                QVERIFY(c->paste("0"));
            else
                keys(*c, between);
            c->setCategory(Converter::Temperature);
            QVERIFY2(!c->fromValue().startsWith('-'), between);
        }

        // A typed number is as before: its minus is dropped for good, and
        // the next digit starts a new number without it.
        keys(*c, "CE 5 negate");
        c->setCategory(Converter::Length);
        c->setCategory(Converter::Temperature);
        QCOMPARE(c->fromValue(), QString("5"));
        keys(*c, "negate");
        QCOMPARE(c->fromValue(), QString("-5"));
        keys(*c, "2");
        QCOMPARE(c->fromValue(), QString("2"));
    }

    // The converted value for the clipboard: the other field, without grouping.
    void copyConvertedIsTheOtherField() {
        QTemporaryDir dir;
        QScopedPointer<Converter> c(freshConverter(dir));
        select(*c, Converter::Length, "in", "cm");
        keys(*c, "CE 1 2");
        QCOMPARE(c->copyText(), QString("12"));
        QCOMPARE(c->copyConverted(), QString("30.48"));
        c->setActiveField(1);
        QCOMPARE(c->copyConverted(), QString("12"));
        c->setActiveField(0);
        keys(*c, "1 2 3 4");
        QCOMPARE(c->toValue(), QString("3,134.36"));
        QCOMPARE(c->copyConverted(), QString("3134.36"));
    }

    void activeFieldSwitching() {
        QTemporaryDir dir;
        QScopedPointer<Converter> c(freshConverter(dir));
        select(*c, Converter::Length, "in", "cm");
        QSignalSpy activeSpy(c.data(), &Converter::activeFieldChanged);
        keys(*c, "1");
        QCOMPARE(c->toValue(), QString("2.54"));

        c->setActiveField(1);
        QCOMPARE(c->activeField(), 1);
        QCOMPARE(activeSpy.count(), 1);
        // Switching changes no value.
        QCOMPARE(c->fromValue(), QString("1"));
        QCOMPARE(c->toValue(), QString("2.54"));
        QCOMPARE(c->copyText(), QString("2.54"));

        // The first digit replaces the value of the newly active field.
        keys(*c, "5");
        QCOMPARE(c->toValue(), QString("5"));
        QCOMPARE(c->fromValue(), QString("1.968503937007874"));
        keys(*c, "0");
        QCOMPARE(c->toValue(), QString("50"));
        QCOMPARE(c->fromValue(), QString("19.68503937007874"));

        // Same field again: nothing happens.
        c->setActiveField(1);
        QCOMPARE(activeSpy.count(), 1);
        c->setActiveField(7);
        QCOMPARE(c->activeField(), 1);

        // Back to the top: backspace after a switch clears, like Windows.
        c->setActiveField(0);
        QCOMPARE(c->fromValue(), QString("19.68503937007874"));
        keys(*c, "back");
        QCOMPARE(c->fromValue(), QString("0"));
        QCOMPARE(c->toValue(), QString("0"));

        // A point after a switch starts "0.".
        keys(*c, "3");
        c->setActiveField(1);
        keys(*c, ".");
        QCOMPARE(c->toValue(), QString("0."));
        QCOMPARE(c->fromValue(), QString("0"));
    }

    void negateAfterSwitchKeepsValue() {
        QTemporaryDir dir;
        QScopedPointer<Converter> c(freshConverter(dir));
        select(*c, Converter::Temperature, "°F", "°C");
        keys(*c, "1 0 0");
        QCOMPARE(c->toValue(), QString("37.77777777777778"));
        c->setActiveField(1);
        keys(*c, "negate");
        QCOMPARE(c->toValue(), QString("-37.77777777777778"));
        QCOMPARE(c->fromValue(), QString("-36"));
        // Negate did not end the switched state: a digit starts afresh.
        keys(*c, "2");
        QCOMPARE(c->toValue(), QString("2"));
        QCOMPARE(c->fromValue(), QString("35.6"));
    }

    void unitChangesFollowWindows() {
        QTemporaryDir dir;
        QScopedPointer<Converter> c(freshConverter(dir));
        select(*c, Converter::Length, "in", "cm");
        keys(*c, "1 2");
        // Changing the inactive field's unit only recalculates.
        c->setToUnit(unitIndex(*c, Converter::Length, "mm"));
        QCOMPARE(c->toValue(), QString("304.8"));
        keys(*c, "3");
        QCOMPARE(c->fromValue(), QString("123"));
        // Changing the active field's unit keeps the number but the next
        // digit starts a new one.
        c->setFromUnit(unitIndex(*c, Converter::Length, "ft"));
        QCOMPARE(c->fromValue(), QString("123"));
        QCOMPARE(c->toValue(), QString("37,490.4"));
        keys(*c, "4");
        QCOMPARE(c->fromValue(), QString("4"));
        QCOMPARE(c->toValue(), QString("1,219.2"));
        // Out-of-range indices are ignored.
        c->setFromUnit(99);
        c->setToUnit(-1);
        QCOMPARE(fromAbbreviation(*c), QString("ft"));
        QCOMPARE(toAbbreviation(*c), QString("mm"));
    }

    void categoriesRememberUnitsAndKeepTheNumber() {
        QTemporaryDir dir;
        QScopedPointer<Converter> c(freshConverter(dir));
        select(*c, Converter::Length, "ft", "m");
        keys(*c, "5");
        c->setCategory(Converter::Weight);
        QCOMPARE(fromAbbreviation(*c), QString("lb"));
        QCOMPARE(c->fromValue(), QString("5"));
        QCOMPARE(c->toValue(), QString("2.26796185"));
        // The next digit starts a new number (the unit changed).
        keys(*c, "2");
        QCOMPARE(c->fromValue(), QString("2"));
        c->setCategory(Converter::Length);
        QCOMPARE(fromAbbreviation(*c), QString("ft"));
        QCOMPARE(toAbbreviation(*c), QString("m"));
        QCOMPARE(c->toValue(), QString("0.6096"));
        c->setCategory(-1);
        c->setCategory(Converter::CategoryCount);
        QCOMPARE(c->category(), int(Converter::Length));
    }

    void swapExchangesUnits() {
        QTemporaryDir dir;
        QScopedPointer<Converter> c(freshConverter(dir));
        select(*c, Converter::Length, "in", "cm");
        keys(*c, "1");
        QSignalSpy fromSpy(c.data(), &Converter::fromUnitChanged);
        QSignalSpy toSpy(c.data(), &Converter::toUnitChanged);
        c->swap();
        QCOMPARE(fromSpy.count(), 1);
        QCOMPARE(toSpy.count(), 1);
        QCOMPARE(fromAbbreviation(*c), QString("cm"));
        QCOMPARE(toAbbreviation(*c), QString("in"));
        QCOMPARE(c->activeField(), 0);
        QCOMPARE(c->fromValue(), QString("1"));
        QCOMPARE(c->toValue(), QString("0.3937007874015748"));
        // Typing continues the number (swap is not a unit pick).
        keys(*c, "0");
        QCOMPARE(c->fromValue(), QString("10"));
        c->swap();
        QCOMPARE(c->toValue(), QString("25.4"));
        // The swapped pair is remembered for the category.
        c->setCategory(Converter::Weight);
        c->setCategory(Converter::Length);
        QCOMPARE(fromAbbreviation(*c), QString("in"));
    }

    void suggestionsLikeWindows() {
        QTemporaryDir dir;
        QScopedPointer<Converter> c(freshConverter(dir));
        select(*c, Converter::Length, "in", "cm");
        QVERIFY(c->suggestions().isEmpty()); // 0 everywhere: Windows hides the row
        QSignalSpy spy(c.data(), &Converter::suggestionsChanged);
        keys(*c, "1");
        QCOMPARE(spy.count(), 1);
        // Closest to 1 first: 0.083 ft, 25.4 mm; best whimsical: 0.72 paperclips.
        QCOMPARE(c->suggestions(), QVariantList({"0.08 ft", "25.4 mm", "0.72 paperclips"}));

        select(*c, Converter::Data, "GB", "MB");
        keys(*c, "CE 1");
        QCOMPARE(c->suggestions(), QVariantList({"0.93 GiB", "7.45 Gi", "1.43 CDs"}));

        // Temperature has no whimsical units; 0 °F still suggests Kelvin
        // because negatives (and zeros) count there.
        select(*c, Converter::Temperature, "°F", "°C");
        keys(*c, "CE");
        QCOMPARE(c->suggestions(), QVariantList({"255.4 K"}));

        // Rounding: 1 decimal from 100, none from 1000, with grouping.
        select(*c, Converter::Length, "km", "m");
        keys(*c, "CE 5");
        QCOMPARE(c->suggestions(), QVariantList({"2.7 nmi", "3.11 mi", "65.79 jumbo jets"}));
        select(*c, Converter::Time, "d", "hr");
        keys(*c, "CE 4 0 0");
        QCOMPARE(c->suggestions(), QVariantList({"1.1 yr", "57.14 wk", "576,000 min"}));

        c->setCategory(Converter::Currency);
        QVERIFY(c->suggestions().isEmpty());
    }

    void suggestionsKeepSixteenDigits() {
        // A suggestion follows the result field's digit rule: from 1e15 on
        // it is written in e-notation with at most 16 significant digits,
        // never as a 19-digit whole number.
        QTemporaryDir dir;
        QScopedPointer<Converter> c(freshConverter(dir));
        select(*c, Converter::Energy, "J", "kcal");
        keys(*c, "1");
        QCOMPARE(c->suggestions(), QVariantList({"0.74 ft•lb", "0.24 cal", "6.241509074460763e+18 eV"}));
        select(*c, Converter::Time, "d", "hr");
        keys(*c, "CE 9 9 9 9 9 9 9 9 9 9 9 9 9 9 9");
        for (const QVariant &s : c->suggestions()) {
            QString number = s.toString().section(' ', 0, 0);
            QVERIFY2(number.remove(',').remove('.').section('e', 0, 0).size() <= 16, qPrintable(s.toString()));
        }
        // Controls: below 1e15 a suggestion stays a grouped whole number.
        select(*c, Converter::Time, "d", "hr");
        keys(*c, "CE 4 0 0");
        QCOMPARE(c->suggestions(), QVariantList({"1.1 yr", "57.14 wk", "576,000 min"}));
        select(*c, Converter::Time, "d", "hr");
        keys(*c, "CE 9 9 9 9 9 9 9 9 9 9 9 9 9 9");
        QCOMPARE(c->suggestions(),
                 QVariantList({"273,785,078,713 yr", "14,285,714,285,714 wk", "1.439999999999986e+17 min"}));
    }

    void keyboard() {
        QTemporaryDir dir;
        QScopedPointer<Converter> c(freshConverter(dir));
        select(*c, Converter::Length, "in", "cm");
        QVERIFY(c->handleKey(Qt::Key_7, "7", 0));
        QVERIFY(c->handleKey(Qt::Key_8, "8", Qt::KeypadModifier));
        QCOMPARE(c->fromValue(), QString("78"));
        QVERIFY(c->handleKey(Qt::Key_Comma, ",", Qt::KeypadModifier));
        QCOMPARE(c->fromValue(), QString("78."));
        QVERIFY(c->handleKey(Qt::Key_Period, ".", 0));
        QVERIFY(c->handleKey(Qt::Key_5, "5", 0));
        QCOMPARE(c->fromValue(), QString("78.5"));
        QVERIFY(c->handleKey(Qt::Key_Backspace, QString(), 0));
        QCOMPARE(c->fromValue(), QString("78."));
        QVERIFY(c->handleKey(Qt::Key_Escape, QString(), 0));
        QCOMPARE(c->fromValue(), QString("0"));
        QVERIFY(c->handleKey(Qt::Key_3, "3", 0));
        QVERIFY(c->handleKey(Qt::Key_Delete, QString(), 0));
        QCOMPARE(c->fromValue(), QString("0"));
        // Shortcuts that belong to the window are not consumed.
        QVERIFY(!c->handleKey(Qt::Key_C, "c", Qt::ControlModifier));
        QVERIFY(!c->handleKey(Qt::Key_1, "1", Qt::AltModifier));
        QVERIFY(!c->handleKey(Qt::Key_A, "a", 0));
        QVERIFY(!c->handleKey(Qt::Key_Return, "\r", 0));
        QVERIFY(!c->handleKey(Qt::Key_Plus, "+", 0));
        QCOMPARE(c->fromValue(), QString("0"));
        // A digit that arrives only as text still counts.
        QVERIFY(c->handleKey(Qt::Key_unknown, "4", 0));
        QCOMPARE(c->fromValue(), QString("4"));
    }

    void changeSignalsOnlyOnChange() {
        QTemporaryDir dir;
        QScopedPointer<Converter> c(freshConverter(dir));
        select(*c, Converter::Length, "in", "cm");
        QSignalSpy fromSpy(c.data(), &Converter::fromValueChanged);
        QSignalSpy toSpy(c.data(), &Converter::toValueChanged);
        QSignalSpy categorySpy(c.data(), &Converter::categoryChanged);
        keys(*c, "0 0 back CE");
        QCOMPARE(fromSpy.count(), 0);
        QCOMPARE(toSpy.count(), 0);
        keys(*c, "2");
        QCOMPARE(fromSpy.count(), 1);
        QCOMPARE(toSpy.count(), 1);
        c->setCategory(Converter::Length);
        QCOMPARE(categorySpy.count(), 0);
        c->setFromUnit(c->fromUnit());
        QCOMPARE(fromSpy.count(), 1);
    }

    void copyAndPaste() {
        QTemporaryDir dir;
        QScopedPointer<Converter> c(freshConverter(dir));
        select(*c, Converter::Length, "in", "cm");
        QVERIFY(c->paste("1,234.5"));
        QCOMPARE(c->fromValue(), QString("1,234.5"));
        QCOMPARE(c->toValue(), QString("3,135.63"));
        QCOMPARE(c->copyText(), QString("1234.5"));
        QVERIFY(c->paste(" 2,5 "));
        QCOMPARE(c->fromValue(), QString("2.5"));
        QVERIFY(c->paste("007"));
        QCOMPARE(c->fromValue(), QString("7"));
        QVERIFY(!c->paste("abc"));
        QVERIFY(!c->paste(""));
        QVERIFY(!c->paste("."));
        QVERIFY(!c->paste("1e15")); // 16 digits once written out
        QVERIFY(!c->paste("1234567890123456"));
        QVERIFY(!c->paste("-5")); // no negatives in Length
        QCOMPARE(c->fromValue(), QString("7"));
        keys(*c, ".");
        QCOMPARE(c->copyText(), QString("7"));
        c->setCategory(Converter::Temperature);
        QVERIFY(c->paste("-5"));
        QCOMPARE(c->fromValue(), QString("-5"));
    }

    void pasteReadsBothNumberFormats() {
        // The paste reads the text with the shared rule of NumberText::plain()
        // (the one Scientific and the notepad follow): with '.' and ',' both
        // present, the last one is the decimal sign; a sign repeated several
        // times groups; a lone comma is a decimal comma.
        QTemporaryDir dir;
        QScopedPointer<Converter> c(freshConverter(dir));
        select(*c, Converter::Length, "in", "cm");
        const QList<QPair<QString, QString>> accepted = {
            {"1.234,56", "1,234.56"},
            {"1,234.56", "1,234.56"},
            {"2.500,00", "2,500.00"},
            {"1.234,5", "1,234.5"},
            {"1,234,567", "1,234,567"},
            {"1.000.000", "1,000,000"},
            {"2,5", "2.5"},
            {"1,234", "1.234"}, // the owner's choice: a lone comma is decimal
            {"1 234,5", "1,234.5"},
            {"1.5e3", "1,500"},
            {"25e-2", "0.25"},
            {"1E+2", "100"},
        };
        for (const auto &[text, shown] : accepted) {
            QVERIFY2(c->paste(text), qPrintable(text));
            QCOMPARE(c->fromValue(), shown);
        }
        QCOMPARE(c->toValue(), QString("254")); // 100 in

        // What plain() refuses, and what does not fit the converter, stays out
        // and leaves the last value alone.
        for (const QString &text : {QStringLiteral("1,23,4"), QStringLiteral("1.2.3"), QStringLiteral("1.234,5,6"),
                                    QStringLiteral("1,234.5.6"), QStringLiteral("12 abc"), QStringLiteral("1e20"),
                                    QStringLiteral("1.234567890123456e3"), QStringLiteral("1e-15"),
                                    QStringLiteral("-1.234,5")}) {
            QVERIFY2(!c->paste(text), qPrintable(text));
            QCOMPARE(c->fromValue(), QString("100"));
        }

        // Currency keeps its own rounding to the minor unit.
        select(*c, Converter::Currency, "EUR", "USD");
        QVERIFY(c->paste("2.500,00"));
        QCOMPARE(c->fromValue(), QString("2,500.00"));
        QVERIFY(c->paste("1.234,56"));
        QCOMPARE(c->fromValue(), QString("1,234.56"));

        // Negatives where they are allowed, in either format.
        c->setCategory(Converter::Temperature);
        QVERIFY(c->paste("-1.234,5"));
        QCOMPARE(c->fromValue(), QString("-1,234.5"));
        QVERIFY(c->paste("−2,5"));
        QCOMPARE(c->fromValue(), QString("-2.5"));
    }

    void pasteChecksCurrencySign() {
        // A currency sign names a currency. In Currency it is accepted only when
        // it names the currency of the field it goes into ($ only USD, ¥ only
        // JPY, since both signs stand for several currencies); "$100" into a
        // Euro field must not become 100 euros. Outside Currency a sign is
        // refused as in 0.6.4 ("€5" is no length). The value stays on refusal.
        QTemporaryDir dir;
        QJsonObject rates = fakeRates();
        rates.insert("GBP", 0.84);
        writeFile(dir.path() + "/rates.json", ratesJson("2026-11-11", QDateTime::currentDateTimeUtc(), rates));
        writeFile(dir.path() + "/rates-market.json",
                  marketJson("2026-11-12", QDateTime::currentDateTimeUtc(), fakeMarket()));
        QScopedPointer<Converter> c(make(dir.path()));

        select(*c, Converter::Currency, "EUR", "USD");
        QVERIFY(c->paste("7"));
        QCOMPARE(c->fromValue(), QString("7"));
        for (const QString &text : {QStringLiteral("$100"), QStringLiteral("£100"), QStringLiteral("¥100"),
                                    QStringLiteral("100 $"), QStringLiteral("€$100"), QStringLiteral("€100 £")}) {
            QVERIFY2(!c->paste(text), qPrintable(text));
            QCOMPARE(c->fromValue(), QString("7"));
        }
        for (const auto &[text, shown] : QList<QPair<QString, QString>>{
                 {"€100", "100"}, {"100 €", "100"}, {" € 1.234,56 ", "1,234.56"}, {"250", "250"}}) {
            QVERIFY2(c->paste(text), qPrintable(text));
            QCOMPARE(c->fromValue(), shown);
        }
        QCOMPARE(c->toValue(), QString("270")); // 250 EUR at 1.08

        // The sign is checked against the active field, not the From field.
        c->setActiveField(1);
        QVERIFY(!c->paste("€5"));
        QVERIFY(c->paste("$5"));
        QCOMPARE(c->toValue(), QString("5"));
        c->setActiveField(0);

        select(*c, Converter::Currency, "GBP", "JPY");
        QVERIFY(c->paste("£3"));
        QCOMPARE(c->fromValue(), QString("3"));
        QVERIFY(!c->paste("€3"));
        QVERIFY(!c->paste("$3"));
        c->setActiveField(1);
        QVERIFY(c->paste("¥500"));
        QCOMPARE(c->toValue(), QString("500"));
        c->setActiveField(0);

        // Other categories refuse any currency sign, as 0.6.4 did.
        select(*c, Converter::Length, "in", "cm");
        QVERIFY(c->paste("5"));
        for (const QString &text : {QStringLiteral("€5"), QStringLiteral("$100"), QStringLiteral("5 £"),
                                    QStringLiteral("¥5")}) {
            QVERIFY2(!c->paste(text), qPrintable(text));
            QCOMPARE(c->fromValue(), QString("5"));
        }
        QVERIFY(c->paste("1.234,5"));
        QCOMPARE(c->fromValue(), QString("1,234.5"));

        // Temperature: a minus is fine, a minus with a currency sign is not.
        c->setCategory(Converter::Temperature);
        QVERIFY(c->paste("-5"));
        QCOMPARE(c->fromValue(), QString("-5"));
        QVERIFY(!c->paste("-€5"));
        QVERIFY(!c->paste("€-5"));
        QCOMPARE(c->fromValue(), QString("-5"));
        QVERIFY(c->paste("−2,5"));
        QCOMPARE(c->fromValue(), QString("-2.5"));
    }

    void currencyCrossRates() {
        QTemporaryDir dir;
        QScopedPointer<Converter> c(freshConverter(dir));
        QVERIFY(!c->ratesLoading());
        QCOMPARE(c->ratesStatus(), QString());
        QCOMPARE(c->ratesDate(), QString("Updated Nov 11, 2026"));
        QCOMPARE(c->isCurrency(), true);

        // EUR first in nothing: currencies are sorted by English name. Since
        // 0.5.0 the ECB currencies are joined by the market ones libqalculate
        // knows (AFN, BTC, XAU, KWD); DEM (fixed) and unknown codes are not listed.
        const QVariantList units = c->units(Converter::Currency);
        QStringList names, codes;
        for (const QVariant &unit : units) {
            names << unit.toMap().value("name").toString();
            codes << unit.toMap().value("abbreviation").toString();
        }
        QCOMPARE(names, QStringList({"Afghan Afghani", "Bitcoin", "Euro", "Gold (one troy ounce)", "Japanese Yen",
                                     "Kuwaiti Dinar", "Swiss Franc", "US Dollar"}));
        QCOMPARE(codes, QStringList({"AFN", "BTC", "EUR", "XAU", "JPY", "KWD", "CHF", "USD"}));

        // Default pair EUR → USD; the ECB's 1.08 wins over the market's 9.99.
        QCOMPARE(fromAbbreviation(*c), QString("EUR"));
        QCOMPARE(toAbbreviation(*c), QString("USD"));
        keys(*c, "1");
        QCOMPARE(c->toValue(), QString("1.08"));
        keys(*c, "CE 1 0");
        QCOMPARE(c->toValue(), QString("10.80"));
        keys(*c, "CE 1 0 0 0");
        QCOMPARE(c->toValue(), QString("1,080"));

        // USD → CHF goes through EUR: 0.94 / 1.08 = 0.870370…
        select(*c, Converter::Currency, "USD", "CHF");
        keys(*c, "CE 1");
        QCOMPARE(c->toValue(), QString("0.87"));
        keys(*c, "CE 1 0 0");
        QCOMPARE(c->toValue(), QString("87.04"));

        // Typing stops at the currency's minor units.
        keys(*c, "CE 1 . 2 3 4");
        QCOMPARE(c->fromValue(), QString("1.23"));

        // Yen has no minor units: no decimals, and "." is disabled when typing yen.
        select(*c, Converter::Currency, "EUR", "JPY");
        keys(*c, "CE 1");
        QCOMPARE(c->toValue(), QString("162"));
        keys(*c, "CE 3");
        QCOMPARE(c->toValue(), QString("487"));
        c->swap();
        QCOMPARE(fromAbbreviation(*c), QString("JPY"));
        QVERIFY(c->disabledCommands().contains("."));
        keys(*c, "CE 1 6 2 . 3 7");
        QCOMPARE(c->fromValue(), QString("16,237"));
        QCOMPARE(c->toValue(), QString("100"));
        QVERIFY(c->suggestions().isEmpty());

        // Market currencies: their own date, ISO minor units, Bitcoin to the
        // satoshi, gold to a millionth of a troy ounce.
        select(*c, Converter::Currency, "EUR", "AFN");
        QCOMPARE(c->ratesDate(), QString("Updated Nov 12, 2026"));
        keys(*c, "CE 1 0");
        QCOMPARE(c->toValue(), QString("805"));
        select(*c, Converter::Currency, "USD", "AFN");
        QCOMPARE(c->ratesDate(), QString("Updated Nov 11, 2026")); // the older of the two
        select(*c, Converter::Currency, "EUR", "KWD");
        keys(*c, "CE 1 0");
        QCOMPARE(c->toValue(), QString("3.400"));
        select(*c, Converter::Currency, "EUR", "BTC");
        keys(*c, "CE 1 0 0");
        QCOMPARE(c->toValue(), QString("0.00162000"));
        select(*c, Converter::Currency, "EUR", "XAU");
        keys(*c, "CE 1 0 0 0");
        QCOMPARE(c->toValue(), QString("0.280000"));
    }

    void currencyHalfDownRounding() {
        // Windows's CurrencyFormatter rounds halves toward negative infinity.
        QTemporaryDir dir;
        writeFile(dir.filePath("rates.json"),
                  ratesJson("2026-11-11", QDateTime::currentDateTimeUtc(), QJsonObject{{"USD", 1.005}}));
        QScopedPointer<Converter> c_(make(dir.path()));
        Converter &c = *c_;
        keys(c, "1");
        QCOMPARE(c.toValue(), QString("1.00"));
        keys(c, "CE 3");
        QCOMPARE(c.toValue(), QString("3.01")); // exactly 3.015, half down
    }

    void missingCacheAndNoConnection() {
        QTemporaryDir dir;
        QScopedPointer<Converter> c_(make(dir.path()));
        Converter &c = *c_;
        QVERIFY(c.ratesLoading());
        QCOMPARE(c.ratesStatus(), QString("Updating…"));
        QTRY_VERIFY_WITH_TIMEOUT(!c.ratesLoading(), 5000);
        QCOMPARE(c.ratesStatus(), QString("No exchange rates yet — check the connection"));
        QCOMPARE(c.ratesDate(), QString());
        // EUR is always there, so the fields still work.
        QCOMPARE(c.units(Converter::Currency).size(), 1);
        keys(c, "5");
        QCOMPARE(c.fromValue(), QString("5"));
        QCOMPARE(c.toValue(), QString("5"));
        QVERIFY(!QFile::exists(dir.filePath("rates.json")));
    }

    void shippedRatesStandIn() {
        // Without any cache, the rates that ship with libqalculate stand in,
        // said with their date; a fetch is tried at once.
        QTemporaryDir dir, shipped;
        writeFile(shipped.filePath("eurofxref-daily.xml"),
                  "<?xml version=\"1.0\"?><gesmes:Envelope><Cube><Cube time='2026-09-28'>"
                  "<Cube currency='USD' rate='1.1378'/><Cube currency='JPY' rate='178.50'/>"
                  "</Cube></Cube></gesmes:Envelope>");
        writeFile(shipped.filePath("rates.json"), marketJson("2026-09-27", QDateTime(), fakeMarket()));
        Converter c(dir.path(), QUrl::fromLocalFile(dir.filePath("unreachable.json")),
                    QUrl::fromLocalFile(dir.filePath("unreachable-market.json")), shipped.path());
        QVERIFY(c.ratesLoading());
        QTRY_VERIFY_WITH_TIMEOUT(!c.ratesLoading(), 5000);
        QCOMPARE(c.ratesStatus(), QString("Offline — showing rates from Sep 28, 2026"));
        QCOMPARE(c.units(Converter::Currency).size(), 7); // EUR, USD, JPY + AFN, KWD, BTC, XAU
        keys(c, "1 0");
        QCOMPARE(c.toValue(), QString("11.38"));
        select(c, Converter::Currency, "EUR", "AFN");
        QCOMPARE(c.ratesStatus(), QString("Offline — showing rates from Sep 27, 2026"));
        // Nothing was fetched, so no cache is written.
        QVERIFY(!QFile::exists(dir.filePath("rates.json")));
    }

    void realShippedRatesListManyCurrencies() {
        // libqalculate's own files (as installed): G62 asks for at least 140.
        if (!QFile::exists("/usr/share/qalculate/rates.json"))
            QSKIP("libqalculate's rates are not installed");
        QTemporaryDir dir;
        Converter c(dir.path(), QUrl::fromLocalFile(dir.filePath("unreachable.json")),
                    QUrl::fromLocalFile(dir.filePath("unreachable-market.json")));
        const QVariantList units = c.units(Converter::Currency);
        qInfo("currencies from the shipped rates: %lld", qlonglong(units.size()));
        QVERIFY2(units.size() >= 140, qPrintable(QString::number(units.size())));
        QStringList names;
        for (const QVariant &unit : units) {
            const QString name = unit.toMap().value("name").toString();
            QVERIFY(!name.isEmpty());
            // A name of its own, not the bare code of an unknown token.
            QVERIFY2(name != unit.toMap().value("abbreviation").toString(), qPrintable(name));
            QVERIFY2(!name.contains("obsolete"), qPrintable(name));
            names << name;
        }
        // Sorted like a dictionary, accents included ("São Tomé" before "Saudi").
        QStringList sorted = names;
        QCollator collator{QLocale(QLocale::English, QLocale::UnitedStates)};
        collator.setCaseSensitivity(Qt::CaseInsensitive);
        std::sort(sorted.begin(), sorted.end(),
                  [&collator](const QString &a, const QString &b) { return collator.compare(a, b) < 0; });
        QVERIFY(names.indexOf(QRegularExpression("^S.o Tom")) < names.indexOf("Saudi Riyal"));
        QCOMPARE(names, sorted);
        QTRY_VERIFY_WITH_TIMEOUT(!c.ratesLoading(), 5000);
    }

    void staleCacheAndNoConnection() {
        QTemporaryDir dir;
        writeFile(dir.filePath("rates.json"),
                  ratesJson("2026-11-11", QDateTime::currentDateTimeUtc().addSecs(-48 * 3600), fakeRates()));
        QScopedPointer<Converter> c_(make(dir.path()));
        Converter &c = *c_;
        QVERIFY(c.ratesLoading());
        QCOMPARE(c.ratesStatus(), QString("Updating…"));
        QTRY_VERIFY_WITH_TIMEOUT(!c.ratesLoading(), 5000);
        QCOMPARE(c.ratesStatus(), QString("Offline — showing rates from Nov 11, 2026"));
        QCOMPARE(c.ratesDate(), QString("Updated Nov 11, 2026"));
        keys(c, "2");
        QCOMPARE(c.toValue(), QString("2.16"));
    }

    void cacheWithoutStampAgesByFileTime() {
        QTemporaryDir dir;
        const QString path = dir.filePath("rates.json");
        writeFile(path, ratesJson("2026-11-11", QDateTime(), fakeRates()));
        {
            QFile file(path);
            QVERIFY(file.open(QIODevice::ReadWrite));
            QVERIFY(file.setFileTime(QDateTime::currentDateTime().addDays(-3), QFileDevice::FileModificationTime));
        }
        QScopedPointer<Converter> stale_(make(dir.path()));
        Converter &stale = *stale_;
        QVERIFY(stale.ratesLoading());
        QTRY_VERIFY_WITH_TIMEOUT(!stale.ratesLoading(), 5000);

        QTemporaryDir dir2;
        writeFile(dir2.filePath("rates.json"), ratesJson("2026-11-11", QDateTime(), fakeRates()));
        writeFile(dir2.filePath("rates-market.json"), marketJson("2026-11-12", QDateTime(), fakeMarket()));
        QScopedPointer<Converter> fresh_(make(dir2.path()));
        Converter &fresh = *fresh_;
        QVERIFY(!fresh.ratesLoading());
        QCOMPARE(fresh.ratesStatus(), QString());
    }

    void successfulFetchWritesCache() {
        QTemporaryDir dir;
        QTemporaryDir server;
        writeFile(server.filePath("latest.json"), ratesJson("2026-11-12", QDateTime(), fakeRates()));
        writeFile(server.filePath("market.json"), marketJson("2026-11-13", QDateTime(), fakeMarket()));
        QScopedPointer<Converter> c_(make(dir.path(), server.filePath("latest.json"), server.filePath("market.json")));
        Converter &c = *c_;
        QSignalSpy unitsSpy(&c, &Converter::unitsChanged);
        QVERIFY(c.ratesLoading());
        QCOMPARE(toAbbreviation(c), QString("EUR")); // USD not known yet
        keys(c, "1");
        QCOMPARE(c.toValue(), QString("1"));
        QTRY_VERIFY_WITH_TIMEOUT(!c.ratesLoading(), 5000);
        QCOMPARE(c.ratesStatus(), QString());
        QCOMPARE(c.ratesDate(), QString("Updated Nov 12, 2026"));
        QVERIFY(unitsSpy.count() >= 1);
        // The wished-for USD appears by itself once rates are there.
        QCOMPARE(toAbbreviation(c), QString("USD"));
        QCOMPARE(c.toValue(), QString("1.08"));

        QFile file(dir.filePath("rates.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QJsonObject cached = QJsonDocument::fromJson(file.readAll()).object();
        QCOMPARE(cached.value("base").toString(), QString("EUR"));
        QCOMPARE(cached.value("date").toString(), QString("2026-11-12"));
        QCOMPARE(cached.value("rates").toObject().value("USD").toDouble(), 1.08);
        const QDateTime fetched = QDateTime::fromString(cached.value("fetched").toString(), Qt::ISODate);
        QVERIFY(fetched.isValid());
        QVERIFY(qAbs(fetched.secsTo(QDateTime::currentDateTimeUtc())) < 60);
        // The market answer is cached beside it.
        QFile market(dir.filePath("rates-market.json"));
        QVERIFY(market.open(QIODevice::ReadOnly));
        const QJsonObject cachedMarket = QJsonDocument::fromJson(market.readAll()).object();
        QCOMPARE(cachedMarket.value("date").toString(), QString("2026-11-13"));
        QCOMPARE(cachedMarket.value("eur").toObject().value("afn").toDouble(), 80.5);
        QVERIFY(QDateTime::fromString(cachedMarket.value("fetched").toString(), Qt::ISODate).isValid());

        // A second converter reads the fresh cache and does not fetch.
        QScopedPointer<Converter> again_(make(dir.path()));
        Converter &again = *again_;
        QVERIFY(!again.ratesLoading());
        QCOMPARE(again.ratesDate(), QString("Updated Nov 12, 2026"));
    }

    void refreshKeepsUserChoiceAndRejectsBadData() {
        QTemporaryDir dir;
        QTemporaryDir server;
        const QString source = server.filePath("latest.json");
        writeFile(source, "{\"base\":\"EUR\",\"date\":\"2026-11-12\",\"rates\":{\"USD\":\"oops\"}}");
        const QString marketSource = server.filePath("market.json");
        writeFile(marketSource, "{\"date\":\"2026-11-12\",\"eur\":\"oops\"}");
        delete freshConverter(dir); // leaves fresh caches dated Nov 11 and 12 behind
        QScopedPointer<Converter> bad_(make(dir.path(), source, marketSource));
        Converter &withBadSource = *bad_;
        QVERIFY(!withBadSource.ratesLoading());
        select(withBadSource, Converter::Currency, "USD", "CHF");
        withBadSource.refreshRates();
        QVERIFY(withBadSource.ratesLoading());
        withBadSource.refreshRates(); // ignored while a fetch runs
        QTRY_VERIFY_WITH_TIMEOUT(!withBadSource.ratesLoading(), 5000);
        QCOMPARE(withBadSource.ratesStatus(), QString("Offline — showing rates from Nov 11, 2026"));
        QCOMPARE(fromAbbreviation(withBadSource), QString("USD"));
        QCOMPARE(toAbbreviation(withBadSource), QString("CHF"));

        writeFile(source, ratesJson("2026-11-12", QDateTime(), QJsonObject{{"USD", 1.1}, {"CHF", 0.99}, {"GBP", 0.87}}));
        // Half of the market's 7 currencies at least (fewer would be refused).
        writeFile(marketSource, marketJson("2026-11-13", QDateTime(),
                                           QJsonObject{{"afn", 81.0}, {"kwd", 0.34}, {"btc", 0.0000162}, {"xau", 0.00028}}));
        withBadSource.refreshRates();
        QTRY_VERIFY_WITH_TIMEOUT(!withBadSource.ratesLoading(), 5000);
        QCOMPARE(withBadSource.ratesStatus(), QString());
        // British Pound added, JPY gone; of the market AFN, KWD, BTC and XAU
        // are left: EUR, USD, CHF, GBP and those four.
        QCOMPARE(withBadSource.units(Converter::Currency).size(), 8);
        QCOMPARE(fromAbbreviation(withBadSource), QString("USD"));
        QCOMPARE(toAbbreviation(withBadSource), QString("CHF"));
        keys(withBadSource, "CE 1 1");
        QCOMPARE(withBadSource.toValue(), QString("9.90"));
    }

    void currencyRatioLine() {
        QTemporaryDir dir;
        QScopedPointer<Converter> c(freshConverter(dir));
        QSignalSpy spy(c.data(), &Converter::currencyRatioChanged);
        QCOMPARE(c->currencyRatio(), QString("1 EUR = 1.08 USD"));
        // From the active field's currency to the other one.
        c->setActiveField(1);
        QCOMPARE(c->currencyRatio(), QString("1 USD = 0.9259 EUR"));
        QCOMPARE(spy.count(), 1);
        select(*c, Converter::Currency, "JPY", "USD");
        // Rates below 1 keep four significant decimals: 1.08 / 162.37.
        QCOMPARE(c->currencyRatio(), QString("1 USD = 150.3426 JPY"));
        c->setActiveField(0);
        QCOMPARE(c->currencyRatio(), QString("1 JPY = 0.006651 USD"));
        select(*c, Converter::Currency, "EUR", "JPY");
        QCOMPARE(c->currencyRatio(), QString("1 EUR = 162.37 JPY"));
        select(*c, Converter::Currency, "EUR", "EUR");
        QCOMPARE(c->currencyRatio(), QString("1 EUR = 1.00 EUR"));
        // Typing does not change the line; other categories have none.
        keys(*c, "5");
        QCOMPARE(c->currencyRatio(), QString("1 EUR = 1.00 EUR"));
        c->setCategory(Converter::Length);
        QCOMPARE(c->currencyRatio(), QString());
    }

    void currencyRatioNeedsRates() {
        QTemporaryDir dir;
        QScopedPointer<Converter> c_(make(dir.path()));
        Converter &c = *c_;
        QTRY_VERIFY_WITH_TIMEOUT(!c.ratesLoading(), 5000);
        QCOMPARE(c.currencyRatio(), QString());
    }

    void currencyInputFitsTheCurrency() {
        QTemporaryDir dir;
        QScopedPointer<Converter> c(freshConverter(dir));
        keys(*c, "1 . 2 3");
        QCOMPARE(c->fromValue(), QString("1.23"));
        // Switching the typed field to yen drops the cents, like Windows.
        c->setFromUnit(unitIndex(*c, Converter::Currency, "JPY"));
        QCOMPARE(c->fromValue(), QString("1"));
        QCOMPARE(c->toValue(), QString("0.01")); // 1.08 / 162.37 = 0.00665 USD
        QVERIFY(c->disabledCommands().contains("."));
        keys(*c, ".");
        QCOMPARE(c->fromValue(), QString("1"));

        // Pasting more decimals than the currency has truncates them.
        c->setFromUnit(unitIndex(*c, Converter::Currency, "EUR"));
        QVERIFY(c->paste("2.999"));
        QCOMPARE(c->fromValue(), QString("2.99"));
        QCOMPARE(c->toValue(), QString("3.23")); // 2.99 × 1.08 = 3.2292

        // Typed decimals from another category are cut on the way in.
        c->setCategory(Converter::Length);
        keys(*c, "CE 4 . 5 6 7");
        c->setCategory(Converter::Currency);
        QCOMPARE(c->fromValue(), QString("4.56"));
    }

    void enteringCurrencyRefreshesStaleRates() {
        QTemporaryDir dir;
        writeFile(dir.filePath("rates.json"),
                  ratesJson("2026-11-11", QDateTime::currentDateTimeUtc().addSecs(-48 * 3600), fakeRates()));
        QScopedPointer<Converter> c_(make(dir.path()));
        Converter &c = *c_;
        QTRY_VERIFY_WITH_TIMEOUT(!c.ratesLoading(), 5000);
        QCOMPARE(c.ratesStatus(), QString("Offline — showing rates from Nov 11, 2026"));
        c.setCategory(Converter::Length);
        QVERIFY(!c.ratesLoading());
        // Coming back to Currency tries again because the rates are old.
        c.setCategory(Converter::Currency);
        QVERIFY(c.ratesLoading());
        QCOMPARE(c.ratesStatus(), QString("Updating…"));
        QTRY_VERIFY_WITH_TIMEOUT(!c.ratesLoading(), 5000);
        QCOMPARE(c.ratesStatus(), QString("Offline — showing rates from Nov 11, 2026"));

        // Fresh rates are not fetched again.
        QTemporaryDir freshDir;
        QScopedPointer<Converter> fresh(freshConverter(freshDir));
        fresh->setCategory(Converter::Length);
        fresh->setCategory(Converter::Currency);
        QVERIFY(!fresh->ratesLoading());
    }

    void brokenCacheIsIgnored() {
        QTemporaryDir dir;
        writeFile(dir.filePath("rates.json"), "{ this is not json");
        QScopedPointer<Converter> c_(make(dir.path()));
        Converter &c = *c_;
        QVERIFY(c.ratesLoading());
        QTRY_VERIFY_WITH_TIMEOUT(!c.ratesLoading(), 5000);
        QCOMPARE(c.ratesStatus(), QString("No exchange rates yet — check the connection"));
        QCOMPARE(c.units(Converter::Currency).size(), 1);

        // A cache in another base currency is not ours either.
        QTemporaryDir usd;
        writeFile(usd.filePath("rates.json"),
                  "{\"base\":\"USD\",\"date\":\"2026-11-11\",\"rates\":{\"EUR\":0.92}}");
        QScopedPointer<Converter> d_(make(usd.path()));
        Converter &d = *d_;
        QTRY_VERIFY_WITH_TIMEOUT(!d.ratesLoading(), 5000);
        QCOMPARE(d.ratesDate(), QString());
        QCOMPARE(d.units(Converter::Currency).size(), 1);
    }

    void numpadDigits() {
        QTemporaryDir dir;
        QScopedPointer<Converter> c(freshConverter(dir));
        select(*c, Converter::Length, "in", "cm");
        for (int digit = 1; digit <= 9; ++digit)
            QVERIFY(c->handleKey(Qt::Key_0 + digit, QString::number(digit), Qt::KeypadModifier));
        QVERIFY(c->handleKey(Qt::Key_0, "0", Qt::KeypadModifier));
        QCOMPARE(c->fromValue(), QString("1,234,567,890"));
        // Shift is not a window shortcut, so digits typed with it still count.
        QVERIFY(c->handleKey(Qt::Key_Escape, QString(), 0));
        QVERIFY(c->handleKey(Qt::Key_5, "5", Qt::ShiftModifier));
        QCOMPARE(c->fromValue(), QString("5"));
        // F9 negates in Temperature only.
        c->setCategory(Converter::Temperature);
        QVERIFY(c->handleKey(Qt::Key_F9, QString(), 0));
        QVERIFY(c->fromValue().startsWith('-'));
    }

    void defaultCacheLocation() {
        // $XDG_STATE_HOME/calc, else ~/.local/state/calc. Both point into temp
        // dirs here so the real cache is never read.
        const QByteArray oldState = qgetenv("XDG_STATE_HOME");
        const QByteArray oldHome = qgetenv("HOME");
        QTemporaryDir state, home;
        qputenv("XDG_STATE_HOME", state.path().toUtf8());
        {
            Converter c({}, QUrl::fromLocalFile(state.filePath("unreachable.json")),
                        QUrl::fromLocalFile(state.filePath("unreachable-market.json")), QString());
            QCOMPARE(c.cacheFile(), state.path() + "/calc/rates.json");
            QCOMPARE(c.rateTable()->qalculateDir(), state.path() + "/calc/qalculate");
            QTRY_VERIFY_WITH_TIMEOUT(!c.ratesLoading(), 5000);
        }
        qunsetenv("XDG_STATE_HOME");
        qputenv("HOME", home.path().toUtf8());
        {
            // A fresh cache under ~/.local/state/calc means no fetch, so the
            // default URL can be checked without touching the network.
            QDir().mkpath(home.filePath(".local/state/calc"));
            writeFreshCaches(home.filePath(".local/state/calc"));
            Converter c;
            QCOMPARE(c.cacheFile(), home.path() + "/.local/state/calc/rates.json");
            QVERIFY(!c.ratesLoading());
            QCOMPARE(c.ratesUrl(), QUrl("https://api.frankfurter.dev/v1/latest?base=EUR"));
            QCOMPARE(c.rateTable()->marketUrl(),
                     QUrl("https://cdn.jsdelivr.net/npm/@fawazahmed0/currency-api@latest/v1/currencies/eur.json"));
            QCOMPARE(c.units(Converter::Currency).size(), 8);
        }
        qputenv("HOME", oldHome);
        if (oldState.isEmpty())
            qunsetenv("XDG_STATE_HOME");
        else
            qputenv("XDG_STATE_HOME", oldState);
    }

    // 0.12.1 (F-010): from 1e30 on an amount is shown in e-notation; the
    // currency's decimals are never padded onto the exponent ("1.25e+3500").
    void hugeAmountsKeepTheirExponent() {
        for (const QString &code : {QStringLiteral("EUR"), QStringLiteral("BTC"), QStringLiteral("XAU"),
                                    QStringLiteral("JPY")}) {
            QCOMPARE(Converter::formatAmount(Real::parse("1.25e35"), code), QString("1.25e+35"));
            QCOMPARE(Converter::formatAmount(Real::parse("-1.25e35"), code), QString("-1.25e+35"));
        }
        QCOMPARE(Converter::formatAmount(Real::parse("1.5e40"), "XAU"), QString("1.5e+40"));
        // Below that the decimals are as always.
        QCOMPARE(Converter::formatAmount(Real::parse("1.5"), "BTC"), QString("1.50000000"));
        QCOMPARE(Converter::formatAmount(Real::parse("1.5"), "EUR"), QString("1.50"));
    }
};

CALC_TEST(ConverterTests)
#include "test_converter.moc"
