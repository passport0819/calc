#include <QtTest>

#include <QElapsedTimer>
#include <QSignalSpy>
#include <QTemporaryDir>

#include <algorithm>

#include "calcengine.h"
#include "freetext.h"
#include "notepad.h"
#include "qalc.h"
#include "testregistry.h"

// The Standard notepad's reading of German and English input (FreeText),
// the calculation by libqalculate (Qalc) and the notepad's lines (Notepad).
class FreeTextTests : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;

    // One line in a fresh notepad, with "always" answers if given.
    QVariantMap line(const QString &text, const QString &settings = {}) {
        Notepad pad(settings.isEmpty() ? m_dir.filePath("none.json") : settings);
        pad.setText(text);
        return pad.lines().constFirst().toMap();
    }

    // Each row is calculated and must come out as the line beside it does,
    // which is written out in full ("1:30 h" as "1 h 30 min").
    void sameAsWrittenOut(const QString &input, const QString &writtenOut) {
        const QVariantMap full = line(writtenOut);
        const QVariantMap map = line(input);
        QVERIFY2(full.value("state").toString() == "ok", qPrintable(writtenOut + ": " + full.value("message").toString()));
        QVERIFY2(map.value("state").toString() == "ok",
                 qPrintable(QString("%1: state %2, message %3, english %4")
                                .arg(input, map.value("state").toString(), map.value("message").toString(),
                                     FreeText::translate(input).english)));
        QCOMPARE(map.value("result").toString(), full.value("result").toString());
    }

    void refused(const QString &input) {
        const QVariantMap map = line(input);
        QVERIFY2(map.value("state").toString() == "error",
                 qPrintable(QString("%1: state %2, result %3, english %4")
                                .arg(input, map.value("state").toString(), map.value("result").toString(),
                                     FreeText::translate(input).english)));
        QVERIFY(map.value("result").toString().isEmpty());
        QVERIFY(!map.value("message").toString().isEmpty());
    }

