#include <QtTest>

#include <QElapsedTimer>
#include <QTemporaryDir>

#include <algorithm>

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
            {"3600 J in kWh", "0.001 kW·h"},
            {"2 kWh * 0,30", "2,160,000 J"},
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
            {"heute + 3 Tage", "error"},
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
};

CALC_TEST(FreeTextTests)
#include "test_freetext.moc"
