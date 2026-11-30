#include <QtTest>

#include <QTemporaryDir>

#include "freetext.h"
#include "notepad.h"
#include "qalc.h"
#include "testregistry.h"

// G156: other ways to show a result. Typed as a conversion at the end of a
// line ("0,75 as fraction", "255 in hex", "10 in binary", "1,5 h as
// duration"), and offered by Notepad::showAs() for the menu on a
// right-click, which writes exactly such a conversion into the line.
class ShowAsTests : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;

    QVariantMap line(const QString &text) {
        Notepad pad(m_dir.filePath("settings.json"));
        pad.setText(text);
        return pad.lines().constLast().toMap();
    }

    static QString shown(const QVariantMap &map) {
        return map.value("state").toString() == QLatin1String("ok") ? map.value("result").toString()
                                                                      : QStringLiteral("<%1: %2>").arg(map.value("state").toString(),
                                                                                                    map.value("message").toString());
    }

    // The entries of showAs() as "label → result".
    static QStringList offers(const Notepad &pad, int index) {
        QStringList out;
        for (const QVariant &entry : pad.showAs(index)) {
            const QVariantMap map = entry.toMap();
            out << map.value("label").toString() + QStringLiteral(" → ") + map.value("result").toString();
        }
        return out;
    }

    // Applies the replacement of one entry, as the menu does.
    static QString applied(const Notepad &pad, int index, const QString &label) {
        for (const QVariant &entry : pad.showAs(index)) {
            const QVariantMap map = entry.toMap();
            if (map.value("label").toString() != label)
                continue;
            QString text = pad.text();
            text.replace(map.value("start").toInt(), map.value("end").toInt() - map.value("start").toInt(),
                         map.value("text").toString());
            return text;
        }
        return QStringLiteral("<no entry %1>").arg(label);
    }