private slots:
    void initTestCase() {
        QVERIFY(m_dir.isValid());
        // No exchange rates in these tests, whatever ran before: a currency
        // then has no rate and is refused (RateTests cover them with rates).
        Qalc::instance().loadRates(m_dir.filePath("qalculate"), {});
    }

    // Every unit, function and constant FreeText can produce is one that
    // libqalculate knows, so no dictionary entry leads to a split word.
    void everyEnglishNameIsKnown() {
        Qalc &qalc = Qalc::instance();
        QStringList unknown;
        for (const QString &name : FreeText::englishNames()) {
            // Compound ones ("km/h", "m^2") are checked part by part.
            for (const QString &part : name.split(QRegularExpression("[/^0-9*()]+"), Qt::SkipEmptyParts))
                if (!qalc.knows(part))
                    unknown << part;
        }
        QVERIFY2(unknown.isEmpty(), qPrintable(unknown.join(", ")));
    }

    // NPDE-10, NPU-9: no name of libqalculate's own reaches the screen. Every
    // unit FreeText can produce, in amounts that call for a prefix, shown as
    // a result and as "read as".
    void unitNamesAreReadable() {
        Qalc &qalc = Qalc::instance();
        // a_j, kcal_th, pfund_de; NauticalMile; kilobit, millibar in a result.
        static const QRegularExpression internal(QStringLiteral("_|[a-z]{3}[A-Z]"));
        static const QRegularExpression longPrefix(
            QStringLiteral("\\b(yotta|zetta|exa|peta|tera|giga|mega|kilo|hecto|deca|deci|centi|milli|micro|nano|pico|femto)[a-z]"));
        QStringList bad;
        for (const QString &name : FreeText::englishNames()) {
            for (const char *amount : {"1", "1000", "0.001", "1000000"}) {
                const QString english = QString("%1 %2").arg(QLatin1String(amount), name);
                const Qalc::Result r = qalc.evaluate(english);
                if (qEnvironmentVariableIsSet("CALC_SHOW_UNITS"))
                    qInfo("%s  =>  %s  (read as %s) %s", qPrintable(english), qPrintable(r.text), qPrintable(r.readAs),
                          qPrintable(r.error));
                if (!r.ok)
                    continue;
                if (r.text.contains(internal) || r.text.contains(longPrefix) || r.text.contains("eurocent"))
                    bad << english + " -> " + r.text;
                if (r.readAs.contains(internal))
                    bad << english + " -> read as " + r.readAs;
            }
        }
        QVERIFY2(bad.isEmpty(), qPrintable(bad.join("\n")));
    }

    // Audit round 1, what comes out as the result: each row is typed, and
    // the result calc must show. Controls stand beside the findings.
    void resultsComeOutRight_data() {
        QTest::addColumn<QString>("input");
        QTest::addColumn<QString>("expected");
        const QList<QPair<const char *, const char *>> cases = {
            // R3B-2: no prefix on a squared second among several units.
            {"70 kg * 9,81 m/s² * 3 km", "2,060,100 kg·m²/s²"},
            {"1 kg * 1 m/s * 1000 km", "1,000,000 kg·m²/s"},
            {"1000 kg * 10 m/s² / 2 mm", "5,000,000 kg/s²"},
            // R3B-9: two speeds give no radiation dose (was 100 Gy).
            {"10 m/s * 36 km/h", "100 m²/s²"},
            {"0,5 * 80 kg * (36 km/h)^2 / 2 s", "2,000 W"},
            // NPDE-9, NPU-1: units of one kind cancel.
            {"10 kg / 500 g", "20"},
            {"2 m / 50 cm", "4"},
            {"4 GB / 2 MB", "2,000"},
            {"1 km / 1 m", "1,000"},
            {"2 L / 250 mL", "8"},
            {"2,99 €/kg * 500 g", "1.50 €"},
            {"3 € pro kg * 250 g", "0.75 €"},
            {"1.20 m x 80 cm", "0.96 m²"},
            {"6 m² / 200 cm", "3 m"},
            {"5 km / 1 km", "5"},
            {"60 € / h * 45 min", "45 €"},
            // NPU-4, NPDE-9: watt-hours come back as watt-hours.
            {"3500 kWh", "3,500 kWh"},
            {"1 kWh + 1000 Wh", "2 kWh"},
            // A new unit word as the unit of an amount stays one before a
            // parenthesis (control of the label rule).
            {"3 qm (2)", "6 m²"},
            {"5 cups (2 + 1)", "15 cup US"},
            {"2 kWh * 0,30", "0.6 kWh"},
            {"2 kWh * 0,30 €/kWh", "0.60 €"},
            {"2 kW * 3 h", "6 kWh"},
            {"5 Wattstunden", "5 Wh"},
            {"500 W * 2 h", "1,000 Wh"},
            {"3500 kWh / 12", "291.6666666666667 kWh"},
            {"5000 mAh * 3,7 V", "66,600 J"},
            {"1 Kilowattstunde in Joule", "3,600,000 J"},
            // NPU-8, as in 0.6.4: libqalculate's prefix.
            {"0.5 m", "500 mm"},
            {"0,25 L", "250 mL"},
            {"5000 m", "5 km"},
            {"2 km", "2 km"},
            {"100 km/h * 2,5 h + 50 km", "300 km"},
            {"500 mL + 1 L", "1.5 L"},
            {"7,4 L / 100 km * 250 km", "18.5 L"},
            // NPU-6: temperatures.
            {"20 °C + 5 K", "25 °C"},
            {"20 °C + 5 °C", "25 °C"},
            {"20 °C - 5 K", "15 °C"},
            {"100 °C in °F", "212 °F"},
            // NPDE-10, NPU-9: readable unit names.
            {"2 Jahre", "2 year"},
            {"350 kcal", "350 kcal"},
            {"2 kcal in cal", "2,000 cal"},
            {"1 Euro in Cent", "100 ct"},
            {"1 MB in Mbit", "8 Mbit"},
            {"1 hPa in mbar", "1 mbar"},
            {"5 nmi", "5 nmi"},
            // NPEN-6: numeric noise is 0, an honest tiny value stays.
            {"sin(180)", "0"},
            {"cos(90)", "0"},
            {"sin(360)", "0"},
            {"tan(180)", "0"},
            {"√2 × √2 − 2", "0"},
            {"cos(60) - 0.5", "0"},
            {"tan(45) - 1", "0"},
            {"1e-80 * 2", "2e−80"},
            {"1 / 1e60", "1e−60"},
            {"sin(1e-60)", "1.74532925199433e−62"},
            {"sin(30)", "0.5"},
            // NPEN-9: 0^0 is 1.
            {"0^0", "1"},
            {"0 hoch 0", "1"},
            {"0^0 + 1", "2"},
            {"0^2", "0"},
            // NPEN-21, NPU-10: at most 16 significant digits.
            {"10^16 + 1", "1e+16"},
            {"2^63", "9.223372036854776e+18"},
            {"99999999999999999", "1e+17"},
            {"9999999999999999", "9,999,999,999,999,999"},
            {"1234567890123456", "1,234,567,890,123,456"},
            {"5 km^1000000", "5 km^1000000"},
            {"2^100", "1.267650600228229e+30"},
            // NPU-11: a negative amount of money carries the minus sign.
            {"5 € - 10,50 €", "−5.50 €"},
            {"-5 kg", "−5 kg"},
            // Review round 1, RQA-2: only one temperature of a scale plus or
            // minus kelvins is shown in that scale; a difference of two
            // temperatures is kelvins, and the other mixed forms give what
            // 0.6.4 gave (python: (30 − 20) + 5 = 15; (20 + 5 + 273.15) / 5
            // = 59.63; 2 × 293.15 + 5 = 591.3; 293.15 / 2 + 5 = 151.575).
            {"30 °C - 20 °C + 5 K", "15 K"},
            {"(20 °C + 5 K) - 20 °C", "5 K"},
            {"20 °C + 5 K - 20 °C", "5 K"},
            // (20 °C + 5 K) / 5, × 2, 2 × 20 °C + 5 K and 20 °C / 2 + 5 K
            // are refused since 0.8.1 (temperatureSumsAreRefused).
            {"-20 °C + 5 K", "−15 °C"},
            {"20 °C + 5 K + 2 K", "27 °C"},
            {"68 °F + 5 K", "77 °F"},
            {"20 °C * 2", "40 °C"},
            {"30 °C - 20 °C", "10 °C"},
            // SEN-9: down to absolute zero, and differences in kelvins.
            {"-273.15 °C in K", "0 K"},
            {"0 K in °C", "−273.15 °C"},
            {"-40 °C in °F", "−40 °F"},
            {"-5 K in K", "−5 K"},
            {"-300 °C", "−300 °C"},
            // RNP-4, CNP-2, SDE-1: grams stay grams.
            {"5 g", "5 g"},
            {"250 g", "250 g"},
            {"0,5 g", "0.5 g"},
            {"0 g", "0 g"},
            {"250 g * 2", "500 g"},
            {"2 g * 3", "6 g"},
            {"250 g / 2", "125 g"},
            {"500 g / 4 * 6", "750 g"},
            {"100 g + 50 g", "150 g"},
            {"500 g + 250 g", "750 g"},
            {"5000 g", "5,000 g"},
            {"7,4 g / 100 km * 250 km", "18.5 g"},
            {"2 mg + 3 g", "3.002 g"},
            // As since 0.6.3: the largest typed prefix that keeps the
            // number at 1 or more.
            {"1 kg - 300 g", "700 g"},
            {"1 km - 300 m", "700 m"},
            {"1 L - 300 mL", "700 mL"},
            {"1 m - 30 cm", "70 cm"},
            {"2 km - 1500 m", "500 m"},
            {"1 kg + 300 g", "1.3 kg"},
            {"300 g + 1 kg", "1.3 kg"},
            {"250 mg * 2", "500 mg"},
            {"2 kg", "2 kg"},
            // RQA-7: no thousands separators in an exponent.
            {"10^-1000", "1e−1000"},
            {"10^-99999", "1e−99999"},
            {"10^99999", "1e+99999"},
            // CNP-7: noise is 0 also when scaled or carrying a unit; an
            // honest tiny value stays.
            {"sin(180) * 1e30", "0"},
            {"sin(180) * 1e60", "0"},
            {"sin(180) * 1e65", "0"},
            {"(√2 × √2 − 2) * 1e60", "0"},
            {"cos(90) * 10 N", "0 N"},
            {"1e-30 * 2", "2e−30"},
            {"1e30 - (1e30 - 1)", "1"},
            {"sin(180) + 1e-60", "1e−60"},
            // CNP-3, SEN-3: the mmHg is 133.322387415 Pa, as in the converter
            // (python's Decimal: 101300 / 133.322387415 = 759.81237633164987).
            {"1 mmHg in Pa", "133.322387415 Pa"},
            {"1013 hPa in mmHg", "759.8123763316499 mmHg"},
            {"760 mmHg in hPa", "1,013.250144354 hPa"},
            // SDE-7: a typed quotient of units comes back in it.
            {"0,32 €/kWh", "0.32 €/kWh"},
            {"32 ct/kWh", "32 ct/kWh"},
            {"6,5 l/100 km", "0.065 L/km"},
            {"100 km / 8 L", "12.5 km/L"},
            {"40 h/Woche * 4 Wochen", "160 h"},
            {"4 € / 2 kg", "2 €/kg"},
            {"50 km/h", "50 km/h"},
            {"3500 kWh * 32 ct/kWh", "1,120 €"},
            {"6 l/100km * 250 km", "15 L"},
            {"0,5 kW * 30 min", "900,000 J"},
            {"60 Ah * 12 V", "2,592,000 J"},
            {"2 h + 30 min", "150 min"},
            // Review round 2: 0.6.4's result stays where it showed one unit
            // (QQA-2, TDE-1, TEN-2, TSH-5); the typed quotient only where
            // 0.6.4 had units nobody typed (python: 3600 / 3600 = 1;
            // 24 × 3600 / 12 = 7200; 230 / 16 = 14.375).
            {"1 J / 1 s", "1 W"},
            {"100 J / 4 s", "25 W"},
            {"3600 J / 1 h", "1 W"},
            {"60 J / 1 min", "1 W"},
            {"100 kJ / 20 s", "5,000 W"},
            {"12 V / 0,5 A", "24 Ω"},
            {"230 V / 16 A", "14.375 Ω"},
            {"1000 J / 10 m", "100 N"},
            {"24 Wh / 12 V", "7,200 C"},
            {"1000 W / 230 V", "4.347826086956522 A"},
            {"15 kWh / 100 km", "0.15 kWh/km"},
            {"3 kW * 1 h / 1 m²", "3 kWh/m²"},
            {"1 kW / 1 s", "1,000 W/s"},
            // TSH-6: base units libqalculate cancelled km/h and s into are
            // one named unit (python: 0.5 × 1200 × (100 / 3.6)² / 8 =
            // 57870.37); typed base units stay as 0.6.4 had them.
            {"0,5 * 1200 kg * (100 km/h)^2 / 8 s", "57,870.37037037037 W"},
            {"9,81 m/s² * 75 kg", "735.75 kg·m/s²"},
            {"100 km/h / 10 s", "2.777777777777778 m/s²"},
            // TSH-3: a rate of one kind typed as units alone stays as typed;
            // amount ÷ amount cancels (40 / 80000 = 0.0005).
            {"15 mg/kg", "15 mg/kg"},
            {"15 mg / kg", "15 mg/kg"},
            {"2 g/kg", "2 g/kg"},
            {"5 ml/l", "5 mL/L"},
            {"3 cm/m", "3 cm/m"},
            {"10 µg/kg", "10 μg/kg"},
            {"40 g / 80 kg", "0.0005"},
            // QQA-6: a unit typed only in a denominator or a power keeps
            // libqalculate's prefix, as in 0.6.4 (rainfall: 1 L/m² = 1 mm).
            {"5 L/m²", "5 mm"},
            {"10 l / 1 m²", "10 mm"},
            {"1 m³ / 2 m²", "500 mm"},
            {"1000 L / 4 m²", "250 mm"},
            {"100 m/s * 1 min", "6 km"},
            {"1 t - 1 g", "999.999 kg"},
            // QQA-10: prices per unit of one currency add up in the first
            // one's units (0.32 − 0.05 = 0.27).
            {"0,32 €/kWh - 5 ct/kWh", "0.27 €/kWh"},
            // TEN-1: a unit of the inverse kind is no unit of the value
            // (1 / 50 = 0.02; 100 / 25 = 4); 0.6.4 showed 50 Hz and 2 W.
            {"1 / (50 Hz)", "0.02 s"},
            {"2 / (50 Hz)", "0.04 s"},
            {"1/(2 W)", "0.5 W^−1"},
            {"100 / (25 W)", "4 W^−1"},
            {"1/(4 N)", "0.25 N^−1"},
            {"1/(4 L)", "0.25 L^−1"},
            {"2/(4 s)", "0.5 s^−1"},
            // QQA-11, QQA-3, KNP-3, KNP-4: only one temperature of a scale plus
            // or minus kelvin amounts is shown in the scale; everything else
            // as 0.6.4 (293.15 + 10 = 303.15; 25 − 30 = −5; 15 − 273.15 =
            // −258.15).
            {"20 °C + 5 K + 5 K", "30 °C"},
            {"21 °C - 3 K", "18 °C"},
            {"20 °C + 2 * 5 K", "303.15 K"},
            {"20 °C + 5 K * 2", "303.15 K"},
            {"(20 °C + 5 K) - 30 °C in K", "−5 K"},
            {"20 °C - 30 °C + 5 K in K", "−5 K"},
            {"5 °C - 21 °C + 2 K in K", "−14 K"},
            // KNP-5: a power of the target is an amount of it; extra SEN-6
            // neighbours: a rate converted to a rate of one kind.
            {"(5 kg)^2 in lb", "121.5090226191843 lb²"},
            {"5 g/kg in mg/kg", "5,000 mg/kg"},
            {"1 mm/m in cm/m", "0.1 cm/m"},
            {"5 min/km in km/h", "12 km/h"},
        };
        for (const auto &c : cases)
            QTest::newRow(c.first) << QString::fromUtf8(c.first) << QString::fromUtf8(c.second);
    }

    void resultsComeOutRight() {
        QFETCH(QString, input);
        QFETCH(QString, expected);
        const QVariantMap map = line(input);
        QVERIFY2(map.value("state").toString() == "ok",
                 qPrintable(QString("%1: state %2, message %3, english %4").arg(input, map.value("state").toString(),
                     map.value("message").toString(), FreeText::translate(input).english)));
        QCOMPARE(map.value("result").toString(), expected);
    }

    // Audit round 1: what has no right number is refused, with these words.
    void refusedWithReason_data() {
        QTest::addColumn<QString>("input");
        QTest::addColumn<QString>("message");
        const QList<QPair<const char *, const char *>> cases = {
            // NPDE-1, NPEN-5, NPU-2: nothing to convert from.
            {"1000 in g", "Cannot convert: no unit to convert from"},
            {"3 nach Stunden", "Cannot convert: no unit to convert from"},
            {"1 in °F", "Cannot convert: no unit to convert from"},
            {"2 in ml", "Cannot convert: no unit to convert from"},
            // "12 in cm" asks since 0.10.0 (inches or no unit: ReadingsTests);
            // with another conversion word there is no inch to mean.
            {"12 nach cm", "Cannot convert: no unit to convert from"},
            {"100 to km", "Cannot convert: no unit to convert from"},
            {"(20 + 5) to °F", "Cannot convert: no unit to convert from"},
            {"(60 + 30) in min", "Cannot convert: no unit to convert from"},
            {"10 / 2 to km", "Cannot convert: no unit to convert from"},
            {"100 as lb", "Cannot convert: no unit to convert from"},
            {"5 in in", "Cannot convert: no unit to convert from"},
            // NPDE-8, NPEN-8: what cannot be added.
            {"5 € + 1", "Cannot add 5 € and 1"},
            {"1.50 € + 1", "Cannot add 1.50 € and 1"},
            {"5 kg + 2", "Cannot add 5 kg and 2"},
            {"5 kg + 3 m", "Cannot add 5 kg and 3 m"},
            {"m + 1", "Cannot add 1 m and 1"},
            // NPU-6: two temperature scales.
            {"100 °F - 20 °C", "Cannot add °F and °C"},
            {"20 °C + 10 °F", "Cannot add °C and °F"},
            // NPEN-14, NPU-12: the unit alone.
            {"5 kg in m", "Cannot convert to m"},
            {"5 kg to km/h", "Cannot convert to km/h"},
            {"3 Stunden in kg", "Cannot convert to kg"},
            // NPEN-15: the words of Scientific mode.
            {"0/0", "Result is undefined"},
            {"1/0", "Cannot divide by zero"},
            {"tan(90)", "Invalid input"},
            {"sqrt(-1)", "Invalid input"},
            {"ln(0)", "Invalid input"},
            {"ln(-1)", "Invalid input"},
            {"log(0)", "Invalid input"},
            {"9^9^9", "Overflow"},
            {"10^10^10", "Overflow"},
            // Review round 1, RFT-4, CNP-4: a root of a unit in parentheses
            // that is no plain unit.
            {"√(16 m)", "No plain result"},
            {"Wurzel(4 kg)", "No plain result"},
            {"sqrt(16 km/h)", "No plain result"},
            {"cbrt(8 m)", "No plain result"},
            // CNP-1: never a unit in an exponent.
            {"2^(3 m)", "No plain result"},
            // Review round 1, RQA-6: no internal names in a message.
            {"5 m in ct", "Cannot convert to ct"},
            {"5 m in Cent", "Cannot convert to ct"},
            // SEN-6: a conversion lands in the target and nothing else.
            {"1 ft lb in J", "Cannot convert to J"},
            {"1 J in N", "Cannot convert to N"},
            {"1 m in ft in", "Cannot convert to ft·in"},
            {"5 kg in m/s", "Cannot convert to m/s"},
            // CNP-12: the terms as typed, where they can be found.
            {"(5 € + 1) * 2", "Cannot add 5 € and 1"},
            {"2 * (3 kg + 4 m)", "Cannot add 3 kg and 4 m"},
            {"5 € * 2 + 1", "Cannot add 10 € and 1"},
            {"2 * (5 € + 1) + 3 m", "Cannot add 5 € and 1"},
            // Too many terms to try each pair: only the kinds.
            {"5 € + 1 + 1 + 1 + 1 + 1 + 1 + 1 + 1 + 1 + 1 + 1 + 1", "Cannot add an amount in € and a plain number"},
            // SEN-9: no temperature below absolute zero.
            {"-300 °C in K", "Below absolute zero"},
            {"-300 °C in °F", "Below absolute zero"},
            {"-500 °F in °C", "Below absolute zero"},
            // Review round 2, QQA-4: one temperature of a scale changed by
            // kelvins below absolute zero (293.15 − 300 = −6.85 K).
            {"20 °C - 300 K", "Below absolute zero"},
            {"-20 °C - 300 K", "Below absolute zero"},
            {"-10 K in °C", "Below absolute zero"},
            // KNP-5: the powers of the target count.
            {"1 m in ft²", "Cannot convert to ft²"},
            {"1 L in m²", "Cannot convert to m²"},
            {"1 m/s in km²/h", "Cannot convert to km²/h"},
            {"1 kg in g²", "Cannot convert to g²"},
            {"√(100 m²) in cm²", "Cannot convert to cm²"},
            // QQA-8: a zero is never the term that cannot be added.
            {"5 kg + 0 + 3 m", "Cannot add 5 kg and 3 m"},
            {"5 kg + 0 m + 3 m", "Cannot add 5 kg and 3 m"},
            {"0 € + 5 € + 1", "Cannot add 5 € and 1"},
        };
        for (const auto &c : cases)
            QTest::newRow(c.first) << QString::fromUtf8(c.first) << QString::fromUtf8(c.second);
    }

    void refusedWithReason() {
        QFETCH(QString, input);
        QFETCH(QString, message);
        const QVariantMap map = line(input);
        QVERIFY2(map.value("state").toString() == "error",
                 qPrintable(QString("%1: state %2, result %3, english %4").arg(input, map.value("state").toString(),
                     map.value("result").toString(), FreeText::translate(input).english)));
        QVERIFY(map.value("result").toString().isEmpty());
        QCOMPARE(map.value("message").toString(), message);
    }

    // "in <unit>" where the unit is one factor of a compound result: only
    // that factor changes. 100 / 1.609344 = 62.1371192237334; 12 / 60 = 0.2;
    // 2 × 0.45359237 = 0.90718474; 0.32 × 1000 = 320.
    void partialConversions_data() {
        QTest::addColumn<QString>("input");
        QTest::addColumn<QString>("expected");
        const QList<QPair<const char *, const char *>> cases = {
            {"100 km/h in mi", "62.1371192237334 mi/h"},
            {"100 km/h in min", "1.666666666666667 km/min"},
            {"100 km/h in m", "100,000 m/h"},
            {"12 €/h in min", "0.2 €/min"},
            {"2 €/kg in lb", "0.90718474 €/lb"},
            {"5 €/kg in g", "0.005 €/g"},
            {"2 €/kg in ct", "200 ct/kg"},
            {"0,32 €/kWh in ct", "32 ct/kWh"},
            {"0,32 €/kWh in MWh", "320 €/MWh"},
            {"100 €/MWh in kWh", "0.1 €/kWh"},
            {"6,5 l/100 km in mi", "0.10460736 L/mi"},
            {"1000 kg/m³ in L", "1 kg/L"},
            {"10 €/m² in cm²", "0.001 €/cm²"},
            {"9,81 m/s² in km", "0.00981 km/s²"},
            {"-12 €/h in min", "−0.2 €/min"},
            {"2 * 6 €/h in min", "0.2 €/min"},
            // The whole quantity is converted as before.
            {"100 km/h in mph", "62.1371192237334 mph"},
            {"100 km/h in m/s", "27.77777777777778 m/s"},
            {"5 km in mi", "3.10685596118667 mi"},
            {"60 N m in J", "60 J"},
            {"5 min/km in km/h", "12 km/h"},
            {"1/(5 kg) in lb", "0.090718474 lb^−1"},
            {"5 m² in ft", "53.81955208354861 ft²"},
            {"1 L in m", "0.001 m³"},
            {"60 €/h * 2 h in ct", "12,000 ct"},
            // B: a ratio of one kind in a ratio of one unit.
            {"5 g/kg in g/g", "0.005 g/g"},
            {"5 g/kg in kg/kg", "0.005 kg/kg"},
            {"15 mg/kg in g/g", "0.000015 g/g"},
            {"5 ml/l in l/l", "0.005 L/L"},
            {"3 cm/m in m/m", "0.03 m/m"},
            {"40 g / 80 kg in g/g", "0.0005 g/g"},
            {"5 g/kg in mg/kg", "5,000 mg/kg"},
        };
        for (const auto &c : cases)
            QTest::newRow(c.first) << QString::fromUtf8(c.first) << QString::fromUtf8(c.second);
    }

    void partialConversions() {
        QFETCH(QString, input);
        QFETCH(QString, expected);
        const QVariantMap map = line(input);
        QVERIFY2(map.value("state").toString() == "ok",
                 qPrintable(QString("%1: %2").arg(input, map.value("message").toString())));
        QCOMPARE(map.value("result").toString(), expected);
    }

    void partialConversionsRefused_data() {
        QTest::addColumn<QString>("input");
        QTest::addColumn<QString>("message");
        const QList<QPair<const char *, const char *>> cases = {
            // Not compound: a joule has no newton to replace.
            {"1 J in N", "Cannot convert to N"},
            {"5 kg in m", "Cannot convert to m"},
            // No factor, or the wrong power of one.
            {"100 km/h in kg", "Cannot convert to kg"},
            {"12 €/h in Hz", "Cannot convert to Hz"},
            {"9,81 m/s² in min", "Cannot convert to min"},
            {"10 €/m² in cm", "Cannot convert to cm"},
            {"1 m/s in km²/h", "Cannot convert to km²/h"},
            // Two factors would match.
            {"15 mg/kg in g", "Cannot convert to g"},
            {"3 cm/m in mm", "Cannot convert to mm"},
            // The unit it has already: nothing to convert.
            {"300 €/Monat in €", "Cannot convert to €"},
            {"100 km/h in km", "Cannot convert to km"},
            {"100 km/h in h", "Cannot convert to h"},
            // A temperature in a rate is a difference, a scale is none.
            {"5 W/K in °C", "Cannot convert to °C"},
            {"5 €/kWh in %", "Cannot convert to %"},
            // B: another kind.
            {"5 g/kg in m/m", "Cannot convert to m/m"},
            {"5 m / 2 m in g/g", "Cannot convert to g/g"},
            {"5 kg in g/g", "Cannot convert to g/g"},
            {"5 kg/m in g/g", "Cannot convert to g/g"},
            {"2 in g/g", "Cannot convert: no unit to convert from"},
        };
        for (const auto &c : cases)
            QTest::newRow(c.first) << QString::fromUtf8(c.first) << QString::fromUtf8(c.second);
    }

    void partialConversionsRefused() {
        QFETCH(QString, input);
        QFETCH(QString, message);
        const QVariantMap map = line(input);
        QVERIFY2(map.value("state").toString() == "error",
                 qPrintable(QString("%1: %2").arg(input, map.value("result").toString())));
        QCOMPARE(map.value("message").toString(), message);
    }

    // A name holds the partly converted value with its units.
    void partialConversionsInNames() {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText("Preis = 2 €/kg\nPfundpreis = Preis in lb\nPfundpreis * 2 lb\nPfundpreis\nPfundpreis in kg\n"
                    "Anteil = 5 g/kg in g/g\nAnteil * 2 kg\nAnteil in mg/kg\nTempo = 100 km/h in mi\nTempo * 2 h");
        auto result = [&pad](int i) { return pad.lines().at(i).toMap().value("result").toString(); };
        QCOMPARE(result(1), QString("0.90718474 €/lb"));
        QCOMPARE(result(2), QString("1.81 €"));
        QCOMPARE(result(3), QString("0.90718474 €/lb"));
        QCOMPARE(result(4), QString("2 €/kg"));
        QCOMPARE(result(5), QString("0.005 g/g"));
        QCOMPARE(result(6), QString("0.01 kg"));
        QCOMPARE(result(7), QString("5,000 mg/kg"));
        QCOMPARE(result(9), QString("124.2742384474668 mi"));
    }

    // A result of 100 ct or more is shown in euro, a price per unit never,
    // and neither is an amount just typed or asked for in cents.
    void centsBecomeEuro_data() {
        QTest::addColumn<QString>("input");
        QTest::addColumn<QString>("expected");
        const QList<QPair<const char *, const char *>> cases = {
            {"3500 kWh * 32 ct/kWh", "1,120 €"},
            {"5 ct * 30", "1.50 €"},
            {"5 ct * 20", "1 €"},
            {"5 ct * -30", "−1.50 €"},
            {"60 ct + 60 ct", "1.20 €"},
            {"250 ct * 3", "7.50 €"},
            {"250 ct / 2", "1.25 €"},
            {"5 ct * 10", "50 ct"},
            {"33 ct * 3", "99 ct"},
            {"250 ct / 5", "50 ct"},
            {"60 ct - 10 ct", "50 ct"},
            {"-5 ct * 10", "−50 ct"},
            {"0 ct * 5", "0 ct"},
            {"32 ct/kWh", "32 ct/kWh"},
            {"320 ct/kWh", "320 ct/kWh"},
            {"200 ct/kWh * 2", "400 ct/kWh"},
            {"3500 kWh * 32 ct/kWh in ct", "112,000 ct"},
            {"5 ct * 30 in ct", "150 ct"},
            {"2 € in ct", "200 ct"},
            {"2 € in Cent", "200 ct"},
            {"1000 ct in €", "10 €"},
            // Typed, nothing calculated: as typed.
            {"250 ct", "250 ct"},
            {"-250 ct", "−250 ct"},
            {"250 Cent", "250 ct"},
            {"2 € 50 ct", "2.50 €"},
        };
        for (const auto &c : cases)
            QTest::newRow(c.first) << QString::fromUtf8(c.first) << QString::fromUtf8(c.second);
    }

    void centsBecomeEuro() {
        QFETCH(QString, input);
        QFETCH(QString, expected);
        const QVariantMap map = line(input);
        QVERIFY2(map.value("state").toString() == "ok",
                 qPrintable(QString("%1: %2").arg(input, map.value("message").toString())));
        QCOMPARE(map.value("result").toString(), expected);
    }

    // Names hold the exact cents: every line reads like the amounts typed.
    void centsInNames() {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText("Preis = 32 ct/kWh\n3500 kWh * Preis\nBrief = 250 ct\nBrief\nBrief * 2\nPorto = 5 ct * 30\n"
                    "Porto\nPorto / 3\nPorto in ct\nPorto + 1 €\nKarte = 2 € in ct\nKarte\nKarte * 2");
        auto result = [&pad](int i) { return pad.lines().at(i).toMap().value("result").toString(); };
        QCOMPARE(result(0), QString("32 ct/kWh"));
        QCOMPARE(result(1), QString("1,120 €"));
        QCOMPARE(result(2), QString("250 ct"));
        QCOMPARE(result(3), QString("250 ct"));
        QCOMPARE(result(4), QString("5 €"));
        QCOMPARE(result(5), QString("1.50 €"));
        QCOMPARE(result(6), QString("1.50 €"));
        QCOMPARE(result(7), QString("50 ct"));
        QCOMPARE(result(8), QString("150 ct"));
        QCOMPARE(result(9), QString("2.50 €"));
        QCOMPARE(result(10), QString("200 ct"));
        QCOMPARE(result(11), QString("200 ct"));
        QCOMPARE(result(12), QString("4 €"));
    }

    // Only a result out of plain grams keeps the gram; every other unit has
    // libqalculate's prefix, as in 0.6.4, and "in <unit>" always wins.
    void unitPrefixes_data() {
        QTest::addColumn<QString>("input");
        QTest::addColumn<QString>("expected");
        const QList<QPair<const char *, const char *>> cases = {
            {"250 g", "250 g"},
            {"1000 g", "1,000 g"},
            {"800 g + 300 g", "1,100 g"},
            {"400 g * 3", "1,200 g"},
            {"0,5 g", "0.5 g"},
            {"2.7 g/cm³ * 1 m³", "2,700,000 g"},
            {"6000 m² / 200 cm", "3 km"},
            {"1,5 kg + 250 g", "1.75 kg"},
            {"1 kg - 300 g", "700 g"},
            {"1500 mg", "1,500 mg"},
            {"1 t - 1 g", "999.999 kg"},
            {"100/(2 g)", "50 g^−1"},
            {"1000/(2 g)", "500 g^−1"},
            {"1/(2 W)", "0.5 W^−1"},
            {"1 mi + 500 m", "2.109344 km"},
            {"1 L / 4", "250 mL"},
            {"500 m + 500 m", "1 km"},
            {"0,5 m", "500 mm"},
            {"1,8 m", "1.8 m"},
            {"5000 m", "5 km"},
            {"5000 m in m", "5,000 m"},
            {"500 m + 500 m in m", "1,000 m"},
            {"1 L / 4 in L", "0.25 L"},
            {"0,5 L", "500 mL"},
            {"5000 L", "5,000 L"},
            {"2000 V", "2 kV"},
            {"1500 W * 2", "3 kW"},
            {"5000 B", "5 kB"},
            {"0,2 bar", "200 mbar"},
            {"0,5 kW", "0.5 kW"},
            {"0,5 h", "0.5 h"},
            {"5000 s", "5,000 s"},
            {"2 h + 30 min", "150 min"},
            {"1 kWh + 1000 Wh", "2 kWh"},
            {"500 W * 2 h", "1,000 Wh"},
            // Never "5 kt": typed back, that is knots. Nor a prefix the
            // notepad does not read.
            {"-2^-80 m", "−8.271806125530277e−25 m"},
            {"0,0005 K", "0.0005 K"},
            {"5000 t", "5,000 t"},
            {"2500 t * 2", "5,000 t"},
        };
        for (const auto &c : cases)
            QTest::newRow(c.first) << QString::fromUtf8(c.first) << QString::fromUtf8(c.second);
    }

    void unitPrefixes() {
        QFETCH(QString, input);
        QFETCH(QString, expected);
        const QVariantMap map = line(input);
        QVERIFY2(map.value("state").toString() == "ok",
                 qPrintable(QString("%1: %2").arg(input, map.value("message").toString())));
        QCOMPARE(map.value("result").toString(), expected);
    }

    void gramsInNames() {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText("Mehl = 800 g\nZucker = 300 g\nMehl + Zucker\nMehl * 2\nSack = 2 kg\nSack - Mehl\nMehl + 1 kg\n"
                    "Weg = 600 m\nWeg + Weg");
        auto result = [&pad](int i) { return pad.lines().at(i).toMap().value("result").toString(); };
        QCOMPARE(result(2), QString("1,100 g"));
        QCOMPARE(result(3), QString("1,600 g"));
        QCOMPARE(result(5), QString("1.2 kg"));
        QCOMPARE(result(6), QString("1.8 kg"));
        QCOMPARE(result(8), QString("1.2 km"));
    }

    // Ampere-hours and watt-hours are written as they are typed, without a
    // dot, and read back as the same amount.
    void batteryUnits_data() {
        QTest::addColumn<QString>("input");
        QTest::addColumn<QString>("expected");
        QTest::addColumn<bool>("readsBack");
        const QList<QPair<const char *, const char *>> cases = {
            {"60 Ah", "60 Ah"},
            {"5000 mAh", "5 Ah"},
            {"5000 mAh in mAh", "5,000 mAh"},
            {"0,5 Ah", "500 mAh"},
            {"60 Ah in mAh", "60,000 mAh"},
            {"2 A * 3 h", "6 Ah"},
            {"60 Ah * 2", "120 Ah"},
            {"12 V * 60 Ah in kWh", "0.72 kWh"},
            {"12 V * 60 Ah in Wh", "720 Wh"},
            {"3600 J in kWh", "0.001 kWh"},
            {"3600000000 J in MWh", "1 MWh"},
            {"1 kWh/m² in Wh/m²", "1,000 Wh/m²"},
            {"60 Ah / 3 m", "20 Ah/m"},
            {"4 kg/Ah", "4 kg/Ah"},
            {"0,32 €/kWh", "0.32 €/kWh"},
            // Everything else keeps its dot.
            {"5 kg * 3 m", "15 kg·m"},
            {"100 mA * 0,001 h", "100 μA·h"},
            {"9,81 m/s² * 75 kg", "735.75 kg·m/s²"},
            {"2 A * 3 s", "6 A·s"},
        };
        for (const auto &c : cases) {
            const QString expected = QString::fromUtf8(c.second);
            QTest::newRow(c.first) << QString::fromUtf8(c.first) << expected << expected.contains("h");
        }
    }

    void batteryUnits() {
        QFETCH(QString, input);
        QFETCH(QString, expected);
        QFETCH(bool, readsBack);
        QCOMPARE(line(input).value("result").toString(), expected);
        // Pasted into the notepad again, the result is the same amount.
        if (readsBack && !expected.contains(QChar(0xb7))) {
            QString typed = expected;
            const QString unit = typed.mid(typed.indexOf(' ') + 1);
            QVERIFY(!unit.isEmpty());
            const QVariantMap again = line(typed.remove(',') + " in " + unit);
            QVERIFY2(again.value("state").toString() == "ok", qPrintable(again.value("message").toString()));
            QCOMPARE(again.value("result").toString(), expected);
        }
    }

    void batteryUnitInAMessage() {
        QCOMPARE(line("5 kg in kWh").value("message").toString(), QString("Cannot convert to kWh"));
        QCOMPARE(line("5 kg in Ah").value("message").toString(), QString("Cannot convert to Ah"));
    }

    // NPDE-9, NPDE-1, NPEN-8: names of earlier lines behave like the same
    // amounts typed in the line.
    void referencesKeepTheirUnits() {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText("Strecke = 420 km\nVerbrauch = 6,5 l/100 km\nStrecke * Verbrauch\n420 km * 6,5 l/100 km");
        QCOMPARE(pad.lines().at(2).toMap().value("result").toString(), QString("27.3 L"));
        QCOMPARE(pad.lines().at(3).toMap().value("result").toString(), QString("27.3 L"));
        pad.setText("rent = 850\nrent in lb\nZahl = 500\nZahl in kg\nrent * 2");
        QCOMPARE(pad.lines().at(1).toMap().value("message").toString(), QString("Cannot convert: no unit to convert from"));
        QCOMPARE(pad.lines().at(3).toMap().value("message").toString(), QString("Cannot convert: no unit to convert from"));
        QCOMPARE(pad.lines().at(4).toMap().value("result").toString(), QString("1,700"));
        pad.setText("miete = 850 €\nmiete + 100\ntotal = miete + 50\nmiete in €\nmiete * 2");
        QCOMPARE(pad.lines().at(1).toMap().value("message").toString(), QString("Cannot add 850 € and 100"));
        QCOMPARE(pad.lines().at(2).toMap().value("state").toString(), QString("error"));
        QCOMPARE(pad.lines().at(3).toMap().value("result").toString(), QString("850 €"));
        QCOMPARE(pad.lines().at(4).toMap().value("result").toString(), QString("1,700 €"));
        pad.setText("Strecke = 5 km\nStrecke in m\nWeg = 0,5 m\nWeg");
        QCOMPARE(pad.lines().at(1).toMap().value("result").toString(), QString("5,000 m"));
        QCOMPARE(pad.lines().at(3).toMap().value("result").toString(), QString("500 mm"));
    }

    // G46: what is typed, and the result calc shows.
    void readsGermanAndEnglish_data() {
        QTest::addColumn<QString>("input");
        QTest::addColumn<QString>("expected");
        const QList<QPair<const char *, const char *>> cases = {
            // Plain arithmetic, both decimal signs
            {"2 + 3", "5"},
            {"2+3*4", "14"},
            {"(2 + 3) * 4", "20"},
            {"1,5 + 2,5", "4"},
            {"1.5 + 2.5", "4"},
            {"0,1 + 0,2", "0.3"},
            {"1/3", "0.3333333333333333"},
            {"10 / 4", "2.5"},
            {"7 − 10", "−3"},
            {"3 × 4", "12"},
            {"12 ÷ 4", "3"},
            {"12 : 4", "3"},
            {"3 x 4", "12"},
            {"2^10", "1,024"},
            {"2 hoch 10", "1,024"},
            {"1.234,56 + 1", "1,235.56"},
            {"1,234.56 + 1", "1,235.56"},
            {"1.000.000 / 4", "250,000"},
            {"2,5e3", "2,500"},
            {",5 + 1", "1.5"},
            {"1234567 * 1000", "1,234,567,000"},
            {"2^100", "1.267650600228229e+30"},
            // German operator words
            {"5 plus 3", "8"},
            {"5 minus 3", "2"},
            {"6 mal 7", "42"},
            {"10 durch 4", "2.5"},
            {"10 geteilt durch 4", "2.5"},
            {"Wurzel aus 16", "4"},
            {"Wurzel(16)", "4"},
            {"√16 + 9", "13"},
            {"Quadratwurzel von 2", "1.414213562373095"},
            {"Kubikwurzel aus 27", "3"},
            {"5 im Quadrat", "25"},
            {"5²", "25"},
            {"10!", "3,628,800"},
            // Percent
            {"19 % von 340", "64.6"},
            {"19% von 340", "64.6"},
            {"19 Prozent von 340", "64.6"},
            {"19% of 340", "64.6"},
            {"340 + 19%", "404.6"},
            {"340 - 19 %", "275.4"},
            {"50%", "0.5"},
            // Functions and constants
            {"sin 30", "0.5"},
            {"sin(30°)", "0.5"},
            {"cos(60)", "0.5"},
            {"log 1000", "3"},
            {"ln(e)", "1"},
            {"2 pi", "6.283185307179586"},
            {"π", "3.141592653589793"},
            {"abs(-5)", "5"},
            // Conversions, German and English
            {"5 kg in lb", "11.02311310924388 lb"},
            {"5 kg nach lb", "11.02311310924388 lb"},
            {"5 kg to lb", "11.02311310924388 lb"},
            {"5 Kilogramm in lb", "11.02311310924388 lb"},
            {"3 Stunden in Minuten", "180 min"},
            {"3 h to min", "180 min"},
            {"90 Minuten in Stunden", "1.5 h"},
            {"5 in in cm", "12.7 cm"},
            {"5 in", "5 in"},
            {"1 Meile in km", "1.609344 km"},
            {"10 Zoll in cm", "25.4 cm"},
            {"6 Fuß in Meter", "1.8288 m"},
            {"100 Grad Celsius in Fahrenheit", "212 °F"},
            {"100 °C to °F", "212 °F"},
            {"20 celsius in fahrenheit", "68 °F"},
            {"1 Liter in Milliliter", "1,000 mL"},
            {"2 Tonnen in kg", "2,000 kg"},
            {"500 Gramm in kg", "0.5 kg"},
            {"1 Kilowattstunde in Joule", "3,600,000 J"},
            {"1 GiB in MiB", "1,024 MiB"},
            {"3600 J in kWh", "0.001 kWh"},
            {"2 kWh * 0,30", "0.6 kWh"},
            {"1 Gigabyte in Megabyte", "1,000 MB"},
            {"100 km/h * 2 h", "200 km"},
            {"100 km pro Stunde in m/s", "27.77777777777778 m/s"},
            {"5 m * 3 m", "15 m²"},
            {"2 h + 30 min", "150 min"},
            {"1 Woche in Tagen", "7 d"},
            {"1 Quadratmeter in cm^2", "10,000 cm²"},
            {"1 PS in W", "735.49875 W"},
            {"10 Knoten in km/h", "18.52 km/h"},
            // Review findings, 14.11.2026
            {"100 km / 50 km/h", "2 h"},
            {"5 m²", "5 m²"},
            {"2 m² + 1 m²", "3 m²"},
            {"5kg→lb", "11.02311310924388 lb"},
            {"(−5)²", "25"},
            {"12 : 4 : 3", "1"},
            // 0.6.2: a result whose units cancelled comes back in a typed unit of its kind.
            {"7,4 L / 100 km * 250 km", "18.5 L"},
            {"7.4 l/100km * 250 km", "18.5 L"},
            {"2 L * 3", "6 L"},
            {"500 mL + 1 L", "1.5 L"},
            {"100 km/h * 2,5 h + 12 km + 7 km + 31 km", "300 km"},
            {"200 mL + 300 mL", "500 mL"},
            {"0,5 km + 200 km/h * 0 h", "0.5 km"},
            {"3 m * 2 m * 1 m", "6 m³"},
            {"10 m³ / 2", "5 m³"},
        };
        for (const auto &c : cases) {
            QTest::newRow(c.first) << QString::fromUtf8(c.first) << QString::fromUtf8(c.second);
        }
    }

    void readsGermanAndEnglish() {
        QFETCH(QString, input);
        QFETCH(QString, expected);
        const QVariantMap map = line(input);
        QVERIFY2(map.value("state").toString() == "ok",
                 qPrintable(QString("%1: state %2, message %3, english %4").arg(input, map.value("state").toString(),
                     map.value("message").toString(), FreeText::translate(input).english)));
        if (qEnvironmentVariableIsSet("CALC_SHOW_READAS"))
            qInfo("%s  =>  read as: %s  =  %s", qPrintable(input), qPrintable(map.value("readAs").toString()),
                  qPrintable(map.value("result").toString()));
        QCOMPARE(map.value("result").toString(), expected);
        QVERIFY(!map.value("readAs").toString().isEmpty());
    }

    // G49: nonsense never becomes a number.
    void refusesNonsense_data() {
        QTest::addColumn<QString>("input");
        QTest::addColumn<QString>("state");
        const QList<QPair<const char *, const char *>> cases = {
            {"hallo", "note"},
            {"met", "note"},
            {"Miete", "note"},
            {"Einkauf für Samstag", "note"},
            {"# nur ein Kommentar", "note"},
            {"Brot 3", "error"},
            {"3 Brot", "error"},
            {"hallo 5", "error"},
            {"Miete × 12", "error"},
            {"5 kg in m", "error"},
            {"5 kg to m", "error"},
            {"3 Stunden in kg", "error"},
            {"1 kilobarn", "error"},
            // Without exchange rates (see initTestCase), never a number.
            {"12 USD", "error"},
            {"5 Franken", "error"}, // ("5 Euro" is 5 €: the euro needs no rate)
            {"5 € in $", "error"},
            {"Wurzel(-1)", "error"},
            {"sqrt(-4)", "error"},
            {"1/0", "error"},
            {"5 + 3 = 9", "error"},
            {"5 nach Hause", "error"},
            // "heute + 3 Tage" is a date since 0.13.0 (NotepadDateTests).
            {"heute + 3 Brot", "error"},
            {"19% of Brot", "error"},
            {"1,2,3", "error"},
            {"1.23.4", "error"},
            {"5 x", "partial"},
            {"x 5", "error"},
            {"10 kn", "ok"}, // knots, not nano-something: checked below
            {"2 Äpfel + 3 Birnen", "error"},
            {"100000000!", "error"},
            // Review findings, 14.11.2026
            {"5 3", "error"},
            {"2 1/2", "error"},
            {"1,5 2", "error"},
            {"1 + 2) + (3 + 4", "error"},
            {"2) * 3", "error"},
            {"5 % 3", "error"},
            {"10 % (2)", "error"},
        };
        for (const auto &c : cases)
            QTest::newRow(c.first) << QString::fromUtf8(c.first) << QString::fromUtf8(c.second);
    }

    void refusesNonsense() {
        QFETCH(QString, input);
        QFETCH(QString, state);
        const QVariantMap map = line(input);
        QCOMPARE(map.value("state").toString(), state);
        if (state == "ok") {
            QVERIFY2(map.value("result").toString().contains("knot"), qPrintable(map.value("result").toString()));
            return;
        }
        if (state != "partial")
            QVERIFY2(map.value("result").toString().isEmpty(), qPrintable(input + " -> " + map.value("result").toString()));
        if (state == "error")
            QVERIFY(!map.value("message").toString().isEmpty());
        if (input == "1/0")
            QCOMPARE(map.value("message").toString(), QString("Cannot divide by zero"));
    }

    // Audit round 1, how FreeText reads words: each row is typed, and the
    // result calc must show. Controls (rows that worked before) stand beside
    // the findings so the repairs change nothing else.
    void readsEverydayForms_data() {
        QTest::addColumn<QString>("input");
        QTest::addColumn<QString>("expected");
        const QList<QPair<const char *, const char *>> cases = {
            // NPDE-2: neighbouring amounts of one kind are added.
            {"2 kg 500 g", "2.5 kg"},
            {"2 Kilo 500 Gramm", "2.5 kg"},
            {"2 l 500 ml", "2.5 L"},
            {"1 Liter 250 Milliliter", "1.25 L"},
            {"1 t 200 kg", "1,200 kg"},
            {"1 GB 200 MB", "1.2 GB"},
            {"3 kg 50 g + 1 kg", "4.05 kg"},
            {"5 Euro 50 Cent", "5.50 €"},
            {"1 h 30 min * 2", "180 min"},
            {"1 m 80 cm", "1.8 m"},
            {"1 h 30 min", "90 min"},
            {"5 ft 11 in", "71 in"},
            {"2 lb 3 oz", "35 oz"},
            {"5 m 20 cm", "5.2 m"},
            {"1 m 80 cm in cm", "180 cm"},
            // NPDE-4: a root takes the whole amount after it.
            {"Wurzel aus 16 m²", "4 m"},
            {"Wurzel aus 25 Quadratmeter", "5 m"},
            {"Kubikwurzel aus 27 m³", "3 m"},
            {"√16 m²", "4 m"},
            {"sqrt 16 m^2", "4 m"},
            {"Wurzel aus 25 %", "0.5"},
            {"√(16 m²)", "4 m"},
            {"√16 + 9", "13"},
            {"Wurzel aus 16", "4"},
            // NPDE-5: a power after a percent squares the percentage.
            {"10 % im Quadrat", "0.01"},
            {"10 %²", "0.01"},
            {"10 % hoch 2", "0.01"},
            {"(10 %)²", "0.01"},
            {"2 m hoch 2", "2 m²"},
            {"4 m im Quadrat", "4 m²"},
            {"340 + 19%", "404.6"},
            // NPDE-7: "in %" converts a plain value to percent.
            {"0,25 in %", "25 %"},
            {"0,25 in Prozent", "25 %"},
            {"1/8 in Prozent", "12.5 %"},
            {"3/4 as %", "75 %"},
            {"20 / 80 in %", "25 %"},
            {"0,2 als Prozent", "20 %"},
            {"0.5 to percent", "50 %"},
            {"3/4 to %", "75 %"},
            {"5 in", "5 in"},
            {"5 in in cm", "12.7 cm"},
            // NPDE-13, NPEN-20, NPU-7, AIF-10: everyday words and spellings.
            {"20 qm * 15", "300 m²"},
            {"20 m2", "20 m²"},
            {"85 m2 * 11", "935 m²"},
            {"5 m2 in cm2", "50,000 cm²"},
            {"3 m3 in l", "3,000 L"},
            {"1 km2 in m2", "1,000,000 m²"},
            {"1 dm3 in L", "1 L"},
            {"1 mm2 in cm2", "0.01 cm²"},
            {"3 cbm in Liter", "3,000 L"},
            {"1 ccm in ml", "1 mL"},
            {"2 Bar in hPa", "2,000 hPa"},
            {"5 Ltr", "5 L"},
            {"1 Std.", "1 h"},
            {"90 Min. in Std.", "1.5 h"},
            {"30 Sek. in min", "0.5 min"},
            {"1,5 Mio", "1,500,000"},
            {"1,5 Mio. + 1", "1,500,001"},
            {"2 Mrd / 80 Mio", "25"},
            {"3 Tsd", "3,000"},
            {"3 Tsd. * 2", "6,000"},
            {"3 Millionen Euro", "3,000,000 €"},
            {"1 Million + 1", "1,000,001"},
            {"2 Milliarden", "2,000,000,000"},
            {"1 Milliarde / 1 Tausend", "1,000,000"},
            {"5 thousand", "5,000"},
            {"2 million", "2,000,000"},
            {"2 billion", "2,000,000,000"},
            {"100 DM in Euro", "51.13 €"},
            {"0,5 Promille von 1000", "0.5"},
            {"5 ‰", "0.005"},
            {"8 Bit in B", "1 B"},
            {"5000 mAh * 3,7 V", "66,600 J"},
            {"2 Ah in mAh", "2,000 mAh"},
            {"5 Dezimeter in cm", "50 cm"},
            {"5 Mikrogramm in mg", "0.005 mg"},
            {"5 Megawatt in kW", "5,000 kW"},
            {"5 Gigawatt in MW", "5,000 MW"},
            {"5 Millibar in Pa", "500 Pa"},
            {"1 Pferdestärke in W", "735.49875 W"},
            {"2 Pferdestärken in W", "1,470.9975 W"},
            {"5 Newton", "5 N"},
            {"5 N", "5 N"},
            {"5 kg * 9,81 m/s² in N", "49.05 N"},
            {"1 Zentner in kg", "50 kg"},
            {"100 kg in Zentner", "2 zentner"},
            {"1 Lichtjahr in km", "9,460,730,472,580.8 km"},
            {"1 light year in km", "9,460,730,472,580.8 km"},
            {"1 ly in km", "9,460,730,472,580.8 km"},
            {"1 au in km", "149,597,870.7 km"},
            {"1 acre in m^2", "4,046.8564224 m²"},
            {"1 hp in W", "745.6998715822702 W"},
            {"1 horsepower in kW", "0.7456998715822702 kW"},
            {"1 cup in mL", "236.5882365 mL"},
            {"1 tbsp in mL", "14.78676478125 mL"},
            {"1 tsp in mL", "4.92892159375 mL"},
            {"1 fl oz in mL", "29.5735295625 mL"},
            {"1 pint in mL", "473.176473 mL"},
            {"1 quart in L", "0.946352946 L"},
            {"1 stone in kg", "6.35029318 kg"},
            // Review round 1, CNP-3: the converter's mmHg, not the torr.
            {"1 mmHg in hPa", "1.33322387415 hPa"},
            {"1 sq ft in m2", "0.09290304 m²"},
            {"10 sqm", "10 m²"},
            {"1 sqft in cm2", "929.0304 cm²"},
            {"10 sq m * 2", "20 m²"},
            {"1 PS in W", "735.49875 W"},
            {"5 bar", "5 bar"},
            // NPEN-13: English operator words.
            {"10 divided by 2", "5"},
            {"10 multiplied by 2", "20"},
            {"3 times 4", "12"},
            {"square root of 16", "4"},
            {"5 squared", "25"},
            {"5 cubed", "125"},
            {"2 to the power of 3", "8"},
            {"cube root of 27", "3"},
            {"10 mod 3", "1"},
            {"10 modulo 3", "1"},
            {"-7 mod 3", "2"},
            {"7 mod -3", "−2"},
            {"5 kg to lb", "11.02311310924388 lb"},
            // NPEN-7: a function without parentheses takes the power with it.
            {"log 10^3", "3"},
            {"log 10³", "3"},
            {"log 100!", "157.9700036547158"},
            {"sqrt 16^2", "16"},
            {"sqrt 3!", "2.449489742783178"},
            {"ln e^2", "2"},
            {"√4²", "4"},
            {"sin 30", "0.5"},
            {"sin 30 °", "0.5"},
            {"sin(30°)", "0.5"},
            {"log 1000", "3"},
            {"2 * -3", "−6"},
            {"2^-1", "0.5"},
            // NPEN-17: invisible characters pasted from the web are ignored.
            {"5​+ 3", "8"},
            {"﻿5 + 3", "8"},
            {"5 +⁠ 3", "8"},
            {"5­ + 3", "8"},
            {"5 + ‌‍3", "8"},
            // Review round 1, RFT-9: every format character, as left-to-right
            // and right-to-left marks and isolates from pasted text.
            {"5\u200E+ 3", "8"},
            {"5 + 3\u200F", "8"},
            {"\u20665 + 3\u2069", "8"},
            {"\u202A5 + 3\u202C", "8"},
            // RFT-3: a power word or sign after another power applies to
            // the whole value before it. Typed '^' chains stay libqalculate's.
            {"2 cubed squared", "64"},
            {"3 squared cubed", "729"},
            {"2³ squared", "64"},
            {"2 squared cubed", "64"},
            {"2 hoch 3 im Quadrat", "64"},
            {"2³ im Quadrat", "64"},
            {"2^3 squared", "64"},
            {"2 squared hoch 3", "64"},
            {"2³^2", "64"},
            {"2 cubed squared squared", "4,096"},
            {"(1 + 1) cubed squared", "64"},
            {"2^3^2", "512"},
            {"2 hoch 3 hoch 2", "512"},
            {"(2^3)^2", "64"},
            {"2^-3 squared", "0.015625"},
            {"5 - 3 squared", "−4"},
            // RFT-4, CNP-4: a root takes the unit when its root is a plain
            // unit; otherwise the root of the number, as in 0.6.4.
            {"√25 Quadratmeter", "5 m"},
            // Review round 2, QFT-4, KNP-2, QFT-5: only one unit with its
            // power, where the unit ends; a unit that goes on keeps 0.6.4's
            // reading, the root of the number.
            {"Wurzel aus 16 m²/s²", "4 m²/s²"},
            {"√16 m²/s²", "4 m²/s²"},
            {"√16 m² pro Monat", "4 m²/month"},
            {"√16 m²/Monat", "4 m²/month"},
            {"√16 m² per s", "4 m²/s"},
            {"√4 m² kg", "2 kg·m²"},
            {"√4 m²·kg", "2 kg·m²"},
            {"√4 m²*kg", "2 kg·m²"},
            {"√4 m² / kg", "2 m²/kg"},
            {"√16 m² s²", "4 m²·s²"},
            {"√16 km² h", "4 h·km²"},
            {"√16 m² * 2", "8 m²"},
            {"Wurzel aus 16 m im Quadrat", "4 m"},
            {"Wurzel aus 16 m hoch 2", "4 m"},
            {"√16 m ²", "4 m"},
            {"√16 m squared", "4 m"},
            {"√16 m^(2)", "4 m"},
            {"sqrt 16 m ^ 2", "4 m"},
            {"√16 m² in cm", "400 cm"},
            {"√16 m² + 1 m", "5 m"},
            {"√16 m² - 1 m", "3 m"},
            {"(√16 m²)", "4 m"},
            {"√16 qm", "4 m"},
            {"Wurzel aus 16 m²", "4 m"},
            {"√16 km/h", "4 km/h"},
            {"√16 m/s", "4 m/s"},
            {"√9 m", "3 m"},
            {"√4 kg", "2 kg"},
            {"√16 m * 2", "8 m"},
            {"√9 kg + 1 kg", "4 kg"},
            {"sqrt 9 kg", "3 kg"},
            {"√2 m", "1.414213562373095 m"},
            {"Wurzel aus 2 m 50 cm", "1.914213562373095 m"},
            {"Wurzel aus 16 m", "4 m"},
            {"Kubikwurzel aus 8 Liter", "0.2 m"},
            {"Wurzel aus 1 ha", "100 m"},
            {"√4 €", "2 €"},
            // RFT-7, CNP-5: compound amounts, each unit smaller than the last.
            {"1 h 30 min 15 s", "5,415 s"},
            {"5 Euro 50 Cent", "5.50 €"},
            // CNP-1, SEN-1: a power or an unspaced fraction in front belongs
            // to the first number.
            {"3^2 m 20 cm", "9.2 m"},
            {"2^3 h 30 min", "510 min"},
            {"2^2 m 50 cm", "4.5 m"},
            {"10^3 m 5 cm", "1,000.05 m"},
            {"2^-1 h 15 min", "45 min"},
            {"2² m 50 cm", "4.5 m"},
            {"1/2 kg 500 g", "1 kg"},
            {"1/2 h 15 min", "45 min"},
            {"3/4 h 15 min", "60 min"},
            {"1/2 cup 2 tbsp", "10 tbsp US"},
            {"3/4 cup 2 tbsp in ml", "207.0147069375 mL"},
            {"1/2 mi 100 yd in m", "896.112 m"},
            {"-2 m 50 cm", "−2.5 m"},
            {"3 * 2 m 50 cm", "7.5 m"},
            {"10 / 2 kg 500 g", "4 kg^−1"}, // recorded: divides by the whole amount
            // RFT-8, SDE-5, SEN-2: "**" typed together is the power.
            {"2**3", "8"},
            {"2 ** 3", "8"},
            {"5 ** 2", "25"},
            {"10**-3", "0.001"},
            {"3 m ** 2", "3 m²"},
            // SDE-4: "in %" around the whole line.
            {"(1/4 in %)", "25 %"},
            {"((0,5 in Prozent))", "50 %"},
            // SEN-5: "degrees" before a temperature scale.
            {"100 degrees Celsius in Fahrenheit", "212 °F"},
            {"100 degrees Fahrenheit in Celsius", "37.77777777777778 °C"},
            {"100 degree celsius", "100 °C"},
            // SEN-10: kitchen measures with a capital as in recipes.
            {"1 Cup in ml", "236.5882365 mL"},
            {"1 Tbsp in ml", "14.78676478125 mL"},
            {"1 Tsp in ml", "4.92892159375 mL"},
            {"2 Cups + 1 cup", "3 cup US"},
            // CNP-6: a parenthesised exponent goes with the number too.
            {"log 10^(3)", "3"},
            {"log 10^(1+2)", "3"},
            {"log 10^-(2)", "−2"},
            {"log 10^-2", "−2"},
            {"ln e^(2)", "2"},
            // CNP-8: calc's own printed exponent.
            {"3e−20", "3e−20"},
            {"8.271806125530277e−25", "8.271806125530277e−25"},
            {"3e−20 * 2", "6e−20"},
            // SDE-6: words of 0.6.4 before a number keep their reading.
            {"kg 5", "5 kg"},
            {"EUR 20", "20 €"},
            // SEN-4: "mm" stays millimetres.
            {"1 mm in km", "0.000001 km"},
            // RFT-1: an amount in words after a division by one in words.
            {"6 Mio / 2 Tsd", "3,000"},
            {"1,5 Mio / 3", "500,000"},
            // Review round 2, QFT-6: after a function other than a root the
            // amounts stay as 0.6.4 read them; the function takes its number.
            {"log 100 m 50 cm", "2.5 m"},
            {"sin 30 m 50 cm", "1 m"},
            // QFT-1, QFT-7, KNP-11: where a compound amount may start.
            {"(2 kg 500 g)", "2.5 kg"},
            {"1 kg + 2 kg 500 g", "3.5 kg"},
            {"(1 h 30 min) * 2", "180 min"},
            {"1 Std. 30 Min.", "90 min"},
            {"1/2 cup 2 tbsp", "10 tbsp US"},
            // QFT-8: a superscript after a typed '^' exponent is the
            // exponent's power, as libqalculate and 0.6.4 read it.
            {"2^3²", "512"},
            {"1 + 2^3²", "513"},
            {"2^(3)²", "512"},
            {"2^-3²", "0.001953125"},
            {"2^3³", "134,217,728"},
            {"log 10^3²", "9"},
            // KNP-6: "Grad" and "degrees" before Kelvin too.
            {"100 Grad Kelvin", "100 K"},
            {"100 degrees Kelvin in Celsius", "−173.15 °C"},
        };
        for (const auto &c : cases)
            QTest::newRow(c.first) << QString::fromUtf8(c.first) << QString::fromUtf8(c.second);
    }

    void readsEverydayForms() {
        QFETCH(QString, input);
        QFETCH(QString, expected);
        const QVariantMap map = line(input);
        QVERIFY2(map.value("state").toString() == "ok",
                 qPrintable(QString("%1: state %2, message %3, english %4").arg(input, map.value("state").toString(),
                     map.value("message").toString(), FreeText::translate(input).english)));
        QCOMPARE(map.value("result").toString(), expected);
    }

    // NPDE-2: a year and six months are a year and a half, whatever the
    // year is printed as.
    void yearsAndMonthsAdd() {
        const QVariantMap map = line("1 Jahr 6 Monate");
        QCOMPARE(map.value("state").toString(), QString("ok"));
        QVERIFY2(map.value("result").toString().startsWith("1.5 "), qPrintable(map.value("result").toString()));
        const QVariantMap months = line("1 Jahr 6 Monate in Monate");
        QCOMPARE(months.value("result").toString(), QString("18 month"));
    }

    // Audit round 1: what must be refused rather than read as a number, and
    // the words the message names.
    void refusesUnclearForms_data() {
        QTest::addColumn<QString>("input");
        QTest::addColumn<QString>("named");
        const QList<QPair<const char *, const char *>> cases = {
            // NPDE-2: amounts of different kinds next to each other.
            {"2 kg 3 m", "2 kg 3 m"},
            {"1 h 5 kg", "1 h 5 kg"},
            {"2 kg 500 g/m", "2 kg 500 g"},
            // NPDE-3 / NPU-3: a bare number after an amount.
            {"5 Euro 500", "Euro 500"},
            {"5 € 5", "€ 5"},
            {"2€5", "€5"},
            {"1 m 80", "m 80"},
            {"1 Meter 80", "Meter 80"},
            {"2 kg 500", "kg 500"},
            {"1 h 30", "h 30"},
            {"1 Std 30", "Std 30"},
            {"5 ft 11", "ft 11"},
            {"5 m 20", "m 20"},
            {"1 h 30 min 20", "min 20"},
            // R3A-1: a fraction or power in front of the leading fraction or
            // power of a compound amount.
            {"1/2^2 kg 500 g", "1/2^2 kg 500 g"},
            {"3/2^2 h 15 min", "3/2^2 h 15 min"},
            {"1/2/2 kg 500 g", "1/2/2 kg 500 g"},
            // A raised digit at the very start has nothing before it to look
            // at (the check for two raised digits read before the line).
            {"³ 5", "³ 5"},
            {"² + 1", ""},
            // R3A-2: no conversion to permille, and never the inch.
            {"0,5 in ‰", "in ‰"},
            {"0,5 in Promille", "in Promille"},
            {"0,5 in ‰ in m", "in ‰"},
            // NPEN-4: a number right after a power or factorial.
            {"7²3", "²3"},
            {"2² 3", "² 3"},
            {"10² 5 kg", "² 5"},
            {"5 m² 3", "² 3"},
            {"(2)² 3", "² 3"},
            {"5 im Quadrat 3", "im Quadrat 3"},
            {"3! 2", "! 2"},
            // NPEN-22: two operators where one is meant.
            {"5 / / 2", "/"},
            {"5 * * 2", "*"},
            {"5 ^ / 2", "/"},
            // NPDE-7: a percent target needs a plain value.
            {"5 m in %", ""},
            // Multipliers only right after a number.
            {"Mio + 5", "Mio"},
            {"10 ^ 2 Mio", "Mio"},
            // "Billion" is a thousand times more in German than in English.
            {"2 Billion", "Billion"},
            // Review round 1, RFT-1: no guess between half a million and one
            // over two million.
            {"1/2 Mio", "Mio"},
            {"1 / 2 Mio", "Mio"},
            {"1:2 Mio", "Mio"},
            {"3/4 Mio €", "Mio"},
            {"100 / 2 Mio", "Mio"},
            {"10 durch 2 Mio", "Mio"},
            {"2 Mio - 1/2 Mio", "Mio"},
            {"1/2 Tausend", "Tausend"},
            // RFT-2: a sign between "^" and the number is still an exponent.
            {"2^-1 Tsd", "Tsd"},
            {"2 ^ -1 Mio", "Mio"},
            {"10 ^ -2 Mio", "Mio"},
            {"10 ^ +2 Mio", "Mio"},
            // RFT-7, CNP-5: the same or a larger unit again.
            {"4 m 5 m", "4 m 5 m"},
            {"2 m 3 m", "2 m 3 m"},
            {"3 € 2 €", "3 € 2 €"},
            {"30 min 1 h", "30 min 1 h"},
            {"20 cm 1 m", "20 cm 1 m"},
            {"500 g 2 kg", "500 g 2 kg"},
            {"1 ft 1 m", "1 ft 1 m"},
            {"1 h 30 min 1 h", "1 h 30 min 1 h"},
            {"10 kg 5 kg - 3 kg", "10 kg 5 kg"},
            // SDE-4: "in %" with more after it.
            {"0,5 in % * 2", "in %"},
            {"0,5 in Prozent * 2", "in Prozent"},
            {"1/4 in % von 200", "in %"},
            {"3 in % von 50", "in %"},
            {"1/2 in % + 3", "in %"},
            {"2 * (1/4 in %)", "in %"},
            // SDE-6: a unit word new after 0.6.4 at the start, before a number.
            {"Bar 50 €", "Bar"},
            {"Min. 5 €", "Min."},
            {"N 5", "N"},
            {"qm 20", "qm"},
            // Review round 2, QFT-3: a new word before a number anywhere
            // a label could stand, and a unit with a power before a number.
            {"- qm 20", "qm"},
            {"(qm 20)", "qm"},
            {"3 * qm 20", "qm"},
            {"10 € / qm 20", "qm"},
            {"- m2 30", "m2"},
            {"- cbm 5", "cbm"},
            {"(cm3 5)", "cm3"},
            {"- sqft 20", "sqft"},
            {"- Bar 50 €", "Bar"},
            {"+ Bar 50 €", "Bar"},
            {"(Bar 50 €)", "Bar"},
            {"(N 5)", "N"},
            {"- N 5", "N"},
            {"- Min. 5 €", "Min."},
            // Final check of round 3: before a parenthesis as well.
            {"Bar (50 €)", "Bar"},
            {"Bar(50 €)", "Bar"},
            {"qm (20)", "qm"},
            {"2 * cup (2)", "cup"},
            {"Quadratmeter 20", "Quadratmeter 20"},
            {"2 * Kubikmeter 3", "Kubikmeter 3"},
            {"20 qm 300 €", "20 qm 300 €"},
            // QFT-1, KNP-11, QFT-7: amounts after a number, a parenthesis or
            // a value are no compound amount; refused as 0.6.4 refused them.
            {"1 1/2 h 15 min", "1 1"},
            {"2 1/2 kg 500 g", "2 1"},
            {"3 1/4 h 10 min", "3 1"},
            {"1 1/2 Stunden 15 Minuten", "1 1"},
            {"10 1/2 ft 6 in", "10 1"},
            {"5 3^2 m 20 cm", "5 3"},
            {"5 2² m 20 cm", "5 2"},
            {"1/2 1/2 h 15 min", "2 1"},
            {"(2) kg 500 g", "(2) kg 500 g"},
            {"(1,5) kg 500 g", "(1,5) kg 500 g"},
            {"(1/2) kg 500 g", "(1/2) kg 500 g"},
            {"(1+2)/2 h 15 min", "(1+2)/2 h 15 min"},
            {"(3)/2 h 15 min", "(3)/2 h 15 min"},
            {"(1)/2 kg 500 g", "(1)/2 kg 500 g"},
            {"(1,5) h 30 min", "(1,5) h 30 min"},
            {"log(100) m 50 cm", "log(100) m 50 cm"},
            {"2 √4 m 50 cm", "2 √4 m 50 cm"},
            {"2^3^2 m 5 cm", "2^3^2 m 5 cm"},
            {"100 °C 5 K", "100 °C 5 K"},
            {"1 K 5 °C", "1 K 5 °C"},
            // QFT-2, KNP-1: superscript digits written together.
            {"10²³", "²³"},
            {"2³²", "³²"},
            {"10³³", "³³"},
            {"3 m²³", "²³"},
            {"1,5 × 10²³ m", "²³"},
            {"sin(30)³²", "³²"},
            // KNP-7: nothing may follow "in %" but the line's end.
            {"0,5 in % in m", "in %"},
            {"0,5 in Prozent in m", "in Prozent"},
            // SEN-4: no millimetres from "Mm" or "MM".
            {"1 Mm in km", "Mm"},
            {"1 MM in km", "MM"},
            // CNP-6: a function's power is plain arithmetic or nothing.
            {"log 10^(sin 30)", "log 10^(sin 30)"},
            // NPEN-17: an emoji is named whole.
            {"5 + 3 🙂", "🙂"},
        };
        for (const auto &c : cases)
            QTest::newRow(c.first) << QString::fromUtf8(c.first) << QString::fromUtf8(c.second);
    }

    void refusesUnclearForms() {
        QFETCH(QString, input);
        QFETCH(QString, named);
        const QVariantMap map = line(input);
        QVERIFY2(map.value("state").toString() == "error",
                 qPrintable(QString("%1: state %2, result %3, english %4").arg(input, map.value("state").toString(),
                     map.value("result").toString(), FreeText::translate(input).english)));
        QVERIFY(map.value("result").toString().isEmpty());
        if (!named.isEmpty())
            QCOMPARE(map.value("message").toString(), QString("not understood: “%1”").arg(named));
        else
            QVERIFY(!map.value("message").toString().isEmpty());
    }

    // Owner's decision: a clock time right before hours or minutes is that
    // time, never a division.
    void clockTimes_data() {
        QTest::addColumn<QString>("input");
        QTest::addColumn<QString>("writtenOut");
        const QList<QPair<const char *, const char *>> cases = {
            {"1:30 h", "1 h 30 min in h"},
            {"1:30h", "1 h 30 min in h"},
            {"01:05 h", "1 h 5 min in h"},
            {"0:45 h", "0 h 45 min in h"},
            {"1:00 h", "1 h 0 min in h"},
            {"23:59 h", "23 h 59 min in h"},
            {"100:20 h", "100 h 20 min in h"},
            {"1:30 Std", "1 h 30 min in h"},
            {"1:30 Std.", "1 h 30 min in h"},
            {"1:30 Stunden", "1 h 30 min in h"},
            {"2:15 Stunde", "2 h 15 min in h"},
            {"1:30 hours", "1 h 30 min in h"},
            {"1:30 hour", "1 h 30 min in h"},
            {"1:30 min", "1 min 30 s"},
            {"1:30 Min", "1 min 30 s"},
            {"1:30 Min.", "1 min 30 s"},
            {"1:30 Minuten", "1 min 30 s"},
            {"1:30 minutes", "1 min 30 s"},
            {"1:30 Minute", "1 min 30 s"},
            // Wherever "1 h 30 min" works; a time that comes out is shown in hours.
            {"1:30 h * 3", "1 h 30 min * 3 in h"},
            {"3 * 1:30 h", "3 * (1 h 30 min) in h"},
            {"8:30 h + 1:45 h", "8 h 30 min + 1 h 45 min in h"},
            {"17:30 h - 8:45 h - 0:30 h", "17 h 30 min - 8 h 45 min - 30 min in h"},
            {"1:30 h × 20 €/h", "30 €"},
            {"20 €/h * 1:30 h", "30 €"},
            {"Arbeitszeit: 1:30 h × 20 €/h", "30 €"},
            {"(1:30 h + 15 min) * 2", "(1 h 30 min + 15 min) * 2 in h"},
            {"1:30 h in min", "90 min"},
            {"1:30 h in h", "1,5 h"},
            {"1:30 min in s", "90 s"},
            {"-1:30 h", "-(1 h 30 min) in h"},
            {"90 km / 1:30 h", "90 km / (1 h 30 min)"},
            {"90 km : 1:30 h", "90 km / (1 h 30 min)"},
            {"1:30 h / 2", "1 h 30 min / 2 in h"},
            {"1:30 h/2", "1 h 30 min / 2 in h"},
            {"1:30 h pro Tag", "1 h 30 min pro Tag"},
            {"1 d 1:30 h", "1 d 1 h 30 min in h"},
            {"4:30 min/km", "4 min 30 s pro km"},
            {"4:30 min/km * 10 km", "2700 s"},
            {"a = 1:30 h", "1 h 30 min in h"},
            // No unit of time, or a colon with spaces around it: a division.
            {"1:50", "1/50"},
            {"1:30", "1/30"},
            {"90 : 30 h", "90 / 30 h"},
            {"1:30 km", "1/30 km"},
            {"1:30 kg", "1/30 kg"},
            {"1:50 000", "1/50000"},
        };
        for (const auto &c : cases)
            QTest::newRow(c.first) << QString::fromUtf8(c.first) << QString::fromUtf8(c.second);
    }

    void clockTimes() {
        QFETCH(QString, input);
        QFETCH(QString, writtenOut);
        sameAsWrittenOut(input, writtenOut);
    }

    // Owner's decision: a line with a clock time in hours shows the time it
    // comes to in hours. Typed without a colon, in minutes, as a rate, as
    // something else than a time or with a conversion, it shows as before.
    void clockTimesInHours_data() {
        QTest::addColumn<QString>("input");
        QTest::addColumn<QString>("result");
        const QList<QPair<const char *, const char *>> cases = {
            {"1:30 h", "1.5 h"},
            {"1:30 h * 3", "4.5 h"},
            {"8:30 h + 1:45 h", "10.25 h"},
            {"3 * 1:30 h", "4.5 h"},
            {"1:30 Std", "1.5 h"},
            {"2:15 Stunden", "2.25 h"},
            {"1:30 hours", "1.5 h"},
            {"0:45 h", "0.75 h"},
            {"-1:30 h", "−1.5 h"},
            {"1:30 h / 2", "0.75 h"},
            {"1:30 h + 15 min", "1.75 h"},
            {"17:30 h - 8:45 h - 0:30 h", "8.25 h"},
            {"1:30 h +", "1.5 h"},
            // As before.
            {"1 h 30 min", "90 min"},
            {"1:30 min", "90 s"},
            {"4:30 min/km", "4.5 min/km"},
            {"1:30 h in min", "90 min"},
            {"1:30 h in s", "5,400 s"},
            {"1:30 h × 20 €/h", "30 €"},
            {"90 km / 1:30 h", "1 km/min"},
            {"1:30 h / 30 min", "3"},
            {"1:30 h pro Tag", "0.0625"},
        };
        for (const auto &c : cases)
            QTest::newRow(c.first) << QString::fromUtf8(c.first) << QString::fromUtf8(c.second);
    }

    void clockTimesInHours() {
        QFETCH(QString, input);
        QFETCH(QString, result);
        QCOMPARE(line(input).value("result").toString(), result);
    }

    // A name of such a line holds the time; what it is shown in changes
    // nothing below.
    void clockTimesInHoursWithNames() {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText("Dauer = 1:30 h\nDauer * 2\nDauer in min\nDauer + 1:30 h\nDauer + 30 min");
        auto at = [&pad](int i) { return pad.lines().at(i).toMap().value("result").toString(); };
        QCOMPARE(at(0), QString("1.5 h"));
        QCOMPARE(at(1), QString("3 h"));
        QCOMPARE(at(2), QString("90 min"));
        QCOMPARE(at(3), QString("3 h"));
        QVERIFY2(at(4) == QString("2 h") || at(4) == QString("120 min"), qPrintable(at(4)));
    }

    void clockTimesRefused_data() {
        QTest::addColumn<QString>("input");
        for (const char *input :
             {"1:75 h", "1:60 h", "1:60 min", "1:5 h", "1:5 min", "1:300 h", "1,5:30 h", "1:30,5 h", "1.5:30 h",
              "1:30:15 h", "1:30:00 h", "2:1:30 h", "1: 30 h", "1 :30 h", "1:30 h:min", "1:30 h²", "1:30 h^2",
              "1:30 h ^ 2", "1:30 h min", "1:30 h kg", "1:30 h 5", "1:30 h 1:30 h", "2 1:30 h", "2 kg 1:30 h",
              "2^1:30 h", "2^-1:30 h", "10/1:30 h", "√1:30 h", "sin 1:30 h", "(2) 1:30 h", "1:30 h (2)", "1:30 h %",
              "90 km / 4:30 min/km", "1:30 h pi", "8:30 - 10:15 h", "Arbeitszeit 1:30 h", "1:30 Uhr"})
            QTest::newRow(input) << QString::fromUtf8(input);
    }

    void clockTimesRefused() {
        QFETCH(QString, input);
        refused(input);
    }

    // Owner's decision: "5 Euro 50" is 5.50 €.
    void eurosAndCents_data() {
        QTest::addColumn<QString>("input");
        QTest::addColumn<QString>("writtenOut");
        const QList<QPair<const char *, const char *>> cases = {
            {"5 Euro 50", "5,50 €"},
            {"5 € 50", "5,50 €"},
            {"5€50", "5,50 €"},
            {"5 EUR 50", "5,50 €"},
            {"1 € 99", "1,99 €"},
            {"0 € 99", "0,99 €"},
            {"5 Euro 05", "5,05 €"},
            {"5 € 00", "5 €"},
            {"5 € 50 + 2 €", "5,50 € + 2 €"},
            {"2 € + 5 € 50", "2 € + 5,50 €"},
            {"5 € 50 + 3 € 20", "8,70 €"},
            {"10 € - 5 € 50", "4,50 €"},
            {"10 € - 5 € 50 - 1 € 25", "3,25 €"},
            {"3 * 5 € 50", "16,50 €"},
            {"3 x 5 € 50", "16,50 €"},
            {"5 € 50 * 3", "16,50 €"},
            {"5 € 50 / 2", "2,75 €"},
            {"5 € 50 pro kg", "5,50 €/kg"},
            {"(5 € 50 + 1 €) * 2", "13 €"},
            {"5 € 50 + 10 %", "5,50 € + 10 %"},
            {"-5 € 50", "-5,50 €"},
            {"11 € / 5 € 50", "11 € / 5,50 €"},
            {"5 € 50 in ct", "550 ct"},
            {"1 000 € 50", "1000,50 €"},
            {"Brot: 5 € 50", "5,50 €"},
            {"a = 5 € 50", "5,50 €"},
            // With the cents named, as before.
            {"5 € 50 ct", "5,50 €"},
            {"5 Euro 50 Cent", "5,50 €"},
            {"5 € 5 ct", "5,05 €"},
        };
        for (const auto &c : cases)
            QTest::newRow(c.first) << QString::fromUtf8(c.first) << QString::fromUtf8(c.second);
    }

    void eurosAndCents() {
        QFETCH(QString, input);
        QFETCH(QString, writtenOut);
        sameAsWrittenOut(input, writtenOut);
    }

    void eurosAndCentsRefused_data() {
        QTest::addColumn<QString>("input");
        for (const char *input :
             {"5 € 5", "5 € 500", "5 € 5,0", "5 € 50,5", "5 € 50 20", "5 € 50 000", "5 € 50 %", "5 € 50 kg", "5 € 50 €",
              "5 € 50 Stück", "5 € 50 20 ct", "5,50 € 50", "5,5 € 50", "2 Mio € 50", "1e3 € 50", "5 € 50 Mio", "5 € 1e1",
              "2 5 € 50", "1/2 € 50", "10/5 € 50", "2^5 € 50", "2^-5 € 50", "√5 € 50", "round 5 € 50", "(2) 5 € 50",
              "5 € 50 (2)", "5 € 50²", "5 € 50^2", "5 € 50!", "5 € 50/2", "5 € 50:2", "5 € 50-70 cm",
              "5 € 50x70 cm", "5 € 50*70 cm", "5 € 50 pi", "2 kg 5 € 50", "5 ct 50", "5 Cent 50",
              "5 m 50", "5 kg 50", "5 € 19 % MwSt", "100 € 19 %",
              // Only the euro: other currencies stay refused.
              "5 $ 50", "5 CHF 50", "5 Franken 50", "5 £ 50", "500 ¥ 50"})
            QTest::newRow(input) << QString::fromUtf8(input);
    }

    void eurosAndCentsRefused() {
        QFETCH(QString, input);
        refused(input);
    }

    // Owner's decision: the tax's or discount's name after an added or
    // taken-off percentage is a label.
    void percentLabels_data() {
        QTest::addColumn<QString>("input");
        QTest::addColumn<QString>("writtenOut");
        const QList<QPair<const char *, const char *>> cases = {
            {"100 € + 19 % MwSt", "119 €"},
            {"100 € + 19% MwSt", "119 €"},
            {"100 € + 19 % MwSt.", "119 €"},
            {"100 € + 19 Prozent MwSt", "119 €"},
            {"100 € + 19 % mwst", "119 €"},
            {"100 € + 19 % USt", "119 €"},
            {"100 € + 19 % USt.", "119 €"},
            {"100 € + 19 % VAT", "119 €"},
            {"100 € + 19 % Mehrwertsteuer", "119 €"},
            {"100 € + 19 % Umsatzsteuer", "119 €"},
            {"100 € - 2 % Skonto", "98 €"},
            {"100 € minus 2 % Skonto", "98 €"},
            {"100 € + 7,5 % MwSt", "107,50 €"},
            {"100 + 19 % MwSt", "119"},
            {"(60 € + 40 €) + 19 % MwSt", "119 €"},
            {"60 € + 40 € + 19 % MwSt", "60 € + 40 € + 19 %"},
            {"(100 € + 19 % MwSt) * 2", "238 €"},
            {"100 € + 19 % MwSt - 2 % Skonto", "100 € + 19 % - 2 %"},
            {"100 € + 19 % MwSt + 5 €", "100 € + 19 % + 5 €"},
            {"100 € + 19 % MwSt in ct", "11900 ct"},
            {"100 € + 19 % MwSt =", "119 €"},
            {"a = 100 € + 19 % MwSt", "119 €"},
        };
        for (const auto &c : cases)
            QTest::newRow(c.first) << QString::fromUtf8(c.first) << QString::fromUtf8(c.second);
    }

    void percentLabels() {
        QFETCH(QString, input);
        QFETCH(QString, writtenOut);
        sameAsWrittenOut(input, writtenOut);
    }

    void percentLabelsRefused_data() {
        QTest::addColumn<QString>("input");
        for (const char *input :
             {"100 € + 19 MwSt", "100 € + 19 € MwSt", "100 € + MwSt 19 %", "100 € MwSt", "19 % MwSt",
              "+ 19 % MwSt", "100 € * 19 % MwSt", "19 % MwSt von 100 €", "100 € + (19 % MwSt)", "100 € + 19 ‰ MwSt",
              "100 € + 19 % MwSt MwSt", "100 € + 19 % MwSt 5", "100 € + 19 % MwSt * 2", "100 € + 19 % MwSt / 2",
              "100 € + 19 % MwSt ^ 2", "100 € + 19 % MwSt (2)", "100 € + 19 % MwSt €", "100 € + 19 % MwSt %",
              "100 € + 19 % MwSt-frei", "100 € + 19 % MwSt²", "100 € * 2 + - 19 % MwSt", "100 € + 2 * 19 % MwSt",
              "100 € + 19 % USTA", "MwSt 100 € + 19 %", "100 € MwSt + 19 %", "100 € + 2 €/kg 19 % MwSt",
              "100 € + 19 % Rabatt", "100 € + MwSt",
              // Taking a tax off with minus gives not the net price: 119 € - 19 % is 96.39 €.
              "119 € - 19 % MwSt", "119 € minus 19 % USt", "119 € - 19 % VAT",
              // A cash discount is only ever taken off: 100 € + 2 % Skonto is no price.
              "100 € + 19 % Skonto", "100 € + 2 % Skonto", "100 € plus 2 % Skonto", "100 € + 2 % skonto",
              "100 + 2 % Skonto", "100 € + 19 % MwSt + 2 % Skonto", "(100 € + 2 % Skonto) * 2"})
            QTest::newRow(input) << QString::fromUtf8(input);
    }

    void percentLabelsRefused() {
        QFETCH(QString, input);
        refused(input);
    }

    // A name of a line above stays the name.
    void percentLabelsAndNames() {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText("MwSt = 19 %\n100 € + MwSt\n100 € + 7 % MwSt\n100 € + 7 % USt");
        auto at = [&pad](int i) { return pad.lines().at(i).toMap(); };
        QCOMPARE(at(1).value("result").toString(), QString("119 €"));
        QCOMPARE(at(2).value("state").toString(), QString("error"));
        QCOMPARE(at(3).value("result").toString(), QString("107 €"));
    }

    // Owner's decision: thousands grouped with single spaces are one number.
    void spaceGroups_data() {
        QTest::addColumn<QString>("input");
        QTest::addColumn<QString>("writtenOut");
        const QList<QPair<QString, const char *>> cases = {
            {"10 000", "10000"},
            {"1 000", "1000"},
            {"100 200", "100200"},
            {"1 234 567", "1234567"},
            {"10 000 €", "10000 €"},
            {"10 000€", "10000 €"},
            {"10 000,50", "10000,50"},
            {"10 000.5", "10000,5"},
            {"1 234 567,89 €", "1234567,89 €"},
            {"10 000 €", "10000 €"},
            {"10 000 €", "10000 €"},
            {"1 234 567", "1234567"},
            {"1 000 + 1", "1001"},
            {"1 + 10 000", "10001"},
            {"-10 000", "-10000"},
            {"10 000 - 1 000", "9000"},
            {"10 000 / 4", "2500"},
            {"2 * 10 000 €", "20000 €"},
            {"3 x 10 000", "30000"},
            {"(10 000 + 1) * 2", "20002"},
            {"10 000²", "100000000"},
            {"10 000 ^ 2", "100000000"},
            {"19 % von 10 000 €", "1900 €"},
            {"10 000 € + 19 %", "11900 €"},
            {"10 000 m in km", "10 km"},
            {"10 000 m to km", "10 km"},
            {"10 000 %", "10000 %"},
            {"Wurzel aus 10 000", "100"},
            {"log 10 000", "4"},
            {"€ 10 000", "10000 €"},
            {"EUR 10 000 + 1 €", "10001 €"},
            {"10 000 € 50 ct", "10000,50 €"},
            {"10 000 km 500 m", "10000 km 500 m"},
            {"10 000 Mio", "10000 Mio"},
            {"a = 10 000", "10000"},
            {"Miete: 1 200 €", "1200 €"},
            {"12 345 g in kg", "12345 g in kg"},
            // As before.
            {"2 kg 500 g", "2,5 kg"},
            {"1 m 800 mm", "1,8 m"},
        };
        for (const auto &c : cases)
            QTest::newRow(qPrintable(c.first)) << c.first << QString::fromUtf8(c.second);
    }

    void spaceGroups() {
        QFETCH(QString, input);
        QFETCH(QString, writtenOut);
        sameAsWrittenOut(input, writtenOut);
    }

    void spaceGroupsRefused_data() {
        QTest::addColumn<QString>("input");
        for (const QString &input : QStringList{
                 "12 34", "1 23", "1 2345", "1 2", "5 3", "1234 567", "0 123", "012 345", "00 000", "1 000 00",
                 "1 000 1", "1 00 000", "1  000", "1 000  000", "1\t000", "1 000", "1  000", "1 000 000",
                 "1,5 000", "1.0 000", "10 000,500", "10 000.500", "1 000e3", "1e3 000",
                 "1 000 1/2", "3 1/2", "3 1/2 000", "030 123 456", "2026 100", "1 000 000 00", "10 000 .5",
                 "5 € 500", "5 € 10 000", "5 € 50 000", "5 kg 10 000", "2 kg 1 500 g", "5 % 10 000", "2 Mio 500 000",
                 "2² 500 000", "5! 500 000", "(2) 10 000", "10 000 (2)", "10 000 pi", "pi 10 000", "(2) € 10 000",
                 "10 000 sin 30", "10 000 √4", "1 000 000 5 €", "10 000 Schritte"})
            QTest::newRow(qPrintable(input)) << input;
    }

    void spaceGroupsRefused() {
        QFETCH(QString, input);
        refused(input);
    }

    // Beside a name a grouped number stays refused; a percentage written
    // with a grouped number stays a percentage as a name.
    void spaceGroupsAndNames() {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText("a = 5\na 10 000\n10 000 a\na * 10 000\nAufschlag = 1 000 %\n5 € + Aufschlag\nR = 10 %\n"
                    "R 10 000\n10 000 - R");
        auto at = [&pad](int i) { return pad.lines().at(i).toMap(); };
        QCOMPARE(at(1).value("state").toString(), QString("error"));
        QCOMPARE(at(2).value("state").toString(), QString("error"));
        QCOMPARE(at(3).value("result").toString(), QString("50,000"));
        QCOMPARE(at(5).value("result").toString(), QString("55 €"));
        QCOMPARE(at(7).value("state").toString(), QString("error"));
        QCOMPARE(at(8).value("result").toString(), QString("9,000"));
    }

    // A number grouped with spaces raises no "1.234" question; without the
    // spaces the question stays.
    void spaceGroupsAskNothing() {
        QCOMPARE(line("10 000,50 €").value("state").toString(), QString("ok"));
        QCOMPARE(line("1.234").value("state").toString(), QString("question"));
        // Three digits after the comma could be one more group: the question
        // is asked as before, and any answer leaves the line refused.
        for (const char *answer : {"decimal", "thousands"})
            QVERIFY(!FreeText::translate("1 234,567", {{"comma3", answer}}).unknownWord.isEmpty());
    }

    // Owner's decision: cents next to dollars are refused, calc does not
    // know which cents; without a dollar a cent is the euro's.
    void centsNextToDollars() {
        for (const char *input : {"20 $ + 50 cents", "20 $ + 50 ct", "20 dollars + 50 cents", "1 dollar + 50 Cent",
                                  "20 USD - 50 ct", "50 cents + 1 $", "50 ct in USD", "2 $ in ct", "$20 + 50 cents",
                                  "20 US-Dollar + 50 Cent", "5 $ 50 cents", "5 € 50 ct in $", "10 ct/kWh * 1 kWh in usd",
                                  "1.000 $ + 50 ct", "Kaffee 2 $ 50 cents"}) {
            const QVariantMap map = line(QString::fromUtf8(input));
            QCOMPARE(map.value("state").toString(), QString("error"));
            QVERIFY(map.value("result").toString().isEmpty());
            QVERIFY2(map.value("message").toString().startsWith("Cents next to a currency"),
                     qPrintable(QString::fromUtf8(input) + ": " + map.value("message").toString()));
        }
        QCOMPARE(line("20 € + 50 cents").value("result").toString(), QString("20.50 €"));
        QCOMPARE(line("50 cents + 2 €").value("result").toString(), QString("2.50 €"));
        QCOMPARE(line("99 ct * 3").value("result").toString(), QString("2.97 €"));
        // Words without a number have no amounts to refuse.
        QCOMPARE(line("dollars and cents").value("message").toString(), QString("No exchange rate for “dollars”"));
        // Since 0.8.1 cents beside any currency but the euro are refused,
        // with a rate for it or not.
        QVERIFY(line("20 CHF + 50 ct").value("message").toString().startsWith("Cents next to a currency"));
        QVERIFY(line("50 £ + 50 cents").value("message").toString().startsWith("Cents next to a currency"));
        QCOMPARE(line("20 $ + 1 €").value("message").toString(), QString("No exchange rate for “$”"));
    }

    // NPDE-7, NPEN-4: names of earlier lines.
    void percentAndPowersWithNames() {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText("Anteil = 20 / 80\nAnteil in %\nrent = 4\nrent² 2\nrent²");
        QCOMPARE(pad.lines().at(1).toMap().value("result").toString(), QString("25 %"));
        QCOMPARE(pad.lines().at(3).toMap().value("state").toString(), QString("error"));
        QCOMPARE(pad.lines().at(4).toMap().value("result").toString(), QString("16"));
        // A line shown in percent still holds its value for the lines below.
        pad.setText("Anteil = 1/4 in %\nAnteil * 100");
        QCOMPARE(pad.lines().at(0).toMap().value("result").toString(), QString("25 %"));
        QCOMPARE(pad.lines().at(1).toMap().value("result").toString(), QString("25"));
    }

    // Review round 1, leftover of the first round: a name whose line is
    // exactly a percentage keeps acting as one. A use reads as if the
    // percentage had been typed there ("200 € - 15 %"), with FreeText's
    // percent rules; 0.6.4 showed "200 € − 0.15", the first round refused.
    void namedPercentagesActAsTyped() {
        Notepad pad(m_dir.filePath("none.json"));
        auto results = [&pad](const QString &text) {
            pad.setText(text);
            QStringList out;
            for (const QVariant &l : pad.lines()) {
                const QVariantMap map = l.toMap();
                out << (map.value("state").toString() == "ok" ? map.value("result").toString()
                                                             : map.value("state").toString() + ": " + map.value("message").toString());
            }
            return out;
        };
        QCOMPARE(results("Rabatt = 15 %\nPreis = 200 €\nPreis - Rabatt\n200 € - Rabatt\nPreis + Rabatt\nPreis * Rabatt\n"
                         "Rabatt\nRabatt * 2\nRabatt * Preis\nPreis × (1 − Rabatt)\nPreis / Rabatt\n2 Rabatt\nRabatt²\n"
                         "Rabatt in %\n-Rabatt"),
                 QStringList({"0.15", "200 €", "170 €", "170 €", "230 €", "30 €", "0.15", "0.3", "30 €", "170 €",
                              "1,333.33 €", "0.3", "0.0225", "15 %", "−0.15"}));
        // R3A-3, R3A-4: a permille, an en dash as the minus, a number that
        // starts with its comma and a zero-width space before the sign
        // give below what the same percentage typed in place gives.
        QCOMPARE(results(QString::fromUtf8("Rabatt = 15 ‰\n200 - Rabatt\n200 - 15 ‰\nR2 = –15 %\n200 - R2\nR3 = ,5 %\n200 - R3\n"
                                           "R4 = 15\u200B%\n200 - R4\nR5 = 3 Promille\n1000 - R5")),
                 QStringList({"0.015", "197", "197", "−0.15", "230", "0.005", "199", "0.15", "170", "0.003", "997"}));
        // R3A-7: a plus sign before an exponent with a raised digit, as in
        // 0.6.4; R3A-8: a refusal names the name, not calc's reference.
        QCOMPARE(results("2^+3²\n2^+1²\n2^ +3²\n2^-3²\n2^3²\n1/2 kg 500 g\n1/2² kg 500 g\n10 / 2 kg 500 g"),
                 QStringList({"512", "2", "512", "0.001953125", "512", "1 kg", "750 g", "4 kg^−1"}));
        QCOMPARE(results("Gewicht = 2 kg\n(Gewicht) 1 kg 500 g\n(Gewicht + 1) 1 kg 500 g").mid(1),
                 QStringList({"error: not understood: “(Gewicht) 1 kg 500 g”",
                              "error: not understood: “(Gewicht + 1) 1 kg 500 g”"}));
        // The percent word, a decimal comma, a sign, a trailing '=', any
        // case, a name of several words.
        QCOMPARE(results("MwSt = 19 Prozent\nNetto = 100 €\nNetto + MwSt\nnetto + mwst\nSkonto = 2,5 % =\nNetto - Skonto\n"
                         "Zuschlag = -5 %\nNetto - Zuschlag\nErmäßigter Satz = 7 percent\nNetto + Ermäßigter Satz"),
                 QStringList({"0.19", "100 €", "119 €", "119 €", "0.025", "97.50 €", "−0.05", "105 €", "0.07", "107 €"}));
        // Review round 2, QNP-3: a no-break or narrow no-break space before
        // the percent sign, the percent words, and the "−(15 %)" the ± key
        // writes (a negative percentage) are named percentages too.
        QCOMPARE(results(QString("Rabatt = 15\u00a0%\nPreis = 200 €\nPreis - Rabatt\n200 - Rabatt\n"
                                 "Satz = 15\u202f%\nPreis - Satz\nSatz2 = 15\u2009%\nPreis - Satz2")),
                 QStringList({"0.15", "200 €", "170 €", "170", "0.15", "170 €", "0.15", "170 €"}));
        QCOMPARE(results("Rabatt = 15 Prozent\nPreis = 200 €\nPreis - Rabatt\nR2 = 15 percent\nPreis - R2\n"
                         "R3 = 15 PROZENT\nPreis + R3"),
                 QStringList({"0.15", "200 €", "170 €", "0.15", "170 €", "0.15", "230 €"}));
        QCOMPARE(results("Rabatt = −(15 %)\n200 - Rabatt\nPreis = 200 €\nPreis - Rabatt\nR2 = -(15 %)\nPreis + R2\n"
                         "R3 = −(15\u00a0%)\nPreis - R3\nR4 = −15 %\n200 - R4"),
                 QStringList({"−0.15", "230", "200 €", "230 €", "−0.15", "170 €", "−0.15", "230 €", "−0.15", "230"}));
        // The ± key on such a line writes that form, and it stays a percentage.
        {
            QString text("Rabatt = 15 %\nPreis = 200 €\nPreis - Rabatt");
            pad.setText(text);
            const QVariantMap edit = pad.applyKey("negate", int(QString("Rabatt = 15 %").size()));
            const int start = edit.value("start").toInt();
            text.replace(start, edit.value("end").toInt() - start, edit.value("text").toString());
            QCOMPARE(text.section('\n', 0, 0), QString("Rabatt = −(15 %)"));
            pad.setText(text);
            QCOMPARE(pad.lines().at(2).toMap().value("result").toString(), QString("230 €"));
        }
        // Controls: a positive percentage in parentheses, or one with more
        // around it, stays a plain value.
        QCOMPARE(results("Anteil = (15 %)\nPreis = 200 €\nPreis - Anteil\nFaktor = −(15 %) + 1\nPreis * Faktor\n"
                         "Preis - Faktor"),
                 QStringList({"0.15", "200 €", "error: Cannot add 200 € and −0.15", "0.85", "170 €",
                              "error: Cannot add 200 € and −0.85"}));
        // A percentage that FreeText would ask about when typed again
        // (12.345) is used as the value calculated, without a question.
        QCOMPARE(results("Satz = 12,3450 %\nPreis = 1000 €\nPreis - Satz"),
                 QStringList({"0.12345", "1,000 €", "876.55 €"}));
        // A change of the percentage reaches the lines below.
        QCOMPARE(results("Rabatt = 20 %\nPreis = 200 €\nPreis - Rabatt"), QStringList({"0.2", "200 €", "160 €"}));
        // Controls: a name whose line is more than a percentage stays its
        // value, and a sum that cannot be added is refused, never shown
        // as "200 € − 30".
        QCOMPARE(results("Anteil = 15 % von 200\nPreis = 200 €\nPreis - Anteil\nAnteil * 2\nQuote = 15 % * 2\nPreis * Quote\n"
                         "Preis - Quote"),
                 QStringList({"30", "200 €", "error: Cannot add 200 € and −30", "60", "0.3", "60 €",
                              "error: Cannot add 200 € and −0.3"}));
        // "read as" shows the name of a value that is not a percentage.
        pad.setText("Rabatt = 15 %\nPreis = 200 €\nPreis - Rabatt");
        QVERIFY(pad.lines().at(2).toMap().value("readAs").toString().startsWith("Preis"));
    }

    // G47: a line that stops half-way shows the complete part, pale.
    void halfTypedLinesArePartial_data() {
        QTest::addColumn<QString>("input");
        QTest::addColumn<QString>("expected");
        QTest::newRow("plus") << "5 +" << "5";
        QTest::newRow("times") << "5 ×" << "5";
        QTest::newRow("open paren") << "(3 + 4" << "7";
        QTest::newRow("conversion") << "5 kg in" << "5 kg";
        QTest::newRow("nach") << "5 kg nach" << "5 kg";
        QTest::newRow("percent of") << "19 % von" << "0.19";
        QTest::newRow("root") << "2 + Wurzel aus" << "2";
        QTest::newRow("mod") << "10 mod" << "10";
        QTest::newRow("square root of") << "2 + square root of" << "2";
        QTest::newRow("name") << "Miete =" << "";
    }

    void halfTypedLinesArePartial() {
        QFETCH(QString, input);
        QFETCH(QString, expected);
        const QVariantMap map = line(input);
        QCOMPARE(map.value("state").toString(), QString("partial"));
        QCOMPARE(map.value("result").toString(), expected);
    }

    // G45: names of earlier lines.
    void namesOfEarlierLines() {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText("Miete = 850\nMiete × 12\nNebenkosten pro Monat = 120\n(Miete + Nebenkosten pro Monat) × 12");
        QCOMPARE(pad.lines().at(0).toMap().value("result").toString(), QString("850"));
        QCOMPARE(pad.lines().at(1).toMap().value("result").toString(), QString("10,200"));
        QCOMPARE(pad.lines().at(3).toMap().value("result").toString(), QString("11,640"));
        QVERIFY(pad.lines().at(1).toMap().value("readAs").toString().contains("Miete"));
        // A change above changes everything below at once.
        pad.setText("Miete = 900\nMiete × 12\nNebenkosten pro Monat = 120\n(Miete + Nebenkosten pro Monat) × 12");
        QCOMPARE(pad.lines().at(1).toMap().value("result").toString(), QString("10,800"));
        QCOMPARE(pad.lines().at(3).toMap().value("result").toString(), QString("12,240"));
        // Case does not matter; a name holds units.
        pad.setText("Strecke = 5 km\nstrecke in m\nSTRECKE / 2 h");
        QCOMPARE(pad.lines().at(1).toMap().value("result").toString(), QString("5,000 m"));
        QCOMPARE(pad.lines().at(2).toMap().value("result").toString(), QString("2.5 km/h"));
        // A name counts only below its line.
        pad.setText("Preis × 2\nPreis = 3");
        QCOMPARE(pad.lines().at(0).toMap().value("state").toString(), QString("error"));
        // A name whose line fails gives no number below.
        pad.setText("Preis = 3 Brot\nPreis × 2");
        QCOMPARE(pad.lines().at(1).toMap().value("state").toString(), QString("error"));
        QVERIFY(pad.lines().at(1).toMap().value("message").toString().contains("Preis"));
        // Redefining: the later definition holds for the lines below it.
        pad.setText("a = 2\na × 10\na = 5\na × 10");
        QCOMPARE(pad.lines().at(1).toMap().value("result").toString(), QString("20"));
        QCOMPARE(pad.lines().at(3).toMap().value("result").toString(), QString("50"));
        // Exact: 1/3 kept, not 16 digits.
        pad.setText("drittel = 1/3\ndrittel × 3");
        QCOMPARE(pad.lines().at(1).toMap().value("result").toString(), QString("1"));
        // Review findings: ':' with a space before it divides; a partial or
        // emptied named line gives no number below; a name that is a word
        // calc reads is refused; x² works on a name.
        pad.setText("Miete = 850\nMiete : 2\npi : 2");
        QCOMPARE(pad.lines().at(1).toMap().value("result").toString(), QString("425"));
        QCOMPARE(pad.lines().at(2).toMap().value("result").toString(), QString("1.570796326794897"));
        pad.setText("a = 5\nb = a + 1");
        pad.setText("a =\nb = a + 1");
        pad.setText("a =\nb = a + 10");
        QCOMPARE(pad.lines().at(1).toMap().value("state").toString(), QString("error"));
        QVERIFY(pad.lines().at(1).toMap().value("result").toString().isEmpty());
        pad.setText("a = 5 +\na × 2");
        QCOMPARE(pad.lines().at(1).toMap().value("state").toString(), QString("error"));
        pad.setText("in = 3\n5 km in m\nh = 8\n5 h + 1 h");
        QCOMPARE(pad.lines().at(0).toMap().value("state").toString(), QString("error"));
        QCOMPARE(pad.lines().at(1).toMap().value("result").toString(), QString("5,000 m"));
        QCOMPARE(pad.lines().at(3).toMap().value("result").toString(), QString("6 h"));
        pad.setText("Miete = 850\nMiete²");
        QCOMPARE(pad.lines().at(1).toMap().value("result").toString(), QString("722,500"));
        pad.setText("a = 5 km\na in");
        QCOMPARE(pad.lines().at(1).toMap().value("state").toString(), QString("partial"));
        QCOMPARE(pad.lines().at(1).toMap().value("result").toString(), QString("5 km"));
        // Many names: "read as" shows the right one (zzcalcref1 vs zzcalcref10).
        QStringList many;
        for (int i = 0; i < 12; ++i)
            many << QString("n%1 = %2").arg(QChar('a' + i)).arg(i);
        many << "na + nk";
        pad.setText(many.join('\n'));
        QCOMPARE(pad.lines().at(12).toMap().value("result").toString(), QString("10"));
        QCOMPARE(pad.lines().at(12).toMap().value("readAs").toString(), QString("na + nk"));
        // Labels and comments.
        pad.setText("Strom: 45 + 12 # April\nEinkauf");
        QCOMPARE(pad.lines().at(0).toMap().value("result").toString(), QString("57"));
        QCOMPARE(pad.lines().at(1).toMap().value("state").toString(), QString("note"));
    }

    // Review round 1, RQA-1: a name used twice in every line, built on names
    // that do the same, calculates as fast as plain lines. Before, the typed
    // forms were walked again for every use: the compound-interest sheet
    // gave "Too complex" from year 12 on. Expected values: python's Decimal,
    // 1000 × 1.05^n rounded half up to cents.
    void chainsOfNamesStayFast() {
        const QStringList years = {"1,050", "1,102.50", "1,157.63", "1,215.51", "1,276.28", "1,340.10",
                                   "1,407.10", "1,477.46", "1,551.33", "1,628.89", "1,710.34", "1,795.86",
                                   "1,885.65", "1,979.93", "2,078.93", "2,182.87", "2,292.02", "2,406.62",
                                   "2,526.95", "2,653.30", "2,785.96", "2,925.26", "3,071.52", "3,225.10",
                                   "3,386.35", "3,555.67", "3,733.46", "3,920.13", "4,116.14", "4,321.94"};
        QStringList sheet = {"Start = 1000 €", "Jahr1 = Start + Start * 0,05"};
        for (int i = 2; i <= 30; ++i)
            sheet << QString("Jahr%1 = Jahr%2 + Jahr%2 * 0,05").arg(i).arg(i - 1);
        Notepad pad(m_dir.filePath("none.json"));
        QElapsedTimer timer;
        timer.start();
        pad.setText(sheet.join('\n'));
        const qint64 sheetMs = timer.elapsed();
        for (int i = 1; i <= 30; ++i)
            QCOMPARE(pad.lines().at(i).toMap().value("result").toString(), years.at(i - 1) + " €");

        // Doubling 39 times: 2^39 m = 549,755,813,888 m.
        QStringList doubling = {"Stufe1 = 1 m"};
        for (int i = 2; i <= 40; ++i)
            doubling << QString("Stufe%1 = Stufe%2 + Stufe%2").arg(i).arg(i - 1);
        timer.restart();
        pad.setText(doubling.join('\n'));
        const qint64 doublingMs = timer.elapsed();
        QCOMPARE(pad.lines().at(19).toMap().value("result").toString(), QString("524.288 km"));
        QCOMPARE(pad.lines().at(39).toMap().value("result").toString(), QString("549,755,813.888 km"));

        // Three uses per line, then one line with 60 uses: 3^8 × 60 m.
        QStringList three = {"Ebene1 = 1 m"};
        for (int i = 2; i <= 9; ++i)
            three << QString("Ebene%1 = Ebene%2 + Ebene%2 + Ebene%2").arg(i).arg(i - 1);
        QStringList uses;
        for (int i = 0; i < 60; ++i)
            uses << "Ebene9";
        three << uses.join(" + ");
        timer.restart();
        pad.setText(three.join('\n'));
        const qint64 threeMs = timer.elapsed();
        QCOMPARE(pad.lines().at(9).toMap().value("result").toString(), QString("393.66 km"));
        qInfo("31-line sheet %lld ms, 40 doublings %lld ms, 60 uses %lld ms", sheetMs, doublingMs, threeMs);
        // A few milliseconds a line; generous for a busy machine, far below
        // what walking every use took (seconds, then "Too complex").
        QVERIFY2(sheetMs < 3000, qPrintable(QString::number(sheetMs)));
        QVERIFY2(doublingMs < 3000, qPrintable(QString::number(doublingMs)));
        QVERIFY2(threeMs < 2000, qPrintable(QString::number(threeMs)));

        // What is remembered of each name is replaced, never added to: the
        // same sheet calculated again with other values holds no more.
        pad.setText(sheet.join('\n'));
        const int held = Qalc::instance().typedFormsHeld();
        for (int round = 2; round < 12; ++round) {
            sheet[0] = QString("Start = %1 €").arg(round * 1000);
            pad.setText(sheet.join('\n'));
        }
        QCOMPARE(pad.lines().at(30).toMap().value("result").toString(), QString("47,541.37 €"));
        QCOMPARE(Qalc::instance().typedFormsHeld(), held);
    }

    // Review round 1, RQA-2, and round 2, QQA-1: names of temperatures. A
    // difference of two temperatures is kelvins. Only a line typed as one
    // temperature changed by kelvins is shown in its scale; its name holds
    // what 0.6.4 held (298.15 K), so differences built on it stay kelvins
    // (python: 25 − 20 = 5). Lines with names are as 0.6.4 had them.
    void temperatureNames() {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText("Innen = 21 °C\nAussen = 5 °C\nInnen - Aussen + 2 K\nInnen - 3 K - Aussen\nTs = 20 °C + 5 K\nTs\n"
                    "Innen + 2 K\nTs - 20 °C\nT = -300 °C\nT in K\nTs - 20 °C in K\nD = Ts - 20 °C\nD in K\nD + 1 K\n"
                    "Ts * 2\nInnen - 300 K\nInnen - Aussen - 20 K in K");
        auto result = [&pad](int i) { return pad.lines().at(i).toMap().value("result").toString(); };
        QCOMPARE(result(2), QString("18 K"));
        QCOMPARE(result(3), QString("13 K"));
        QCOMPARE(result(4), QString("25 °C"));
        QCOMPARE(result(5), QString("298.15 K"));
        QCOMPARE(result(6), QString("296.15 K"));
        QCOMPARE(result(7), QString("5 K"));
        QCOMPARE(pad.lines().at(9).toMap().value("message").toString(), QString("Below absolute zero"));
        QCOMPARE(result(10), QString("5 K"));
        QCOMPARE(result(11), QString("5 K"));
        QCOMPARE(result(12), QString("5 K"));
        QCOMPARE(result(13), QString("6 K"));
        // Since 0.8.1 refused: counted from absolute zero (was 596.3 K).
        QCOMPARE(result(14), QString());
        QCOMPARE(pad.lines().at(14).toMap().value("message").toString(),
                 QString("Temperatures cannot be added together, only kelvins to one"));
        QCOMPARE(result(15), QString("−5.85 K"));
        QCOMPARE(result(16), QString("−4 K"));
    }

    // Review round 2: names calculate like the amounts typed into them, and
    // a forced prefix stays out of what a name holds (TSH-4: python 3.29 /
    // 0.75 = 4.3867 €/kg); a rate of one kind times an amount (TSH-3: 24 ×
    // 15 = 360 mg); U / I in ohms (TSH-5); a period from a frequency (TEN-1:
    // 1 / 50 = 0.02 s, × 1000 Hz = 20); power from kinetic energy (TSH-6).
    void namesAsTyped() {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText("Preis = 3,29 €\nPackung = 750 g\nPreis / Packung\nP2 = 3 €\nG2 = 500 g\nP2 / G2\nPackung\n"
                    "Körpergewicht = 24 kg\nDosis pro kg = 15 mg/kg\nKörpergewicht * Dosis pro kg\nU = 230 V\nI = 10 A\n"
                    "U / I\nf = 50 Hz\nT = 1 / f\nT in s\nT * 1 kHz\nmass = 1200 kg\nv1 = 100 km/h\n"
                    "energy = 0,5 * mass * v1^2\nenergy / 8 s");
        auto result = [&pad](int i) { return pad.lines().at(i).toMap().value("result").toString(); };
        QCOMPARE(result(2), QString("4.386666666666667 €/kg"));
        QCOMPARE(result(5), QString("6 €/kg"));
        QCOMPARE(result(6), QString("750 g"));
        QCOMPARE(result(8), QString("15 mg/kg"));
        QCOMPARE(result(9), QString("360 mg"));
        QCOMPARE(result(12), QString("23 Ω"));
        QCOMPARE(result(14), QString("0.02 s"));
        QCOMPARE(result(15), QString("0.02 s"));
        QCOMPARE(result(16), QString("20"));
        QCOMPARE(result(20), QString("57,870.37037037037 W"));
    }

    // RQA-4: "read as" shows the digits typed; only results have 16.
    void readAsKeepsTypedDigits() {
        const QVariantMap map = line("12345678901234567 - 12345678901234566");
        QCOMPARE(map.value("result").toString(), QString("1"));
        QCOMPARE(map.value("readAs").toString(), QString("12345678901234567 − 12345678901234566"));
        QCOMPARE(line("99999999999999999").value("result").toString(), QString("1e+17"));
        // QQA-9: whatever the length of the number typed.
        QCOMPARE(line("12345678901234567890 - 1").value("readAs").toString(), QString("12345678901234567890 − 1"));
        QCOMPARE(line("1234567890123456789012345 - 1").value("readAs").toString(),
                 QString("1234567890123456789012345 − 1"));
        QCOMPARE(line("0,1234567890123456789 * 1").value("readAs").toString(), QString("0.1234567890123456789 × 1"));
        QCOMPARE(line("3,14159265358979323846 * 2").value("readAs").toString(), QString("3.14159265358979323846 × 2"));
        QCOMPARE(line("0,1 + 0,2").value("readAs").toString(), QString("0.1 + 0.2"));
    }

    // SEN-6, CNP-1: a unit inside an exponent is never a result, however it
    // got there.
    void unitInExponentNeverShown() {
        for (const char *english : {"11.2^m", "2^(m/m * m)", "11.2^m to m", "e^(1 m)"}) {
            const Qalc::Result r = Qalc::instance().evaluate(QString::fromUtf8(english));
            QVERIFY2(!r.ok, qPrintable(QString("%1 -> %2").arg(QLatin1String(english), r.text)));
        }
    }

    // RNP-4: every unit libqalculate gives a default prefix (gram: kilo,
    // are: hecto, darcy and metre of mercury: milli) is shown as typed.
    void unitsWithADefaultPrefixAsTyped() {
        const QList<QPair<const char *, const char *>> cases = {
            {"250 g", "250 g"}, {"5 are", "5 a"}, {"3 darcy", "3 darcy"}, {"2 mHg", "2 mHg"}, {"5 hectare", "5 ha"}};
        for (const auto &c : cases)
            QCOMPARE(Qalc::instance().evaluate(QString::fromUtf8(c.first)).text, QString::fromUtf8(c.second));
    }

    // SDE-7: a typed quotient of units holds through names.
    void typedQuotientsThroughNames() {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText("Arbeitspreis = 0,32 €/kWh\nArbeitspreis\n3500 kWh * Arbeitspreis\nVerbrauch = 6,5 l/100 km\n"
                    "Strecke = 420 km\nStrecke * Verbrauch\nVerbrauch * 100 km");
        auto result = [&pad](int i) { return pad.lines().at(i).toMap().value("result").toString(); };
        QCOMPARE(result(0), QString("0.32 €/kWh"));
        QCOMPARE(result(1), QString("0.32 €/kWh"));
        QCOMPARE(result(2), QString("1,120 €"));
        QCOMPARE(result(3), QString("0.065 L/km"));
        QCOMPARE(result(5), QString("27.3 L"));
        QCOMPARE(result(6), QString("6.5 L"));
    }

    // G50: questions, "this time", "always", forgetting.
    void ambiguousInputAsks() {
        const QString settings = m_dir.filePath("ask.json");
        QFile::remove(settings);
        Notepad pad(settings);
        pad.setText("1,000 + 1\n2,500 × 2");
        QVariantMap first = pad.lines().at(0).toMap();
        QCOMPARE(first.value("state").toString(), QString("question"));
        QVERIFY(first.value("result").toString().isEmpty());
        const QVariantMap q = first.value("questions").toList().constFirst().toMap();
        QCOMPARE(q.value("key").toString(), QString("comma3"));
        QCOMPARE(q.value("options").toStringList(), QStringList({"decimal", "thousands"}));

        // This time: only this line.
        pad.answer(0, "comma3", "thousands", false);
        QCOMPARE(pad.lines().at(0).toMap().value("result").toString(), QString("1,001"));
        QCOMPARE(pad.lines().at(1).toMap().value("state").toString(), QString("question"));
        QVERIFY(!QFile::exists(settings));

        // Always: every line, and the settings file has it.
        pad.answer(1, "comma3", "decimal", true);
        QCOMPARE(pad.lines().at(1).toMap().value("result").toString(), QString("5"));
        QCOMPARE(pad.lines().at(0).toMap().value("result").toString(), QString("1,001")); // this time wins
        QVERIFY(QFile::exists(settings));
        QCOMPARE(QFile(settings).permissions() & (QFileDevice::ReadOther | QFileDevice::ReadGroup), QFileDevice::Permissions());
        const QVariantList remembered = pad.lines().at(1).toMap().value("remembered").toList();
        QCOMPARE(remembered.size(), 1);
        QCOMPARE(remembered.constFirst().toMap().value("key").toString(), QString("comma3"));

        // A new notepad (a restart) knows the answer.
        Notepad again(settings);
        again.setText("1,000 + 1");
        QCOMPARE(again.lines().at(0).toMap().value("result").toString(), QString("2"));
        // Taking it back asks again.
        again.forget("comma3");
        QCOMPARE(again.lines().at(0).toMap().value("state").toString(), QString("question"));
        Notepad third(settings);
        third.setText("1,000 + 1");
        QCOMPARE(third.lines().at(0).toMap().value("state").toString(), QString("question"));
    }

    void ambiguousWordsAsk() {
        const QString settings = m_dir.filePath("words.json");
        Notepad pad(settings);
        pad.setText("3 Pfund in kg\n1.000 + 1\n10 kb in B\n5 Mb in kB");
        QStringList keys;
        for (const QVariant &l : pad.lines())
            keys << l.toMap().value("questions").toList().value(0).toMap().value("key").toString();
        QCOMPARE(keys, QStringList({"pfund", "dot3", "bits:kb", "bits:mb"}));
        pad.answer(0, "pfund", "pfund_de", false);
        QCOMPARE(pad.lines().at(0).toMap().value("result").toString(), QString("1.5 kg"));
        pad.answer(0, "pfund", "lb", false);
        QCOMPARE(pad.lines().at(0).toMap().value("result").toString(), QString("1.36077711 kg"));
        pad.answer(1, "dot3", "thousands", false);
        QCOMPARE(pad.lines().at(1).toMap().value("result").toString(), QString("1,001"));
        pad.answer(2, "bits:kb", "kbit", false);
        QCOMPARE(pad.lines().at(2).toMap().value("result").toString(), QString("1,250 B"));
        pad.answer(3, "bits:mb", "MB", false);
        QCOMPARE(pad.lines().at(3).toMap().value("result").toString(), QString("5,000 kB"));
        // An ambiguous number with an exponent asks too.
        pad.setText("1,000e3");
        QCOMPARE(pad.lines().at(0).toMap().value("state").toString(), QString("question"));
        pad.answer(0, "comma3", "thousands", false);
        QCOMPARE(pad.lines().at(0).toMap().value("result").toString(), QString("1,000,000"));
        // Unambiguous spellings never ask.
        pad.setText("1 KB in B\n2 MB in kB\n0,500 + 1\n1234,567 + 1\n12,5 + 1");
        for (const QVariant &l : pad.lines())
            QCOMPARE(l.toMap().value("state").toString(), QString("ok"));
    }

    // G51: what the keys do to the text.
    void keysEditTheCursorLine() {
        Notepad pad(m_dir.filePath("none.json"));
        auto apply = [&](const QString &command, int cursor, int selStart = -1, int selEnd = -1) {
            const QVariantMap r = pad.applyKey(command, cursor, selStart, selEnd);
            if (r.isEmpty())
                return cursor;
            QString text = pad.text();
            text.replace(r.value("start").toInt(), r.value("end").toInt() - r.value("start").toInt(), r.value("text").toString());
            pad.setText(text);
            return r.value("cursor").toInt();
        };
        int c = 0;
        for (const char *k : {"1", "2", "+", "3", "*", "4"})
            c = apply(k, c);
        QCOMPARE(pad.text(), QString("12 + 3 × 4"));
        QCOMPARE(pad.lines().at(0).toMap().value("result").toString(), QString("24"));
        c = apply("back", c);
        c = apply("back", c);
        QCOMPARE(pad.text(), QString("12 + 3"));
        c = apply("=", 2);
        QCOMPARE(pad.text(), QString("12 + 3\n"));
        QCOMPARE(c, 7);
        for (const char *k : {"9", "/", "2"})
            c = apply(k, c);
        QCOMPARE(pad.lines().at(1).toMap().value("result").toString(), QString("4.5"));
        c = apply("sqrt", c);
        QCOMPARE(pad.text(), QString("12 + 3\n√(9 ÷ 2)"));
        c = apply("negate", c);
        QCOMPARE(pad.text(), QString("12 + 3\n−(√(9 ÷ 2))"));
        c = apply("negate", c);
        QCOMPARE(pad.text(), QString("12 + 3\n√(9 ÷ 2)"));
        c = apply("CE", c);
        QCOMPARE(pad.text(), QString("12 + 3\n"));
        c = apply("7", c);
        c = apply("square", c);
        QCOMPARE(pad.text(), QString("12 + 3\n7²"));
        QCOMPARE(pad.lines().at(1).toMap().value("result").toString(), QString("49"));
        c = apply("inverse", c);
        QCOMPARE(pad.text(), QString("12 + 3\n1 ÷ (7²)"));
        // ± takes away only a "−(…)" that wraps the whole line.
        pad.setText("−(1 + 2) + (3 + 4)");
        apply("negate", 3);
        QCOMPARE(pad.text(), QString("−(−(1 + 2) + (3 + 4))"));
        // x² on a negative number keeps the sign inside.
        pad.setText("−5");
        apply("square", 2);
        QCOMPARE(pad.text(), QString("(−5)²"));
        QCOMPARE(pad.lines().at(0).toMap().value("result").toString(), QString("25"));
        pad.setText("12 + 3\n1 ÷ (7²)");
        c = apply("negate", 2);
        QCOMPARE(pad.text(), QString("12 + 3\n1 ÷ (7²)").replace(0, 6, "−(12 + 3)"));
        // A name keeps its place: the keys work on what is calculated.
        pad.setText("Miete = 850");
        apply("negate", 11);
        QCOMPARE(pad.text(), QString("Miete = −850"));
        // A selection is replaced; C clears everything.
        pad.setText("123");
        apply("5", 0, 1, 3);
        QCOMPARE(pad.text(), QString("15"));
        apply("C", 1);
        QCOMPARE(pad.text(), QString());
        QVERIFY(pad.applyKey("back", 0).isEmpty());
    }

    // NPEN-10: on a conversion line the keys work on the amount before the
    // conversion word, on a line ending in '=' on the calculation before
    // it; the line stays one calc reads.
    void keysOnConversionsAndEquals() {
        Notepad pad(m_dir.filePath("none.json"));
        // The key at the end of the line; the text after it and its result.
        auto key = [&](const QString &text, const QString &command) {
            pad.setText(text);
            const QVariantMap r = pad.applyKey(command, int(text.size()));
            if (r.isEmpty())
                return QPair<QString, QString>(text, QStringLiteral("(nothing)"));
            QString changed = text;
            changed.replace(r.value("start").toInt(), r.value("end").toInt() - r.value("start").toInt(), r.value("text").toString());
            pad.setText(changed);
            const QVariantMap map = pad.lines().constLast().toMap();
            return QPair<QString, QString>(changed, map.value("state").toString() == "ok" ? map.value("result").toString()
                                                                                         : map.value("message").toString());
        };
        using P = QPair<QString, QString>;
        QCOMPARE(key("5 kg in lb", "negate"), P("−(5 kg) in lb", "−11.02311310924388 lb"));
        QCOMPARE(key("−(5 kg) in lb", "negate"), P("5 kg in lb", "11.02311310924388 lb"));
        QCOMPARE(key("5 kg in lb", "square"), P("(5 kg)² in lb", "121.5090226191843 lb²"));
        QCOMPARE(key("5 kg in lb", "inverse"), P("1 ÷ (5 kg) in lb", "0.090718474 lb^−1"));
        // KNP-5: the root of an area is no area, so the key does not apply.
        QCOMPARE(key("100 m² in cm²", "sqrt"), P("100 m² in cm²", "(nothing)"));
        QCOMPARE(key("5 in in cm", "negate"), P("−(5 in) in cm", "−12.7 cm"));
        QCOMPARE(key("0,25 in %", "negate"), P("−0,25 in %", "−25 %"));
        QCOMPARE(key("Weg = 5 km to m", "negate"), P("Weg = −(5 km) to m", "−5,000 m"));
        QCOMPARE(key("5 + 3 =", "negate"), P("−(5 + 3) =", "−8"));
        QCOMPARE(key("5 + 3 =", "square"), P("(5 + 3)² =", "64"));
        QCOMPARE(key("5 + 3 =", "inverse"), P("1 ÷ (5 + 3) =", "0.125"));
        QCOMPARE(key("16 =", "sqrt"), P("√16 =", "4"));
        QCOMPARE(key("total = 5 + 3 =", "negate"), P("total = −(5 + 3) =", "−8"));
        // A key that would leave a line calc cannot read does nothing.
        QCOMPARE(key("3 kg in %", "square"), P("3 kg in %", "(nothing)"));
        // Controls: lines without a conversion or '=' as before.
        QCOMPARE(key("5 kg", "negate"), P("−(5 kg)", "−5 kg"));
        QCOMPARE(key("12 + 3", "negate"), P("−(12 + 3)", "−15"));
        QCOMPARE(key("Miete in Berlin = 5\nMiete in Berlin × 2", "negate").first,
                 QString("Miete in Berlin = 5\n−(Miete in Berlin × 2)"));

        // Review round 1, RNP-2: the conversion word is found as the line is
        // calculated, with the names taken out. "Gewicht in kg / Tag" is the
        // name divided by a day, no conversion, so the keys act on all of it
        // (as in 0.6.4): 1/(80 kg/d), not 1/(80 kg)/d.
        const QString weight = "Gewicht in kg = 80 kg\n";
        QCOMPARE(key(weight + "Gewicht in kg / Tag", "inverse"),
                 P(weight + "1 ÷ (Gewicht in kg / Tag)", "0.0125 d/kg"));
        // (√(80 kg/d) has no plain result, so there the key does nothing.)
        QCOMPARE(key(weight + "Gewicht in kg / Tag", "sqrt"), P(weight + "Gewicht in kg / Tag", "(nothing)"));
        QCOMPARE(key(weight + "Gewicht in kg / Tag", "negate"), P(weight + "−(Gewicht in kg / Tag)", "−80 kg/d"));
        QCOMPARE(key(weight + "Gewicht in kg / Tag", "square"), P(weight + "(Gewicht in kg / Tag)²", "6,400 kg²/d²"));
        // Controls: a real conversion after such a name is still one, and
        // the key acts on the amount before it.
        QCOMPARE(key(weight + "Gewicht in kg in lb", "negate"),
                 P(weight + "−(Gewicht in kg) in lb", "−176.3698097479021 lb"));
        QCOMPARE(key("Weg = 5 km\nWeg in m", "negate"), P("Weg = 5 km\n−Weg in m", "−5,000 m"));
        QCOMPARE(key("Weg = 5 km\n2 × Weg in m", "negate"), P("Weg = 5 km\n−(2 × Weg) in m", "−10,000 m"));
        // A named percentage stands for more characters than its name: the
        // conversion word is still found in the typed line.
        QCOMPARE(key("Anteil = 50 %\nWeg = 4 km\nWeg - Anteil in m", "negate"),
                 P("Anteil = 50 %\nWeg = 4 km\n−(Weg - Anteil) in m", "−2,000 m"));
    }

    // NPEN-1: a name that differs from a unit only in case is still a name
    // where it is typed in its own spelling, and the unit stays the unit.
    void namesKeepUnitsTheirMeaning() {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText("w = 3\n2 W\nG = 2\n500 g in kg\nT = 9\n2 t in kg\nM = 5\n3 m\nS = 10\n30 s\nLb = 3\n2 lb\n"
                    "M * 2\nw * 2\nS + T");
        QStringList results;
        for (const QVariant &l : pad.lines())
            results << l.toMap().value("result").toString();
        QCOMPARE(results, QStringList({"3", "2 W", "2", "0.5 kg", "9", "2,000 kg", "5", "3 m", "10", "30 s", "3",
                                       "2 lb", "10", "6", "19"}));
        // Names spelled like a word calc reads, in any case where the word
        // is read in any case, are refused as before.
        for (const char *name : {"m", "kg", "W", "in", "Meter", "kb", "Kb", "MB", "Pfund", "pfd"}) {
            pad.setText(QString("%1 = 3").arg(name));
            const QVariantMap map = pad.lines().constFirst().toMap();
            QVERIFY2(map.value("state").toString() == "error", name);
            QVERIFY2(map.value("message").toString().contains("calc reads itself"), name);
        }
        // "kb" asks again, the name could not take it.
        pad.setText("kb = 3\n2 kb");
        QCOMPARE(pad.lines().at(1).toMap().value("state").toString(), QString("question"));
        // A name whose line failed does not stop the unit below.
        pad.setText("w = 3 Brot\n2 W\nw * 2");
        QCOMPARE(pad.lines().at(1).toMap().value("result").toString(), QString("2 W"));
        QCOMPARE(pad.lines().at(2).toMap().value("state").toString(), QString("error"));
        // "read as" names the name, not the unit.
        pad.setText("M = 5\nM * 2 m");
        QCOMPARE(pad.lines().at(1).toMap().value("result").toString(), QString("10 m"));
        QVERIFY(pad.lines().at(1).toMap().value("readAs").toString().startsWith("M "));
    }

    // Review round 1, RFT-5, RNP-3, CNP-11, SDE-2: a notepad written with
    // 0.6.4 keeps its numbers. A word calc reads only since then may name a
    // line again, and below that line the name holds, as in 0.6.4 (the
    // results are 0.6.4's, line by line). Words calc read in 0.6.4 already
    // stay refused as names.
    void namesNewAfter064() {
        Notepad pad(m_dir.filePath("none.json"));
        auto results = [&pad]() {
            QStringList list;
            for (const QVariant &l : pad.lines()) {
                const QVariantMap map = l.toMap();
                list << (map.value("state").toString() == "ok" ? map.value("result").toString()
                                                               : map.value("state").toString());
            }
            return list;
        };
        pad.setText("Karte = 300 €\nBar = 200 €\nKarte + Bar\nBar * 2\nPromille = 0,8\nPromille * 2\nN = 12\n"
                    "100 € / N\nN * 2\nn = 3\n5 N\n2 * N");
        QCOMPARE(results(), QStringList({"300 €", "200 €", "500 €", "400 €", "0.8", "1.6", "12", "8.33 €", "24", "3",
                                         "15", "6"}));
        pad.setText("qm = 80\nqm * 12 €\nDM = 100\nDM * 2\ncup = 4\ncup * 3\nAh = 2\nAh * 3\nhp = 7\nhp * 2\n"
                    "au = 3\nau + 1\nmod = 5\nmod + 1\nMio = 5\nMio * 2\nTausend = 2\nTausend + 1\nsquared = 3\n"
                    "squared * 2\nBit = 8\nBit * 2\nstone = 6\nstone + 1\nZentner = 9\nZentner / 3");
        QCOMPARE(results(), QStringList({"80", "960 €", "100", "200", "4", "12", "2", "6", "7", "14", "3", "4", "5", "6",
                                         "5", "10", "2", "3", "3", "6", "8", "16", "6", "7", "9", "3"}));
        // Above the definition, and without one, the word is calc's.
        pad.setText("5 N\nN = 2\n5 N\n2 Bar in hPa");
        QCOMPARE(results(), QStringList({"5 N", "2", "10", "2,000 hPa"}));
        // Words calc read in 0.6.4 already stay refused, and keep their
        // meaning below behind a number; bare they get a hint instead of a
        // number (refusedNamesUsedBelow).
        pad.setText("kg = 5\nkg * 2\nbar = 3\n2 bar\nbit = 4\nStunden = 2\nLiter = 2\nm = 1\nh = 8");
        const QStringList refused = results();
        for (const int i : {0, 2, 4, 5, 6, 7, 8})
            QVERIFY2(refused.at(i) == "error", qPrintable(QString::number(i) + ": " + refused.at(i)));
        QCOMPARE(refused.at(1), QString("error"));
        QCOMPARE(refused.at(3), QString("2 bar"));
    }

    // Review round 2, TSH-1, TSH-2: every name of several words is a name,
    // as in 0.6.4, and used where 0.6.4 used it (the results are 0.6.4's,
    // line by line). NPEN-12: where such a name made of calc's own words,
    // or beginning or ending with a joining word, stands right after an
    // amount, the line could mean calc's words ("50 km per day"): refused.
    void namesOfSeveralWords() {
        Notepad pad(m_dir.filePath("none.json"));
        auto results = [&pad]() {
            QStringList list;
            for (const QVariant &l : pad.lines()) {
                const QVariantMap map = l.toMap();
                list << (map.value("state").toString() == "ok" ? map.value("result").toString()
                                                               : map.value("state").toString());
            }
            return list;
        };
        for (const char *name : {"per day", "in cm", "to m", "km h", "light year", "divided by", "Kosten in",
                                 "in Berlin", "Anteil von", "Pfund Sterling", "Stunden pro Woche", "pro Kopf"}) {
            pad.setText(QString("%1 = 3\n%1 * 2").arg(name));
            QCOMPARE(results(), QStringList({"3", "6"}));
            QCOMPARE(pad.lines().constFirst().toMap().value("name").toString(), QString(name));
        }
        pad.setText("Stunden pro Woche = 40\nStunden pro Woche * 15 €");
        QCOMPARE(results(), QStringList({"40", "600 €"}));
        pad.setText("hours per week = 40\nworkdays = 5\nhours per week / workdays");
        QCOMPARE(results(), QStringList({"40", "5", "8"}));
        pad.setText("Liter pro Tag = 120 l\nPersonen = 3\nJahresverbrauch = Liter pro Tag * Personen * 365\n"
                    "Jahresverbrauch in m³");
        QCOMPARE(results(), QStringList({"120 L", "3", "131,400 L", "131.4 m³"}));
        pad.setText("mg pro kg = 10\nDosis = mg pro kg * 18");
        QCOMPARE(results(), QStringList({"10", "180"}));
        pad.setText("kWh pro Jahr = 3500\nkWh pro Jahr * 0,30 €");
        QCOMPARE(results(), QStringList({"3,500", "1,050 €"}));
        pad.setText("Euro pro Monat = 300\nEuro pro Monat * 12\nkm pro Tag = 40\nkm pro Tag * 220\nm pro s = 3\n"
                    "m pro s * 10");
        QCOMPARE(results(), QStringList({"300", "3,600", "40", "8,800", "3", "30"}));
        pad.setText("Summe = 1289 €\npro Kopf = Summe / 4\nPro Tag = Summe / 7\npro Person = 25 €\npro Person * 4\n"
                    "Netto = 840 €\nNach Rabatt = Netto - 15 %\nBohnen = 1 kg\npro Tasse = 8 g");
        QCOMPARE(results(), QStringList({"1,289 €", "322.25 €", "184.14 €", "25 €", "100 €", "840 €", "714 €", "1 kg",
                                         "8 g"}));
        // Names with a word of their own stay names.
        pad.setText("Nebenkosten pro Monat = 120\nMiete in Berlin = 900\nZins in Prozent = 3\n"
                    "Nebenkosten pro Monat + Miete in Berlin + Zins in Prozent");
        QCOMPARE(pad.lines().at(3).toMap().value("result").toString(), QString("1,023"));
        // Right after an amount: the line says that the words are a name.
        pad.setText("per day = 3\n50 km per day\nin cm = 7\n5 m in cm\nkm h = 10\n100 km h\nkm pro Tag = 40\n"
                    "50 km pro Tag\npro Kopf = 4\n1000 € pro Kopf\n1000 € * pro Kopf\npro Kopf * 1000 €\n"
                    "Nebenkosten pro Monat = 120\n2 Nebenkosten pro Monat");
        const QStringList guarded = results();
        QCOMPARE(guarded, QStringList({"3", "error", "7", "error", "10", "error", "40", "error", "4", "error",
                                       "4,000 €", "4,000 €", "120", "240"}));
        QCOMPARE(pad.lines().at(1).toMap().value("message").toString(),
                 QString("“per day” is a name here: write × before it or rename the line"));
        QCOMPARE(pad.lines().at(7).toMap().value("message").toString(),
                 QString("“km pro Tag” is a name here: write × before it or rename the line"));
        QCOMPARE(pad.lines().at(9).toMap().value("message").toString(),
                 QString("“pro Kopf” is a name here: write × before it or rename the line"));
        // Above the definition the words are calc's.
        pad.setText("50 km per day\nper day = 3");
        QCOMPARE(results(), QStringList({"50 km/d", "3"}));
    }

    // NPEN-16: a trailing '=' is ignored after a name too; "a = b = c"
    // stays an error.
    void namedLineEndingInEquals() {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText("total = 5 + 3 =\ntotal × 2\n5 + 3 =\na = 2 = 3\nb = 5 + 3 = 8");
        QCOMPARE(pad.lines().at(0).toMap().value("result").toString(), QString("8"));
        QCOMPARE(pad.lines().at(0).toMap().value("name").toString(), QString("total"));
        QCOMPARE(pad.lines().at(1).toMap().value("result").toString(), QString("16"));
        QCOMPARE(pad.lines().at(2).toMap().value("result").toString(), QString("8"));
        QCOMPARE(pad.lines().at(3).toMap().value("state").toString(), QString("error"));
        QCOMPARE(pad.lines().at(4).toMap().value("state").toString(), QString("error"));
        pad.setText("total =");
        QCOMPARE(pad.lines().at(0).toMap().value("state").toString(), QString("partial"));
    }

    // NPEN-2: what calc puts into the notepad from the history or the
    // memory is read back as the same number.
    void historyAndMemoryReadBack() {
        CalcEngine calc;
        Notepad pad(m_dir.filePath("none.json"));
        pad.setCalculator(&calc);
        QSignalSpy inserted(&pad, &Notepad::insertRequested);
        // History entries from notepad lines: the result, inserted alone and
        // after "10 + ", "2 × " and "10 ".
        for (const char *input : {"1e-20 * 3", "2^-80", "-(2^-80)", "2^80", "10^18", "5 - 8", "1/3", "-1/3",
                                  "1234/1000", "1234.5 - 2000", "1e-20 kg * 3", "5 kg - 7 kg", "-2^-80 m",
                                  "1234e-23", "2 kg 500 g", "100 km/h"}) {
            pad.setText(QString::fromUtf8(input));
            const QVariantMap source = pad.lines().constFirst().toMap();
            QVERIFY2(source.value("state").toString() == "ok", input);
            const QString result = source.value("result").toString();
            calc.addNotepadEntry(QString::fromUtf8(input), result, source.value("number").toString());
            inserted.clear();
            QVERIFY(pad.insertHistory(0));
            QCOMPARE(inserted.size(), 1);
            const QString text = inserted.constFirst().constFirst().toString();
            pad.setText(text + "\n10 + " + text + "\n2 × " + text + "\n" + text + " − " + text);
            const QVariantMap alone = pad.lines().at(0).toMap();
            QVERIFY2(alone.value("state").toString() == "ok" && alone.value("result").toString() == result,
                     qPrintable(QString("%1 -> %2 inserted as %3 -> %4 %5").arg(input, result, text,
                         alone.value("result").toString(), alone.value("message").toString())));
            if (!source.value("hasUnit").toBool()) {
                // Against the same text through a name: its sign stays its own.
                pad.setText(QString("v = %1\n10 + v\n2 × v").arg(text) + "\n10 + " + text
                            + "\n2 × " + text);
                QCOMPARE(pad.lines().at(3).toMap().value("result").toString(),
                         pad.lines().at(1).toMap().value("result").toString());
                QCOMPARE(pad.lines().at(4).toMap().value("result").toString(),
                         pad.lines().at(2).toMap().value("result").toString());
            }
        }
        // History entries of the Standard mode and its memory, in Windows'
        // forms ("1.e+18", "-5").
        auto keys = [&](const QStringList &presses) {
            calc.press("C");
            for (const QString &p : presses)
                calc.press(p);
        };
        const QList<QPair<QStringList, QString>> memory = {
            {{"1", "0", "0", "0", "0", "0", "0", "0", "0", "0", "square", "="}, "1e+18"},
            {{"1", "/", "1", "0", "0", "0", "0", "0", "0", "0", "0", "0", "0", "=", "square"}, "1e−20"},
            {{"1", "/", "1", "0", "0", "0", "0", "0", "0", "0", "0", "0", "0", "=", "square", "negate"}, "−1e−20"},
            {{"5", "negate", "="}, "−5"},
            {{"1", "2", "3", "4", "5", "6", "7", "8", "negate", "="}, "−12,345,678"},
            {{"1", ".", "2", "3", "4", "="}, "1.234"},
        };
        for (const auto &m : memory) {
            keys(m.first);
            calc.memoryAction("MS");
            inserted.clear();
            QVERIFY(pad.memoryKey("MR", 0));
            const QString text = inserted.constFirst().constFirst().toString();
            pad.setText(text + "\n10 + " + text);
            QVERIFY2(pad.lines().at(0).toMap().value("result").toString() == m.second,
                     qPrintable(QString("%1 inserted as %2 -> %3 %4").arg(calc.memoryText(0), text,
                         pad.lines().at(0).toMap().value("result").toString(),
                         pad.lines().at(0).toMap().value("message").toString())));
            calc.memoryAction("MC");
        }
        keys({"5", "negate", "-", "3", "="});
        inserted.clear();
        QVERIFY(pad.insertHistory(0));
        QCOMPARE(calc.history().constFirst().toMap().value("result").toString(), QString("-8"));
        pad.setText("10 + " + inserted.constFirst().constFirst().toString());
        QCOMPARE(pad.lines().at(0).toMap().value("result").toString(), QString("2"));
    }

    // NPDE-11: the remembered answer to "Pfund" names the answer chosen.
    void rememberedPfundNamesTheAnswer() {
        const QList<QPair<QString, QString>> answers = {
            {"lb", "Pfund is the pound (453.59 g)"},
            {"pfund_de", "Pfund is 500 g"},
            {"GBP", "Pfund is pound sterling (GBP)"},
        };
        for (const auto &a : answers) {
            const QString settings = m_dir.filePath("pfund-" + a.first + ".json");
            QFile::remove(settings);
            Notepad pad(settings);
            pad.setText("2 Pfund\n3 Pfund");
            pad.answer(0, "pfund", a.first, true);
            const QVariantList remembered = pad.lines().at(1).toMap().value("remembered").toList();
            QCOMPARE(remembered.size(), 1);
            QCOMPARE(remembered.constFirst().toMap().value("label").toString(), a.second);
        }
    }

    // ROB-1: the time limit holds for everything libqalculate does for a
    // line, printing too. A result it would print digit for digit for up to
    // a minute (6.8e+150514997) is "Too complex" at once, typed or restored
    // at start; large results that print quickly keep their value.
    // Review round 1, RNP-6, RQA-3, CNP-10, CEN-5: which of the two a line
    // gets depends on the size of its numbers alone, never on how busy the
    // machine is: printable are sizes up to about 1e±100000, which print in
    // about a millisecond; 1e999999 took up to 300 ms on a busy machine.
    void hugeResultsEndInTime() {
        const QStringList huge = {"sqrt(2)^(10^9)", "3^(10^8) m in ft", "2^(10^8) kg", "7^(10^7)",
                                  "sqrt(2)^(10^9) J * 5 h", "1e-2000000", "1e999999 m in mm", "1e999999",
                                  "1e500000 m", "1e999999 m in km", "1e100001", "1e-100001", "2^1000000",
                                  "10^-100001"};
        Notepad pad(m_dir.filePath("none.json"));
        for (const QString &line : huge) {
            QElapsedTimer timer;
            timer.start();
            pad.setText(line);
            const qint64 ms = timer.elapsed();
            const QVariantMap map = pad.lines().constFirst().toMap();
            QVERIFY2(ms < 2000, qPrintable(QString("%1: %2 ms").arg(line).arg(ms)));
            QCOMPARE(map.value("state").toString(), QString("error"));
            QCOMPARE(map.value("message").toString(), QString("Too complex"));
        }
        QElapsedTimer timer;
        timer.start();
        Notepad restored(m_dir.filePath("none.json"));
        restored.restoreState(QJsonObject{{"text", huge.join('\n')}});
        QVERIFY2(timer.elapsed() < 2000 * huge.size(), qPrintable(QString::number(timer.elapsed())));
        for (const QVariant &line : restored.lines())
            QCOMPARE(line.toMap().value("message").toString(), QString("Too complex"));

        const QList<QPair<QString, QString>> kept = {
            {"2^1000", "1.071508607186267e+301"},
            {"2^(10^5)", "9.990020930143845e+30102"},
            {"3^(10^5) m in ft", "4.379827474509191e+47712 ft"},
            {"1e99999", "1e+99999"},
            {"1e100000", "1e+100000"},
            {"1e99999 m", "1e+99999 m"},
            {"1e99999 m in km", "1e+99996 km"},
            {"1e-99999", "1e−99999"},
            {"1e-400", "1e−400"},
        };
        for (const auto &[line, result] : kept) {
            pad.setText(line);
            const QVariantMap map = pad.lines().constFirst().toMap();
            QCOMPARE(map.value("state").toString(), QString("ok"));
            QCOMPARE(map.value("result").toString(), result);
        }
    }

    // NPEN-11: what is calculated in a line is refused beyond 2,000
    // characters at once, instead of being read for seconds; a long
    // comment is no calculation and stays a note.
    void overlongLinesRefusedAtOnce() {
        QStringList terms;
        for (int i = 0; i < 10000; ++i)
            terms << "1";
        // 4,000 terms (15,997 characters): beyond 20,000 characters a line
        // is not read at all (below).
        const QString sum = terms.mid(0, 4000).join(" + ");
        const QString nested = QString(5000, '(') + "1" + QString(5000, ')');
        Notepad pad(m_dir.filePath("none.json"));
        for (const QString &line : {sum, nested, "Summe = " + sum}) {
            QElapsedTimer timer;
            timer.start();
            pad.setText(line);
            const qint64 ms = timer.elapsed();
            QVERIFY2(ms < 1000, qPrintable(QString::number(ms)));
            const QVariantMap map = pad.lines().constFirst().toMap();
            QCOMPARE(map.value("state").toString(), QString("error"));
            QCOMPARE(map.value("message").toString(), QString("Too long: more than 2,000 characters"));
        }
        // The keys do nothing harmful on such a line either.
        QElapsedTimer keys;
        keys.start();
        pad.applyKey("negate", int(pad.text().size()));
        QVERIFY2(keys.elapsed() < 1000, qPrintable(QString::number(keys.elapsed())));

        // Below the limit a line is calculated as always.
        pad.setText(terms.mid(0, 500).join(" + ")); // 1,997 characters
        QCOMPARE(pad.lines().constFirst().toMap().value("result").toString(), QString("500"));
        pad.setText(QString(999, '(') + "1" + QString(999, ')'));
        QCOMPARE(pad.lines().constFirst().toMap().value("result").toString(), QString("1"));
        pad.setText("# " + QString(3000, 'x'));
        QCOMPARE(pad.lines().constFirst().toMap().value("state").toString(), QString("note"));

        // Review round 1, RNP-5: the limit is for what would be calculated.
        // A long line of words without anything to calculate stays a note,
        // as in 0.6.4, however long it is; beyond 20,000 characters a line
        // is a note without being read at all, so a pasted book costs no
        // time.
        QStringList words;
        for (int i = 0; i < 2000; ++i)
            words << "Einkaufsliste fuer das Wochenende mit vielen Dingen";
        for (const int count : {45, 380, 1900}) { // 2,339, 19,759 and 98,799 characters
            const QString prose = words.mid(0, count).join(' ');
            for (const QString &line : {prose, "Liste = " + prose}) {
                QElapsedTimer timer;
                timer.start();
                pad.setText(line);
                const qint64 ms = timer.elapsed();
                QVERIFY2(ms < 1000, qPrintable(QString("%1 characters: %2 ms").arg(line.size()).arg(ms)));
                QCOMPARE(pad.lines().constFirst().toMap().value("state").toString(), QString("note"));
            }
        }
        // A long line that holds something to calculate is still refused.
        pad.setText(words.mid(0, 45).join(' ') + " 5 + 3");
        QCOMPARE(pad.lines().constFirst().toMap().value("message").toString(),
                 QString("Too long: more than 2,000 characters"));
        // Review round 2, QNP-2: decided by its digits alone, never read as
        // a whole. A pasted row of amounts took FreeText 3 s before the
        // refusal, on every edit of the line; a name or a number word
        // without a digit leaves the line a note.
        {
            QString row;
            while (row.size() < 19990)
                row += "5 € ";
            for (const QString &line : {row, "Summe = " + row, row.left(15000), "5,50 € " + row.left(12000)}) {
                QElapsedTimer timer;
                timer.start();
                pad.setText(line);
                const qint64 ms = timer.elapsed();
                QVERIFY2(ms < 300, qPrintable(QString("%1 characters: %2 ms").arg(line.size()).arg(ms)));
                QCOMPARE(pad.lines().constFirst().toMap().value("message").toString(),
                         QString("Too long: more than 2,000 characters"));
            }
        }
        pad.setText("Preis = 5\n" + words.mid(0, 45).join(' ') + " Preis");
        QCOMPARE(pad.lines().at(1).toMap().value("state").toString(), QString("note"));
        pad.setText(words.mid(0, 45).join(' ') + " fünf Euro");
        QCOMPARE(pad.lines().constFirst().toMap().value("state").toString(), QString("note"));
        // Only the part that is calculated counts: digits in a long
        // comment or label do not make a short calculation too long.
        pad.setText("Summe: 5 + 3 # " + words.mid(0, 45).join(" 1 "));
        QCOMPARE(pad.lines().constFirst().toMap().value("result").toString(), QString("8"));
        pad.setText("# 2026 " + words.mid(0, 45).join(' '));
        QCOMPARE(pad.lines().constFirst().toMap().value("state").toString(), QString("note"));
        // A sum beyond the hard limit (10,000 terms, 39,997 characters) is
        // not read at all either.
        {
            QElapsedTimer timer;
            timer.start();
            pad.setText(terms.join(" + "));
            QVERIFY2(timer.elapsed() < 1000, qPrintable(QString::number(timer.elapsed())));
            QCOMPARE(pad.lines().constFirst().toMap().value("state").toString(), QString("note"));
        }
        // Short prose stays a note (control).
        pad.setText("Einkaufsliste fuer das Wochenende");
        QCOMPARE(pad.lines().constFirst().toMap().value("state").toString(), QString("note"));
    }

    // UIQ-5 / NPEN-11: a long notepad full of names is calculated once in
    // well under a second or two, and typing in its first line calculates
    // that line and the lines that use its name, not every line below it.
    // Before: 200 named and 200 plain lines took about 11 s to load and as
    // long again for every key typed in line 1.
    void longNotepadsStayFast() {
        QStringList lines;
        for (int i = 0; i < 100; ++i)
            lines << QString("Posten%1 = %1,50 €").arg(i) << QString("Summe%1 = Posten%1 × 2").arg(i);
        for (int i = 0; i < 200; ++i)
            lines << "12 + 7 * 3";
        Notepad pad(m_dir.filePath("none.json"));
        QElapsedTimer timer;
        timer.start();
        pad.edit(lines.join('\n'), 0);
        const qint64 load = timer.elapsed();
        QCOMPARE(pad.lines().size(), 400);
        QCOMPARE(pad.lines().at(199).toMap().value("result").toString(), QString("199 €"));
        QCOMPARE(pad.lines().at(399).toMap().value("result").toString(), QString("33"));

        qint64 slowest = 0;
        for (int key = 1; key <= 5; ++key) {
            lines[0] = QString("Posten0 = %1,50 €").arg(key);
            timer.restart();
            pad.edit(lines.join('\n'), int(lines.at(0).size()));
            slowest = qMax(slowest, timer.elapsed());
            QCOMPARE(pad.lines().at(1).toMap().value("result").toString(), QString("%1 €").arg(2 * key + 1));
        }
        qInfo("400 lines: loaded in %lld ms, a key in line 1 at most %lld ms", load, slowest);
        QVERIFY2(load < 3000, qPrintable(QString::number(load)));
        QVERIFY2(slowest < 500, qPrintable(QString::number(slowest)));
    }

    // NPEN-11: lines kept from before give exactly what a fresh notepad
    // calculates, through edits that change names, values and answers.
    void keptLinesEqualFreshOnes() {
        QStringList lines = {"a = 5", "b = a × 2", "a = 7", "a + b", "c = a +", "c × 3", "1,000 + 1", "Rent = 850",
                             "Rent × 12", "rent + a", "Bad = 1/0", "Bad + 1", "# note", "Label: 3 + 4", "kaputt blabla",
                             "x y = 3", "x y × 2", "x × 2", "2 kg 500 g", "Total = Rent + b", "Total in %"};
        const QString settings = m_dir.filePath("kept.json");
        QFile::remove(settings);
        Notepad pad(settings);
        auto check = [&](const QString &step) {
            pad.edit(lines.join('\n'), 0);
            Notepad fresh(settings);
            fresh.restoreState(pad.saveState());
            QCOMPARE(fresh.lines().size(), pad.lines().size());
            for (int i = 0; i < pad.lines().size(); ++i)
                QVERIFY2(pad.lines().at(i) == fresh.lines().at(i),
                         qPrintable(QString("%1, line %2 “%3”: %4 vs %5")
                                        .arg(step)
                                        .arg(i)
                                        .arg(lines.value(i), pad.lines().at(i).toMap().value("result").toString(),
                                             fresh.lines().at(i).toMap().value("result").toString())));
        };
        check("start");
        lines[0] = "a = 6";
        check("value changed");
        lines[2] = "a = 7 +";
        check("redefinition broken");
        lines[2] = "A = 8";
        check("redefinition in capitals");
        lines.insert(0, "Rent = 1");
        check("line inserted at the top");
        lines.removeAt(0);
        check("line removed at the top");
        lines[7] = "Rent = 900";
        check("name used further down changed");
        lines.insert(9, "rent = 2");
        check("name redefined in between");
        lines[15] = "x = 4";
        check("shorter name instead of the longer");
        pad.answer(6, "comma3", "thousands", false);
        check("question answered this time");
        lines[6] = "2,000 + 1";
        check("question line changed");
        lines.swapItemsAt(0, 1);
        check("lines swapped");
        lines[0] = "b = 1";
        check("first line renamed");
    }

    // G57: fast enough to calculate while typing.
    void fastEnoughWhileTyping() {
        QStringList inputs;
        for (int i = 0; i < 40; ++i)
            inputs << QString("%1 kg in lb").arg(i) << QString("Wurzel aus %1 + 19 % von 340").arg(i)
                   << QString("%1,5 × 3 hoch 2").arg(i);
        Notepad pad(m_dir.filePath("none.json"));
        QList<qint64> times;
        for (const QString &input : std::as_const(inputs)) {
            QElapsedTimer timer;
            timer.start();
            pad.setText(input);
            times << timer.nsecsElapsed();
        }
        std::sort(times.begin(), times.end());
        const double medianMs = times.at(times.size() / 2) / 1e6;
        qInfo("median per line: %.3f ms, slowest %.3f ms", medianMs, times.last() / 1e6);
        QVERIFY2(medianMs < 5.0, qPrintable(QString::number(medianMs)));
    }

    // The notepad's saved state brings the text and "this time" answers back.
    void stateRoundTrip() {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText("1,000 + 1\ny = 2\ny × 3");
        pad.answer(0, "comma3", "thousands", false);
        const QJsonObject state = pad.saveState();
        Notepad again(m_dir.filePath("none.json"));
        again.restoreState(state);
        QCOMPARE(again.text(), pad.text());
        QCOMPARE(again.lines().at(0).toMap().value("result").toString(), QString("1,001"));
        QCOMPARE(again.lines().at(2).toMap().value("result").toString(), QString("6"));
    }

    // Owner decision: a unit word right behind an amount of money ("45 €
    // Bar", paid in cash) multiplied the two to "45 bar·€"; as in 0.6.4 the
    // line is refused, and the message says what to write. The same for a
    // unit in front of money ("Monat 50 €") and in parentheses. With an
    // operator, as a price per unit and in a conversion everything stays.
    void moneyBesideAUnitIsRefused_data() {
        QTest::addColumn<QString>("input");
        QTest::addColumn<QString>("named"); // the place the message names
        const struct {
            const char *input, *named;
        } rows[] = {
            {"45 € Bar", "45 € Bar"},
            {"45 € bar", "45 € bar"},
            {"45€bar", "45€bar"},
            {"45 € Bar", "45 € Bar"},
            {"5 € cup", "5 € cup"},
            {"5 € cups", "5 € cups"},
            {"5 Euro Tage", "5 Euro Tage"},
            {"5 ct Bar", "5 ct Bar"},
            {"20 € h", "20 € h"},
            {"20€h", "20€h"},
            {"20 € kg", "20 € kg"},
            {"20 € Monat", "20 € Monat"},
            {"20 € Std.", "20 € Std."},
            {"20 € h * 3", "20 € h"},
            {"20 € h/kg", "20 € h"},
            {"2 h * 3 € kg", "3 € kg"},
            {"5 Mio € h", "5 Mio € h"},
            {"1/2 € h", "2 € h"},
            {"√16 € h", "16 € h"},
            {"5 € sq ft", "5 € sq ft"},
            {"5 € kg/kg", "5 € kg"},
            {"5 € 50 ct Bar", "5 € 50 ct Bar"},
            {"€ 20 h", "€ 20 h"},
            {"€20 Bar", "€20 Bar"},
            {"EUR 20 h", "EUR 20 h"},
            {"Karte: 45 € Bar", "45 € Bar"},
            {"(20 €) h", "(20 €) h"},
            {"(5 € + 3 €) kg", "(5 € + 3 €) kg"},
            {"45 € (bar)", "45 € (bar)"},
            {"5 € (2 kg)", "5 € (2 kg)"},
            {"(20 €)(3 h)", "(20 €)(3 h)"},
            {"(20 €) 3 h", "(20 €) 3 h"},
            // A unit in front of money.
            {"3 h €", "3 h €"},
            {"3 m² €", "3 m² €"},
            {"3 m^2 €", "3 m^2 €"},
            {"Monat 50 €", "Monat 50 €"},
            {"Tag 50 €", "Tag 50 €"},
            {"kg 5 €", "kg 5 €"},
            {"Stunden 20 €", "Stunden 20 €"},
            {"h (20 €)", "h (20 €)"},
            {"(3 h) (20 €)", "(3 h) (20 €)"},
            {"(3 h) 20 €", "(3 h) 20 €"},
            // Review F-003: the money divided by a plain number is no price
            // per unit, a plain number between them changes nothing, and
            // money below a fraction line is still money.
            {"Monat 50 € / 2", "Monat 50 €"},
            {"kg 5 € / 2", "kg 5 €"},
            {"Monat 50 € / (2)", "Monat 50 €"},
            {"20 € (1/2) h", "20 € (1/2) h"},
            {"20 € √4 h", "20 € √4 h"},
            {"20 € √(4) h", "20 € √(4) h"},
            {"20 € (2) (3) h", "20 € (2) (3) h"},
            {"h (1/2) 20 €", "h (1/2) 20 €"},
            {"(10 / 2 €) h", "(10 / 2 €) h"},
            {"h (10 / 2 €)", "h (10 / 2 €)"},
            // Re-audit F-017: a fraction line ends at a plus or minus, a
            // price is per the unit before it only, and a constant is a
            // plain number.
            {"(10 € / 2 + 5 €) h", "(10 € / 2 + 5 €) h"},
            {"((10 € / 2) + 5 €) h", "((10 € / 2) + 5 €) h"},
            {"(10 h / 2 + 5 h) 20 €", "(10 h / 2 + 5 h) 20 €"},
            {"(10 h / 2 - 5 h) 20 €", "(10 h / 2 - 5 h) 20 €"},
            {"kg 50 € / h", "kg 50 €"},
            {"kg 50 € / 2 h", "kg 50 €"},
            {"h 50 € / kg", "h 50 €"},
            {"(3 kg) 50 € / h", "(3 kg) 50 €"},
            {"20 € pi h", "20 € pi h"},
            {"20 € (2 pi) h", "20 € (2 pi) h"},
            {"h pi 20 €", "h pi 20 €"},
            // CodeRabbit: a price is per the whole unit of the amount, its
            // power too: an area times a price per length is m·€.
            {"(2 m²) 20 €/m", "(2 m²) 20 €"},
            {"(2 m) 20 €/m²", "(2 m) 20 €"},
            {"(2 m^2) 20 €/m", "(2 m^2) 20 €"},
            {"(2 m²) 20 €/(1 m)", "(2 m²) 20 €"},
            {"(2 m) 20 €/m^(2)", "(2 m) 20 €"},
            {"(2 m) 20 €/m^-1", "(2 m) 20 €"},
        };
        for (const auto &r : rows)
            QTest::newRow(r.input) << QString::fromUtf8(r.input) << QString::fromUtf8(r.named);
    }

    void moneyBesideAUnitIsRefused() {
        QFETCH(QString, input);
        QFETCH(QString, named);
        const QVariantMap map = line(input);
        QCOMPARE(map.value("state").toString(), QString("error"));
        QCOMPARE(map.value("result").toString(), QString());
        QCOMPARE(map.value("message").toString(),
                 QString("“%1”: write × or / between money and unit, or leave the unit out").arg(named));
    }

    // A name that holds money counts as an amount of money.
    void moneyNamesBesideAUnit() {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText("Miete = 850 €\nMiete Bar\nMiete h\nMiete (3 h)\n3 h Miete\nMiete / Monat\nMiete * 2 h\n2 Miete\n"
                    "Lohn = 20 €/h\nLohn h\n3 h Lohn\nZahl = 3\nZahl h\nMiete Zahl\nMiete = 4\nMiete h");
        const QString refused = "“Miete %1”: write × or / between money and unit, or leave the unit out";
        auto map = [&pad](int i) { return pad.lines().at(i).toMap(); };
        QCOMPARE(map(1).value("message").toString(), refused.arg("Bar"));
        QCOMPARE(map(2).value("message").toString(), refused.arg("h"));
        QCOMPARE(map(3).value("message").toString(), refused.arg("(3 h)"));
        // A name behind an amount multiplies, as before.
        QCOMPARE(map(4).value("result").toString(), QString("2,550 h·€"));
        QCOMPARE(map(5).value("result").toString(), QString("850 €/month"));
        QCOMPARE(map(6).value("result").toString(), QString("1,700 h·€"));
        QCOMPARE(map(7).value("result").toString(), QString("1,700 €"));
        QCOMPARE(map(9).value("result").toString(), QString("20 €"));
        QCOMPARE(map(10).value("result").toString(), QString("60 €"));
        QCOMPARE(map(12).value("result").toString(), QString("3 h"));
        QCOMPARE(map(13).value("result").toString(), QString("2,550 €"));
        QCOMPARE(map(15).value("result").toString(), QString("4 h"));
        // The line follows when the name becomes money above it.
        pad.setText(pad.text().replace("Miete = 4", "Miete = 4 €"));
        QCOMPARE(map(15).value("message").toString(), refused.arg("h"));
    }

    void moneyWithAnOperatorStays_data() {
        QTest::addColumn<QString>("input");
        QTest::addColumn<QString>("result");
        const struct {
            const char *input, *result;
        } rows[] = {
            {"20 €/kg", "20 €/kg"},
            {"20 € / kg", "20 €/kg"},
            {"5 € pro Tag", "5 €/d"},
            {"20 € per h", "20 €/h"},
            {"5 € × 3 kg", "15 kg·€"},
            {"5 € * 2 h", "10 h·€"},
            {"5 € x 2 h", "10 h·€"},
            {"5 € mal 2 h", "10 h·€"},
            {"2 h * 5 €", "10 h·€"},
            {"12 €/h", "12 €/h"},
            {"12 €/h 3 h", "36 €"},
            {"12 €/h * 3 h", "36 €"},
            {"12 €/h h", "12 €"},
            {"(2 h) 20 €/h", "40 €"},
            {"(12 €/h) (3 h)", "36 €"},
            {"1 h 30 min (20 €/h)", "30 €"},
            {"1 kg 500 g", "1.5 kg"},
            {"5 € 50 ct", "5.50 €"},
            {"5 €", "5 €"},
            {"€ 20", "20 €"},
            {"EUR 20 + 5 €", "25 €"},
            {"€ 20/kg", "20 €/kg"},
            {"(20 €) / h", "20 €/h"},
            {"(20 €) * h", "20 h·€"},
            // The money cancels: a plain number before the unit.
            {"(10 € / 5 €) h", "2 h"},
            {"(8 h / 4 h) 20 €", "40 €"},
            {"10^2 €", "100 €"},
            {"5 Mio €", "5,000,000 €"},
            {"100 € in ct", "10,000 ct"},
            {"20 % von 50 €", "10 €"},
            {"2 (5 €)", "10 €"},
            {"(5 €) 2", "10 €"},
            // Review F-003: a price per unit stays, divided by a unit only.
            {"20 € / 2", "10 €"},
            {"20 € (1/2)", "10 €"},
            {"(1/2) 20 €", "10 €"},
            {"√4 × 20 €", "40 €"},
            {"(10 / 2) h", "5 h"},
            {"Monat 50 €/Monat", "50 €"},
            {"(2 h) 20 €/(1 h)", "40 €"},
            // Re-audit F-017: what stays.
            {"(2 h) 20 €/min", "2,400 €"},
            {"20 €/kg 3 kg", "60 €"},
            {"(10 € / −2 €) h", "−5 h"},
            {"(10 € / 5 € + 1) h", "3 h"},
            {"20 € pi", "62.83 €"},
            {"(2 pi) 20 €", "125.66 €"},
            // CodeRabbit: the same unit with the same power, or one of its
            // kind.
            {"(2 m²) 20 €/m²", "40 €"},
            {"(2 m × 3 m) 20 €/m²", "120 €"},
            {"(2 h) 20 €/h", "40 €"},
            {"(-2 h) 20 €/h", "−40 €"},
            {"(2 m²) 20 €/cm²", "400,000 €"},
            {"(2 m²) 20 €/m^2", "40 €"},
            {"(2 m²) 20 €/m^(2)", "40 €"},
        };
        for (const auto &r : rows)
            QTest::newRow(r.input) << QString::fromUtf8(r.input) << QString::fromUtf8(r.result);
    }

    void moneyWithAnOperatorStays() {
        QFETCH(QString, input);
        QFETCH(QString, result);
        const QVariantMap map = line(input);
        QCOMPARE(map.value("result").toString(), result);
        QCOMPARE(map.value("state").toString(), QString("ok"));
    }

    // A word that is not understood is named first, as before, so a line of
    // words is still one the AI fallback may be asked about.
    void unknownWordsComeBeforeMoneyAndUnit() {
        QCOMPARE(line("Karte 45 € Bar").value("message").toString(), QString("not understood: “Karte”"));
        QCOMPARE(line("5 € kg Brot").value("message").toString(), QString("not understood: “Brot”"));
    }

    // Owner decision: a raised digit after a space behind another power
    // ("2² ³", "2^3 ²") has no reading calc could be sure of; refused
    // whatever the gap, as "2²³" always was.
    void powersWithAGap_data() {
        QTest::addColumn<QString>("input");
        QTest::addColumn<QString>("result"); // empty: refused
        for (const char *base : {"2²", "2^3", "2 ^ 3", "2^(3)", "2^-3", "2**3", "2 hoch 3", "2^3!", "2^√9", "2^sqrt(9)",
                                 "2^3^2", "(1+2)²", "m * 5 m²", "5 m^2", "9,81 m/s^2", "log 10^3", "sqrt 2²", "10 %²"}) {
            int number = 0;
            for (const char *gap : {" ", "  ", " ", " ", " ", " ", "　", "​", " ⁠"}) {
                ++number;
                for (const char *power : {"²", "³"}) {
                    const QString input = QString::fromUtf8(base) + QString::fromUtf8(gap) + QString::fromUtf8(power);
                    QTest::newRow(qPrintable(QString("%1 gap %2 %3").arg(QString::fromUtf8(base)).arg(number).arg(QString::fromUtf8(power))))
                        << input << QString();
                }
            }
        }
        const struct {
            const char *input, *result;
        } rows[] = {
            {"2²³", ""},
            {"2^3 ²+1", ""},
            {"2² ²²", ""},
            {"5² + 3²", "34"},
            {"5 ² + 3 ²", "34"},
            {"2 ²", "4"},
            {"2 ² ", "4"},
            {"2² ", "4"},
            {"2 ²", "4"},
            {"2 ³ + 1", "9"},
            {"2^3²", "512"},
            {"2^3^2", "512"},
            {"2 ^ 3 ^ 2", "512"},
            {"(2^3) ²", "64"},
            {"(2²) ³", "64"},
            {"2² squared", "16"},
            {"2^3 squared", "64"},
            {"2^3 im Quadrat", "64"},
            {"2²^3", "64"},
            {"2² hoch 3", "64"},
            {"2^3 + 4 ²", "24"},
            {"2^3 * 4 ²", "128"},
            {"5 m ²", "5 m²"},
            {"2^3 m ²", "8 m²"},
            {"2² m ²", "4 m²"},
            {"5 ! ²", "14,400"},
            {"sqrt 16 ²", "16"},
        };
        for (const auto &r : rows)
            QTest::newRow(r.input) << QString::fromUtf8(r.input) << QString::fromUtf8(r.result);
    }

    void powersWithAGap() {
        QFETCH(QString, input);
        QFETCH(QString, result);
        const QVariantMap map = line(input);
        QCOMPARE(map.value("result").toString(), result);
        QCOMPARE(map.value("state").toString(), QString(result.isEmpty() ? "error" : "ok"));
        if (result.isEmpty())
            QVERIFY2(map.value("message").toString().startsWith("not understood: “"), qPrintable(map.value("message").toString()));
    }

    void powersWithAGapOfNames() {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText("n = 3\n2^n ²\n2^n²\nn ²\nn² ³");
        auto map = [&pad](int i) { return pad.lines().at(i).toMap(); };
        QCOMPARE(map(1).value("message").toString(), QString("not understood: “2^n ²”"));
        // The name's place in the line has a gap of its own: not told apart
        // ((2^n)² = 64 was shown, where "2^3²" is 512).
        QCOMPARE(map(2).value("message").toString(), QString("not understood: “2^n²”"));
        QCOMPARE(map(3).value("result").toString(), QString("9"));
        QCOMPARE(map(4).value("message").toString(), QString("not understood: “² ³”"));
    }

    // Owner decision: after a refused name line ("Stunden = 8") a later line
    // that uses the word bare, with no number before it, shows a hint
    // instead of a number: "Stunden × 20 €" was 20 h·€ where 160 € was
    // meant. Only words tried as a name above are affected.
    void refusedNamesUsedBelow_data() {
        QTest::addColumn<QString>("name");  // the line above
        QTest::addColumn<QString>("input");
        QTest::addColumn<QString>("shown"); // a result, or "?word:reading" for the hint
        const struct {
            const char *name, *input, *shown;
        } rows[] = {
            {"Stunden = 8", "Stunden × 20 €", "?Stunden:the unit hour"},
            {"Stunden = 8", "20 € × Stunden", "?Stunden:the unit hour"},
            {"Stunden = 8", "20 €*Stunden", "?Stunden:the unit hour"},
            {"Stunden = 8", "stunden * 20", "?stunden:the unit hour"},
            {"Stunden = 8", "Lohn: Stunden * 20 €", "?Stunden:the unit hour"},
            {"Stunden = 8", "Lohn = Stunden * 20 €", "?Stunden:the unit hour"},
            {"Stunden = 8", "100 / Stunden", "?Stunden:the unit hour"},
            {"Stunden = 8", "160 € / Stunden", "?Stunden:the unit hour"},
            {"Stunden = 8", "160 € durch Stunden", "?Stunden:the unit hour"},
            {"Stunden = 8", "2 h + Stunden", "?Stunden:the unit hour"},
            {"Stunden = 8", "(Stunden + 2 h) * 3", "?Stunden:the unit hour"},
            {"Stunden = 8", "-Stunden * 3", "?Stunden:the unit hour"},
            {"Stunden = 8", "Stunden² * 3", "?Stunden:the unit hour"},
            {"Stunden = 8 h", "Stunden * 2", "?Stunden:the unit hour"},
            {"Stunden = ", "Stunden * 2", "?Stunden:the unit hour"},
            // Before a word that is not understood too: the AI is not asked.
            {"Stunden = 8", "Stunden * 20 Taler", "?Stunden:the unit hour"},
            {"Std = 8", "Std. * 20", "?Std.:the unit hour"},
            {"h = 8", "h * 20 €", "?h:the unit hour"},
            {"kWh = 3500", "kWh * 0,32 €", "?kWh:the unit kilowatt·hour"},
            {"m = 3", "m * 4", "?m:the unit meter"},
            {"e = 5", "e * 2", "?e:the constant e"},
            {"pi = 3", "2 * pi", "?pi:the constant pi"},
            {"Euro = 5", "Euro * 3", "?Euro:the unit euro"},
            // With a number, as a unit: as always.
            {"Stunden = 8", "3 Stunden", "3 h"},
            {"Stunden = 8", "3 Stunden × 20 €", "60 h·€"},
            {"Stunden = 8", "20 € * 3 Stunden", "60 h·€"},
            {"Stunden = 8", "(2 + 1) Stunden", "3 h"},
            {"Stunden = 8", "2² Stunden", "4 h"},
            {"Stunden = 8", "90 min in Stunden", "1.5 h"},
            {"Stunden = 8", "20 € pro Stunden", "20 €/h"},
            {"Stunden = 8", "20 €/Stunden", "20 €/h"},
            {"h = 8", "20 €/h * 3 h", "60 €"},
            {"h = 8", "100 km/h in m/s", "27.77777777777778 m/s"},
            {"h = 8", "5 kW h", "5 kWh"},
            {"m = 3", "5 m^2", "5 m²"},
            {"m = 3", "100 g/(m²)", "100 g/m²"},
            {"m = 3", "9,81 m/s² * 2 kg", "19.62 kg·m/s²"},
            {"pi = 3", "2 pi", "6.283185307179586"},
            {"Euro = 5", "EUR 20 + 3 Euro", "23 €"},
            {"Euro = 5", "Euro 20", "20 €"},
            // Another word, and words that were no refused name.
            {"Stunden = 8", "Minuten * 20", "20 min"},
            {"Stunden: 8", "Stunden * 20", "20 h"},
            {"8 Stunden", "Stunden * 20", "20 h"},
            {"x = 3", "2 x 4", "8"},
            {"in = 3", "5 cm in in", "1.968503937007874 in"},
            {"sin = 3", "sin 30", "0.5"},
            {"mal = 3", "2 mal 4", "8"},
        };
        for (const auto &r : rows)
            QTest::newRow(qPrintable(QString::fromUtf8(r.name) + " | " + QString::fromUtf8(r.input)))
                << QString::fromUtf8(r.name) << QString::fromUtf8(r.input) << QString::fromUtf8(r.shown);
    }

    void refusedNamesUsedBelow() {
        QFETCH(QString, name);
        QFETCH(QString, input);
        QFETCH(QString, shown);
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText(name + "\n" + input);
        const QVariantMap map = pad.lines().at(1).toMap();
        if (shown.startsWith('?')) {
            const QString word = shown.mid(1).section(':', 0, 0), reading = shown.section(':', 1);
            QCOMPARE(map.value("message").toString(),
                     QString("“%1” was not accepted as a name above; it is read as %2").arg(word, reading));
            QCOMPARE(map.value("state").toString(), QString("error"));
            QCOMPARE(map.value("result").toString(), QString());
            return;
        }
        QCOMPARE(map.value("result").toString(), shown);
        QCOMPARE(map.value("state").toString(), QString("ok"));
    }

    // The hint follows the lines above: only below the refused name, gone
    // when that line goes, and a line it refuses is no value for a name.
    void refusedNamesFollowTheLinesAbove() {
        Notepad pad(m_dir.filePath("none.json"));
        auto map = [&pad](int i) { return pad.lines().at(i).toMap(); };
        const QString hint = "“Stunden” was not accepted as a name above; it is read as the unit hour";
        pad.setText("Stunden × 20 €\nStunden = 8\nStunden × 20 €\nLohn = Stunden × 20 €\nLohn × 2\nStunden");
        QCOMPARE(map(0).value("result").toString(), QString("20 h·€"));
        QCOMPARE(map(1).value("message").toString(),
                 QString("“Stunden” is a word calc reads itself; choose another name"));
        QCOMPARE(map(2).value("message").toString(), hint);
        QCOMPARE(map(3).value("message").toString(), hint);
        QCOMPARE(map(4).value("message").toString(), QString("“Lohn” has no result"));
        QCOMPARE(map(5).value("state").toString(), QString("note"));
        // An edit below the refused line, which is not calculated again.
        pad.setText("Stunden × 20 €\nStunden = 8\nStunden × 20 €\nStunden × 30 €");
        QCOMPARE(map(3).value("message").toString(), hint);
        pad.setText("Stunden × 20 €\nArbeitszeit = 8\nStunden × 20 €\nStunden × 30 €");
        QCOMPARE(map(2).value("result").toString(), QString("20 h·€"));
        QCOMPARE(map(3).value("result").toString(), QString("30 h·€"));
        pad.setText("Stunden × 20 €\nStunden = 8\nStunden × 20 €\nStunden × 30 €");
        QCOMPARE(map(2).value("message").toString(), hint);
        QCOMPARE(map(3).value("message").toString(), hint);
        // Among words that are not understood those are named, as before.
        pad.setText("Stunden = 8\n5 kg je Stunden\nStunden am Montag 5");
        QCOMPARE(map(1).value("message").toString(), QString("not understood: “je”"));
        QCOMPARE(map(2).value("message").toString(), QString("not understood: “am”"));
        // A name of several words with the word in it is that name.
        pad.setText("Stunden = 8\nStunden Mai = 5\nStunden Mai × 2");
        QCOMPARE(map(2).value("result").toString(), QString("10"));
    }

    // Owner decision: a long note whose only digits stand inside words is
    // a note, as a short one is; a digit standing alone makes it a
    // calculation that is too long.
    void longNotesWithDigitsInsideWords() {
        Notepad pad(m_dir.filePath("none.json"));
        QStringList filler;
        for (int i = 0; i < 45; ++i)
            filler << "Einkaufsliste fuer das Wochenende mit vielen Dingen";
        const QString prose = filler.join(' ');
        QVERIFY(prose.size() > 2000);
        auto state = [&pad](const QString &text) {
            pad.setText(text);
            return pad.lines().constFirst().toMap().value("state").toString();
        };
        for (const char *word : {"H2O", "CO2", "A4", "covid19", "H2O, CO2 und A4-Papier", "Q3", "a_1", "größe2", "µ5"}) {
            const QString w = QString::fromUtf8(word);
            for (const QString &text : {prose + " " + w, w + " " + prose, prose + " (" + w + ")", "Liste = " + prose + " " + w}) {
                QVERIFY2(state(text) == QLatin1String("note"), qPrintable(text.right(40)));
                QCOMPARE(pad.lines().constFirst().toMap().value("message").toString(), QString());
            }
        }
        for (const char *number : {"5", "5kg", "3D", "COVID-19", "H2O 5", "1,5", ".5", "2²", "(4)", "A4/2"}) {
            const QString n = QString::fromUtf8(number);
            QVERIFY2(state(prose + " " + n) == QLatin1String("error"), number);
            QCOMPARE(pad.lines().constFirst().toMap().value("message").toString(),
                     QString("Too long: more than 2,000 characters"));
        }
        // Fast however the digits stand.
        QString row;
        while (row.size() < 19990)
            row += "A4 ";
        QElapsedTimer timer;
        timer.start();
        QCOMPARE(state(row), QString("note"));
        QVERIFY2(timer.elapsed() < 300, qPrintable(QString::number(timer.elapsed())));
        // As short: the same reading.
        QCOMPARE(state("Viel H2O und CO2 auf A4"), QString("note"));
    }

    // Owner decision: a difference of two temperatures with kelvins is a
    // number of kelvins, no temperature: it has no place on a scale
    // ("30 °C − 20 °C + 5 K in °C" was −258.15 °C).
    void temperatureDifferencesStayOffScales_data() {
        QTest::addColumn<QString>("input");
        QTest::addColumn<QString>("shown"); // a result, or "!" for refused
        const struct {
            const char *input, *shown;
        } rows[] = {
            {"30 °C - 20 °C + 5 K in °C", "!"},
            {"30 °C − 20 °C + 5 K in °C", "!"},
            {"30 °C - 20 °C + 5 K in °F", "!"},
            {"30 °C - 20 °C - 5 K in °C", "!"},
            {"5 K + 30 °C - 20 °C in °C", "!"},
            {"30 °C + 5 K - 20 °C in °C", "!"},
            {"(30 °C - 20 °C) + 5 K in °C", "!"},
            {"(30 °C + 5 K) - 20 °C in °C", "!"},
            {"(30 °C - 20 °C + 5 K) * 2 in °C", "!"},
            {"2 * (30 °C - 20 °C + 5 K) in °C", "!"},
            {"(30 °C - 20 °C) / 2 + 5 K in °C", "!"},
            {"(30 °C - 20 °C + 5 K) / 2 in °C", "!"},
            {"-(20 °C) + 30 °C + 5 K in °C", "!"},
            {"0 °C - 30 °C + 5 K in °C", "!"},
            {"300 K - 20 °C in °C", "!"},
            {"300 K - 20 °C + 5 K in °C", "!"},
            {"300 K - 20 °C in °F", "!"},
            {"abs(20 °C - 30 °C + 5 K) in °C", "!"},
            // Review F-005: a negative temperature added after another is
            // one subtracted; more than one temperature with kelvins (the
            // sum is in kelvins from absolute zero, 2 × 293.15 + 5 K); a
            // difference without kelvins (shown in its scale) only in that
            // scale ("30 °C − 20 °C in °F" was 50 °F, in K 283.15 K).
            {"30 °C + (-20 °C) + 5 K in °C", "!"},
            {"30 °C + (-20 °C) in °F", "!"},
            {"300 K + (-20 °C) in °C", "!"},
            {"5 K + (-20 °C) in °C", "!"},
            {"20 °C + 20 °C + 5 K in °C", "+"},
            {"2 * 20 °C + 5 K in °C", "+"},
            {"20 °C + 20 °C + 5 K in °F", "+"},
            {"30 °C - 20 °C in °F", "!"},
            {"100 °F - 50 °F in °C", "!"},
            {"30 °C - 20 °C in K", "!"},
            {"100 °F - 50 °F in K", "!"},
            // Re-audit F-015: with kelvins, a part or a multiple of a
            // temperature has no place on a scale either. libqalculate
            // halves 293.15 K: "20 °C / 2 + 5 K in °C" was −121.575 °C.
            {"20 °C / 2 + 5 K in °C", "~"},
            {"0.5 * 20 °C + 5 K in °C", "~"},
            {"20 °C / 2 + 5 K in °F", "~"},
            {"(20 °C + 5 K) / 2 in °C", "~"},
            {"-(20 °C + 5 K) in °C", "~"},
            // CodeRabbit: a constant or a root is a factor too ("20 °C × pi
            // + 5 K in °C" was 652.8 °C).
            {"20 °C / pi + 5 K in °C", "~"},
            {"20 °C * pi + 5 K in °C", "~"},
            {"20 °C * e + 5 K in °F", "~"},
            {"pi * 20 °C + 5 K in °C", "~"},
            {"20 °C * sqrt(2) + 5 K in °C", "~"},
            {"20 °C * √2 + 5 K in °C", "~"},
            {"20 °C / (2 pi) + 5 K in °C", "~"},
            // No difference, or not onto a scale: as before.
            {"20 °C / 2", "10 °C"},
            {"20 °C / 2 in °F", "50 °F"},
            {"20 °C * 2 / 2 + 5 K in °C", "25 °C"},
            {"20 °C + 5 K in °F", "77 °F"},
            {"30 °C - 20 °C + 5 K", "15 K"},
            {"30 °C - 20 °C + 5 K in K", "15 K"},
            {"20 °C - 30 °C + 5 K in K", "−5 K"},
            {"30 °C - 20 °C", "10 °C"},
            {"30 °C - 20 °C in °C", "10 °C"},
            {"30 °C in °F", "86 °F"},
            {"5 K in °C", "−268.15 °C"},
            {"300 K in °C", "26.85 °C"},
            {"300 K - 20 K in °C", "6.85 °C"},
            {"20 °C + 5 K", "25 °C"},
            {"20 °C + 5 K in °C", "25 °C"},
            {"-20 °C + 5 K in °C", "−15 °C"},
            {"30 °C + 5 K in °F", "95 °F"},
            {"30 °C - 5 K in °C", "25 °C"},
            {"5 K + 30 °C in °C", "35 °C"},
            {"20 °C + 5 K - 5 K in °C", "20 °C"},
            {"30 °C - 20 °C + 10 °C in °F", "68 °F"},
            // Its sum is a temperature again: 303.15 − 293.15 + 283.15 + 5 K.
            {"30 °C - 20 °C + 10 °C + 5 K in °C", "25 °C"},
            {"25 °C + (30 °C - 20 °C + 5 K) in °C", "40 °C"},
            // Review F-005: what stays. A temperature that is negative on
            // its own, a difference in its own scale, a sum of one scale
            // without kelvins (shown as one temperature in that scale) and
            // sums with kelvins in kelvins.
            {"-20 °C + 5 K in °F", "5 °F"},
            {"30 °C + (-20 °C)", "10 °C"},
            {"30 °C + (-20 °C) in °C", "10 °C"},
            {"100 °F - 50 °F in °F", "50 °F"},
            {"100 °F - 50 °F", "50 °F"},
            {"20 °C + 5 °C in °F", "77 °F"},
            {"20 °C + 5 °C in °C", "25 °C"},
            {"30 °C - 20 °C + 10 °C in K", "293.15 K"},
        };
        for (const auto &r : rows)
            QTest::newRow(r.input) << QString::fromUtf8(r.input) << QString::fromUtf8(r.shown);
    }

    void temperatureDifferencesStayOffScales() {
        QFETCH(QString, input);
        QFETCH(QString, shown);
        const QVariantMap map = line(input);
        if (shown != QLatin1String("!") && shown != QLatin1String("+") && shown != QLatin1String("~")) {
            QCOMPARE(map.value("result").toString(), shown);
            QCOMPARE(map.value("state").toString(), QString("ok"));
            return;
        }
        QCOMPARE(map.value("state").toString(), QString("error"));
        QCOMPARE(map.value("result").toString(), QString());
        // "!" a difference, "+" more than one temperature, "~" a part or a
        // negative of one.
        const QString target = input.mid(input.lastIndexOf(QLatin1String(" in ")) + 4);
        QCOMPARE(map.value("message").toString(),
                 QString(shown == QLatin1String("+")   ? "A sum of temperatures cannot be converted to %1"
                         : shown == QLatin1String("~") ? "A scaled temperature cannot be converted to %1"
                                                       : "A temperature difference cannot be converted to %1")
                     .arg(target));
    }

    // The user's choice in 0.8.1: more than one temperature, or a part or
    // multiple of one, beside kelvins is refused with and without a
    // conversion (libqalculate counts each from absolute zero: 20 °C + 20 °C
    // + 5 K was 591.3 K). One temperature plus kelvins and a difference
    // plus kelvins stay.
    void temperatureSumsAreRefused() {
        const QString sum = "Temperatures cannot be added together, only kelvins to one";
        const QString part = "A scaled temperature cannot be added to kelvins";
        const QList<QPair<QString, QString>> rows = {
            {"20 °C + 20 °C + 5 K", sum},
            {"(20 °C + 5 K) * 2", sum},
            {"2 * 20 °C + 5 K", sum},
            {"(20 °C + 5 K) / 5", part},
            {"20 °C / 2 + 5 K", part},
            {"20 °C + 20 °C + 5 K in K", "A sum of temperatures cannot be converted to K"},
            {"20 °C / 2 + 5 K in K", "A scaled temperature cannot be converted to K"},
        };
        for (const auto &r : rows) {
            const QVariantMap map = line(r.first);
            QCOMPARE(map.value("state").toString(), QString("error"));
            QCOMPARE(map.value("result").toString(), QString());
            QCOMPARE(map.value("message").toString(), r.second);
        }
        QCOMPARE(line("-(20 °C + 5 K)").value("message").toString(), part);
        QCOMPARE(line("-(20 °C + 5 K) in K").value("message").toString(),
                 QString("A scaled temperature cannot be converted to K"));
        QCOMPARE(line("20 °C + 5 K").value("result").toString(), QString("25 °C"));
        QCOMPARE(line("-20 °C + 5 K").value("result").toString(), QString("−15 °C"));
        QCOMPARE(line("30 °C - 20 °C + 5 K").value("result").toString(), QString("15 K"));
        // Review 0.8.1 (Antigravity F-002 to F-004): scaled and negated
        // temperatures, compound kelvin targets and unit ratios.
        for (const char *input : {"20 °C - 20 °C / 2 + 5 K", "300 K - 2 * 20 °C", "-(20 °C) - 5 K",
                                  "20 °C * (50 cm / 1 m) + 5 K"})
            QCOMPARE(line(QString::fromUtf8(input)).value("state").toString(), QString("error"));
        QCOMPARE(line("-(20 °C) - 5 K in K").value("message").toString(),
                 QString("A scaled temperature cannot be converted to K"));
        QCOMPARE(line("20 °C * (1 m / 2 m) + 5 K in °C").value("message").toString(),
                 QString("A scaled temperature cannot be converted to °C"));
        QCOMPARE(line("(20 °C + 20 °C + 5 K) / 1 h in K/s").value("message").toString(),
                 QString("A sum of temperatures cannot be converted to K/s"));
        QCOMPARE(line("2 * 20 °C - 20 °C + 5 K").value("result").toString(), QString("298.15 K"));
        // libqalculate adds "30 °C + (−20 °C)" from absolute zero beside
        // kelvins (561.3 K); the check catches it.
        QCOMPARE(line("30 °C + (-20 °C) + 5 K").value("message").toString(),
                 QString("Temperatures here would be counted from absolute zero: only kelvins can be added to one temperature"));
        QCOMPARE(line("(30 °C - 20 °C) * 2 + 5 K").value("result").toString(), QString("25 K"));
        QCOMPARE(line("5 K / 1 h in K/s").value("state").toString(), QString("ok"));
        // Review 0.8.1 round 2: whatever the shape, a line beside kelvins
        // whose value counts temperatures from absolute zero is refused
        // (worked out once more with the scale read as kelvins).
        const QString zero = "Temperatures here would be counted from absolute zero: only kelvins can be added to one temperature";
        for (const char *input : {"20 °C * 50 cm / 1 m + 5 K", "20 °C * 1 m / 2 m + 5 K in °C", "20 °C * 1 h / 30 min + 5 K",
                                  "(20 °C * 1 m + 5 K * 1 m) / 2 m", "1 h / (20 °C + 20 °C + 5 K)",
                                  "1 h / (20 °C + 20 °C + 5 K) in s/K", "(20 °C + 20 °C + 5 K) * 1 K",
                                  "(20 °C + 20 °C + 5 K)^2", "30 °C - 20 °C - 20 °C + 5 K", "-5 K - 20 °C",
                                  "20 °C * pi - 20 °C * e + 5 K", "20 °C * (50 cm / 1 m) - 20 °C + 5 K"})
            QCOMPARE(line(QString::fromUtf8(input)).value("message").toString(), zero);
        // What stays: one temperature, differences, products of a difference.
        QCOMPARE(line("68 °F + 5 K").value("result").toString(), QString("77 °F"));
        QCOMPARE(line("300 K - 50 °F").value("result").toString(), QString("16.85 K"));
        QCOMPARE(line("(30 °C - 20 °C + 5 K) * 1 K").value("result").toString(), QString("15 K²"));
        QCOMPARE(line("(30 °C - 20 °C - 10 K) * 1 K").value("state").toString(), QString("ok"));
        QCOMPARE(line("(30 °C - 20 °C) * pi + 5 K").value("result").toString(), QString("36.41592653589793 K"));
        QCOMPARE(line("1 h / (30 °C - 20 °C + 5 K)").value("state").toString(), QString("ok"));
        // CodeRabbit: a difference with kelvins stays a difference.
        QCOMPARE(line("300 K - 20 °C").value("result").toString(), QString("6.85 K"));
        QCOMPARE(line("300 K - 20 °C in K").value("result").toString(), QString("6.85 K"));
        QCOMPARE(line("20 °C + 20 °C").value("result").toString(), QString("40 °C"));
    }

    // The user's choice in 0.8.1: a name worked out as a difference
    // converts like the difference typed (0.8.0: "D in °F" was 50 °F).
    void differenceNamesStayDifferences() {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText("D = 30 °C - 20 °C\nD in °F\nD in K\nD in °C\nD\nD + 2 K\nE = D\nE in °F\nWarm = 20 °C\nWarm in °F\n"
                    "Warm + 2 K in °F\nD + 2 K in °C");
        auto shown = [&pad](int i) {
            const QVariantMap map = pad.lines().at(i).toMap();
            return map.value("state").toString() == QLatin1String("ok") ? map.value("result").toString()
                                                                        : map.value("message").toString();
        };
        QCOMPARE(shown(0), QString("10 °C"));
        QCOMPARE(shown(1), QString("A temperature difference cannot be converted to °F"));
        QCOMPARE(shown(2), QString("A temperature difference cannot be converted to K"));
        QCOMPARE(shown(3), QString("10 °C"));
        QCOMPARE(shown(4), QString("10 °C"));
        QCOMPARE(shown(5), QString("A temperature difference cannot be added to kelvins"));
        // Review 0.8.1 F-001: a difference of exactly one degree is stored
        // as the unit alone and is still a difference; a temperature halved
        // into one degree is a temperature.
        Notepad one(m_dir.filePath("none.json"));
        one.setText("D = 21 °C - 20 °C\nD + 2 K\n20 °C + D + 2 K\nDF = 61 °F - 60 °F\nDF + 5 K\nT = 2 °C / 2\nT + 5 K\n"
                    "E = 30 °C - 20 °C\n(E + 2 K) / 1 h in K/s");
        auto oneShown = [&one](int i) {
            const QVariantMap map = one.lines().at(i).toMap();
            return map.value("state").toString() == QLatin1String("ok") ? map.value("result").toString()
                                                                        : map.value("message").toString();
        };
        const QString added = "A temperature difference cannot be added to kelvins";
        QCOMPARE(oneShown(0), QString("1 °C"));
        QCOMPARE(oneShown(1), added);
        QCOMPARE(oneShown(2), added);
        QCOMPARE(oneShown(4), added);
        QCOMPARE(oneShown(6), QString("279.15 K"));
        QCOMPARE(oneShown(8), QString("A temperature difference cannot be converted to K/s"));
        one.setText("D = 30 °C - 20 °C\n1 h / (D + 2 K)");
        QCOMPARE(oneShown(1),
                 QString("Temperatures here would be counted from absolute zero: only kelvins can be added to one temperature"));
        // CodeRabbit: nor onto its own scale with kelvins.
        QCOMPARE(shown(11), QString("A temperature difference cannot be converted to °C"));
        QCOMPARE(shown(7), QString("A temperature difference cannot be converted to °F"));
        QCOMPARE(shown(9), QString("68 °F"));
        QCOMPARE(shown(10), QString("71.6 °F"));
    }

    // The same through names, whatever line the difference was worked out in.
    void temperatureDifferencesThroughNames() {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText("Innen = 21 °C\nAussen = 5 °C\nInnen - Aussen + 2 K in °C\nE = Innen - Aussen + 2 K\nE\nE in K\nE in °C\n"
                    "E * 2 in °F\nE + 1 K in °C\nAussen + E in °C\nWarm = Innen + 2 K\nWarm in °C\nWarm - Aussen\nWarm - Aussen in °C\n"
                    "D = Innen - Aussen\nD in °C\nG = Innen - Aussen + 2 K in K\nG in °C\nH = Warm in °C\nH in °F\nE = 5 K\nE in °C\n"
                    "Innen - Aussen in K\nInnen - Aussen in °F\nAussen + (-1 °C) + 1 K in °C");
        auto shown = [&pad](int i) {
            const QVariantMap map = pad.lines().at(i).toMap();
            return map.value("state").toString() == QLatin1String("ok") ? map.value("result").toString()
                                                                        : map.value("message").toString();
        };
        const QString toC = "A temperature difference cannot be converted to °C";
        QCOMPARE(shown(2), toC);
        QCOMPARE(shown(4), QString("18 K"));
        QCOMPARE(shown(5), QString("18 K"));
        QCOMPARE(shown(6), toC);
        QCOMPARE(shown(7), QString("A temperature difference cannot be converted to °F"));
        QCOMPARE(shown(8), toC);
        QCOMPARE(shown(9), QString("23 °C"));
        QCOMPARE(shown(11), QString("23 °C"));
        QCOMPARE(shown(12), QString("18 K"));
        QCOMPARE(shown(13), toC);
        QCOMPARE(shown(15), QString("16 °C"));
        QCOMPARE(shown(17), toC);
        QCOMPARE(shown(19), QString("73.4 °F"));
        QCOMPARE(shown(21), QString("−268.15 °C"));
        // Review F-005: a difference without kelvins in its own scale only.
        // (A name holds a temperature whatever it was worked out from, so
        // "D in °F" is converted, as before.)
        QCOMPARE(shown(22), QString("A temperature difference cannot be converted to K"));
        QCOMPARE(shown(23), QString("A temperature difference cannot be converted to °F"));
        QCOMPARE(shown(24), toC);
    }
};

CALC_TEST(FreeTextTests)
#include "test_freetext.moc"
