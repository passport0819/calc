#include <QtTest>

#include <QDateTime>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>

#include <memory>

#include "notepad.h"
#include "qalc.h"
#include "ratetable.h"
#include "testregistry.h"

// Results of the notepad with the wrong units or none, found by a review of
// 0.16.0: sums that cannot be added shown as a result inside a quotient,
// rates in several prefixes left unadded or in units nobody typed, a heating
// value as a radiation dose, an exchange rate as an unnamed other number.
// Beside every corrected line stand neighbours that keep what they gave
// before.
class FixQalcTests : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;
    std::unique_ptr<RateTable> m_rates;
    int m_files = 0;

    static void writeJson(const QString &path, const QJsonObject &root) {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QJsonDocument(root).toJson());
    }

    // The last line of a new notepad with this text.
    QVariantMap calculated(const QString &text) {
        Notepad pad(m_dir.filePath(QStringLiteral("settings%1.json").arg(++m_files)));
        pad.setText(text);
        return pad.lines().constLast().toMap();
    }

    // The result, or the message in angle brackets.
    static QString shown(const QVariantMap &map) {
        return map.value("state").toString() == QLatin1String("ok")
                   ? map.value("result").toString()
                   : QStringLiteral("<%1>").arg(map.value("message").toString());
    }

    static void columns() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("expected");
    }

    static void row(const char *text, const char *expected) {
        QTest::newRow(QByteArray(text).replace('\n', " | ").constData()) << QString::fromUtf8(text) << QString::fromUtf8(expected);
    }

    void compare() {
        QFETCH(QString, text);
        QFETCH(QString, expected);
        QCOMPARE(shown(calculated(text)), expected);
    }