private slots:
    void initTestCase() { QVERIFY(m_dir.isValid()); }

    void typedFraction_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("result");
        QTest::newRow("three quarters") << "0,75 as fraction" << "3/4";
        QTest::newRow("German") << "0,75 als Bruch" << "3/4";
        QTest::newRow("in Bruch") << "0.125 in Bruch" << "1/8";
        QTest::newRow("to fraction") << "1.5 to fraction" << "3/2";
        QTest::newRow("a third stays exact") << "1/3 as fraction" << "1/3";
        QTest::newRow("reduced") << "50/100 as fraction" << "1/2";
        QTest::newRow("calculated") << "1/2 + 1/3 as fraction" << "5/6";
        QTest::newRow("negative") << "-0,75 as fraction" << "−3/4";
        QTest::newRow("a whole number") << "6/3 as fraction" << "2";
        QTest::newRow("percent") << "15 % as fraction" << "3/20";
        QTest::newRow("no thousands commas") << "12345/7 as fraction" << "12345/7";
    }
    void typedFraction() {
        QFETCH(QString, text);
        QFETCH(QString, result);
        QCOMPARE(shown(line(text)), result);
    }

    // Never a made-up fraction: only an exact value has one.
    void fractionRefusals_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("message");
        QTest::newRow("a root") << "Wurzel aus 2 as fraction" << "No exact fraction: the value is not exact";
        QTest::newRow("pi") << "pi as fraction" << "No exact fraction: the value is not exact";
        QTest::newRow("a unit") << "0,75 m as fraction" << "Only a number without a unit can be shown as a fraction";
        QTest::newRow("money") << "0,75 € as fraction" << "Only a number without a unit can be shown as a fraction";
        QTest::newRow("too long") << "1/12345678901234567 as fraction" << "No short fraction: more than 16 digits";
    }
    void fractionRefusals() {
        QFETCH(QString, text);
        QFETCH(QString, message);
        const QVariantMap map = line(text);
        QCOMPARE(map.value("state").toString(), QString("error"));
        QCOMPARE(map.value("message").toString(), message);
    }

    void typedBases_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("result");
        QTest::newRow("hex") << "255 in hex" << "0xFF";
        QTest::newRow("to hex") << "255 to hex" << "0xFF";
        QTest::newRow("hexadezimal") << "10 in hexadezimal" << "0xA";
        QTest::newRow("hexadecimal") << "4096 as hexadecimal" << "0x1000";
        QTest::newRow("binary") << "255 in binary" << "0b11111111";
        QTest::newRow("binär") << "42 in binär" << "0b101010";
        QTest::newRow("bin") << "5 in bin" << "0b101";
        QTest::newRow("calculated") << "2^10 in hex" << "0x400";
        QTest::newRow("zero") << "0 in hex" << "0x0";
        QTest::newRow("negative") << "-255 in hex" << "−0xFF";
        QTest::newRow("64 bits") << "2^64 - 1 in hex" << "0xFFFFFFFFFFFFFFFF";
    }
    void typedBases() {
        QFETCH(QString, text);
        QFETCH(QString, result);
        QCOMPARE(shown(line(text)), result);
    }

    void baseRefusals_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("message");
        QTest::newRow("not whole") << "2,5 in hex" << "Only a whole number can be shown in hex";
        QTest::newRow("not whole, binary") << "1/3 in binary" << "Only a whole number can be shown in binary";
        QTest::newRow("a unit") << "255 m in hex" << "Only a whole number can be shown in hex";
        QTest::newRow("too large") << "2^64 in hex" << "Too large to show in hex: more than 64 bits";
        QTest::newRow("too large, binary") << "2^70 in binary" << "Too large to show in binary: more than 64 bits";
    }
    void baseRefusals() {
        QFETCH(QString, text);
        QFETCH(QString, message);
        const QVariantMap map = line(text);
        QCOMPARE(map.value("state").toString(), QString("error"));
        QCOMPARE(map.value("message").toString(), message);
    }

    void typedDuration_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("result");
        QTest::newRow("hours") << "1,5 h as duration" << "1 h 30 min";
        QTest::newRow("German") << "1,5 h als Dauer" << "1 h 30 min";
        QTest::newRow("in Dauer") << "90 min in Dauer" << "1 h 30 min";
        QTest::newRow("seconds") << "3725 s as duration" << "1 h 2 min 5 s";
        QTest::newRow("days") << "51 h as duration" << "2 d 3 h";
        QTest::newRow("only minutes") << "0,5 h as duration" << "30 min";
        QTest::newRow("only seconds") << "45 s as duration" << "45 s";
        QTest::newRow("a part of a second") << "90,5 s as duration" << "1 min 30.5 s";
        QTest::newRow("calculated") << "3 × 50 min as duration" << "2 h 30 min";
        QTest::newRow("a week is seven days") << "1 Woche as duration" << "7 d";
        QTest::newRow("zero") << "0 s as duration" << "0 s";
        QTest::newRow("negative") << "30 min - 2 h as duration" << "−(1 h 30 min)";
        QTest::newRow("many days") << "1000 h as duration" << "41 d 16 h";
        // F-001: a result that is not exact is rounded to the shown
        // precision first, and 60 s carry over into a minute.
        QTest::newRow("not exact, two minutes") << "sqrt(2)^2 * 60 s as duration" << "2 min";
        QTest::newRow("not exact, one minute") << "sin(30) * 2 min as duration" << "1 min";
        QTest::newRow("just under an hour") << "3599.99999999999999999 s as duration" << "1 h";
        QTest::newRow("just under a day") << "86399.99999999999999999 s as duration" << "1 d";
        QTest::newRow("too long for hours") << "1e25 s as duration" << "1.157407407407407e+20 d";
        // Re-audit of F-001: a power of ten that is not exact.
        QTest::newRow("not exact, a tenth") << "cos(60) * 0.2 s as duration" << "0.1 s";
        QTest::newRow("not exact, a hundredth") << "sqrt(10)^2 * 1e-3 s as duration" << "0.01 s";
        QTest::newRow("not exact, too long for hours") << "cos(60) * 2e25 s as duration" << "1.157407407407407e+20 d";
    }
    void typedDuration() {
        QFETCH(QString, text);
        QFETCH(QString, result);
        QCOMPARE(shown(line(text)), result);
    }

    // What "as duration" shows is read back as the same time.
    void durationReadsBack_data() {
        QTest::addColumn<QString>("text");
        QTest::newRow("hours") << "1,5 h";
        QTest::newRow("seconds") << "3725 s";
        QTest::newRow("days") << "51 h";
        QTest::newRow("a part of a second") << "90,5 s";
    }
    void durationReadsBack() {
        QFETCH(QString, text);
        const QString duration = shown(line(text + " as duration"));
        QCOMPARE(shown(line(duration + " in s")), shown(line(text + " in s")));
    }

    void durationRefusals_data() {
        QTest::addColumn<QString>("text");
        QTest::newRow("a plain number") << "90 as duration";
        QTest::newRow("a length") << "5 km as duration";
        QTest::newRow("a rate") << "5 km/h as duration";
        QTest::newRow("money") << "5 € as duration";
    }
    void durationRefusals() {
        QFETCH(QString, text);
        const QVariantMap map = line(text);
        QCOMPARE(map.value("state").toString(), QString("error"));
        QCOMPARE(map.value("message").toString(), QString("Only an amount of time can be shown as a duration"));
    }

    // The words mean a way to show a result only as the whole target of a
    // conversion at the end of the line; anywhere else they are not
    // understood, as before.
    void wordsOnlyAsATarget_data() {
        QTest::addColumn<QString>("text");
        QTest::newRow("hex alone") << "5 hex";
        QTest::newRow("hex first") << "hex 5";
        QTest::newRow("after it") << "255 in hex + 1";
        QTest::newRow("two targets") << "255 in hex in binary";
        QTest::newRow("with a unit") << "5 km in hex m";
        QTest::newRow("fraction of") << "fraction of 5";
        QTest::newRow("bin in a sentence") << "bin 10 km gelaufen";
        QTest::newRow("duration first") << "Dauer 5 h";
    }
    void wordsOnlyAsATarget() {
        QFETCH(QString, text);
        const QVariantMap map = line(text);
        QVERIFY2(map.value("state").toString() == "error" || map.value("state").toString() == "note",
                 qPrintable(shown(map)));
        QVERIFY2(!map.contains("result") || map.value("result").toString().isEmpty(), qPrintable(shown(map)));
    }

    // The words may still name a line, as before 0.10.0 ("Dauer = 3 h" is in
    // the corpus); below that line the name holds.
    void wordsStayFreeForNames() {
        for (const char *name : {"Dauer", "Bruch", "hex", "bin", "duration", "fraction", "binary"})
            QVERIFY2(!FreeText::isReserved(QString::fromLatin1(name)), name);
        Notepad pad(m_dir.filePath("settings.json"));
        pad.setText("Dauer = 3 h\nDauer × 2\nDauer as duration");
        QCOMPARE(shown(pad.lines().at(0).toMap()), QString("3 h"));
        QCOMPARE(shown(pad.lines().at(1).toMap()), QString("6 h"));
        QCOMPARE(shown(pad.lines().at(2).toMap()), QString("3 h"));
    }

    // A name for such a line holds the plain value, like "in %".
    void aNameHoldsTheValue() {
        Notepad pad(m_dir.filePath("settings.json"));
        pad.setText("Teil = 0,75 as fraction\nTeil × 4\nZeit = 1,5 h as duration\nZeit × 2\nMaske = 255 in hex\nMaske + 1");
        QCOMPARE(shown(pad.lines().at(0).toMap()), QString("3/4"));
        QCOMPARE(shown(pad.lines().at(1).toMap()), QString("3"));
        QCOMPARE(shown(pad.lines().at(2).toMap()), QString("1 h 30 min"));
        QCOMPARE(shown(pad.lines().at(3).toMap()), QString("3 h"));
        QCOMPARE(shown(pad.lines().at(4).toMap()), QString("0xFF"));
        QCOMPARE(shown(pad.lines().at(5).toMap()), QString("256"));
    }

    // Such a result is no plain number for the memory keys.
    void noPlainNumber() {
        Notepad pad(m_dir.filePath("settings.json"));
        pad.setText("0,75 as fraction\n255 in hex\n0,75");
        QCOMPARE(pad.numberOf(0), QString());
        QCOMPARE(pad.numberOf(1), QString());
        QCOMPARE(pad.numberOf(2), QString("0.75"));
    }

    void readAsNamesTheForm() {
        QCOMPARE(line("0,75 as fraction").value("readAs").toString(), QString("0.75 → fraction"));
        QCOMPARE(line("255 in hex").value("readAs").toString(), QString("255 → hexadecimal"));
        QCOMPARE(line("5 in bin").value("readAs").toString(), QString("5 → binary"));
        QCOMPARE(line("1,5 h as duration").value("readAs").toString(), QString("1.5 hour → duration"));
    }

    // ---- The menu ----

    void offersForAPlainNumber() {
        Notepad pad(m_dir.filePath("settings.json"));
        pad.setText("0,75\n255\n1/3\n5");
        QCOMPARE(offers(pad, 0), QStringList{"Fraction → 3/4"});
        QCOMPARE(offers(pad, 1), (QStringList{"Hexadecimal → 0xFF", "Binary → 0b11111111"}));
        QCOMPARE(offers(pad, 2), QStringList{"Fraction → 1/3"});
        // 5 as a fraction is 5: nothing new to show.
        QCOMPARE(offers(pad, 3), (QStringList{"Hexadecimal → 0x5", "Binary → 0b101"}));
    }

    void offersOtherUnits() {
        Notepad pad(m_dir.filePath("settings.json"));
        pad.setText("5 km\n2 kg\n90 min\n20 °C");
        const QStringList length = offers(pad, 0);
        QVERIFY2(length.contains("m → 5,000 m"), qPrintable(length.join(" | ")));
        QVERIFY2(length.contains("mi → 3.10685596118667 mi"), qPrintable(length.join(" | ")));
        // The unit the result already has is not offered again.
        for (const QString &entry : length)
            QVERIFY2(!entry.startsWith("km →"), qPrintable(entry));
        // Only units of the result's kind.
        for (const QString &entry : length)
            QVERIFY2(!entry.contains("kg") && !entry.contains("°") && !entry.endsWith(" s"), qPrintable(entry));
        const QStringList mass = offers(pad, 1);
        QVERIFY2(mass.contains("lb → 4.409245243697552 lb"), qPrintable(mass.join(" | ")));
        QVERIFY2(mass.contains("g → 2,000 g"), qPrintable(mass.join(" | ")));
        const QStringList time = offers(pad, 2);
        QVERIFY2(time.contains("Duration → 1 h 30 min"), qPrintable(time.join(" | ")));
        QVERIFY2(time.contains("h → 1.5 h"), qPrintable(time.join(" | ")));
        QVERIFY2(time.contains("s → 5,400 s"), qPrintable(time.join(" | ")));
        const QStringList temperature = offers(pad, 3);
        QVERIFY2(temperature.contains("°F → 68 °F"), qPrintable(temperature.join(" | ")));
        QVERIFY2(temperature.contains("K → 293.15 K"), qPrintable(temperature.join(" | ")));
    }

    // Every entry gives exactly the result it promises once it is written
    // into the line, and the line is one calc reads itself.
    void everyOfferKeepsItsPromise_data() {
        QTest::addColumn<QString>("text");
        QTest::newRow("number") << "0,75";
        QTest::newRow("whole number") << "255";
        QTest::newRow("length") << "5 km";
        QTest::newRow("mass") << "2 kg";
        QTest::newRow("time") << "90 min";
        QTest::newRow("temperature") << "20 °C";
        QTest::newRow("speed") << "100 km/h";
        QTest::newRow("volume") << "0,5 l";
        QTest::newRow("area") << "100 m²";
        QTest::newRow("energy") << "3 kWh";
        QTest::newRow("power") << "100 PS";
        QTest::newRow("data") << "4 GB";
        QTest::newRow("pressure") << "2 bar";
        QTest::newRow("a calculation") << "3 × 50 min";
        QTest::newRow("with a name") << "Weg = 5 km";
        QTest::newRow("with a comment") << "5 km # to the lake";
        QTest::newRow("with an equals sign") << "5 km + 3 km =";
        QTest::newRow("already converted") << "5 km in mi";
        QTest::newRow("already a fraction") << "0,75 as fraction";
        QTest::newRow("label") << "Strecke: 5 km";
    }
    void everyOfferKeepsItsPromise() {
        QFETCH(QString, text);
        Notepad pad(m_dir.filePath("settings.json"));
        pad.setText(text);
        const QVariantList entries = pad.showAs(0);
        QVERIFY2(!entries.isEmpty(), qPrintable(text));
        QVERIFY(entries.size() <= 12);
        const QString before = shown(pad.lines().constFirst().toMap());
        QSet<QString> results;
        for (const QVariant &entry : entries) {
            const QVariantMap map = entry.toMap();
            const QString label = map.value("label").toString();
            QVERIFY2(map.value("result").toString() != before, qPrintable(text + ": " + label + " shows nothing new"));
            QVERIFY2(!results.contains(map.value("result").toString()), qPrintable(text + ": " + label + " twice"));
            results << map.value("result").toString();
            QString changed = text;
            changed.replace(map.value("start").toInt(), map.value("end").toInt() - map.value("start").toInt(),
                            map.value("text").toString());
            Notepad other(m_dir.filePath("settings.json"));
            other.setText(changed);
            QVERIFY2(shown(other.lines().constFirst().toMap()) == map.value("result").toString(),
                     qPrintable(QString("%1 → “%2”: promised %3, got %4")
                                    .arg(text, changed, map.value("result").toString(), shown(other.lines().constFirst().toMap()))));
            QVERIFY(map.value("cursor").toInt() >= map.value("start").toInt());
            QVERIFY(map.value("cursor").toInt() <= changed.size());
        }
    }

    // Where the conversion is written: after what the line calculates, in
    // front of a comment, in place of a conversion that is already there
    // and of a trailing "=".
    void whereItIsWritten() {
        Notepad pad(m_dir.filePath("settings.json"));
        pad.setText("5 km\nWeg = 5 km # to the lake\n5 km in mi\n5 km + 3 km =\n0,75 as fraction");
        QCOMPARE(applied(pad, 0, "m").split('\n').at(0), QString("5 km in m"));
        QCOMPARE(applied(pad, 1, "m").split('\n').at(1), QString("Weg = 5 km in m # to the lake"));
        QCOMPARE(applied(pad, 2, "m").split('\n').at(2), QString("5 km in m"));
        QCOMPARE(applied(pad, 3, "m").split('\n').at(3), QString("5 km + 3 km in m"));
        QVERIFY(offers(pad, 4).isEmpty() || !offers(pad, 4).join(' ').contains("Fraction"));
    }

    // F-002: "5 in cm" answered as inches keeps the inches: no plain
    // number on offer, and another length is still 5 inches.
    void inchesStayInches() {
        Notepad pad(m_dir.filePath("settings.json"));
        pad.setText("5 in cm");
        pad.answer(0, "inch", "inches", false);
        QCOMPARE(shown(pad.lines().constFirst().toMap()), QString("12.7 cm"));
        const QStringList entries = offers(pad, 0);
        QVERIFY2(!entries.isEmpty(), "no offers");
        for (const QString &entry : entries) {
            QVERIFY2(!entry.startsWith("Decimal") && !entry.startsWith("Hexadecimal") && !entry.startsWith("Binary")
                         && !entry.startsWith("Fraction"),
                     qPrintable(entries.join(" | ")));
        }
        QVERIFY2(entries.contains("mm → 127 mm"), qPrintable(entries.join(" | ")));
        pad.setText(applied(pad, 0, "mm"));
        QCOMPARE(pad.lines().constFirst().toMap().value("state").toString(), QString("ok"));
        QCOMPARE(shown(pad.lines().constFirst().toMap()), QString("127 mm"));
    }

    // "A number before 'in' is in inches", answered for always, makes no
    // plain number a length: its menu offers no units ("0,75 in mm" would
    // calculate, as 0.75 inches).
    void alwaysInchesMakesNoNumberALength() {
        Notepad pad(m_dir.filePath("settings-inches.json"));
        pad.setText("5 in cm\n0,75\n255\n0,75 as fraction");
        pad.answer(0, "inch", "inches", true);
        QCOMPARE(shown(pad.lines().constFirst().toMap()), QString("12.7 cm"));
        QCOMPARE(offers(pad, 1), QStringList{"Fraction → 3/4"});
        QCOMPARE(offers(pad, 2), (QStringList{"Hexadecimal → 0xFF", "Binary → 0b11111111"}));
        QCOMPARE(offers(pad, 3), QStringList{"Decimal → 0.75"});
        // The inches themselves keep their lengths.
        QVERIFY2(offers(pad, 0).contains("mm → 127 mm"), qPrintable(offers(pad, 0).join(" | ")));
    }

    // F-003: a "this time" answer goes with the line when the menu writes
    // a conversion into it; calc does not ask again.
    void menuKeepsThisTimeAnswers() {
        Notepad pad(m_dir.filePath("settings.json"));
        pad.setText("1,000 m");
        pad.answer(0, "comma3", "thousands", false);
        QCOMPARE(shown(pad.lines().constFirst().toMap()), QString("1 km"));
        QVariantMap mm;
        for (const QVariant &entry : pad.showAs(0))
            if (entry.toMap().value("label").toString() == QLatin1String("mm"))
                mm = entry.toMap();
        QVERIFY2(!mm.isEmpty(), qPrintable(offers(pad, 0).join(" | ")));
        const QVariantMap used = pad.useShowAs(0, mm);
        QCOMPARE(used.value("text").toString(), mm.value("text").toString());
        pad.setText(applied(pad, 0, "mm"));
        QCOMPARE(pad.text(), QString("1,000 m in mm"));
        QCOMPARE(pad.lines().constFirst().toMap().value("state").toString(), QString("ok"));
        QCOMPARE(shown(pad.lines().constFirst().toMap()), QString("1,000,000 mm"));
        // Nothing for a line that is not there or an entry outside the line.
        QVERIFY(pad.useShowAs(5, mm).isEmpty());
        QVariantMap outside = mm;
        outside["end"] = 100;
        QVERIFY(pad.useShowAs(0, outside).isEmpty());
    }

    void currencyOffers() {
        // No rates in this test: money offers nothing it cannot calculate.
        Notepad pad(m_dir.filePath("settings.json"));
        pad.setText("5 €");
        for (const QVariant &entry : pad.showAs(0))
            QVERIFY(!entry.toMap().value("result").toString().isEmpty());
    }

    // Nothing for a line without a finished result, and nothing out of range.
    void nothingWithoutAResult() {
        Notepad pad(m_dir.filePath("settings.json"));
        pad.setText("hallo\n5 +\n5 / 0\n\n1,000");
        for (int i = -1; i <= 6; ++i)
            QVERIFY2(pad.showAs(i).isEmpty(), qPrintable(QString::number(i)));
    }

    // Lines that use the lines above offer the same.
    void worksWithTheLineAbove() {
        Notepad pad(m_dir.filePath("settings.json"));
        pad.setText("60 min\n+ 30 min");
        QCOMPARE(shown(pad.lines().at(1).toMap()), QString("90 min"));
        QVERIFY2(offers(pad, 1).contains("Duration → 1 h 30 min"), qPrintable(offers(pad, 1).join(" | ")));
        QCOMPARE(applied(pad, 1, "Duration").split('\n').at(1), QString("+ 30 min as duration"));
        // Asking changes nothing in the notepad.
        QCOMPARE(shown(pad.lines().at(0).toMap()), QString("60 min"));
        QCOMPARE(shown(pad.lines().at(1).toMap()), QString("90 min"));
    }

    // A sum offers the units of its kind, written behind "Summe"; a sum
    // already converted offers the others in place of its conversion.
    void aSumOffersUnits() {
        Notepad pad(m_dir.filePath("settings.json"));
        pad.setText("30 min\n90 min\nSumme");
        // "h → 2 h" is "Duration → 2 h" already.
        QVERIFY2(offers(pad, 2).contains("s → 7,200 s"), qPrintable(offers(pad, 2).join(" | ")));
        QCOMPARE(applied(pad, 2, "s").split('\n').at(2), QString("Summe in s"));
        pad.setText("30 min\n90 min\nSumme in h");
        QVERIFY2(offers(pad, 2).contains("min → 120 min"), qPrintable(offers(pad, 2).join(" | ")));
        QCOMPARE(applied(pad, 2, "min").split('\n').at(2), QString("Summe in min"));
        pad.setText("2 km\n4 km\nMittel # Schnitt");
        QCOMPARE(applied(pad, 2, "m").split('\n').at(2), QString("Mittel in m # Schnitt"));
    }

    // Asking for the offers leaves every stored value as it was: the line
    // below still calculates with the value above.
    void askingChangesNothing() {
        Notepad pad(m_dir.filePath("settings.json"));
        pad.setText("Weg = 5 km\nWeg × 2\n+ 1 km\nSumme");
        const QVariantList before = pad.lines();
        for (int i = 0; i < 4; ++i)
            pad.showAs(i);
        QCOMPARE(pad.lines(), before);
        pad.setText("Weg = 5 km\nWeg × 2\n+ 1 km\nSumme\nWeg × 3");
        QCOMPARE(shown(pad.lines().at(4).toMap()), QString("15 km"));
        QCOMPARE(shown(pad.lines().at(3).toMap()), QString("26 km"));
    }

    void offersAreQuick() {
        Notepad pad(m_dir.filePath("settings.json"));
        pad.setText("100 km/h");
        QElapsedTimer timer;
        timer.start();
        const int count = pad.showAs(0).size();
        const qint64 ms = timer.elapsed();
        qInfo("showAs: %d entries in %lld ms", count, ms);
        QVERIFY2(ms < 400, qPrintable(QString::number(ms)));
    }
};

CALC_TEST(ShowAsTests)
#include "test_showas.moc"
