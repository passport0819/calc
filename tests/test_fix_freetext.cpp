#include <QtTest>

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>

#include "freetext.h"
#include "notepad.h"
#include "qalc.h"
#include "ratetable.h"
#include "testregistry.h"

// Lines the notepad read as something nobody means, found by a review of
// 0.16.0: amounts with the unit in front, units typed right at a number, a
// doubled percent sign, the angle unit of a sine without parentheses, and
// the like. Beside every corrected line stand its neighbours, which keep
// what they gave before ("stays").
class FixFreetextTests : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;
    int m_files = 0;

    QString settings() { return m_dir.filePath(QStringLiteral("settings%1.json").arg(++m_files)); }

    static QVariantMap lastLine(const Notepad &pad) { return pad.lines().constLast().toMap(); }

    // The last line of a new notepad with this text.
    QVariantMap calculated(const QString &text) {
        Notepad pad(settings());
        pad.setText(text);
        return lastLine(pad);
    }

    static void row(const char *text, const char *result) {
        QTest::newRow(text) << QString::fromUtf8(text) << QString::fromUtf8(result);
    }

    void compare(const QString &text, const QString &result) {
        const QVariantMap map = calculated(text);
        QVERIFY2(map.value("state").toString() == QLatin1String("ok"),
                 qPrintable(QString("%1: %2, %3").arg(text, map.value("state").toString(), map.value("message").toString())));
        QVERIFY2(map.value("result").toString() == result,
                 qPrintable(QString("%1 = %2, expected %3 (read as %4)")
                                .arg(text, map.value("result").toString(), result, map.value("readAs").toString())));
    }