private slots:
    void initTestCase() {
        QVERIFY(m_dir.isValid());
        // Round rates, so every result can be checked by hand.
        const QString fetched = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
        writeJson(m_dir.filePath("rates.json"),
                  {{"amount", 1.0}, {"base", "EUR"}, {"date", "2026-11-11"}, {"fetched", fetched},
                   {"rates", QJsonObject{{"USD", 1.25}, {"GBP", 0.5}, {"JPY", 160}}}});
        writeJson(m_dir.filePath("rates-market.json"),
                  {{"date", "2026-11-12"}, {"fetched", fetched}, {"eur", QJsonObject{{"afn", 80}}}});
        m_rates = std::make_unique<RateTable>(m_dir.path(), QUrl::fromLocalFile(m_dir.filePath("none.json")),
                                              QUrl::fromLocalFile(m_dir.filePath("none-market.json")), QString());
        QCOMPARE(shown(calculated("100 € in $")), QString("125 $"));
    }

    void cleanupTestCase() { m_rates.reset(); }

    // ---- qalc-2, notepad-5: a sum left over below the top of a value ----

    void sumsLeftInside_data() {
        columns();
        row("100 km / (2 h + 30)", "<Cannot add 2 h and 30>");
        row("20 €/h + 5 km/h", "<Cannot add 20 €/h and 5 km/h>");
        row("5 €/h + 3 kg/h", "<Cannot add 5 €/h and 3 kg/h>");
        row("50 €/Monat + 3 GB/Monat", "<Cannot add 50 €/month and 3 GB/month>");
        row("(5 € + 3) / 2 h", "<Cannot add 5 € and 3>");
        row("100 € / (3 kg + 2)", "<Cannot add 3 kg and 2>");
        row("20 €/h\n5/h\nSumme", "<Cannot add 20 €/h and 5 h^−1>");
        row("1 / (5 € + 3)", "<Cannot add 5 € and 3>");
        row("100 € / (3 + 1 €)", "<Cannot add 3 and 1 €>");
        row("1 / (5 kg + 3 m)", "<Cannot add 5 kg and 3 m>");
        row("10 / (2 kg + 1)", "<Cannot add 2 kg and 1>");
        // More terms than are tried in pairs: the kinds of the sum inside.
        row("1 / (5 € + 1 + 1 + 1 + 1 + 1 + 1 + 1 + 1 + 1 + 1 + 1 + 1)", "<Cannot add an amount in € and a plain number>");
        // Sums that add up stay results.
        row("(5 € + 3) * 2", "<Cannot add 5 € and 3>");
        row("100 km / (2 h + 30 min) in km/h", "40 km/h");
        row("(2 h + 30 min) * 20 €/h", "50 €");
        row("10 € / (1 kg + 1000 g)", "5 €/kg");
        row("1 / (5 € + 3 €)", "0.125 €^−1");
        row("(5 € + 3 €) / 2 h", "4 €/h");
        row("20 €/h + 5 €/h", "25 €/h");
        row("100 / (3 + 2)", "20");
    }
    void sumsLeftInside() { compare(); }

    // ---- qalc-3: rates of one unit in several prefixes ----

    void ratesOfOneUnitAdd_data() {
        columns();
        row("3 g/kg + 500 mg/kg", "3.5 g/kg");
        row("500 mg/kg + 3 g/kg", "3,500 mg/kg");
        row("3 mL/L + 1 cL/L", "13 mL/L");
        row("3 cm/m + 5 mm/m", "3.5 cm/m");
        row("3 g/kg - 500 mg/kg", "2.5 g/kg");
        row("Dosis = 3 g/kg + 500 mg/kg\nDosis * 2", "7 g/kg");
        row("Dosis = 3 g/kg + 500 mg/kg\nDosis * 70 kg", "245 g");
        row("5 mg/kg\n3 g/kg\nSumme", "3,005 mg/kg");
        row("5 mg/kg\n3 g/kg\nMittel", "1,502.5 mg/kg");
        // A ratio of two such rates is a number.
        row("10 g/kg / (2 g/kg + 500 mg/kg)", "4");
        row("5 g / (2 g/kg + 500 mg/kg)", "2 kg");
        row("(3 g/kg + 500 mg/kg) * 80 kg", "280 g");
        // As before.
        row("15 mg/kg", "15 mg/kg");
        row("3 g/kg + 2 g/kg", "5 g/kg");
        row("3 g/kg + 500 mg/kg in mg/kg", "3,500 mg/kg");
        row("40 g / 80 kg", "0.0005");
        row("10 kg / 500 g", "20");
    }
    void ratesOfOneUnitAdd() { compare(); }

    // ---- qalc-4: prices and rates typed with several prefixes ----

    void ratesInSeveralPrefixesAdd_data() {
        columns();
        row("300 €/MWh + 5 ct/kWh", "350 €/MWh");
        row("5 ct/kWh + 300 €/MWh", "35 ct/kWh");
        row("Spot = 90 €/MWh\nNetz = 12 ct/kWh\nSpot + Netz", "210 €/MWh");
        row("Spot = 90 €/MWh\nNetz = 12 ct/kWh\nPreis = Spot + Netz\nPreis * 1000 kWh", "210 €");
        row("Spot = 90 €/MWh\nNetz = 12 ct/kWh\nSpot + Netz in ct/kWh", "21 ct/kWh");
        row("5 kWh/m² + 300 Wh/m²", "5.3 kWh/m²");
        row("15 kWh/100 km + 20 Wh/km", "0.17 kWh/km");
        row("5 MB/s + 300 kB/s", "5.3 MB/s");
        row("250 Wh/kg + 0,1 kWh/kg", "350 Wh/kg");
        // Shown in units typed before: as they were.
        row("0,32 €/kWh - 5 ct/kWh", "0.27 €/kWh");
        row("100 km/h + 500 m/h", "100.5 km/h");
        row("500 m/h + 100 km/h", "100.5 km/h");
        row("500 mg/L + 2 g/L", "2.5 g/L");
        row("5 €/km + 1 €/m", "1.005 €/m");
        row("5 MB/s", "5 MB/s");
        row("5 kWh + 300 Wh", "5.3 kWh");
    }
    void ratesInSeveralPrefixesAdd() { compare(); }

    // ---- qalc-5: rates multiplied ----

    void ratesMultiplied_data() {
        columns();
        row("0,30 €/kWh * 2 kW", "0.6 €/h");
        row("2 kW * 0,30 €/kWh", "0.6 €/h");
        row("1000 W/m² * 5 h", "5,000 Wh/m²");
        // The time a rate is per comes from the other one.
        row("12 € / h * 40 h/week", "480 €/week");
        row("40 h/Woche * 20 €/h", "800 €/week");
        row("12 €/h * 8 h/d", "96 €/d");
        row("850 €/Monat * 12 Monate/Jahr", "10,200 €/year");
        row("50 km/Tag * 220 Tage/Jahr", "11,000 km/year");
        row("Lohn = 20 €/h\nLohn * 40 h/Woche", "800 €/week");
        // As before.
        row("12 €/h * 40 h", "480 €");
        row("3 €/kg * 2 kg/m²", "6 €/m²");
        row("60 km/h * 2 h/d", "120 km/d");
        row("10 m/s * 36 km/h", "100 m²/s²");
        row("8 h/d * 5 d/Woche", "0.2380952380952381");
        row("40 h/Woche * 20 €/h in €/Woche", "800 €/week");
        row("1000 W/m² * 5 h in kWh/m²", "5 kWh/m²");
        row("0,5 kW * 30 min", "900,000 J");
        row("100 km/h / 10 s", "2.777777777777778 m/s²");
        row("1,80 €/L * 7 L/100 km", "0.126 €/km");
    }
    void ratesMultiplied() { compare(); }

    // ---- qalc-6: energy per mass is no radiation dose ----

    void energyPerMass_data() {
        columns();
        row("4,18 kJ/kg", "4.18 kJ/kg");
        row("42 MJ/kg", "42 MJ/kg");
        row("500 kcal / 100 g", "5 kcal/g");
        row("2000 kcal / 70 kg", "28.57142857142857 kcal/kg");
        row("100 Wh / 250 g", "0.4 Wh/g");
        row("Brennwert = 42 MJ/kg\nBrennwert", "42 MJ/kg");
        row("42 MJ/kg + 500 kJ/kg", "42.5 MJ/kg");
        row("10 J / 2 kg", "5 J/kg");
        // As before.
        row("42 MJ/kg * 3 kg", "126 MJ");
        row("100 Wh / 0,25 kg", "400 Wh/kg");
        row("100 kW/t", "100 kW/t");
        row("10 m/s * 36 km/h", "100 m²/s²");
        row("1 J / 1 s", "1 W");
        row("1000 J / 10 m", "100 N");
    }
    void energyPerMass() { compare(); }

    // ---- qalc-8: an exchange rate as typed ----

    void exchangeRates_data() {
        columns();
        row("Kurs = 1,10 $/€", "1.1 $/€");
        row("Kurs = 1,10 $/€\nKurs", "1.1 $/€");
        row("1,10 $/€ * 2", "2.2 $/€");
        row("162 ¥/€", "162 ¥/€");
        row("0,85 £/€", "0.85 £/€");
        row("20 €/h * 1,10 $/€", "22 $/h");
        // The name calculates as before.
        row("Kurs = 1,10 $/€\n100 € * Kurs", "110 $");
        row("Kurs = 1,10 $/€\n110 $ / Kurs", "100 €");
        // A ratio of two amounts is a number (1 € is 1.25 $).
        row("5 € / 5 $", "1.25");
        row("100 € / 5 $", "25");
        row("30 ct/€", "0.3");
        row("5 € * 3 $", "<not understood>");
        row("5 € + 5 $", "9 €");
        // Turned round, or multiplied: the table's rate has no part in it.
        row("1 / (1,10 $/€)", "0.9090909090909091 €/$");
        row("Kurs = 1,10 $/€\n1 / Kurs", "0.9090909090909091 €/$");
        row("Kurs = 1,10 $/€\n2 / Kurs", "1.818181818181818 €/$");
        row("Kurs = 1,10 $/€\nZurück = 1 / Kurs\nZurück", "0.9090909090909091 €/$");
        row("Kurs = 1,10 $/€\nZurück = 1 / Kurs\n110 $ * Zurück", "100 €");
        row("Kurs = 1,10 $/€\nZurück = 1 / Kurs\n1 / Zurück", "1.1 $/€");
        row("1,10 $/€ * 0,90 £/$", "0.99 £/€");
        row("Kurs = 1,10 $/€\nPfundkurs = 0,90 £/$\nKurs * Pfundkurs", "0.99 £/€");
        row("Kurs = 1,10 $/€\nPfundkurs = 0,90 £/$\n100 € * Kurs * Pfundkurs", "99 £");
        row("0,99 £/€ / (0,90 £/$)", "1.1 $/€");
        row("1,10 $/€ + 0,05 $/€", "1.15 $/€");
        // By a power too, and a price divided by one like one multiplied.
        row("Kurs = 1,10 $/€\nKurs ^ -1", "0.9090909090909091 €/$");
        row("(1,10 $/€) ^ (-1)", "0.9090909090909091 €/$");
        row("Kurs = 1,10 $/€\nKurs ^ -2", "<not understood>");
        row("22 $/h / (1,10 $/€)", "20 €/h");
        row("Kurs = 1,10 $/€\n22 $/h / Kurs", "20 €/h");
        row("Kurs = 1,10 $/€\n22 $/h * Kurs ^ -1", "20 €/h");
        row("Kurs = 1,10 $/€\n0,33 $/kWh / Kurs", "0.3 €/kWh");
        row("22 $ / 2 h / (1,10 $/€)", "10 €/h");
        row("30 ct/kWh * 100 € / 20 €/h", "0.0015 €/W"); // cents and euro are one currency
        row("30 ct/L - 12 €/mL", "−11.9997 €/mL"); // nothing cancels in a sum
        // Nothing is left of the currencies, or nothing that means anything.
        row("Kurs = 1,10 $/€\nKurs / Kurs", "1");
        row("1,10 $/€ * 0,50 €/$", "0.55");
        row("30 ct/€ * 30 ct/€", "0.09");
        row("Kurs = 1,10 $/€\nKurs * Kurs", "<not understood>");
        row("1,10 $/€ * 162 ¥/£", "<not understood>");
        // Amounts or prices among them: a ratio, a number as before.
        row("1 / (5 € / 5 $)", "0.8");
        row("20 €/h / (20 $/h)", "1.25");
    }
    void exchangeRates() { compare(); }

    // No rate of the table took part in an exchange rate shown as typed.
    void typedExchangeRateNamesNoRatesDate() {
        QVERIFY(!calculated("Kurs = 1,10 $/€").contains("ratesShort"));
        QVERIFY(!calculated("1 / (1,10 $/€)").contains("ratesShort"));
        QVERIFY(!calculated("1,10 $/€ * 0,90 £/$").contains("ratesShort"));
        QVERIFY(!calculated("1,10 $/€ * 0,50 €/$").contains("ratesShort"));
        QVERIFY(calculated("5 € / 5 $").contains("ratesShort"));
        QVERIFY(calculated("(5 € + 5 $) / £").contains("ratesShort"));
        QVERIFY(calculated("100 € in $").contains("ratesShort"));
    }

    // ---- qalc-9: the units in a message ----

    void messagesNameTypedUnits_data() {
        columns();
        row("3 kWh + 5", "<Cannot add 3 kWh and 5>");
        row("0,30 €/kWh + 5", "<Cannot add 0.3 €/kWh and 5>");
        row("5 kW + 3 kWh", "<Cannot add 5 kW and 3 kWh>");
        row("(3 kWh + 5) / 2", "<Cannot add 3 kWh and 5>");
        row("4 kJ/kg + 5", "<Cannot add 4 kJ/kg and 5>");
        row("5 kg in €/kWh", "<Cannot convert to €/kWh>");
        row("5 kg in €/MWh", "<Cannot convert to €/MWh>");
        row("5 kg in kWh", "<Cannot convert to kWh>");
        // As before.
        row("5 min + 3", "<Cannot add 5 min and 3>");
        row("10 Ah + 5 V", "<Cannot add 10 Ah and 5 V>");
        row("5 € * 2 + 1", "<Cannot add 10 € and 1>");
        row("5 kg in m/s", "<Cannot convert to m/s>");
    }
    void messagesNameTypedUnits() { compare(); }

    // ---- qalc-10: a named temperature difference times or by kelvins ----

    void namedDifferences_data() {
        columns();
        const char *fromZero = "<Temperatures here would be counted from absolute zero: only kelvins can be added to one temperature>";
        row("D1 = 30 °C - 20 °C\nD1 * 100 W/K", "1 kW");
        row("D1 = 30 °C - 20 °C\nD1 / 5 K", "2");
        row("D1 = 30 °C - 20 °C\n5 K / D1", "0.5");
        row("D1 = 30 °C - 20 °C\n0,24 W/(m²*K) * 100 m² * D1", "240 W");
        row("D1 = 30 °C - 20 °C\nD1 * 100 W/K in W", "1,000 W");
        row("D1 = 30 °C - 20 °C\nD1 * 100 W/K + 500 W", "1.5 kW");
        // 21 − 20 = 1 degree, held as the unit alone; 10 °F are 50/9 K.
        row("D1 = 21 °C - 20 °C\nD1 * 100 W/K", "100 W");
        row("D1 = 50 °F - 40 °F\nD1 * 9 W/K", "50 W");
        row("Innen = 21 °C\nAussen = 5 °C\nD1 = Innen - Aussen\nD1 * 100 W/K", "1.6 kW");
        row("D1 = 30 °C - 20 °C\nD2 = D1 * 2\nD2 * 100 W/K", "2 kW");
        // The name itself still holds its 10 °C afterwards.
        row("D1 = 30 °C - 20 °C\nD1 * 100 W/K\nD1", "10 °C");
        row("D1 = 30 °C - 20 °C\nP = D1 * 100 W/K\nP * 3 h", "3,000 Wh");
        // A temperature is no difference, whatever it was worked out from.
        row("T = 20 °C\nT * 100 W/K", fromZero);
        row("T = 20 °C\nD1 = 30 °C - 20 °C\nU = T + D1\nU * 100 W/K", fromZero);
        row("D1 = 30 °C - 20 °C / 2\nD1 * 100 W/K", fromZero);
        // Sums and conversions stay refused.
        row("D1 = 30 °C - 20 °C\nD1 + 2 K", "<A temperature difference cannot be added to kelvins>");
        row("D1 = 30 °C - 20 °C\nD1 in K", "<A temperature difference cannot be converted to K>");
        row("D1 = 30 °C - 20 °C\n1 h / (D1 + 2 K)", fromZero);
        // Typed in the line, as before.
        row("(30 °C - 20 °C) * 100 W/K", "1 kW");
        row("(30 °C - 20 °C) / 5 K", "2");
    }
    void namedDifferences() { compare(); }

    void namedDifferenceReadsAsTheName() {
        QCOMPARE(calculated("D1 = 30 °C - 20 °C\nD1 * 100 W/K").value("readAs").toString(),
                 QString("D1 × (100 watt/kelvin)"));
    }
};

CALC_TEST(FixQalcTests)
#include "test_fix_qalc.moc"