private slots:
    void initTestCase() {
        QVERIFY(m_dir.isValid());
        // The euro needs no rate; no other currency has one here.
        Qalc::instance().loadRates(m_dir.filePath("qalculate"), {});
        QCOMPARE(RateTable::today(), QDate(2026, 11, 13));
    }

    // ---- a currency or a unit in front of its number ----

    void unitInFront_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("result");
        row("€1200/€400", "3");
        row("€ 1200/€ 400", "3");
        row("100 €/€5", "20");
        row("100 €/€ 5", "20");
        row("€50/€200 in %", "25 %");
        row("€60/12 months", "5 €/month");
        row("€3/100 g * 250 g", "7.50 €");
        row("€20/2 kg", "10 €/kg");
        row("20 km/€5", "4 km/€");
        row("−€5/€2", "−2.5");
        row("€2^3/€2", "4");
        row("€5²/€5", "5");
        row("€10 000/€100", "100");
        row("€3 Mio/€2 Mio", "1.5");
        row("(€1200/€400) * 2", "6");
        row("€100/€5/2", "10");
        row("kg 5/kg 2", "2.5");
        row("m 100/8 s", "12.5 m/s");
        row("km 100/h 2", "50 km/h");
        row("n = 5\n10 €/€n", "2");
        // stays
        row("€100 / €5", "20");
        row("1200 €/400 €", "3");
        row("€20", "20 €");
        row("EUR 20", "20 €");
        row("-€5", "−5 €");
        row("€5²", "25 €");
        row("€(5+3)", "8 €");
        row("€(5+3)/€2", "4"); // was 16
        row("€5^(1+2)", "125 €");
        row("€2^(1+2)/€2", "4"); // was 16
        row("€5 %", "0.05 €");
        row("€100 + 19 %", "119 €");
        row("€2,99/kg * 500 g", "1.50 €");
        row("€12/h 3 h", "36 €");
        row("kg 5", "5 kg");
        row("m 5²", "25 m");
        row("km 100 / h 2", "50 km/h");
        // The unit belongs to the rate before the number there.
        row("5 kg/m 3", "15 kg/m");
        row("20 €/h 3", "60 €/h");
        row("60/min 5", "300 min^−1");
        row("100 km/€ 5", "500 km/€");
    }
    void unitInFront() {
        QFETCH(QString, text);
        QFETCH(QString, result);
        compare(text, result);
    }

    void unitInFrontIsReadBehind() {
        QCOMPARE(calculated("€20").value("readAs").toString(), QString("20 euro"));
        QCOMPARE(calculated("€1200/€400").value("readAs").toString(), calculated("1200 €/400 €").value("readAs").toString());
        // Money beside a unit is still refused.
        for (const char *text : {"€5 kg", "Monat €50", "3 h €20/h"})
            QVERIFY2(calculated(text).value("message").toString().contains("between money and unit"), text);
    }

    // With rates, the dollar sign as it is typed in English.
    void dollarsInFront() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        auto write = [&dir](const QString &name, const QJsonObject &root) {
            QFile file(dir.filePath(name));
            return file.open(QIODevice::WriteOnly) && file.write(QJsonDocument(root).toJson()) > 0;
        };
        const QString fetched = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
        QVERIFY(write("rates.json", {{"amount", 1.0}, {"base", "EUR"}, {"date", "2026-11-11"}, {"fetched", fetched},
                                     {"rates", QJsonObject{{"USD", 1.25}, {"GBP", 0.5}}}}));
        QVERIFY(write("rates-market.json", {{"date", "2026-11-12"}, {"fetched", fetched}, {"eur", QJsonObject{{"afn", 80}}}}));
        {
            RateTable table(dir.path(), QUrl::fromLocalFile(dir.filePath("unreachable.json")),
                            QUrl::fromLocalFile(dir.filePath("unreachable-market.json")), QString());
            compare("$100/$5", "20");
            compare("$60/12 months", "5 $/month");
            compare("£9/£3", "3");
            compare("$20", "20 $");
            compare("$20 - 10 %", "18 $");
        }
        Qalc::instance().loadRates(m_dir.filePath("qalculate"), {});
    }

    // ---- a unit typed right at what it belongs to ----

    void gluedUnit_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("result");
        row("1/2kWh", "0.5 kWh");
        row("3/4kWh * 0,30 €/kWh", "0.23 €");
        row("100/4kWh", "25 kWh");
        row("1/2MWh", "0.5 MWh");
        row("1/2Wh", "0.5 Wh");
        row("100/4Ah", "25 Ah");
        row("100/4mAh", "25 mAh");
        row("1/2²kWh", "0.25 kWh");
        row("1/2kWh in kWh", "0.5 kWh");
        row("2kWh/4h", "0.5 kW");
        row("6 Mio/2Tsd€", "3,000 €");
        row("(5+3)€/2€", "4");
        row("(5+3)kg/2 kg", "4");
        // stays
        row("1/2 kWh", "0.5 kWh");
        row("1/2kg", "0.5 kg");
        row("1/2€", "0.50 €");
        row("10 €/5kWh", "2 €/kWh");
        row("2kWh/4kWh", "0.5");
        row("√4kWh", "2 kWh");
        row("5!kWh", "120 kWh");
        row("0,30 €/kWh * 10kWh", "3 €");
        row("6 Mio/2 Tsd €", "3,000 €");
        // Units behind a slash, joined as one denominator.
        row("5 €/m²kWh", "5 €/(kWh·m²)");
    }
    void gluedUnit() {
        QFETCH(QString, text);
        QFETCH(QString, result);
        compare(text, result);
    }

    // ---- dividing by a price or a rate ----

    void divisionByARate_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("result");
        row("90 € / 0,30 €/kWh", "300 kWh");
        row("90 €/0,30 €/kWh", "300 kWh");
        row("90 € / 0,30 €/kWh in kWh", "300 kWh");
        row("90 € / 0,30 €/kWh * 2", "600 kWh");
        row("90 € durch 0,30 €/kWh", "300 kWh");
        row("90 € / 0,30 € pro kWh", "300 kWh");
        row("90 € / 1,80 € pro Liter", "50 L");
        row("90 € / −3 €/kWh", "−30 kWh");
        row("90 € / €3/kWh", "30 kWh");
        row("90 € / €3/L", "30 L");
        row("900 kWh / 15 kWh/m²", "60 m²");
        row("60 kWh / 20 kWh/h", "3 h");
        row("900 kWh / 300 kWh/Monat in Monaten", "3 month");
        row("5000 mAh / 500 mAh/h", "10 h");
        row("100 / 5 kWh/kg", "20 kg/kWh");
        row("900 kg / 15 kg/m²/h", "60 h·m²");
        row("n = 6\n90 € / n €/kWh", "15 kWh");
        // A rate per a number of units, with spaces around the division.
        row("60 L / 6 L/100 km", "1,000 km");
        row("60 l / 6 l/100km", "1,000 km");
        row("60 L / 6 L/100 km in km", "1,000 km");
        row("60 L / 6 L pro 100 km", "1,000 km");
        row("60 L / 6 L/100 km * 2", "2,000 km");
        row("10 kg / 2 kg/5 m²", "25 m²");
        row("n = 6\n60 L / n L/100 km", "1,000 km");
        // stays
        row("60 L/6 L/100 km", "0.0001 m^−1"); // without spaces: from the left
        row("60 L / 6 L / 100 km", "0.0001 m^−1");
        row("100 € / 5 €/2 / 5 m", "2 m^−1");
        row("6 L/100 km", "0.06 L/km");
        row("6 L / 100 km", "0.06 L/km");
        row("1/2 L/100 km", "0.005 L/km"); // was 0.005 m⁴
        row("3/4 L/100 km * 200 km", "1.5 L");
        row("90 € / (0,30 €/kWh)", "300 kWh");
        row("90 € / 1,80 €/L", "50 L");
        row("90 € / 20 €/h", "4.5 h");
        row("100 € / 5 €/m²", "20 m²");
        row("100 km / 50 km/h", "2 h");
        row("60 € / 2 €/(m² h)", "30 h·m²"); // was 30 h^−1·m^−2
        row("60 min / 10 min pro kg", "6 kg"); // was 6 kg^−1
        row("Budget = 90 €\nBudget / 1,80 € pro Liter", "50 L");
        row("100 km / 2 h pro kg", "50 km/(kg·h)"); // may be meant so
        // A fraction in front of the unit is the number of the rate.
        row("1/2 kWh/m²", "0.5 kWh/m²");
        row("1/2kWh/m²", "0.5 kWh/m²");
        row("90/2 €/kWh", "45 €/kWh");
        row("90/2 €/m²", "45 €/m²");
        row("(5+3)/2 €/kWh", "4 €/kWh");
        row("5²/2 €/kWh", "12.5 €/kWh");
        row("1/2 kg/(3 m)", "0.1666666666666667 kg/m");
        row("5 kg/2 m/(3 s)", "0.8333333333333333 kg/(m·s)");
        row("60 L / 20 L/h / 2", "1.5 h");
        row("100 € / 5 € / m²", "20 m^−2");
        row("100 € / 5 €/2", "10");
        row("60 / 6/100", "0.1");
        row("60 L / 6/100 km", "0.1 L/km");
        row("5 kWh * 0,30 €/kWh", "1.50 €");
        row("6,5 L/100 km * 200 km", "13 L");
    }
    void divisionByARate() {
        QFETCH(QString, text);
        QFETCH(QString, result);
        compare(text, result);
    }

    // An unspaced fraction after a spaced "×" is one number, behind an
    // amount with a unit too, where its unit or percent sign was divided by.
    void multiplicationByAFraction_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("result");
        row("200 € * 1/2 %", "1 €"); // was 10,000 €
        row("20 €/h * 1/2 h", "10 €"); // was 10 €/h²
        row("40 h * 1/2 €/h", "20 €"); // was 20 h²/€
        row("20 €/h mal 3/4 h", "15 €");
        row("20 €/kWh * 1/2kWh", "10 €");
        row("200 km * 3/4 L/100 km", "1.5 L"); // as "3/4 L/100 km * 200 km"
        // stays
        row("3 * 1/2 h", "1.5 h");
        row("3 * 1/2", "1.5");
        row("3 * 1/2 * 4 h", "6 h");
        row("3 * 1/2² h", "0.75 h");
        row("20 € * 1/2", "10 €");
        row("20 € * 1 / 2 h", "10 €/h");
        row("20 €*1/2 h", "10 €/h"); // no space tells what belongs together
        row("1 h + 1/2 h", "1.5 h");
    }
    void multiplicationByAFraction() {
        QFETCH(QString, text);
        QFETCH(QString, result);
        compare(text, result);
    }

    void namedAndTypedRatesAgree() {
        QCOMPARE(calculated("Preis = 0,30 €/kWh\n90 € / Preis").value("result").toString(), QString("300 kWh"));
        QCOMPARE(calculated("Verbrauch = 6 L/100 km\n60 L / Verbrauch").value("result").toString(), QString("1,000 km"));
    }

    // ---- a percent sign ----

    void doubledPercent_data() {
        QTest::addColumn<QString>("text");
        for (const char *text : {"200 € + 10 %%", "200 € + 10 % %", "Rabatt = 15 %%", "10 % Prozent", "200 * 10 %%", "10 ‰ %",
                                 "10 % ‰", "10 %% + 5", "5 %% 3", "20 %% von 50"})
            QTest::newRow(text) << QString::fromUtf8(text);
    }
    void doubledPercent() {
        QFETCH(QString, text);
        const QVariantMap map = calculated(text);
        QCOMPARE(map.value("state").toString(), QString("error"));
        QCOMPARE(map.value("result").toString(), QString());
        QVERIFY2(map.value("message").toString().startsWith("not understood"), qPrintable(map.value("message").toString()));
    }

    void percent_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("result");
        // A percent sign belongs to the number before it, in an exponent too.
        row("100 ^ 50 %", "10");
        row("100 hoch 50 %", "10");
        row("2^50 %", "1.414213562373095");
        row("2^-50 %", "0.7071067811865475");
        row("2^+50 %", "1.414213562373095");
        row("4^50% + 1", "3");
        row("4^500 ‰", "2");
        row("n = 50\n4^n %", "2");
        row("log 10^50 %", "0.5");
        row("√16^50 %", "2");
        // stays
        row("2^(50 %)", "1.414213562373095");
        row("log 10^2", "2");
        row("10² %", "1");
        row("10 %²", "0.01");
        row("10 %² %", "0.0001");
        row("10 %^2", "0.01");
        row("200 € + 10 %", "220 €");
        row("1 / 25 %", "4");
        row("√25 %", "0.5");
        row("Rabatt = 15 %\n200 € - Rabatt", "170 €");
    }
    void percent() {
        QFETCH(QString, text);
        QFETCH(QString, result);
        compare(text, result);
    }

    // ---- functions without parentheses ----

    void functionArgument_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("result");
        row("sin -30°", "−0.5");
        row("sin −30°", "−0.5");
        row("cos −60°", "0.5");
        row("tan -45 Grad", "−1");
        row("10 m * sin -30°", "−5 m");
        row("cos pi rad", "−1");
        row("cos -pi rad", "−1");
        row("Winkel = 60\ncos Winkel°", "0.5");
        row("Winkel = 30\nsin -Winkel", "−0.5");
        row("Winkel = 30\nsin -Winkel°", "−0.5");
        row("n = -5\nabs -n", "5");
        row("n = -16\n√-n", "4");
        row("n = 30\nsin n²", "0"); // as "sin 30²"
        row("Kubikwurzel aus -8 m³", "−2 m");
        // stays
        row("sin 30°", "0.5");
        row("sin(-30°)", "−0.5");
        row("sin -30", "−0.5");
        row("sin +30", "0.5");
        row("sin -30²", "0");
        row("sin -(30)", "−0.5");
        row("abs -5 kg", "5 kg");
        row("abs -5 + 3", "8");
        row("abs -5-3", "2");
        row("exp -2", "0.1353352832366127");
        row("exp -5%", "0.951229424500714");
        row("abs -5 %", "0.05");
        row("round -2,5", "−3");
        row("cos(pi rad)", "−1");
        row("sin pi/2", "0.02740183257439477");
        row("sin 30/2", "0.25");
        row("ln e²", "2");
        row("sin 30 * 5°", "2.5°");
        row("5 * sin(30)°", "2.5°");
        row("Winkel = 30°\nsin Winkel", "0.5");
        row("n = 5\nabs n kg", "5 kg");
        row("Kubikwurzel aus -8", "−2");
        row("n = 16\n√n", "4");
    }
    void functionArgument() {
        QFETCH(QString, text);
        QFETCH(QString, result);
        compare(text, result);
    }

    // Whether the angle unit belongs to the whole of "pi/6" or only to what
    // the function takes cannot be told; a sine has no unit in any case.
    void unclearAngleIsRefused_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("message");
        row("sin pi/6 rad", "not understood: “sin pi/6 rad”");
        row("sin pi / 6 rad", "not understood: “sin pi / 6 rad”");
        row("cos 2pi rad", "not understood: “cos 2pi rad”");
        row("cos 2 pi rad", "not understood: “cos 2 pi rad”");
        row("sin 1/2 rad", "not understood: “sin 1/2 rad”");
        row("2 * sin 30/2° + 1", "not understood: “sin 30/2°”");
        row("sin -pi/6 rad", "not understood: “sin -pi/6 rad”");
        row("n = 30\nsin n/2°", "not understood: “sin n/2°”");
    }
    void unclearAngleIsRefused() {
        QFETCH(QString, text);
        QFETCH(QString, message);
        const QVariantMap map = calculated(text);
        QCOMPARE(map.value("state").toString(), QString("error"));
        QCOMPARE(map.value("message").toString(), message);
    }

    // ---- multiples of pi and roots ----

    void constants_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("result");
        row("2pi/3 rad in deg", "120°");
        row("2 pi/3 rad in deg", "120°");
        row("2π/3 rad in deg", "120°");
        row("5pi/6 rad in Grad", "150°");
        row("3pi/4 rad", "2.356194490192345 rad");
        row("sin(2pi/3 rad)", "0.8660254037844386");
        row("-2pi/3 rad in deg", "−120°");
        row("2pi/3 m", "2.094395102393195 m");
        row("√π", "1.772453850905516");
        row("√pi", "1.772453850905516");
        row("2√π", "3.544907701811032");
        row("√e²", "2.718281828459045");
        row("√√16", "2");
        row("√sin 30", "0.7071067811865475");
        row("√sin(30)", "0.7071067811865475");
        row("√abs(-4)", "2");
        row("n = 16\n√√n", "2");
        // stays
        row("pi/2 rad in deg", "90°");
        row("2*pi/3 rad in deg", "120°");
        row("2/3 pi rad in deg", "120°");
        row("1/2pi", "1.570796326794897");
        row("1 / 2pi", "0.1591549430918953");
        row("2pi/3", "2.094395102393195");
        row("2pi rad", "6.283185307179586 rad");
        row("√9", "3");
        row("√(π)", "1.772453850905516");
        row("√ π", "1.772453850905516");
        row("√16 m²", "4 m");
        row("√16 km/h", "4 km/h");
        row("√9 m", "3 m");
    }
    void constants() {
        QFETCH(QString, text);
        QFETCH(QString, result);
        compare(text, result);
    }

    // The √x key on a line that is only a constant leaves a line calc reads.
    void rootKeyOnAConstant() {
        for (const char *constant : {"π", "pi", "e"}) {
            Notepad pad(settings());
            pad.setText(QString::fromUtf8(constant));
            const QVariantMap change = pad.applyKey("sqrt", int(pad.text().size()), -1, -1);
            QVERIFY(!change.isEmpty());
            pad.setText(pad.text().replace(change.value("start").toInt(),
                                           change.value("end").toInt() - change.value("start").toInt(),
                                           change.value("text").toString()));
            QVERIFY2(lastLine(pad).value("state").toString() == "ok", qPrintable(pad.text()));
        }
    }

    // ---- words ----

    void words_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("result");
        row("20 Quadrat Meter", "20 m²");
        row("50 Quadrat Meter * 12 €/m²", "600 €");
        row("5 Quadrat Kilometer", "5 km²");
        row("20 quadrat m", "20 m²");
        row("240 € / 20 Quadrat Meter", "12 €/m²");
        row("12 €/Quadrat Meter * 50 m²", "600 €");
        row("50 Euro-Cent", "50 ct");
        row("50 Euro-Cent * 3", "1.50 €");
        row("50 Euro-Cents * 3", "1.50 €");
        row("2 € in Euro-Cent", "200 ct");
        row("12 in x 8 in", "96 in²");
        row("5 in x 3", "15 in");
        row("5 ft 3 in x 2 ft 6 in", "1,890 in²");
        row("5 x -3", "−15");
        row("3 x −2 €", "−6 €");
        // stays
        row("20 Quadratmeter", "20 m²");
        row("5 Quadrat", "25");
        row("5 m Quadrat", "5 m²");
        row("5 im Quadrat", "25");
        row("50 Eurocent * 3", "1.50 €");
        row("5 Euro - 50 Cent", "4.50 €");
        row("5 Euro-50 Cent", "4.50 €");
        row("12 in * 8 in", "96 in²");
        row("12 inch x 8 inch", "96 in²");
        row("5 x 3", "15");
        row("5 * -3", "−15");
        row("5 in in cm", "12.7 cm");
    }
    void words() {
        QFETCH(QString, text);
        QFETCH(QString, result);
        compare(text, result);
    }

    void wordsNotUnderstood_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("message");
        row("5 Quadrat kg", "not understood: “Quadrat”");
        // Could be 5x minus 3 with an unknown x.
        row("5x - 3", "not understood: “x”");
        row("5x-3", "not understood: “x”");
        row("5 x - 3", "not understood: “x”");
        row("5x -3", "not understood: “x”");
        row("5 x x 3", "not understood: “x”");
        row("12 in x cm", "not understood: “x”");
    }
    void wordsNotUnderstood() {
        QFETCH(QString, text);
        QFETCH(QString, message);
        const QVariantMap map = calculated(text);
        QCOMPARE(map.value("state").toString(), QString("error"));
        QCOMPARE(map.value("message").toString(), message);
    }

    // The line is still being typed.
    void multiplicationBeingTyped() {
        QCOMPARE(calculated("5 x").value("state").toString(), QString("partial"));
        const QVariantMap inches = calculated("12 in x");
        QCOMPARE(inches.value("state").toString(), QString("partial"));
        QCOMPARE(inches.value("result").toString(), QString("12 in"));
        const QVariantMap sign = calculated("5 x -");
        QCOMPARE(sign.value("state").toString(), QString("partial"));
        QCOMPARE(sign.value("result").toString(), QString("5"));
    }

    // ---- two amounts next to each other, the first number a name ----

    void namedCompoundAmount_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("result");
        row("n = 2\nn kg 500 g", "2.5 kg");
        row("n = 5\nn € 50 ct", "5.50 €");
        row("n = 2\n2 * n kg 500 g", "5 kg");
        row("n = 2\nn kg 500 g * 2", "5 kg");
        // stays
        row("n = 2\nn h 30 min", "150 min");
        row("n = 2\nn m 50 cm", "2.5 m");
        row("n = 2\nn h 20 €/h", "40 €");
        row("n = 2\n10 / n kg 500 g", "4 kg^−1"); // as "10 / 2 kg 500 g"
        row("2 kg 500 g", "2.5 kg");
    }
    void namedCompoundAmount() {
        QFETCH(QString, text);
        QFETCH(QString, result);
        compare(text, result);
    }

    // As with numbers typed in the name's place.
    void unclearNamedAmounts_data() {
        QTest::addColumn<QString>("text");
        for (const char *text : {"n = 5\nn € 50", "n = 5\nn g 2 kg", "n = 5\n3 n kg 500 g", "n = 5\n1/n kg 500 g"})
            QTest::newRow(text) << QString::fromUtf8(text);
    }
    void unclearNamedAmounts() {
        QFETCH(QString, text);
        const QVariantMap map = calculated(text);
        QCOMPARE(map.value("state").toString(), QString("error"));
        QVERIFY2(map.value("message").toString().startsWith("not understood"), qPrintable(map.value("message").toString()));
    }

    // ---- grouped thousands in a date line ----

    void groupedDaysInADateLine() {
        const QString thousandDays = calculated("Hochzeit = 1.6.2024\nHochzeit + 1000 Tage").value("result").toString();
        QCOMPARE(thousandDays, QString("Friday, February 26, 2027"));
        // Grouped with spaces there is no question.
        QCOMPARE(calculated("Hochzeit = 1.6.2024\nHochzeit + 1 000 Tage").value("result").toString(), thousandDays);
        QCOMPARE(calculated("in 1 000 Tagen").value("result").toString(), calculated("in 1000 Tagen").value("result").toString());

        struct Case {
            const char *text, *key, *plain;
        };
        for (const Case &c : {Case{"Hochzeit = 1.6.2024\nHochzeit + 1.000 Tage", "dot3", "Hochzeit = 1.6.2024\nHochzeit + 1000 Tage"},
                              Case{"heute + 10.000 days", "dot3", "heute + 10000 days"},
                              Case{"24.12.2026 - 1.000 Tage", "dot3", "24.12.2026 - 1000 Tage"},
                              Case{"in 1.000 Tagen", "dot3", "in 1000 Tagen"},
                              Case{"today + 1,000 days", "comma3", "today + 1000 days"}}) {
            Notepad pad(settings());
            pad.setText(c.text);
            QVERIFY2(lastLine(pad).value("state").toString() == "question", c.text);
            pad.answer(int(pad.lines().size()) - 1, c.key, "thousands", false);
            QVERIFY2(lastLine(pad).value("state").toString() == "ok",
                     qPrintable(QString::fromUtf8(c.text) + ": " + lastLine(pad).value("message").toString()));
            QCOMPARE(lastLine(pad).value("result").toString(), calculated(c.plain).value("result").toString());
        }
        // 1.000 as one day with three decimals is no whole number of days.
        Notepad pad(settings());
        pad.setText("heute + 1.000 Tage");
        pad.answer(0, "dot3", "decimal", false);
        QCOMPARE(lastLine(pad).value("state").toString(), QString("error"));
        // Not grouped in threes, or not a whole number.
        for (const char *text : {"heute + 10 00 Tage", "heute + 1.5 Tage", "heute + 0 500 Tage"})
            QVERIFY2(calculated(text).value("state").toString() == "error", text);
        QCOMPARE(calculated("heute + 1.000.000 Tage").value("message").toString(),
                 calculated("heute + 1000000 Tage").value("message").toString());
    }
};

CALC_TEST(FixFreetextTests)
#include "test_fix_freetext.moc"
