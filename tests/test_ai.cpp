#include <QtTest>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QTcpServer>
#include <QTcpSocket>

#include "aibench.h"
#include "aihelper.h"
#include "freetext.h"
#include "notepad.h"
#include "qalc.h"
#include "ratetable.h"
#include "fakeserver.h"
#include "testregistry.h"

namespace {

// Exchange rates for currency lines: libqalculate's bundled table, nothing
// fetched, nothing of the user's.
struct BundledRates {
    QTemporaryDir dir;
    RateTable rates{dir.path(), QUrl::fromLocalFile(dir.filePath("none")), QUrl::fromLocalFile(dir.filePath("none")),
                    QStringLiteral("/usr/share/qalculate"), RateTable::StartLater};
};

// Asks once and returns the answer. No answer at all is a failure of the
// calling test by itself: Answer::status defaults to Failed, so a test that
// expects Failed would otherwise pass although answered() never came.
AiClient::Answer askOnce(AiClient &client, const QString &line) {
    AiClient::Answer answer;
    bool done = false;
    const QMetaObject::Connection connection =
        QObject::connect(&client, &AiClient::answered, &client, [&](const QString &, const AiClient::Answer &a) {
            answer = a;
            done = true;
        });
    client.ask(line);
    QTest::qWaitFor([&] { return done; }, 15000);
    QObject::disconnect(connection);
    if (!done) {
        answer.detail = QStringLiteral("no answer within 15 s");
        QTest::qFail("askOnce: no answered() within 15 s", __FILE__, __LINE__);
    }
    return answer;
}

} // namespace

class AiTests : public QObject {
    Q_OBJECT

private slots:
    void maskReplacesEveryNumber_data() {
        QTest::addColumn<QString>("line");
        QTest::addColumn<QString>("masked");
        QTest::addColumn<QStringList>("numbers");
        QTest::newRow("vat") << "19 Prozent Mehrwertsteuer auf 240 Euro" << "N1 Prozent Mehrwertsteuer auf N2 Euro"
                             << QStringList{"19", "240"};
        QTest::newRow("comma") << "Rechnung 47,50 €, 10% Trinkgeld" << "Rechnung N1 €, N2% Trinkgeld"
                               << QStringList{"47,50", "10"};
        QTest::newRow("glued unit") << "5kg Äpfel für 6.75 EUR" << "N1kg Äpfel für N2 EUR" << QStringList{"5", "6.75"};
        QTest::newRow("thousands") << "1.200 Euro über 8 Jahre" << "N1 Euro über N2 Jahre" << QStringList{"1.200", "8"};
        QTest::newRow("exponent") << "2e5 Bytes in MB" << "N1 Bytes in MB" << QStringList{"2e5"};
        QTest::newRow("no number") << "Einkaufsliste" << "Einkaufsliste" << QStringList{};
    }

    void maskReplacesEveryNumber() {
        QFETCH(QString, line);
        QFETCH(QString, masked);
        QFETCH(QStringList, numbers);
        const Ai::Masked m = Ai::mask(line);
        QCOMPARE(m.text, masked);
        QCOMPARE(m.numbers, numbers);
    }

    // Numbers written as words are masked like digits; their numerals come
    // back in calc's line.
    void numberWordsBecomePlaceholders_data() {
        QTest::addColumn<QString>("line");
        QTest::addColumn<QString>("masked");
        QTest::addColumn<QStringList>("numbers");
        const auto row = [](const char *line, const char *masked, const QStringList &numbers) {
            QTest::newRow(line) << QString::fromUtf8(line) << QString::fromUtf8(masked) << numbers;
        };
        row("zwei mal dreißig", "N1 mal N2", {"2", "30"});
        row("zwo mal dreissig", "N1 mal N2", {"2", "30"});
        row("zweihundertdreiundzwanzig Euro plus 5", "N1 Euro plus N2", {"223", "5"});
        row("Dreißig Prozent von fünfhundert", "N1 Prozent von N2", {"30", "500"});
        row("fuenf Karten zu zwoelf Euro", "N1 Karten zu N2 Euro", {"5", "12"});
        row("eintausendfünfhundert durch drei", "N1 durch N2", {"1500", "3"});
        row("hundertundeins plus hunderteins", "N1 plus N2", {"101", "101"});
        row("neunzehnhundertneunzig plus elf", "N1 plus N2", {"1990", "11"});
        row("achtundachtzigtausendacht Euro auf 8 Leute", "N1 Euro auf N2 Leute", {"88008", "8"});
        row("tausend Euro auf 3 Leute", "N1 Euro auf N2 Leute", {"1000", "3"});
        row("dreimal 5 Euro", "N1mal N2 Euro", {"3", "5"});
        row("zweieinhalb Stunden zu 40 Euro", "N1 Stunden zu N2 Euro", {"2.5", "40"});
        row("zwei hundert Euro durch 4", "N1 Euro durch N2", {"200", "4"});
        row("hundert tausend Euro durch acht", "N1 Euro durch N2", {"100000", "8"});
        row("eins plus eins", "N1 plus N2", {"1", "1"});
        row("null Prozent von 80", "N1 Prozent von N2", {"0", "80"});
        row("fünf mal sieben", "N1 mal N2", {"5", "7"});
        row("sieben Äpfel zu 2 Euro", "N1 Äpfel zu N2 Euro", {"7", "2"});
        row("Summe aus drei, vier und acht.", "Summe aus N1, N2 und N3.", {"3", "4", "8"});
        row("zwei Millionen durch 5", "N1 Millionen durch N2", {"2", "5"});
        row("Pegel -drei plus 5", "Pegel -N1 plus N2", {"3", "5"});
        row("fu\xcc\x88nf mal 3", "N1 mal N2", {"5", "3"}); // decomposed ü
        row("twenty-three percent of 80", "N1 percent of N2", {"23", "80"});
        row("Twenty three percent of eighty", "N1 percent of N2", {"23", "80"});
        row("two hundred and five dollars plus 3", "N1 dollars plus N2", {"205", "3"});
        row("split a hundred and fifty dollars by 3", "split a N1 dollars by N2", {"150", "3"});
        row("three thousand two hundred divided by eleven", "N1 divided by N2", {"3200", "11"});
        row("two hundred thousand over 12 months", "N1 over N2 months", {"200000", "12"});
        row("one dollar plus 20 cents", "N1 dollar plus N2 cents", {"1", "20"});
        row("sum of two hundred and three hundred", "sum of N1 and N2", {"200", "300"});
    }

    void numberWordsBecomePlaceholders() {
        QFETCH(QString, line);
        QFETCH(QString, masked);
        QFETCH(QStringList, numbers);
        const Ai::Masked m = Ai::mask(line);
        QCOMPARE(m.text, masked);
        QCOMPARE(m.numbers, numbers);
        QVERIFY(Ai::clean(m));
        // calc reads each one put back as that number.
        for (const QString &n : numbers)
            QCOMPARE(FreeText::translate(n).english.trimmed(), n);
    }

    // A word that is no number for sure stays wording, as before.
    void ordinaryWordsAreNoNumbers_data() {
        QTest::addColumn<QString>("line");
        QTest::addColumn<QString>("masked");
        const auto row = [](const char *line, const char *masked) {
            QTest::newRow(line) << QString::fromUtf8(line) << QString::fromUtf8(masked);
        };
        // The article, and "eins", "one", "null" away from a calculation.
        row("ein Eis für 3 Euro", "ein Eis für N1 Euro");
        row("eine Kugel und einen Keks zu 2 Euro", "eine Kugel und einen Keks zu N1 Euro");
        row("eins von 5 Geräten ist kaputt", "eins von N1 Geräten ist kaputt");
        row("one of the 5 items", "one of the N1 items");
        row("null Bock auf 3 Termine", "null Bock auf N1 Termine");
        // Nouns, verbs and other words of the same spelling.
        row("eine Vier in Mathe bei 5 Noten", "eine Vier in Mathe bei N1 Noten");
        row("die Elf zahlt 30 Euro", "die Elf zahlt N1 Euro");
        row("the elf costs 12 dollars", "the elf costs N1 dollars");
        row("gib acht auf 5 Euro", "gib acht auf N1 Euro");
        row("vor 3 Hunden in acht nehmen", "vor N1 Hunden in acht nehmen");
        row("200 g Mehl sieben", "N1 g Mehl sieben");
        row("200 g Mehl sieben und rühren", "N1 g Mehl sieben und rühren");
        // Parts of longer words.
        row("zweite Rate 50 Euro", "zweite Rate N1 Euro");
        row("Achtung 5 Euro", "Achtung N1 Euro");
        row("manchmal 5 Euro, einmal 3 Euro", "manchmal N1 Euro, einmal N2 Euro");
        row("tausende Euro für 3 Leute", "tausende Euro für N1 Leute");
        row("Zehner und Zwanziger, 3 Stück", "Zehner und Zwanziger, N1 Stück");
        row("drei-Zimmer-Wohnung für 900 Euro", "drei-Zimmer-Wohnung für N1 Euro");
        row("three-year loan of 900", "three-year loan of N1");
        row("Hundertschaft mit 80 Leuten", "Hundertschaft mit N1 Leuten");
        // More than one reading.
        row("halb drei, 2 Stunden", "halb drei, N1 Stunden");
        row("half past three, 2 hours", "half past three, N1 hours");
        row("fünf vor zwölf, 3 Leute", "fünf vor zwölf, N1 Leute");
        row("ein paar hundert Euro durch 4", "ein paar hundert Euro durch N1");
        row("a few hundred dollars by 4", "a few hundred dollars by N1");
        row("a couple of hundred dollars by 4", "a couple of hundred dollars by N1");
        row("5 tausend Euro durch 4", "N1 tausend Euro durch N2");
        row("5 hundert Euro durch 4", "N1 hundert Euro durch N2");
        row("100 zwei Euro Münzen", "N1 zwei Euro Münzen");
        row("zwei 500 Euro Scheine", "zwei N1 Euro Scheine");
        row("zwei fünf mal 3", "zwei fünf mal N1");
        row("hundert zwei Euro Münzen mal 3", "hundert zwei Euro Münzen mal N1");
        row("zwei Komma fünf mal 3", "zwei Komma fünf mal N1");
        row("one point five times 3", "one point five times N1");
        row("zwei,fünf mal 3", "zwei,fünf mal N1");
        row("zwei-drei Leute zu 5 Euro", "zwei-drei Leute zu N1 Euro");
        row("fünf und zwanzig Euro plus 3", "fünf und zwanzig Euro plus N1");
        row("sum of two hundred and five, divided by 3", "sum of two hundred and five, divided by N1");
        row("two two dollar bills, 3 times", "two two dollar bills, N1 times");
        row("dreizwei mal 3", "dreizwei mal N1");
        row("zehnzwanzig mal 3", "zehnzwanzig mal N1");
    }

    void ordinaryWordsAreNoNumbers() {
        QFETCH(QString, line);
        QFETCH(QString, masked);
        QCOMPARE(Ai::mask(line).text, masked);
    }

    // F-002: no number word leaves as typed. Numbers side by side that are
    // no one number are masked each ("dreimal fünf" is 3 times 5), or the
    // line is not sent at all when calc cannot read them safely ("zehn
    // zwanzig", "zwei Komma fünf", "5 hundert").
    void numberWordsNeverLeaveAsTyped() {
        const QList<std::tuple<QString, QString, QStringList>> masked{
            {"dreimal fünf Euro", "N1mal N2 Euro", {"3", "5"}},
            {"zweimal hundert Euro", "N1mal N2 Euro", {"2", "100"}},
            {"viermal zwanzig Minuten", "N1mal N2 Minuten", {"4", "20"}},
            {"dreimal fünfundzwanzig Euro plus 3", "N1mal N2 Euro plus N3", {"3", "25", "3"}},
            {"zweieinhalb tausend", "N1", {"2500"}},
            {"zweieinhalb tausend Euro durch 4", "N1 Euro durch N2", {"2500", "4"}},
            {"dreieinhalb hundert Euro", "N1 Euro", {"350"}},
            {"-eins kg", "-N1 kg", {"1"}},
            {"-one kg", "-N1 kg", {"1"}},
            {"−zwei Grad plus 5", "−N1 Grad plus N2", {"2", "5"}},
        };
        for (const auto &[line, text, numbers] : masked) {
            const Ai::Masked m = Ai::mask(line);
            QCOMPARE(m.text, text);
            QCOMPARE(m.numbers, numbers);
            QVERIFY2(Ai::clean(m), qPrintable(line));
        }
        // Not one number and not two clear ones: the line stays here.
        for (const char *line : {"zehn zwanzig", "zehn zwanzig Euro mal 3", "zwei fünf mal 3", "hundert zwei Euro Münzen mal 3",
                                 "two two dollar bills, 3 times", "5 hundert Euro durch 4", "5 tausend Euro durch 4",
                                 "100 zwei Euro Münzen", "zwei 500 Euro Scheine", "zwei Komma fünf mal 3",
                                 "one point five times 3", "zwei,fünf mal 3", "zwei/drei von 90 Euro", "fünf und zwanzig Euro plus 3",
                                 "sum of two hundred and five, divided by 3", "zwei-drei Leute zu 5 Euro", "two-three people at 5 dollars",
                                 "zweieinhalb fünf"}) {
            QVERIFY2(!Ai::clean(Ai::mask(QString::fromUtf8(line))), line);
        }
        // A word that is no number here still goes as wording: the article,
        // "eins" and "one" away from a calculation, nouns and verbs of the
        // same spelling, parts of longer words, clock times, vague amounts.
        for (const char *line : {"ein Eis für 3 Euro", "eins von 5 Geräten ist kaputt", "one of the 5 items", "null Bock auf 3 Termine",
                                 "eine Vier in Mathe bei 5 Noten", "die Elf zahlt 30 Euro", "the elf costs 12 dollars",
                                 "gib acht auf 5 Euro", "200 g Mehl sieben", "zweite Rate 50 Euro", "drei-Zimmer-Wohnung für 900 Euro",
                                 "three-year loan of 900", "Hundertschaft mit 80 Leuten", "halb drei, 2 Stunden",
                                 "half past three, 2 hours", "fünf vor zwölf, 3 Leute", "ein paar hundert Euro durch 4",
                                 "a few hundred dollars by 4", "manchmal 5 Euro, einmal 3 Euro"}) {
            const QString typed = QString::fromUtf8(line);
            QVERIFY2(Ai::clean(Ai::mask(typed)), line);
        }
        // A list's dash is no sign: "eins" there is wording as before.
        QCOMPARE(Ai::mask("- eins von 5 Geräten ist kaputt").text, QString("- eins von N1 Geräten ist kaputt"));
    }

    // A notepad name that is a number word stays the name it is sent as.
    void aNameIsNoNumberWord() {
        QCOMPARE(Ai::mask("Vier Wände plus drei Stühle mal 5", {"Vier Wände"}).text,
                 QString("Vier Wände plus N1 Stühle mal N2"));
        QCOMPARE(Ai::mask("zwölf mal 5", {"Zwölf"}).text, QString("zwölf mal N1"));
        QCOMPARE(Ai::mask("zwölf mal 5").text, QString("N1 mal N2"));
    }

    // Over the whole test list: no digit of a sentence goes out, except the
    // placeholder numbers themselves.
    void noTypedDigitLeavesInTheTestList() {
        QFile file(QStringLiteral(CALC_SOURCE_DIR "/tests/ai/sentences.tsv"));
        QVERIFY(file.open(QIODevice::ReadOnly | QIODevice::Text));
        int lines = 0;
        const QRegularExpression placeholder("(?<![\\p{L}\\p{Nd}_])N\\d+", QRegularExpression::UseUnicodePropertiesOption);
        for (const QByteArray &raw : file.readAll().split('\n')) {
            const QString row = QString::fromUtf8(raw);
            if (row.isEmpty() || row.startsWith('#'))
                continue;
            const QString sentence = row.split('\t').value(2);
            QString sent = Ai::mask(sentence).text;
            sent.remove(placeholder);
            QVERIFY2(!sent.contains(QRegularExpression("\\d", QRegularExpression::UseUnicodePropertiesOption)),
                     qPrintable(sentence + " -> " + sent));
            QVERIFY2(Ai::clean(Ai::mask(sentence)), qPrintable(sentence));
            const QByteArray body = Ai::requestBody(Ai::Options{"m", Ai::allowedProviders(), Ai::Options::Default}, Ai::mask(sentence).text, {});
            const QString user = QJsonDocument::fromJson(body).object()["messages"].toArray()[1].toObject()["content"].toString();
            QCOMPARE(user, Ai::mask(sentence).text);
            ++lines;
        }
        QVERIFY(lines >= 170);
    }

    void unmaskPutsNumbersBack() {
        QString error;
        QCOMPARE(Ai::unmask("N2 EUR * N1%", {"19", "240"}, &error), QString("240 EUR * 19%"));
        QVERIFY(error.isEmpty());
        QCOMPARE(Ai::unmask("(N1 + N2 + N3) / 3", {"7,5", "8", "9,25"}), QString("(7,5 + 8 + 9,25) / 3"));
        QCOMPARE(Ai::unmask("N1kg to lb", {"5"}), QString("5kg to lb"));
        QCOMPARE(Ai::unmask("Miete * 6", {}), QString("Miete * 6"));
    }

    void unmaskRefusesLostOrInventedNumbers() {
        QString error;
        QVERIFY(Ai::unmask("N1 * 2", {"19", "240"}, &error).isEmpty()); // N2 lost
        QVERIFY(error.contains("N2"));
        QVERIFY(Ai::unmask("N1 * N3", {"19", "240"}, &error).isEmpty()); // N3 never sent
        QVERIFY(error.contains("N3"));
        QVERIFY(Ai::unmask("N0 + N1 + N2", {"1", "2"}, &error).isEmpty());
        // A percent divided by 100 twice gives a plausible wrong number.
        for (const QString &twice : {QString("N2 EUR * N1% / 100"), QString("(N2 * N1%)/100"), QString("N2 * N1 % * 0.01")}) {
            QVERIFY2(Ai::unmask(twice, {"7", "12,50"}, &error).isEmpty(), qPrintable(twice));
            QVERIFY(error.contains("twice"));
        }
        QCOMPARE(Ai::unmask("N2 * N1% / 1000", {"7", "5"}), QString("5 * 7% / 1000"));
        // A percent behind a closing parenthesis is still a percent before
        // "/ 100 kg": no price per hundred units.
        for (const QString &twice : {QString("(N2 EUR * N1%) / 100 kg"), QString("(N1%) / 100 kg * N2 EUR"),
                                     QString("N2 EUR * (N1%) / 100 g")}) {
            QVERIFY2(Ai::unmask(twice, {"19", "240"}, &error).isEmpty(), qPrintable(twice));
            QVERIFY(error.contains("twice"));
        }
        QCOMPARE(Ai::unmask("N2 EUR / 100 g * N1 g", {"250", "1,99"}), QString("1,99 EUR / 100 g * 250 g"));
        // A placeholder comes back as sent: "N01" would slip past the
        // checks that compare placeholders by their text.
        QVERIFY(Ai::unmask("N2 EUR + N01 EUR", {"500", "200"}, &error).isEmpty());
        QVERIFY(error.contains("not as sent"));
        QVERIFY(Ai::unmask("N02 * N1", {"500", "200"}, &error).isEmpty());
        // A number the model brings itself is a made-up fact unless it is a
        // constant the wording implies.
        QVERIFY(Ai::unmask("N1 * 3700000", {"2"}, &error).isEmpty());
        QVERIFY(error.contains("3700000"));
        QVERIFY(Ai::unmask("N1 * 1.852 to km/h", {"25"}, &error).isEmpty());
        QCOMPARE(Ai::unmask("N1 / 12", {"4,20"}), QString("4,20 / 12"));
        QCOMPARE(Ai::unmask("N1 h * 60 to min", {"3"}), QString("3 h * 60 to min"));
        QCOMPARE(Ai::unmask("N1 m^2 * N2 EUR/m^2", {"85", "11,80"}), QString("85 m^2 * 11,80 EUR/m^2"));
        // Money is not divided by a year.
        QVERIFY(Ai::unmask("N1 EUR * N2% / 1 year", {"12000", "3,5"}, &error).isEmpty());
        QVERIFY(error.contains("time unit"));
        QCOMPARE(Ai::unmask("N1 km / (N2 min) to km/h", {"10", "52"}), QString("10 km / (52 min) to km/h"));
        QCOMPARE(Ai::unmask("N1 EUR/month * N2 year", {"29,99", "2"}), QString("29,99 EUR/month * 2 year"));
        QCOMPARE(Ai::unmask("(N2 - N1) / N1 * 100", {"7", "8"}), QString("(8 - 7) / 7 * 100"));
    }

    // Digits mask() cannot replace never leave: such a line is not clean.
    void cleanRefusesHiddenDigits_data() {
        QTest::addColumn<QString>("line");
        QTest::addColumn<QStringList>("names");
        QTest::addColumn<bool>("clean");
        QTest::newRow("plain") << "19 Prozent Mehrwertsteuer auf 240 Euro" << QStringList{} << true;
        QTest::newRow("name") << "Miete für ein halbes Jahr" << QStringList{"Miete"} << true;
        QTest::newRow("password") << "PIN hunter2 plus 5" << QStringList{} << false;
        QTest::newRow("invoice") << "Rechnung A4711 über 50 Euro" << QStringList{} << false;
        QTest::newRow("quarter") << "Q3 Umsatz 1200 Euro" << QStringList{} << false;
        QTest::newRow("glued x") << "3x5 Meter" << QStringList{} << false;
        QTest::newRow("variable") << "x2 + 5" << QStringList{} << false;
        QTest::newRow("iban") << "IBAN DE89 3704 0044 plus 5" << QStringList{} << false;
        QTest::newRow("underscore") << "Rechnung_2024_17 + 5" << QStringList{} << false;
        QTest::newRow("fullwidth") << "１２３ Euro mal 2" << QStringList{} << false;
        QTest::newRow("arabic-indic") << "٣٠٠ Euro mal 2" << QStringList{} << false;
        QTest::newRow("typed placeholder") << "Konto N7 plus 5" << QStringList{} << false;
        QTest::newRow("name with digit") << "Konto2 für ein halbes Jahr" << QStringList{"Konto2"} << false;
        // Number signs that are not digits are numbers all the same (ROB-6,
        // AIF-7); only ² and ³ stay, as exponents of units.
        QTest::newRow("half") << "½ Liter Milch für drei Leute" << QStringList{} << false;
        QTest::newRow("quarter cake") << "¼ Kuchen pro Person" << QStringList{} << false;
        QTest::newRow("three quarters") << "¾ Liter Milch in ml" << QStringList{} << false;
        QTest::newRow("third") << "⅓ von 300" << QStringList{} << false;
        QTest::newRow("superscript six") << "10⁶ Euro in Dollar" << QStringList{} << false;
        QTest::newRow("superscript one") << "10¹ Euro in Dollar" << QStringList{} << false;
        QTest::newRow("subscript") << "CO₂ Ausstoß 5 kg mal 3" << QStringList{} << false;
        QTest::newRow("circled") << "① plus ②" << QStringList{} << false;
        QTest::newRow("parenthesised") << "⑴ plus 2" << QStringList{} << false;
        QTest::newRow("roman") << "Ⅻ Stunden in Minuten" << QStringList{} << false;
        QTest::newRow("name with half") << "Anteil½ für ein halbes Jahr" << QStringList{"Anteil½"} << false;
        QTest::newRow("square metres") << "Wohnung 85 m² zu 11 Euro pro m²" << QStringList{} << true;
        QTest::newRow("cubic metres") << "Raum 20 m³ Luft mal 3" << QStringList{} << true;
        // Units written with a digit hide no number of the user (AIF-10).
        QTest::newRow("m2") << "Wohnung 85 m2 zu 11 Euro pro m2" << QStringList{} << true;
        QTest::newRow("m3") << "Raum 20 m3 Luft" << QStringList{} << true;
        QTest::newRow("glued m2") << "Wohnung 85m2 zu 11 Euro" << QStringList{} << true;
        QTest::newRow("units in any case") << "5 KM2 und 3 Cm3 und 2 mm2 und 4 MM3 und 1 dm2 und 7 dm3 und 2 cm2"
                                           << QStringList{} << true;
        QTest::newRow("km2") << "Fläche 12 km2 in ha" << QStringList{} << true;
        QTest::newRow("CO2") << "CO2 Ausstoß 5 kg mal 3" << QStringList{} << true;
        QTest::newRow("co2") << "co2 Ausstoß 5 kg mal 3" << QStringList{} << true;
        QTest::newRow("m4") << "Raum 20 m4 Luft" << QStringList{} << false;
        QTest::newRow("km3") << "Raum 20 km3 Luft" << QStringList{} << false;
        QTest::newRow("m22") << "Raum 20 m22 Luft" << QStringList{} << false;
        QTest::newRow("Am2") << "Raum 20 Am2 Luft" << QStringList{} << false;
        QTest::newRow("m2 glued after") << "Raum 20 m2x Luft" << QStringList{} << false;
        QTest::newRow("CO22") << "CO22 Ausstoß 5 kg" << QStringList{} << false;
        QTest::newRow("m2 glued to a number") << "Code 4m2 mal 5" << QStringList{} << true;
        QTest::newRow("name m2") << "m2 für ein halbes Jahr" << QStringList{"Raum2"} << false;
        // Number signs outside the Basic Multilingual Plane are whole
        // characters of two UTF-16 units; ² and ³ are unit exponents only
        // right after a letter (RAI-4, CEN-4).
        QTest::newRow("mathematical bold digits") << "Kontonummer 𝟏𝟐𝟑𝟒𝟓𝟔 hat 50 Euro bitte" << QStringList{} << false;
        QTest::newRow("mathematical monospace digits") << "Konto 𝟷𝟸𝟹 plus 3 bitte" << QStringList{} << false;
        QTest::newRow("digit comma") << "Konto 🄂 plus drei" << QStringList{} << false;
        QTest::newRow("name with a bold digit") << "Konto𝟏 für ein halbes Jahr" << QStringList{"Konto𝟏"} << false;
        QTest::newRow("superscripts as a number") << "PIN ²²³³ für 5 Karten bitte" << QStringList{} << false;
        QTest::newRow("room number") << "Zimmer ³²³ kostet 80 Euro pro Nacht für drei Nächte" << QStringList{} << false;
        QTest::newRow("square of a number") << "Fläche 5² mal drei bitte" << QStringList{} << false;
        QTest::newRow("cube of a number") << "Preis 10³ Euro plus Steuer" << QStringList{} << false;
        QTest::newRow("square of ten") << "Preis 10² Euro plus Steuer" << QStringList{} << false;
        QTest::newRow("cube in dollar") << "10³ Euro in Dollar" << QStringList{} << false;
        QTest::newRow("exponent twice") << "Raum 20 m²² Luft" << QStringList{} << false;
        QTest::newRow("name with a square") << "Fläche² für ein halbes Jahr" << QStringList{"Fläche²"} << true;
        QTest::newRow("square centimetres") << "Fliese 20 cm² mal 30 Stück bitte" << QStringList{} << true;
        QTest::newRow("glued square metres") << "Wohnung 85m² zu 11 Euro" << QStringList{} << true;
    }

    void cleanRefusesHiddenDigits() {
        QFETCH(QString, line);
        QFETCH(QStringList, names);
        QFETCH(bool, clean);
        QCOMPARE(Ai::clean(Ai::mask(line), names), clean);
    }

    // The model's own numbers are read the way calc reads them, so an
    // exponent, a decimal comma or a digit glued to a placeholder is never
    // a whitelisted constant.
    void unmaskRefusesDisguisedNumbers() {
        for (const QString &bad : {QString("N1 * 9e9"), QString("N1 * 2e5"), QString("N1 * .37"), QString("N1 * 3,7"),
                                   QString("N1 * 12,5"), QString("N1 * 3 7"), QString("N1.5 * 2"), QString("N1,5 * 2"),
                                   QString("N1 5"), QString("N1 * x2"), QString("N1 * \uFF11\uFF12"),
                                   QString("N1 * 1e30")}) {
            QString error;
            QVERIFY2(Ai::unmask(bad, {"4"}, &error).isEmpty(), qPrintable(bad + " was accepted"));
            QVERIFY2(!error.isEmpty(), qPrintable(bad));
        }
        QCOMPARE(Ai::unmask("N1 * 0.5", {"4"}), QString("4 * 0.5"));
        QCOMPARE(Ai::unmask("log10(N1)", {"1000"}), QString("log10(1000)"));
        QCOMPARE(Ai::unmask("N1 m^2 * 2", {"4"}), QString("4 m^2 * 2"));
    }

    // A comment or a name in the answer: calc would calculate only the
    // part before the comment, or give the sentence a name later lines use
    // (ROB-2, ROB-3).
    void unmaskRefusesCommentsAndNames() {
        for (const QString &bad : {QString("N1 EUR # * (1 + N2%)"), QString("N1 EUR // N2%"), QString("N1 m #N2"),
                                   QString("Miete = Miete * N1 + N2"), QString("x = N1 * N2"), QString("N1 * N2 == N2")}) {
            QString error;
            QVERIFY2(Ai::unmask(bad, {"100", "19"}, &error).isEmpty(), qPrintable(bad + " was accepted"));
            QVERIFY2(!error.isEmpty(), qPrintable(bad));
        }
        QCOMPARE(Ai::unmask("N1 EUR * (1 + N2%)", {"100", "19"}), QString("100 EUR * (1 + 19%)"));
        QCOMPARE(Ai::unmask("N1 m / N2", {"100", "19"}), QString("100 m / 19"));
        QCOMPARE(Ai::unmask("Miete * N1 + N2", {"6", "5"}), QString("Miete * 6 + 5"));
    }

    // A percent already is a hundredth; any other division by 100 of the
    // same product is a second one (AIF-1).
    void unmaskRefusesEveryPercentDividedTwice() {
        const QList<QPair<QString, QStringList>> twice{
            {"N2 / 100 * N1% * N3 / 12", {"3", "12000", "5"}},
            {"N1% * N2 / 100", {"20", "50"}},
            {"N2 * N1 % / 12 * N3 / 100", {"3", "12000", "5"}},
            {"N2 * N1 percent / 100", {"20", "50"}},
            {"N2 * N1 pct / 100", {"20", "50"}},
            {"N2 * N1 Prozent / 100", {"20", "50"}},
            {"N2 * N1% / (100 + N1)", {"19", "240"}},
            {"(N2 - N1) / N1 * 100%", {"7", "8"}},
            {"(N2 - N1) / N1 * 100 %", {"7", "8"}},
            {"(N1 + N2 * N1%) / 100", {"7", "8"}},
            {"N1 / 100 * -N2%", {"7", "8"}},
            {"N2 EUR * N1% / 100", {"7", "12,50"}},
            {"(N2 * N1%)/100", {"7", "12,50"}},
            // Only a mass, volume or length after the 100, behind no percent,
            // makes it an amount (QAI-1, KOT-2): a conversion word, a
            // constant, a currency, an operator word does not.
            {"N2 EUR * N1% / 100 to USD", {"19", "240"}},
            {"N2 EUR * N1% / 100 to EUR", {"3", "12000"}},
            {"N2 EUR * N1% / 100 in EUR", {"3", "12000"}},
            {"N2 kg * N1% / 100 to lb", {"19", "240"}},
            {"N2 EUR * N1 percent / 100 to EUR", {"19", "240"}},
            {"N2 EUR * N1% / 100 e", {"19", "240"}},
            {"N2 EUR * N1% / 100 pi", {"19", "240"}},
            {"N2 * N1% / 100 times 1", {"19", "240"}},
            {"N2 EUR * N1% / 100 EUR", {"19", "240"}},
            {"N2 EUR * N1% / 100 Stück", {"19", "240"}},
            // A percent divided by "100 kg" is still a percent divided by 100.
            {"N2 kg * N1% / 100 kg", {"19", "240"}},
            {"N2 EUR * N1 percent / 100 kg", {"19", "240"}},
            {"N2 EUR * N1 Prozent / 100 g", {"19", "240"}},
        };
        for (const auto &c : twice) {
            QString error;
            QVERIFY2(Ai::unmask(c.first, c.second, &error).isEmpty(), qPrintable(c.first + " was accepted"));
            QVERIFY2(error.contains("twice"), qPrintable(c.first + ": " + error));
        }
        // A percent and a hundredth of something else, and the forms of the
        // test list, stay.
        QCOMPARE(Ai::unmask("N1 * N2% + N3 / 100", {"50", "20", "7"}), QString("50 * 20% + 7 / 100"));
        QCOMPARE(Ai::unmask("N2 * N1% / 1000", {"7", "5"}), QString("5 * 7% / 1000"));
        QCOMPARE(Ai::unmask("N1 - N1 / (1 + N2%)", {"238", "19"}), QString("238 - 238 / (1 + 19%)"));
        QCOMPARE(Ai::unmask("(N2 - N1) / N1 * 100", {"7", "8"}), QString("(8 - 7) / 7 * 100"));
        QCOMPARE(Ai::unmask("N1 / 100 * N2", {"7", "8"}), QString("7 / 100 * 8"));
        QCOMPARE(Ai::unmask("N1 * (1 - N2%) * (1 - N3%)", {"240", "10", "5"}), QString("240 * (1 - 10%) * (1 - 5%)"));
        // "/ 100 g" is a price per 100 g, not a second hundredth (RAI-5).
        QCOMPARE(Ai::unmask("N2 EUR / 100 g * N3 g * (1 - N1%)", {"10", "2.5", "400"}),
                 QString("2.5 EUR / 100 g * 400 g * (1 - 10%)"));
        QCOMPARE(Ai::unmask("N1% * N2 EUR / 100 kg", {"10", "80"}), QString("10% * 80 EUR / 100 kg"));
        QCOMPARE(Ai::unmask("N2 EUR / 100 ml * N3 ml * (1 - N1%)", {"10", "2.5", "400"}),
                 QString("2.5 EUR / 100 ml * 400 ml * (1 - 10%)"));
        QCOMPARE(Ai::unmask("N2 EUR / 100 Liter * N3 L * (1 + N1%)", {"10", "2.5", "400"}),
                 QString("2.5 EUR / 100 Liter * 400 L * (1 + 10%)"));
        QCOMPARE(Ai::unmask("N2 EUR / 100 km * N3 km * (1 + N1%)", {"10", "2.5", "400"}),
                 QString("2.5 EUR / 100 km * 400 km * (1 + 10%)"));
        // Any "100%" stays refused, as documented.
        QString error;
        QVERIFY(Ai::unmask("N1 EUR * (100% - N2%)", {"3000", "20"}, &error).isEmpty());
        QVERIFY(Ai::unmask("N2 EUR * N1% / 100 * N3 g", {"10", "2.5", "400"}, &error).isEmpty());
        QVERIFY(error.contains("twice"));
    }

    // Money divided by a year is refused, a quantity per time that the line
    // asks for is not (AIF-3).
    void unmaskRefusesOnlyMoneyPerYear() {
        for (const QString &bad : {QString("N2 EUR * N1% / 1 year"), QString("N2 EUR * N1% / year"),
                                   QString("N2 EUR * N1% per year"), QString("N2 * N1% USD / (1 year)"),
                                   QString("N2 € * N1% / years"), QString("N2 EUR / 1 year * N1%"),
                                   // However the money is spelled (RAI-3, CAU-1): a code in
                                   // any case, a currency word, a sign, no unit at all, a name.
                                   QString("N2 eur * N1% / 1 year"), QString("N2 Euro * N1% / 1 year"),
                                   QString("N2 euro * N1% / 1 year"), QString("N2 EURO * N1% / 1 year"),
                                   QString("N2 euros * N1% / 1 year"), QString("N2 dollar * N1% / 1 year"),
                                   QString("N2 Dollars * N1% / year"), QString("N2 usd * N1% / year"),
                                   QString("N2 Pfund * N1% / year"), QString("N2 pounds * N1% / year"),
                                   QString("N2 Franken * N1% / year"), QString("N2 cent * N1% / year"),
                                   QString("N2 $ * N1% per year"), QString("N2 * N1% / 1 year"),
                                   QString("N2 * N1% / year"), QString("Kapital * N1% / 1 year * N2"),
                                   QString("N2 kWh * N1 EUR/kWh / 1 year"), QString("(N2 + N1) / 1 year"),
                                   // A time that divides takes nothing back.
                                   QString("N2 EUR / (N1 month) / 1 year"),
                                   // The year in any spelling calc reads (QAI-6, KOT-3).
                                   QString("N2 EUR * N1% / Year"), QString("N2 EUR * N1% / YEAR"),
                                   QString("N2 EUR * N1% / Jahr"), QString("N2 EUR * N1% / 1 Jahr"),
                                   QString("N2 EUR * N1% / jahr"), QString("N2 EUR * N1% / Jahre"),
                                   QString("N2 EUR * N1% per Jahr"), QString("N2 EUR * N1% pro Jahr"),
                                   QString("N2 EUR * N1% / (1 Jahr)"), QString("N2 EUR / YEARS * N1%"),
                                   // A conversion to money does not take the year back.
                                   QString("N2 EUR * N1% / 1 year to USD")}) {
            QString error;
            QVERIFY2(Ai::unmask(bad, {"3", "12000"}, &error).isEmpty(), qPrintable(bad + " was accepted"));
            QVERIFY2(error.contains("time unit"), qPrintable(bad + ": " + error));
        }
        // CAU-1's slips with a factor that is no time: 1,800 €/year for five
        // months' interest.
        for (const QString &bad : {QString("N2 Euro * N1% / 1 year * N3"), QString("N2 euro * N1% / 1 year * N3"),
                                   QString("N2 * N1% / 1 year * N3"), QString("N2 EUR * N1% / 1 year * N3"),
                                   QString("N2 EUR * N1% / 1 Jahr * N3"), QString("N2 EUR * N1% / 1 Year * N3"),
                                   QString("N2 EUR * N1% / 1 YEAR * N3"),
                                   // A time inside the divisor divides too (QAI-6).
                                   QString("N2 EUR * N1% / (year * N3 month)"),
                                   QString("N2 EUR * N1% / (Jahr * N3 Monate)"),
                                   QString("N2 EUR * N1% / (N3 month * 1 year)")}) {
            QString error;
            QVERIFY2(Ai::unmask(bad, {"3", "12000", "5"}, &error).isEmpty(), qPrintable(bad + " was accepted"));
            QVERIFY2(error.contains("time unit"), qPrintable(bad + ": " + error));
        }
        // A unit that cancels takes nothing back and makes nothing "no money".
        for (const QString &bad : {QString("N2 EUR * N1% / 1 year * s / s"), QString("N2 EUR * N1% / year * 1 s / 1 s"),
                                   QString("N2 EUR * N1% / year * (s / s)"), QString("N2 EUR * N1% / year * (1 s / (1 s))"),
                                   QString("s * N2 EUR * N1% / s / year"), QString("N2 EUR * N1% / 1 Jahr * Tage / Tag"),
                                   QString("N2 EUR * N1% / year * year / year"), QString("N2 EUR * N1% / year * month per month"),
                                   QString("N2 EUR * N1% / year * d / h"), QString("N2 EUR * N1% / year * s^(1 - 1)"),
                                   QString("N2 EUR * N1% / year * s * s^-1"), QString("N2 EUR * N1% / 1 year * h / (N1 h)"),
                                   QString("N2 * N1% / 1 year * km / km"), QString("N2 * N1% / year * kg / g"),
                                   QString("N2 * N1% / year * km / (1 km)"), QString("N2 * N1% / year * (kWh / kWh)"),
                                   QString("N2 * N1% / year * m^(1 - 1)"), QString("N2 * N1% / year * sqrt(m^2) / m"),
                                   QString("N2 * N1% / year * kWh / J"), QString("km / km * N2 * N1% / year"),
                                   QString("N2 * N1% / year * m^2 / m / m"), QString("N2 * N1% / year * km / km / s")}) {
            QString error;
            QVERIFY2(Ai::unmask(bad, {"3", "12000"}, &error).isEmpty(), qPrintable(bad + " was accepted"));
            QVERIFY2(error.contains("time unit"), qPrintable(bad + ": " + error));
        }
        // F-004: "12000 € zu 3 % für 2 Jahre" is not 180 €/year. A number
        // before the year in the divisor divides like "/ (N3 year)", and a
        // time that does not cancel exactly (year², s·€, €/s²) takes nothing
        // back.
        for (const QString &bad : {QString("N1 EUR * N2% / N3 year"), QString("N1 EUR * N2% / N3 Jahre"),
                                   QString("N1 EUR * N2% / 2 year"), QString("N1 EUR * N2% / N3 years * N3"),
                                   QString("N1 EUR * N2% / 1 year * 1 month * 1 month"),
                                   QString("N1 EUR * N2% / 1 year * 1 year * 1 year"),
                                   QString("N1 EUR * N2% / 1 year * 1 s / 1 s / 1 s"),
                                   QString("N1 EUR * N2% / year * N3 month * N3 month"),
                                   QString("N1 EUR * N2% / year * N3 year * N3 year")}) {
            QString error;
            QVERIFY2(Ai::unmask(bad, {"12000", "3", "2"}, &error).isEmpty(), qPrintable(bad + " was accepted"));
            QVERIFY2(error.contains("time unit"), qPrintable(bad + ": " + error));
        }
        QCOMPARE(Ai::unmask("N1 EUR * N2% / year * N3 year", {"12000", "3", "2"}), QString("12000 EUR * 3% / year * 2 year"));
        QCOMPARE(Ai::unmask("N1 EUR * N2% * N3 year / year", {"12000", "3", "2"}), QString("12000 EUR * 3% * 2 year / year"));
        // A unit that stays does.
        for (const QString &good : {QString("N1 km / year * N2 km / km"), QString("N1 km/h * N2 h / year"),
                                    QString("N1 kW * N2 h / year"), QString("(N1 km + N2 km) / year"),
                                    QString("(N1 km - N2 km) / year"), QString("N1 m * N2 cm / year"),
                                    QString("N1 m * N2 cm * 5 / year"), QString("Kapital * N1% / year * N2 month"),
                                    QString("N1 m^2 * N2 / year"), QString("N1 L / N2 min / year"),
                                    QString("N1 EUR * N2 d / year * 2 h / h")}) {
            QString error;
            QVERIFY2(!Ai::unmask(good, {"5", "3"}, &error).isEmpty(), qPrintable(good + ": " + error));
        }
        QCOMPARE(Ai::unmask("N1 EUR * N2% / year * (N3 month + N4 d)", {"1000", "3", "6", "5"}),
                 QString("1000 EUR * 3% / year * (6 month + 5 d)"));
        // A time multiplied before the year takes it back too (RAI-6).
        QCOMPARE(Ai::unmask("N2 EUR * N1% * N3 month / year", {"3", "1000", "6"}),
                 QString("1000 EUR * 3% * 6 month / year"));
        QCOMPARE(Ai::unmask("N2 EUR * N1% * (N3 month / 1 year)", {"3", "1000", "6"}),
                 QString("1000 EUR * 3% * (6 month / 1 year)"));
        QCOMPARE(Ai::unmask("N2 EUR * N1% * N3 d / 1 year", {"3", "1000", "90"}),
                 QString("1000 EUR * 3% * 90 d / 1 year"));
        QCOMPARE(Ai::unmask("N3 month * N2 Euro * N1% / year", {"3", "1000", "6"}),
                 QString("6 month * 1000 Euro * 3% / year"));
        QCOMPARE(Ai::unmask("N2 EUR * N1% * N3 Monate / Jahr", {"3", "1000", "6"}),
                 QString("1000 EUR * 3% * 6 Monate / Jahr"));
        QCOMPARE(Ai::unmask("N2 EUR * N1% * (N3 Tage / 1 Jahr)", {"3", "1000", "90"}),
                 QString("1000 EUR * 3% * (90 Tage / 1 Jahr)"));
        // An amount that is clearly no money may be divided by a year.
        QCOMPARE(Ai::unmask("N1 km / 1 year", {"12000"}), QString("12000 km / 1 year"));
        QCOMPARE(Ai::unmask("N1 Kilometer / year", {"12000"}), QString("12000 Kilometer / year"));
        QCOMPARE(Ai::unmask("N1 kWh * N2 / 1 year", {"3500", "2"}), QString("3500 kWh * 2 / 1 year"));
        QCOMPARE(Ai::unmask("N1 EUR + N2 km / 1 year", {"5", "100"}), QString("5 EUR + 100 km / 1 year"));
        // What calc reads as a unit that is no currency, not a fixed list
        // (QAI-7): energy, volume, data, mass per year.
        for (const QString &unit : QStringList{"MWh", "Wh", "kWh", "m³", "m^3", "kJ", "GiB", "MiB", "km", "kg", "ml", "cl"}) {
            const QString answer = QStringLiteral("N1 %1 / year").arg(unit);
            QString error;
            QVERIFY2(!Ai::unmask(answer, {"6000"}, &error).isEmpty(), qPrintable(answer + ": " + error));
            QVERIFY2(!Ai::unmask(QStringLiteral("N1 %1 / Jahr").arg(unit), {"6000"}, &error).isEmpty(), qPrintable(unit));
        }
        // A target that is no currency: calc converts or refuses.
        QCOMPARE(Ai::unmask("N1 MWh / year to kW", {"6000"}), QString("6000 MWh / year to kW"));
        QCOMPARE(Ai::unmask("N1 Wh / year to W", {"500"}), QString("500 Wh / year to W"));
        // Per month and per week are not this check's concern (documented).
        QCOMPARE(Ai::unmask("N1 EUR / 1 month", {"3000"}), QString("3000 EUR / 1 month"));
        QCOMPARE(Ai::unmask("N1 km / 1 week * N2 week", {"10", "4"}), QString("10 km / 1 week * 4 week"));
        QCOMPARE(Ai::unmask("N1 EUR / 1 month * 1 year", {"3000"}), QString("3000 EUR / 1 month * 1 year"));
        QCOMPARE(Ai::unmask("N1 EUR / 1 year to EUR/month", {"36000"}), QString("36000 EUR / 1 year to EUR/month"));
        QCOMPARE(Ai::unmask("N1 EUR / 1 year * N2 month", {"36000", "4"}), QString("36000 EUR / 1 year * 4 month"));
        QCOMPARE(Ai::unmask("N1 EUR/month * N2 year", {"29,99", "2"}), QString("29,99 EUR/month * 2 year"));
        QCOMPARE(Ai::unmask("N1 km / (N2 min) to km/h", {"10", "52"}), QString("10 km / (52 min) to km/h"));
    }

    // A minus typed right before a number belongs to it: the answer must
    // keep it (AIF-4).
    void signsKeptRefusesALostMinus() {
        QCOMPARE(Ai::mask("Kontostand -500 Euro plus 200 Euro Eingang").text, QString("Kontostand -N1 Euro plus N2 Euro Eingang"));
        const QList<QPair<QString, QString>> lost{
            {"Kontostand -N1 Euro plus N2 Euro Eingang", "N1 EUR + N2 EUR"},
            {"Temperatur −N1 Grad Celsius in Fahrenheit", "N1 °C to °F"},
            {"-N1 plus N2", "N2 + N1"},
            {"-N1 m mal N2", "(N1 m) * N2 - N1"},
            {"Pegel N1 m, dann -N2 m", "N1 m + N2 m"},
            // A second sign on the number takes it back (RAI-2, QAI-5, KOT-4):
            // twice negated, "+-", a negative factor, abs().
            {"Kontostand -N1 Euro plus N2 Euro Eingang bitte", "-(-N1) + N2"},
            {"Kontostand -N1 Euro", "-(-N1)"},
            {"Kontostand -N1 Euro", "- -N1"},
            {"Kontostand -N1 Euro plus N2 Euro Eingang bitte", "N2 - +-N1"},
            {"Kontostand -N1 Euro plus N2 Euro Eingang bitte", "N2 +-N1"},
            {"Kontostand -N1 Euro plus N2 Euro Eingang bitte", "N2 + -N1"},
            {"Kontostand -N1 Euro plus N2 Euro Eingang bitte", "-N1 * -1 + N2"},
            {"Kontostand -N1 Euro plus N2 Euro Eingang bitte", "-1 * -N1 + N2"},
            {"Kontostand -N1 Euro plus N2 Euro Eingang bitte", "N2 + -N1 * -1"},
            {"Kontostand -N1 Euro plus N2 Euro Eingang bitte", "N2 + (-1) * N1"},
            {"Kontostand -N1 Euro plus N2 Euro Eingang bitte", "abs(-N1) + N2"},
            {"Kontostand -N1 Euro plus N2 Euro Eingang bitte", "abs(-N1 EUR) + N2 EUR"},
            {"Kontostand -N1 Euro plus N2 Euro Eingang bitte", "ABS(N2 + -N1)"},
            // A minus that subtracts the number is no sign: "N2 - N1" is 3 for
            // a rise from -5 to 8 (QAI-4); the typed number is "-N1".
            {"Kontostand -N1 Euro plus N2 Euro Eingang", "N2 EUR - N1 EUR"},
            {"Temperatur von -N1 auf N2 Grad gestiegen, um wie viel", "N2 - N1"},
            {"-N1 m mal N2", "(N2 - N1) * 1"},
            // A word that is no unit after an amount leaves the minus a sign.
            {"Temperatur von N1 bis -N2 Grad", "N1 + N2"},
            {"N1 Leute -N2 Leute", "N1 + N2"},
            {"Kontostand -N1 Euro", "N1 EUR"},
            // Between two amounts, a minus with a space before it and none
            // after is the sign of the next number (QAI-3, KOT-5).
            {"Kontostand N1 Euro -N2 Euro Miete was bleibt", "N1 EUR + N2 EUR"},
            {"Kontostand N1 Euro -N2 Euro Miete was bleibt", "N1 EUR - N2 EUR"},
            {"Konto N1 € -N2 € Schulden, Summe", "N1 EUR + N2 EUR"},
            {"Temperaturen N1 Grad -N2 Grad N3 Grad Durchschnitt", "(N1 + N2 + N3) / 3"},
            {"Kurs N1 $ -N2 $ heute", "N1 USD + N2 USD"},
            {"Werte N1 um -N2 Grad Summe", "N1 + N2"},
            {"Konto N1 -N2 bitte", "N1 + N2"},
            {"Sack N1 kg -N2 kg Verpackung", "N1 kg - N2 kg"},
            {"(N1 + N2) -N3", "N1 + N2 + N3"},
            {"N1% -N2", "N2 * N1%"},
            {"Miete -N1", "Miete + N1"},
            {"Guthaben N1 Euro -N2 Euro Gebühr -N3 Euro", "N1 EUR - N2 EUR - N3 EUR"},
        };
        for (const auto &c : lost) {
            QString error;
            QVERIFY2(!Ai::signsKept(c.first, c.second, {}, &error), qPrintable(c.first + " -> " + c.second));
            QVERIFY2(error.contains("minus"), qPrintable(error));
        }
        const QList<QPair<QString, QString>> kept{
            {"Kontostand -N1 Euro plus N2 Euro Eingang", "-N1 EUR + N2 EUR"},
            {"Temperatur −N1 Grad Celsius in Fahrenheit", "−N1 °C to °F"},
            {"Temperatur −N1 Grad Celsius in Fahrenheit", "-(N1) °C to °F"},
            {"-N1 m mal N2", "(-N1 m) * N2"},
            {"-N1 m mal N2", "N2 * -N1 m"},
            // A minus between two numbers with space on both sides or on
            // neither is an operator or a range, not a sign.
            {"von N1-N2 Euro", "N1 - N2"},
            {"von N1-N2 Euro", "(N1 + N2) / 2"},
            {"(N1 + N2) - N3", "N1 + N2 + N3"},
            {"N1% - N2", "N2 * N1%"},
            {"Miete - N1", "Miete + N1"}, // with the name Miete, as below
            {"Miete-N1", "Miete + N1"},
            {"N1 Euro plus N2 Euro", "N1 EUR + N2 EUR"},
            // After an amount with its unit or currency the minus subtracts
            // (CAU-3).
            {"Jacke N1 € - N2 % Rabatt, was zahle ich", "N1 EUR - N1 EUR * N2%"},
            {"N1€ - N2% Rabatt", "N1 EUR - N1 EUR * N2%"},
            {"N1 EUR - N2 % Rabatt", "N1 EUR * (100 - N2) / 100"},
            {"Kontostand N1 Euro - N2 Euro Miete, was bleibt", "N1 EUR - N2 EUR"},
            {"Kontostand N1 Euro - N2 Euro Miete, was bleibt", "N1 EUR + (0 - N2 EUR)"},
            {"Sack N1 kg - N2 kg Verpackung", "N1 kg - N2 kg"},
            // The number with its sign, as typed.
            {"Kontostand -N1 Euro plus N2 Euro Eingang bitte", "-N1 + N2"},
            {"Kontostand -N1 Euro plus N2 Euro Eingang bitte", "N2 + (-N1)"},
            {"Sack N1 kg -N2 kg Verpackung", "N1 kg + (-N2 kg)"},
            {"Kontostand N1 Euro -N2 Euro Miete was bleibt", "N1 EUR + (-N2 EUR)"},
            {"Temperaturen N1 Grad -N2 Grad N3 Grad Durchschnitt", "(N1 + (-N2) + N3) / 3"},
            // Subtracting the number typed is its difference (QAI-4).
            {"Temperatur von -N1 auf N2 Grad gestiegen, um wie viel", "N2 - (-N1)"},
            {"Temperatur von -N1 auf N2 Grad gestiegen, um wie viel", "N2 - -N1"},
            {"von N1 bis -N2 Grad, Spanne", "N1 - (-N2)"},
            {"Kontostand -N1 Euro plus N2 Euro Eingang bitte", "N2 − −N1"},
            {"Kontostand -N1 Euro plus N2 Euro Eingang bitte", "N2 – ( – N1)"},
        };
        for (const auto &c : kept) {
            QString error;
            QVERIFY2(Ai::signsKept(c.first, c.second, {"Miete"}, &error), qPrintable(c.first + " -> " + c.second + ": " + error));
        }
        // Without the name, "Miete" is wording and the minus a sign.
        QVERIFY(!Ai::signsKept("Miete -N1", "Miete + N1", {}));
    }

    // A discount, "Jacke 80 € −20%": a minus right before a percentage that
    // ends the line or its part, after money or a number, subtracts. The
    // answer takes the percentage off; nothing else passes.
    void aDiscountSubtracts() {
        BundledRates rates;
        const QStringList lines{"Jacke N1 € −N2%", "Jacke N1 € -N2 %", "Jacke N1€ –N2%", "Jacke N1 Euro -N2%", "Jacke N1 -N2%",
                                "Jacke N1 EUR −N2%, was zahle ich", "Jacke N1 € −N2%?", "Jacke N1 $ -N2 Prozent",
                                "Jacket N1 USD -N2 percent."};
        const QStringList right{"N1 EUR * (1 - N2%)", "N1 EUR - N2%", "N1 EUR - N1 EUR * N2%", "N1 * (100 - N2) / 100",
                                "(1 - N2%) * N1 EUR", "N1 EUR * (1 − (N2%))", "N1 EUR - (N1 EUR * N2%)", "N1 EUR - N2 / 100 * N1 EUR",
                                "N1 EUR * (1 + -N2%)", "N1 EUR + (-N2%)", "(100 - N2) / 100 * N1 EUR", "N1 * (1 - N2%)",
                                "N1 - N1 * N2%", "N1 * (1 + -N2%)"};
        const QStringList wrong{"N1 EUR * (1 + N2%)", "N1 EUR * N2%", "N1 EUR + N2%", "N1 EUR / (1 + N2%)", "N1 EUR / (1 - N2%)",
                                "N1 EUR * -N2%", "-N1 EUR * N2%", "N1 EUR - -N2%", "N1 EUR - N1 EUR * (1 - N2%)",
                                "N1 EUR - N1 EUR / (1 + N2%)", "N1 EUR * (1 - N2% * -1)", "N1 EUR * (1 - N2%) + N2",
                                "N1 EUR * (1 - abs(-N2%))", "N1 EUR - N1 EUR * N2 ^ -1",
                                // F-007: the factor taken off added instead of multiplied
                                // (80.8 for 80 −20%), or the amount counted twice.
                                "N1 + (1 - N2%)", "N1 EUR + (1 - N2%)", "(1 - N2%) + N1 EUR", "N1 EUR - (1 - N2%)",
                                "N1 EUR + N1 EUR * (1 - N2%)", "N1 EUR + 2 * (1 - N2%)", "N1 EUR * (1 - N2%) + N1 EUR",
                                "N1 EUR * (1 - N2% + 1)",
                                // The amount scaled with its discount: 128 for 80 −20%
                                // (CodeRabbit). The reduction is the typed amount's.
                                "(N1 EUR + N1 EUR) * (1 - N2%)", "2 * N1 EUR * (1 - N2%)", "N1 EUR * 2 * (1 - N2%)",
                                "N1 EUR * (1 - N2%) / 2", "(N1 EUR - N1 EUR * N2%) * 3", "N1 EUR * N1 * (1 - N2%)"};
        for (const QString &line : lines) {
            QString error;
            for (const QString &answer : right)
                QVERIFY2(Ai::signsKept(line, answer, {}, &error), qPrintable(line + " -> " + answer + ": " + error));
            for (const QString &answer : wrong) {
                QVERIFY2(!Ai::signsKept(line, answer, {}, &error), qPrintable(line + " -> " + answer));
                QVERIFY2(error.contains("minus"), qPrintable(error));
            }
        }
        // Only exactly this pattern; elsewhere the minus is a sign as before.
        const QList<QPair<QString, QString>> sign{
            {"Jacke N1 € −N2% Rabatt", "N1 EUR * (1 - N2%)"},        // more words after it
            {"Kurs N1 € -N2% +N3%", "N1 EUR * (1 - N2%) * (1 + N3%)"},
            {"Wert N1 kg -N2%", "N1 kg * (1 - N2%)"},                // no money
            {"Rendite N1% -N2%", "N1% - N2%"},                       // no amount
            {"Rendite -N1%", "0.5 - N1%"},
            {"Zinsen von -N1%", "1 - N1%"},
            {"Jacke N1 € -N2 €", "N1 EUR - N2 EUR"},                 // no percentage
            {"Jacke N1 € (-N2%)", "N1 EUR * (1 - N2%)"},
            {"N1 Leute -N2%", "N1 * (1 - N2%)"},
            {"Miete -N1%", "Miete * (1 - N1%)"},
        };
        for (const auto &c : sign)
            QVERIFY2(!Ai::signsKept(c.first, c.second, {"Miete"}), qPrintable(c.first + " -> " + c.second));
        QVERIFY(Ai::signsKept("Rendite N1% -N2%", "N1% + (-N2%)", {}));
        // The sign of the amount itself stays checked.
        QVERIFY(Ai::signsKept("Konto -N1 € −N2%", "-N1 EUR * (1 - N2%)", {}));
        QVERIFY(!Ai::signsKept("Konto -N1 € −N2%", "N1 EUR * (1 - N2%)", {}));
        QVERIFY(!Ai::signsKept("Konto -N1 € −N2%", "-N1 EUR * (1 + N2%)", {}));
        QVERIFY(!Ai::signsKept("Konto -N1 € −N2%", "-N1 EUR * N2%", {}));
        QVERIFY(Ai::signsKept("Konto -N1 € −N2%", "-N1 EUR - (-N1 EUR) * N2%", {}));
        QVERIFY(!Ai::signsKept("Konto -N1 € −N2%", "(-N1 EUR - N1 EUR) * (1 - N2%)", {}));
        // Not read as a percentage: 80 € - 20 €, 80 € * (1 - 20), 79.80 €.
        for (const char *answer : {"N1 EUR - N2 EUR", "N1 EUR * (1 - N2)", "N1 EUR - N2 / 100", "(N1 EUR - N2) / 100"})
            QVERIFY2(!Ai::signsKept("Jacke N1 € −N2%", answer, {}), answer);
        // With a space on both sides nothing changes: not checked.
        QVERIFY(Ai::signsKept("Jacke N1 € - N2 %", "N1 EUR - N1 EUR * N2%", {}));
        // What else the line adds stays added; the percentage comes off the
        // amount before it (F-007).
        const QString shipping = "Jacke N1 € −N2%, Versand N3 €";
        for (const char *answer : {"N1 EUR * (1 - N2%) + N3 EUR", "N3 EUR + N1 EUR * (1 - N2%)", "N1 EUR - N2% + N3 EUR",
                                   "N1 EUR - N1 EUR * N2% + N3 EUR", "N1 EUR - (N1 EUR * N2%) + N3 EUR"}) {
            QString error;
            QVERIFY2(Ai::signsKept(shipping, answer, {}, &error), qPrintable(QString(answer) + ": " + error));
        }
        // calc reads "0 - 20%" as 0 * (1 - 20%): nothing comes off.
        for (const char *answer : {"(N1 EUR + N3 EUR) * (1 - N2%)", "N1 EUR + N3 EUR * (1 - N2%)", "N1 EUR + (1 - N2%) + N3 EUR",
                                   "N1 EUR + N1 EUR * (0 - N2%) + N3 EUR", "(N1 EUR + N1 EUR) * (1 - N2%) + N3 EUR"})
            QVERIFY2(!Ai::signsKept(shipping, answer, {}), answer);
    }

    // The root of an even power is abs(): it takes the minus back too.
    void signsKeptRefusesTheRootOfASquare() {
        const QString line = "Kontostand -N1 Euro plus N2 Euro Eingang bitte";
        for (const char *back : {"sqrt((-N1)^2) + N2", "sqrt((-N1)²) + N2", "SQRT( ( -N1 EUR ) ^ 2 ) + N2", "N2 + √((-N1)²)",
                                 "Wurzel((-N1)^2) + N2", "sqrt(((-N1)^2)) + N2", "sqrt((-N1)^4) + N2", "sqrt((-N1) ** 2) + N2",
                                 "sqrt((-N1) hoch 2) + N2", "sqrt((-N1) squared) + N2", "sqrt((-N1)^(2)) + N2",
                                 "sqrt((-N1) * (-N1)) + N2", "sqrt(-N1 * -N1) + N2", "sqrt(2 * (-N1)^2) + N2",
                                 "((-N1)^2)^0.5 + N2", "((-N1)^2)^(1/2) + N2", "((-N1)²) ^ (0.5) + N2",
                                 "sqrt((-N1)^N2)", "sqrt((N2 + (-N1))^2)", "square root of ((-N1)^2) + N2",
                                 "Wurzel aus ((-N1)^2) + N2", "sqrt (-N1)^2 + N2"}) {
            QString error;
            QVERIFY2(!Ai::signsKept(line, QString::fromUtf8(back), {}, &error), back);
            QVERIFY2(error.contains("taken back"), qPrintable(error));
        }
        // A square alone, a root of a sum of squares (a distance) and a root
        // of two different numbers are right.
        for (const char *kept : {"(-N1)^2 + N2", "sqrt((-N1)^2 + N2^2)", "sqrt(N2^2 + (-N1)²)", "sqrt(-N1 * (0.5 - N2))", "cbrt(-N1) + N2",
                                 "sqrt(((-N1)^2 + N2^2) / 2)", "sqrt(N2^2) + (-N1)", "sqrt(N2) * (-N1)^2", "cbrt((-N1)^3) + N2",
                                 "sqrt((-N1)^2 - 4 * N2)", "-N1 + N2^0.5"}) {
            QString error;
            QVERIFY2(Ai::signsKept(line, QString::fromUtf8(kept), {}, &error), qPrintable(QString::fromUtf8(kept) + ": " + error));
        }
        // Without a typed minus a root of a square is nothing to check.
        QVERIFY(Ai::signsKept("Wurzel aus dem Quadrat von N1", "sqrt(N1^2)", {}));
        // F-007: an exponent that comes to a fraction is a root too, however
        // it is written; a whole one is a plain even power.
        for (const char *back : {"((-N1)^2)^(2/4) + N2", "((-N1)^2)^(0.5 * 1) + N2", "((-N1)^2)^(1/2 * 1) + N2",
                                 "((-N1)^2)^(3/2) + N2", "((-N1)^2)^(1/3) + N2", "((-N1)^2) ^ (2 / 4) + N2",
                                 "((-N1)^2)^(1/N2)"}) {
            QString error;
            QVERIFY2(!Ai::signsKept(line, QString::fromUtf8(back), {}, &error), back);
            QVERIFY2(error.contains("taken back"), qPrintable(error));
        }
        for (const char *kept : {"((-N1)^2)^2 + N2", "((-N1)^2)^(4/2) + N2", "((-N1)^2)^(1 * 1) + N2"}) {
            QString error;
            QVERIFY2(Ai::signsKept(line, QString::fromUtf8(kept), {}, &error), qPrintable(QString::fromUtf8(kept) + ": " + error));
        }
        // Powers are right-associative: in "((-N1)^2)^2^(1-2)" the exponent
        // is 2^(1-2) = 1/2, a root, not 2 (CodeRabbit). The whole chain is
        // the exponent, in every spelling.
        for (const char *back : {"((-N1)^2)^2^(1-2) + N2", "((-N1)^2)^2^0.5 + N2", "((-N1)^2) ^ 2 ^ (1 - 2) + N2",
                                 "((-N1)^2) ** 2 ** (1-2) + N2", "((-N1)^2) hoch 2 hoch (1-2) + N2",
                                 "((-N1)^2) to the power of 2 to the power of 0.5 + N2", "((-N1)^2)^(2)^(1/4) + N2",
                                 "((-N1)^2)^2^-1 + N2", "((-N1)^2)^4^N2"}) {
            QString error;
            QVERIFY2(!Ai::signsKept(line, QString::fromUtf8(back), {}, &error), back);
            QVERIFY2(error.contains("taken back"), qPrintable(error));
        }
        for (const char *kept : {"((-N1)^2)^2^1 + N2", "((-N1)^2)^2^2 + N2", "((-N1)^2) ** 2 ** 2 + N2",
                                 "((-N1)^2)^(4/2)^(1 * 1) + N2"}) {
            QString error;
            QVERIFY2(Ai::signsKept(line, QString::fromUtf8(kept), {}, &error), qPrintable(QString::fromUtf8(kept) + ": " + error));
        }
    }

    // F-001: a factor that starts with "(" but does not end with its ")"
    // is read once; no answer makes the check call itself for ever. Each is
    // decided by whether the sign can be lost: an even power under a root
    // takes it back, a unit, a percent, an odd power or mod keep it.
    void signsKeptEndsForEveryAnswer() {
        const QString line = "Kontostand -N1 Euro plus N2 Euro Eingang bitte";
        for (const char *kept : {"sqrt((-N1) m) + N2", "sqrt((-N1) %) + N2", "sqrt((-N1) EUR) + N2", "sqrt((-N1) cubed) + N2",
                                 "sqrt((-N1) mod N2)", "sqrt(((-N1) m) m) + N2", "sqrt((-N1) m * N2)"}) {
            QString error;
            QVERIFY2(Ai::signsKept(line, QString::fromUtf8(kept), {}, &error), qPrintable(QString::fromUtf8(kept) + ": " + error));
        }
        for (const char *back : {"sqrt((-N1) to the power of 2) + N2", "((-N1) to the power of 2)^0.5 + N2",
                                 "sqrt((-N1) m * (-N1) m) + N2", "sqrt((-N1) (-N1)) + N2", "sqrt((-N1) squared) + N2"}) {
            QString error;
            QVERIFY2(!Ai::signsKept(line, QString::fromUtf8(back), {}, &error), back);
            QVERIFY2(error.contains("taken back"), qPrintable(error));
        }
        // However deep the parentheses go, the check comes back.
        for (const int depth : {50, 500, 5000}) {
            const QString deep = QStringLiteral("sqrt(") + QString(depth, QLatin1Char('(')) + QStringLiteral("-N1")
                                 + QString(depth, QLatin1Char(')')) + QStringLiteral(" m) + N2");
            QString error;
            Ai::signsKept(line, deep, {}, &error);
            const QString open = QStringLiteral("sqrt(") + QString(depth, QLatin1Char('(')) + QStringLiteral("-N1) m) + N2");
            Ai::signsKept(line, open, {}, &error);
        }
    }

    // The names of the answer: only those sent, and every one sent (AIF-2).
    void namesKeptRefusesForeignAndLostNames() {
        const QStringList known{"Miete", "Strom", "Miete Juni"};
        QString error;
        QVERIFY(!Ai::namesKept("Strom * 12", {"Miete"}, known, &error));
        QVERIFY2(error.contains("Strom"), qPrintable(error));
        QVERIFY(!Ai::namesKept("Miete * 12", {"Miete", "Strom"}, known, &error));
        QVERIFY2(error.contains("Strom"), qPrintable(error));
        QVERIFY(!Ai::namesKept("N1 * 12", {"Miete"}, known, &error));
        QVERIFY(Ai::namesKept("Miete * 12", {"Miete"}, known, &error));
        QVERIFY(Ai::namesKept("miete * 12", {"Miete"}, known, &error)); // names are read in any case
        QVERIFY(Ai::namesKept("(Miete + Strom) * 12", {"Miete", "Strom"}, known, &error));
        // "Miete Juni" is one name: "Miete" inside it is no use of Miete, so
        // an answer that drops the separate Miete has lost an operand (RAI-1).
        QVERIFY(!Ai::namesKept("Miete Juni * 2", {"Miete", "Miete Juni"}, known, &error));
        QVERIFY2(error == "name Miete not used", qPrintable(error));
        QVERIFY(Ai::namesKept("Miete Juni + Miete", {"Miete", "Miete Juni"}, known, &error));
        QVERIFY(Ai::namesKept("Miete + Miete Juni", {"Miete", "Miete Juni"}, known, &error));
        QVERIFY(Ai::namesKept("Miete Juni * 2", {"Miete Juni"}, known, &error));
        QVERIFY(!Ai::namesKept("Miete Juni + Miete", {"Miete Juni"}, known, &error));
        QVERIFY2(error == "name Miete not sent", qPrintable(error));
        // A spelling that is one of calc's words is calc's, not the name
        // (RNP-1): "e" is Euler's number, "m" a metre.
        QVERIFY(!Ai::namesKept("e * 2", {"E"}, {"E"}, &error));
        QVERIFY2(error == "name E not used", qPrintable(error));
        QVERIFY(!Ai::namesKept("m * 2", {"M"}, {"M"}, &error));
        QVERIFY(Ai::namesKept("E * 2", {"E"}, {"E"}, &error));
        QVERIFY(Ai::namesKept("N1 m * 2", {}, {"M"}, &error));
        QVERIFY(!Ai::namesKept("Miete * 2", {"Miete Juni"}, known, &error));
        QVERIFY(Ai::namesKept("N1 kg * 2", {}, known, &error));
        QVERIFY(Ai::namesKept("N1 kg * Strompreis", {}, known, &error)); // not a name, only like one
    }

    // calc --ai-bench judges an answer with the notepad's own checks, so a
    // measurement says what the notepad would show.
    void theBenchJudgesLikeTheNotepad() {
        QString why;
        QCOMPARE(Notepad::aiAnswerLine("N2 * N1%", Ai::mask("19 Prozent Mehrwertsteuer auf 240"), {}, {}, &why),
                 QString("240 * 19%"));
        QVERIFY(why.isEmpty());
        // A label the model writes.
        QVERIFY(Notepad::aiAnswerLine("Preis: N1 m * (1 + N2%)", Ai::mask("Preis 100 Meter plus 19 Prozent Zuschlag"), {},
                                      {}, &why).isEmpty());
        QVERIFY2(why.contains("label"), qPrintable(why));
        // A lost minus.
        QVERIFY(Notepad::aiAnswerLine("N1 m + N2 m", Ai::mask("Pegel -5 Meter plus 2 Meter bitte"), {}, {}, &why).isEmpty());
        QVERIFY2(why.contains("minus"), qPrintable(why));
        // A name not sent, a name lost.
        QVERIFY(Notepad::aiAnswerLine("Strom * 12", Ai::mask("Miete für ein Jahr"), {"Miete"}, {"Miete", "Strom"}, &why)
                    .isEmpty());
        QVERIFY2(why.contains("Strom"), qPrintable(why));
        QVERIFY(Notepad::aiAnswerLine("N1 * 12", Ai::mask("Miete für ein Jahr"), {"Miete"}, {"Miete"}, &why).isEmpty());
        // A number lost, money per year.
        QVERIFY(Notepad::aiAnswerLine("N1 * 2", Ai::mask("19 Prozent Mehrwertsteuer auf 240"), {}, {}, &why).isEmpty());
        QVERIFY2(why.contains("N2"), qPrintable(why));
        QVERIFY(Notepad::aiAnswerLine("N2 Euro * N1% / 1 year", Ai::mask("Zinsen 3 Prozent auf 1000 Euro"), {}, {}, &why)
                    .isEmpty());
        QVERIFY2(why.contains("time unit"), qPrintable(why));

        // The bench itself (QAI-8): its verdict on an answer the notepad
        // refuses is "declined", for the notepad's reason; a right answer
        // is a hit.
        QTemporaryDir dir;
        struct Case {
            QString sentence, expected, answer;
        };
        const QList<Case> cases{
            {"Pegel -5 Meter plus 2 Meter bitte", "-5 m + 2 m", "-N1 m + N2 m"},
            {"Pegel -5 Meter plus 2 Meter bitte", "-5 m + 2 m", "N1 m + N2 m"},           // a lost minus
            {"Pegel -5 Meter plus 2 Meter bitte", "-5 m + 2 m", "N2 m - +-N1 m"},         // a sign taken back
            {"Pegel 5 Meter -2 Meter bitte", "5 m - 2 m", "N1 m + N2 m"},                 // a glued minus lost
            {"19 Prozent Mehrwertsteuer auf 240", "240 * 19%", "N2 * N1% / 100 to EUR"},  // percent twice
            {"19 Prozent Mehrwertsteuer auf 240", "240 * 19%", "N1 * 2"},                 // a number lost
            {"Preis 100 Meter plus 19 Prozent Zuschlag", "100 m * (1 + 19%)", "Preis: N1 m * (1 + N2%)"},
        };
        for (const Case &c : cases) {
            QString benchWhy, notepadWhy;
            const QString verdict = aiBenchVerdict(dir.path(), c.sentence, c.expected, c.answer, &benchWhy);
            const bool refused = Notepad::aiAnswerLine(c.answer, Ai::mask(c.sentence), {}, {}, &notepadWhy).isEmpty();
            if (refused) {
                QVERIFY2(verdict == "declined", qPrintable(c.answer + ": " + verdict));
                QCOMPARE(benchWhy, notepadWhy);
            } else {
                QVERIFY2(verdict == "hit", qPrintable(c.answer + ": " + verdict + " " + benchWhy));
            }
        }
        QCOMPARE(aiBenchVerdict(dir.path(), cases.at(0).sentence, cases.at(0).expected, cases.at(0).answer), QString("hit"));
        QCOMPARE(aiBenchVerdict(dir.path(), cases.at(1).sentence, cases.at(1).expected, cases.at(1).answer, &why),
                 QString("declined"));
        QVERIFY2(why.contains("minus"), qPrintable(why));
    }

    // Every expected calculation of the test lists, with the numbers of
    // its sentence as placeholders, passes every check the notepad makes
    // (numbers, names, signs, no label): the checks refuse slips, never the
    // right reading (QAI-8).
    void everyExpectedCalculationPassesTheChecks() {
        // The sentence's numbers as calc reads them, with the owner's
        // answers ("1,000" is one, "1.200" a thousand two hundred).
        const QMap<QString, QString> answers{{"comma3", "decimal"}, {"dot3", "thousands"}};
        const auto value = [&answers](const QString &typed) {
            bool ok = false;
            const double v = FreeText::translate(typed, answers).english.trimmed().toDouble(&ok);
            return ok ? v : qQNaN();
        };
        QHash<QString, QString> sentenceOf; // expected -> its sentence
        QList<QPair<QString, QString>> rows; // sentence, expected calculation
        for (const char *list : {"/tests/ai/sentences.tsv", "/tests/ai/g89-sentences.tsv"}) {
            QFile file(QStringLiteral(CALC_SOURCE_DIR) + list);
            QVERIFY(file.open(QIODevice::ReadOnly | QIODevice::Text));
            for (const QString &l : QString::fromUtf8(file.readAll()).split('\n')) {
                const QStringList c = l.split('\t');
                if (!l.startsWith('#') && c.size() > 3 && !c.at(3).trimmed().isEmpty()) {
                    rows << qMakePair(c.at(2), c.at(3).trimmed());
                    if (!sentenceOf.contains(c.at(3).trimmed()))
                        sentenceOf.insert(c.at(3).trimmed(), c.at(2));
                }
            }
        }
        QFile forms(QStringLiteral(CALC_SOURCE_DIR "/tests/ai/convert-forms.tsv"));
        QVERIFY(forms.open(QIODevice::ReadOnly | QIODevice::Text));
        int formRows = 0;
        for (const QString &l : QString::fromUtf8(forms.readAll()).split('\n')) {
            const QStringList c = l.split('\t');
            if (l.trimmed().isEmpty() || l.startsWith('#') || c.size() < 3)
                continue;
            QVERIFY2(sentenceOf.contains(c.at(0)), qPrintable(c.at(0)));
            rows << qMakePair(sentenceOf.value(c.at(0)), Ai::assemble(c.at(1), c.at(2), c.value(3), {}));
            ++formRows;
        }
        QVERIFY(rows.size() > 250 && formRows > 100);
        for (const auto &row : std::as_const(rows)) {
            const Ai::Masked masked = Ai::mask(row.first);
            QList<double> values;
            for (const QString &n : masked.numbers)
                values << value(n);
            // Each number of the calculation becomes the placeholder of the
            // sentence's number with its value, one not used yet first; the
            // others are constants the model may write.
            QString expression = row.second;
            QSet<int> taken;
            const QList<QPair<int, int>> spans = FreeText::numberSpans(row.second);
            QList<QPair<QPair<int, int>, int>> replace; // span -> placeholder
            for (const auto &span : spans) {
                const double v = row.second.mid(span.first, span.second).toDouble();
                int found = -1;
                for (int k = 0; k < values.size() && found < 0; ++k)
                    if (!taken.contains(k) && values.at(k) == v)
                        found = k;
                for (int k = 0; k < values.size() && found < 0; ++k)
                    if (values.at(k) == v)
                        found = k;
                if (found >= 0) {
                    taken.insert(found);
                    replace << qMakePair(span, found);
                }
            }
            for (int i = int(replace.size()) - 1; i >= 0; --i)
                expression.replace(replace.at(i).first.first, replace.at(i).first.second,
                                   QStringLiteral("N%1").arg(replace.at(i).second + 1));
            QString why;
            if (row.first == QLatin1String("1/3 of 2400 GBP")) {
                // The list drops the "1" of "1/3"; every number of the line
                // must be used, so the model has to write it ("N3 GBP * N1 /
                // N2"). Refusing a dropped number is never a wrong number.
                QVERIFY(Notepad::aiAnswerLine(expression, masked, {}, {}, &why).isEmpty());
                QCOMPARE(why, QString("placeholder N1 not used"));
                QVERIFY(!Notepad::aiAnswerLine("N3 GBP * N1 / N2", masked, {}, {}, &why).isEmpty());
                continue;
            }
            if (row.first.startsWith(QLatin1String("two price hikes in a row"))) {
                // The same for a number word that only counts what the line
                // lists; the digit "2" is refused alike.
                QVERIFY(Notepad::aiAnswerLine(expression, masked, {}, {}, &why).isEmpty());
                QCOMPARE(why, QString("placeholder N1 not used"));
                continue;
            }
            QVERIFY2(!Notepad::aiAnswerLine(expression, masked, {}, {}, &why).isEmpty(),
                     qPrintable(row.first + " -> " + expression + ": " + why));
        }
    }

    void parseReplyAcceptsOnlyTheAgreedForm() {
        Ai::Parsed p = Ai::parseReply(completion(R"({"understood": true, "expression": "N2 EUR * N1%"})"));
        QVERIFY(p.ok);
        QVERIFY(p.understood);
        QCOMPARE(p.expression, QString("N2 EUR * N1%"));
        QCOMPARE(p.provider, QString("DeepInfra"));
        QCOMPARE(p.cost, 0.00002);

        p = Ai::parseReply(completion("```json\n{\"understood\": true, \"expression\": \"N1 h to min\"}\n```"));
        QVERIFY(p.ok);
        QCOMPARE(p.expression, QString("N1 h to min"));

        p = Ai::parseReply(completion(R"({"understood": false, "expression": ""})"));
        QVERIFY(p.ok);
        QVERIFY(!p.understood);

        p = Ai::parseReply(completion(R"({"understood": true, "expression": ""})"));
        QVERIFY(!p.understood); // nothing to calculate

        for (const QString &bad : {QString("The answer is 45.6"), QString(R"({"expression": "N1"})"),
                                   QString(R"({"understood": "yes", "expression": "N1"})"), QString("{")}) {
            p = Ai::parseReply(completion(bad));
            QVERIFY2(!p.ok, qPrintable(bad));
            QVERIFY(!p.understood);
        }
        p = Ai::parseReply(completion(QStringLiteral(R"({"understood": true, "expression": "%1"})").arg(QString(250, 'N'))));
        QVERIFY(!p.ok);
        QVERIFY(!Ai::parseReply("<html>").ok);
        QVERIFY(!Ai::parseReply(R"({"error": {"message": "no"}})").ok);
    }

    // Round 5: the form is put together by calc, and only plain arithmetic
    // and units from the list get through.
    void assembleBuildsTheLine_data() {
        QTest::addColumn<QString>("expression");
        QTest::addColumn<QString>("from");
        QTest::addColumn<QString>("to");
        QTest::addColumn<QStringList>("names");
        QTest::addColumn<QString>("line"); // empty: refused
        const QStringList none;
        QTest::newRow("plain") << "(N1 + N2) / 2" << "" << "" << none << "(N1 + N2) / 2";
        QTest::newRow("one token") << "N1" << "EUR" << "USD" << none << "N1 EUR to USD";
        QTest::newRow("parenthesised") << "N2 * N1%" << "EUR" << "" << none << "(N2 * N1%) EUR";
        QTest::newRow("speed") << "N1 / N2" << "km/min" << "km/h" << none << "(N1 / N2) km/min to km/h";
        QTest::newRow("same unit twice") << "N1 * N2" << "m^2" << "m^2" << none << "(N1 * N2) m^2";
        QTest::newRow("temperature") << "N1" << "°F" << "°C" << none << "N1 °F to °C";
        QTest::newRow("functions") << "sqrt(N1) + sin(N2 deg) * pi + e" << "" << "" << none
                                   << "sqrt(N1) + sin(N2 deg) * pi + e";
        QTest::newRow("name") << "Miete * 6" << "" << "USD" << QStringList{"Miete"} << "Miete * 6 to USD";
        QTest::newRow("name with space") << "Miete Juni / 2" << "" << "" << QStringList{"Miete Juni"} << "Miete Juni / 2";
        QTest::newRow("name alone") << "Miete" << "EUR" << "" << QStringList{"Miete"} << "Miete EUR";
        QTest::newRow("unit in expression") << "N1 kg * N2" << "EUR" << "" << none << "";
        QTest::newRow("currency in expression") << "N1 EUR" << "" << "USD" << none << "";
        QTest::newRow("euro sign in expression") << "N1 €" << "" << "" << none << "";
        QTest::newRow("unknown word") << "N1 * Einwohner" << "" << "" << none << "";
        QTest::newRow("name not on the pad") << "Miete * 6" << "" << "" << none << "";
        QTest::newRow("from not in list") << "N1" << "furlong" << "" << none << "";
        QTest::newRow("to not in list") << "N1" << "km" << "parsec" << none << "";
        QTest::newRow("to without from") << "N1" << "" << "USD" << none << "";
        QTest::newRow("empty") << " " << "EUR" << "" << none << "";
        QTest::newRow("too long") << QString(201, '1') << "" << "" << none << "";
        QTest::newRow("newline") << "N1\nN2" << "" << "" << none << "";
    }
    void assembleBuildsTheLine() {
        QFETCH(QString, expression);
        QFETCH(QString, from);
        QFETCH(QString, to);
        QFETCH(QStringList, names);
        QFETCH(QString, line);
        QString why;
        QCOMPARE(Ai::assemble(expression, from, to, names, &why), line);
        QCOMPARE(why.isEmpty(), !line.isEmpty());
    }

    // Every expected calculation of the test list can be written as the
    // form, and calc gives the same result for it (tests/ai/convert-forms.tsv).
    void everyExpectedCalculationFitsTheForm() {
        QHash<QString, int> wanted;
        {
            QFile list(QStringLiteral(CALC_SOURCE_DIR "/tests/ai/sentences.tsv"));
            QVERIFY(list.open(QIODevice::ReadOnly | QIODevice::Text));
            for (const QString &l : QString::fromUtf8(list.readAll()).split('\n')) {
                const QStringList c = l.split('\t');
                if (!l.startsWith('#') && c.size() > 3 && !c.at(3).trimmed().isEmpty())
                    wanted.insert(c.at(3).trimmed(), 0);
            }
        }
        QVERIFY(wanted.size() > 100);
        QFile file(QStringLiteral(CALC_SOURCE_DIR "/tests/ai/convert-forms.tsv"));
        QVERIFY(file.open(QIODevice::ReadOnly | QIODevice::Text));
        BundledRates rates;
        Notepad pad(rates.dir.filePath("settings.json"));
        const auto calc = [&pad](const QString &line) {
            pad.setText(line);
            return pad.lines().value(0).toMap();
        };
        int checked = 0;
        for (const QString &l : QString::fromUtf8(file.readAll()).split('\n')) {
            if (l.trimmed().isEmpty() || l.startsWith('#'))
                continue;
            const QStringList c = l.split('\t');
            QVERIFY2(c.size() >= 3, qPrintable(l));
            QString why;
            const QString line = Ai::assemble(c.at(1), c.at(2), c.value(3), {}, &why);
            QVERIFY2(!line.isEmpty(), qPrintable(c.at(0) + ": " + why));
            const QVariantMap got = calc(line), expected = calc(c.at(0));
            QCOMPARE(got.value("state").toString(), QString("ok"));
            QVERIFY2(got.value("result") == expected.value("result"),
                     qPrintable(QStringLiteral("%1 -> %2 gives %3, expected %4")
                                    .arg(c.at(0), line, got.value("result").toString(),
                                         expected.value("result").toString())));
            QVERIFY2(wanted.contains(c.at(0)), qPrintable(c.at(0) + " is not in sentences.tsv"));
            ++wanted[c.at(0)];
            ++checked;
        }
        for (auto it = wanted.cbegin(); it != wanted.cend(); ++it)
            QVERIFY2(it.value() == 1, qPrintable(it.key() + " has no form"));
        QCOMPARE(checked, int(wanted.size()));
    }

    // Every unit of the list is one calc reads.
    void everyFormUnitIsCalcs() {
        BundledRates rates;
        Notepad pad(rates.dir.filePath("settings.json"));
        const QStringList units = Ai::convertUnits();
        QCOMPARE(units.size(), int(QSet<QString>(units.cbegin(), units.cend()).size())); // no doubles
        for (const QString &u : units) {
            pad.setText(QStringLiteral("2 ") + u);
            QVERIFY2(pad.lines().value(0).toMap().value("state") == QStringLiteral("ok"), qPrintable(u));
        }
        QVERIFY(units.contains("EUR/kg"));
        QVERIFY(units.contains("km/h"));
        QVERIFY(!units.contains(QString()));
    }

    void convertRequestAsksForTheForm() {
        Ai::Options o = Ai::optionsFor(Ai::defaultModel());
        o.form = Ai::Options::Convert;
        const QJsonObject body = QJsonDocument::fromJson(Ai::requestBody(o, "N1 Euro in Dollar", {})).object();
        const QJsonObject format = body["response_format"].toObject()["json_schema"].toObject();
        QCOMPARE(format["name"].toString(), QString("calc_form"));
        QVERIFY(format["strict"].toBool());
        const QJsonObject schema = format["schema"].toObject();
        QCOMPARE(schema["required"].toArray(), (QJsonArray{"understood", "expression", "from", "to"}));
        QCOMPARE(schema["additionalProperties"].toBool(true), false);
        for (const char *field : {"from", "to"}) {
            QStringList allowed;
            for (const QJsonValue &v : schema["properties"].toObject()[field].toObject()["enum"].toArray())
                allowed << v.toString();
            QCOMPARE(allowed, QStringList{QString()} + Ai::convertUnits());
        }
        const QString system = body["messages"].toArray()[0].toObject()["content"].toString();
        QCOMPARE(system, Ai::systemPromptConvert());
        QVERIFY(system.contains("\"from\""));
        // Everything else as before: only the list, no fallback.
        QCOMPARE(body["provider"].toObject()["allow_fallbacks"].toBool(true), false);
        QCOMPARE(body["provider"].toObject()["only"].toArray().size(), Ai::allowedProviders().size());
        // The expression form is unchanged.
        o.form = Ai::Options::Expression;
        const QJsonObject plain = QJsonDocument::fromJson(Ai::requestBody(o, "N1 Euro in Dollar", {})).object();
        const QJsonObject plainSchema = plain["response_format"].toObject()["json_schema"].toObject()["schema"].toObject();
        QCOMPARE(plainSchema["required"].toArray(), (QJsonArray{"understood", "expression"}));
        QCOMPARE(plain["messages"].toArray()[0].toObject()["content"].toString(), Ai::systemPrompt());
    }

    void parseReplyPutsTheFormTogether() {
        const auto form = [](const QString &json, const QStringList &names = {}) {
            return Ai::parseReply(completion(json), Ai::Options::Convert, names);
        };
        Ai::Parsed p = form(R"({"understood": true, "expression": "N2 * N1%", "from": "EUR", "to": ""})");
        QVERIFY(p.ok);
        QVERIFY(p.understood);
        QCOMPARE(p.expression, QString("(N2 * N1%) EUR"));
        QVERIFY(p.form.contains("\"from\":\"EUR\""));
        p = form(R"({"understood": true, "expression": "Miete * 6", "from": "", "to": "USD"})", {"Miete"});
        QCOMPARE(p.expression, QString("Miete * 6 to USD"));
        p = form(R"({"understood": false, "expression": "", "from": "", "to": ""})");
        QVERIFY(p.ok);
        QVERIFY(!p.understood);
        QVERIFY(p.expression.isEmpty());
        // A form calc refuses gives no number, and says why.
        p = form(R"({"understood": true, "expression": "N1 kg * N2", "from": "EUR", "to": ""})");
        QVERIFY(p.ok);
        QVERIFY(!p.understood);
        QVERIFY(p.expression.isEmpty());
        QCOMPARE(p.error, QString("unit in the expression: kg"));
        p = form(R"({"understood": true, "expression": "N1", "from": "smoot", "to": ""})");
        QVERIFY(!p.understood);
        // Without both unit fields it is not the agreed form.
        p = form(R"({"understood": true, "expression": "N1", "from": "EUR"})");
        QVERIFY(!p.ok);
        // The expression form ignores the fields and never assembles.
        p = Ai::parseReply(completion(R"({"understood": true, "expression": "N1", "from": "EUR", "to": "USD"})"));
        QCOMPARE(p.expression, QString("N1"));
        QVERIFY(p.form.isEmpty());
    }

    void clientAssemblesTheForm() {
        FakeServer server(200, completion(R"({"understood": true, "expression": "N1", "from": "EUR", "to": "USD"})"));
        AiClient client(server.url());
        client.setKey("test-key");
        Ai::Options o = client.options();
        o.form = Ai::Options::Convert;
        client.setOptions(o);
        const AiClient::Answer a = askOnce(client, "wie viel sind N1 Euro in Dollar");
        QCOMPARE(a.status, AiClient::Ok);
        QCOMPARE(a.expression, QString("N1 EUR to USD"));
        QVERIFY(a.form.contains("USD"));
        QCOMPARE(server.body()["response_format"].toObject()["json_schema"].toObject()["name"].toString(),
                 QString("calc_form"));

        FakeServer refused(200, completion(R"({"understood": true, "expression": "N1 EUR", "from": "", "to": "USD"})"));
        AiClient client2(refused.url());
        client2.setKey("test-key");
        client2.setOptions(o);
        const AiClient::Answer b = askOnce(client2, "wie viel sind N1 Euro in Dollar");
        QCOMPARE(b.status, AiClient::NotUnderstood);
        QCOMPARE(b.detail, QString("unit in the expression: EUR"));
    }

    void requestNamesOnlyAllowedProvidersWithoutFallback() {
        const QJsonObject body =
            QJsonDocument::fromJson(Ai::requestBody(Ai::Options{"google/gemma-4-26b-a4b-it", Ai::allowedProviders(), Ai::Options::Default},
                                                    "N1 Prozent von N2", {"Miete"}))
                .object();
        const QJsonObject provider = body["provider"].toObject();
        QCOMPARE(provider["allow_fallbacks"].toBool(true), false);
        QCOMPARE(provider["require_parameters"].toBool(), true);
        QStringList only;
        for (const QJsonValue &v : provider["only"].toArray())
            only << v.toString();
        QCOMPARE(only, Ai::allowedProviders());
        for (const QString &banned : QStringList{"siliconflow", "novita", "alibaba", "deepseek", "moonshotai", "z-ai", "minimax",
                                      "baidu", "tencent", "parasail", "primeintellect", "venice"})
            QVERIFY2(!only.contains(banned), qPrintable(banned));
        QCOMPARE(body["model"].toString(), QString("google/gemma-4-26b-a4b-it"));
        QCOMPARE(body["temperature"].toInt(-1), 0);
        QVERIFY(!body.contains("reasoning"));
        QCOMPARE(body["response_format"].toObject()["type"].toString(), QString("json_schema"));
        const QString user = body["messages"].toArray()[1].toObject()["content"].toString();
        QCOMPARE(user, QString("N1 Prozent von N2\n(names: Miete)"));
    }

    void clientSendsWithoutCookiesAndReadsTheAnswer() {
        FakeServer server(200, completion(R"({"understood": true, "expression": "N2 EUR * N1%"})"));
        AiClient client(server.url());
        client.setKey("test-key");
        Ai::Options o = client.options();
        o.model = "test/model";
        client.setOptions(o);
        const AiClient::Answer a = askOnce(client, "N1 Prozent auf N2 Euro");
        QCOMPARE(a.status, AiClient::Ok);
        QCOMPARE(a.expression, QString("N2 EUR * N1%"));
        QCOMPARE(a.provider, QString("DeepInfra"));
        const QString headers = QString::fromLatin1(server.headers()).toLower();
        QVERIFY(headers.contains("user-agent: calc\r\n"));
        QVERIFY(headers.contains("authorization: bearer test-key"));
        QVERIFY(!headers.contains("cookie"));
        const QJsonObject provider = server.body()["provider"].toObject();
        QCOMPARE(provider["allow_fallbacks"].toBool(true), false);
        QCOMPARE(provider["require_parameters"].toBool(), true);
        QStringList only;
        for (const QJsonValue &v : provider["only"].toArray())
            only << v.toString();
        QCOMPARE(only, Ai::allowedProviders());
        QCOMPARE(server.body()["model"].toString(), QString("test/model"));
    }

    // The real client goes to OpenRouter, and every model gets the list.
    void clientGoesOnlyToOpenRouterWithTheList() {
        QCOMPARE(AiClient().endpoint(), QUrl("https://openrouter.ai/api/v1/chat/completions"));
        QCOMPARE(AiClient().options().providers, Ai::allowedProviders());
        QVERIFY(!Ai::allowedProviders().isEmpty());
        for (const QString &model : {Ai::defaultModel(), QString("anthropic/claude-haiku-5.5"), QString("unknown/model")})
            QCOMPARE(Ai::optionsFor(model).providers, Ai::allowedProviders());
        // Without the list nothing goes out.
        FakeServer server(200, completion(R"({"understood": true, "expression": "N1"})"));
        AiClient client(server.url());
        client.setKey("k");
        Ai::Options o = client.options();
        o.providers.clear();
        client.setOptions(o);
        const AiClient::Answer refused = askOnce(client, "N1");
        QCOMPARE(refused.status, AiClient::Failed);
        QCOMPARE(refused.detail, QString("no allowed providers"));
        QCOMPARE(server.requests, 0);
    }

    // A cookie the server sets is never sent back, and a redirect to
    // another host is not followed.
    void clientKeepsNoCookiesAndFollowsNoRedirect() {
        {
            FakeServer server;
            server.setReplies({{429, "{}", 0, "Set-Cookie: session=abc; Path=/\r\n"},
                               {200, completion(R"({"understood": true, "expression": "N1"})"), 0, {}}});
            AiClient client(server.url());
            client.setKey("k");
            QCOMPARE(askOnce(client, "N1").status, AiClient::Ok);
            QCOMPARE(server.requests, 2);
            QVERIFY2(!QString::fromLatin1(server.headers(1)).toLower().contains("cookie"), server.headers(1).constData());
        }
        {
            FakeServer elsewhere(200, completion(R"({"understood": true, "expression": "N1"})"));
            FakeServer server;
            server.setReplies({{307, "{}", 0, "Location: " + elsewhere.url().toString().toLatin1() + "\r\n"}});
            AiClient client(server.url());
            client.setKey("k");
            QVERIFY(askOnce(client, "N1").status != AiClient::Ok);
            QTest::qWait(200);
            QCOMPARE(elsewhere.requests, 0);
        }
    }

    // A second try after "too many requests" belongs to its own request: a
    // new question in the meantime is sent once, not twice.
    void retryNeverSendsANewerRequestTwice() {
        FakeServer server;
        server.setReplies({{429, "{}", 0, {}},
                           {200, completion(R"({"understood": true, "expression": "N1"})"), 1500, {}}});
        AiClient client(server.url());
        client.setKey("k");
        client.ask("first N1");
        QTRY_COMPARE(server.requests, 1);
        QTest::qWait(100); // the 429 is in, the second try waits
        client.cancel();
        bool done = false;
        QObject::connect(&client, &AiClient::answered, &client, [&](const QString &, const AiClient::Answer &) { done = true; });
        client.ask("second N1");
        QTRY_VERIFY_WITH_TIMEOUT(done, 5000);
        QTest::qWait(300);
        QCOMPARE(server.requests, 2);
    }

    void clientReportsEveryFailure() {
        {
            AiClient client(QUrl("http://127.0.0.1:9/none"));
            const AiClient::Answer a = askOnce(client, "N1 x");
            QCOMPARE(a.status, AiClient::NoKey); // no key: nothing goes out
        }
        {
            FakeServer server(402, R"({"error": {"message": "limit"}})");
            AiClient client(server.url());
            client.setKey("k");
            QCOMPARE(askOnce(client, "N1").status, AiClient::Limit);
        }
        {
            // Too many requests: tried once more, then reported as an error.
            FakeServer server(429, R"({"error": {"message": "busy"}})");
            AiClient client(server.url());
            client.setKey("k");
            const AiClient::Answer a = askOnce(client, "N1");
            QCOMPARE(a.status, AiClient::Failed);
            QCOMPARE(server.requests, 2);
        }
        {
            FakeServer server(429, "{}");
            AiClient client(server.url());
            client.setKey("k");
            client.setTimeout(1500); // no time for a second try
            QCOMPARE(askOnce(client, "N1").status, AiClient::Failed);
            QCOMPARE(server.requests, 1);
        }
        {
            FakeServer server(401, "{}");
            AiClient client(server.url());
            client.setKey("k");
            QCOMPARE(askOnce(client, "N1").status, AiClient::BadKey);
        }
        {
            FakeServer server(200, completion(R"({"understood": true, "expression": "N1"})"), 3000);
            AiClient client(server.url());
            client.setKey("k");
            client.setTimeout(300);
            QCOMPARE(askOnce(client, "N1").status, AiClient::Timeout);
        }
        {
            const ClosedPort closed; // nobody listens there, nobody can
            QVERIFY(closed.port());
            AiClient client(QUrl(QStringLiteral("http://127.0.0.1:%1/x").arg(closed.port())));
            client.setKey("k");
            QCOMPARE(askOnce(client, "N1").status, AiClient::Offline);
        }
        {
            FakeServer server(200, completion("45.6"));
            AiClient client(server.url());
            client.setKey("k");
            QCOMPARE(askOnce(client, "N1").status, AiClient::Failed);
        }
        {
            FakeServer server(200, completion(R"({"understood": false, "expression": ""})"));
            AiClient client(server.url());
            client.setKey("k");
            QCOMPARE(askOnce(client, "Einkaufsliste").status, AiClient::NotUnderstood);
        }
    }

    // 0.12.1 (release audit F-014): an answer over 1 MiB is cut off and
    // counts as an error; the answer of an ask() taken back never arrives,
    // also not the one that comes without a request (no key).
    void clientCutsHugeAnswersAndForgetsCancelledOnes() {
        {
            QByteArray body = completion(R"({"understood": true, "expression": "N1"})");
            body.append(QByteArray(2 * 1024 * 1024, ' '));
            FakeServer server(200, body);
            AiClient client(server.url());
            client.setKey("k");
            const AiClient::Answer a = askOnce(client, "N1");
            QCOMPARE(a.status, AiClient::Failed);
        }
        {
            AiClient client(QUrl("http://127.0.0.1:9/none"));
            QSignalSpy spy(&client, &AiClient::answered);
            client.ask("N1", {});
            client.cancel();
            QTest::qWait(50);
            QCOMPARE(spy.count(), 0);
        }
    }

    // F-014: a number word beside a clock time or a vague amount is no part
    // of it, and one glued to a sign is still a number word: it never
    // leaves as typed. Such a line is not sent.
    void numberWordsBesideAClockTimeStayHome() {
        for (const char *line : {"halb drei fünf Euro", "ein paar hundert fünf Euro", "fünf vor zwölf drei Euro",
                                 "a couple of hundred five dollars", "half past three five dollars", "drei fünf vor zwölf",
                                 "ein paar hundert zwei mal 3", "a few hundred two dollars by 4", "viertel nach drei zwei Euro",
                                 "dreimal/2 Euro", "zweieinhalb/2 Euro", "twenty-three/2 Euro", "dreimal5 Euro",
                                 "fünf-zwanzig/2 Euro"}) {
            const Ai::Masked m = Ai::mask(QString::fromUtf8(line));
            QVERIFY2(!Ai::clean(m), qPrintable(QString::fromUtf8(line) + " -> " + m.text));
        }
        // The documented wording stays wording: the clock time itself, a
        // vague amount alone, the article, a word with a number in it.
        const QList<QPair<QString, QString>> wording{
            {"halb drei, 2 Stunden", "halb drei, N1 Stunden"},
            {"halb drei", "halb drei"},
            {"fünf vor zwölf", "fünf vor zwölf"},
            {"half past three", "half past three"},
            {"ein paar hundert Euro durch 4", "ein paar hundert Euro durch N1"},
            {"ein paar hundert tausend Euro durch 4", "ein paar hundert tausend Euro durch N1"},
            {"a couple of hundred dollars by 4", "a couple of hundred dollars by N1"},
            {"ein/2 Euro", "ein/N1 Euro"},
            {"drei-Zimmer/Monat 900 Euro", "drei-Zimmer/Monat N1 Euro"},
        };
        for (const auto &[line, masked] : wording) {
            const Ai::Masked m = Ai::mask(line);
            QCOMPARE(m.text, masked);
            QVERIFY2(Ai::clean(m), qPrintable(line));
        }
    }

    // F-016: a factor written beside another without "*" multiplies too
    // ("sqrt(1 ((-N1)^2))"), and a year divides also as "/ (N3) year" and
    // "year^-1".
    void implicitProductsAndYearPowersAreSeen() {
        const QString line = "Pegel -N1 plus N2";
        for (const char *back : {"sqrt(1 ((-N1)^2)) + N2", "sqrt(4 ((-N1)^2)) + N2", "sqrt(((-N1)^2) 1) + N2",
                                 "sqrt(((-N1)^2) %) + N2", "(1 ((-N1)^2))^0.5 + N2", "sqrt(N2 ((-N1)^2))",
                                 "sqrt(2 (-N1) (-N1)) + N2", "sqrt(((-N1)^2) m^2) + N2"}) {
            QString error;
            QVERIFY2(!Ai::signsKept(line, QString::fromUtf8(back), {}, &error), back);
            QVERIFY2(error.contains("taken back"), qPrintable(error));
        }
        for (const char *kept : {"-N1 + N2", "sqrt(2 ((-N1)^2 + N2^2))", "sqrt(1 (-N1) m) + N2", "(2 (-N1))^2 + N2",
                                 "sqrt((-N1) m) + N2", "sqrt((-N1) %) + N2"}) {
            QString error;
            QVERIFY2(Ai::signsKept(line, QString::fromUtf8(kept), {}, &error), qPrintable(QString::fromUtf8(kept) + ": " + error));
        }
        for (const QString &bad : {QString("N1 EUR * N2% / (N3) year"), QString("N1 EUR * N2% * year^-1"),
                                   QString("N1 EUR * N2% * year^(-1)"), QString("N1 EUR * N2% * Jahr^-1"),
                                   QString("N1 EUR * N2% / (N3) Jahre"), QString("N1 EUR * N2% * (N3 year)^-1"),
                                   QString("N1 EUR * N2% * year ^ -1 * N3")}) {
            QString error;
            const QStringList numbers = bad.contains("N3") ? QStringList{"12000", "3", "2"} : QStringList{"12000", "3"};
            QVERIFY2(Ai::unmask(bad, numbers, &error).isEmpty(), qPrintable(bad + " was accepted"));
            QVERIFY2(error.contains("time unit"), qPrintable(bad + ": " + error));
        }
        QCOMPARE(Ai::unmask("N1 EUR * N2% * year^-1 * N3 year", {"12000", "3", "2"}),
                 QString("12000 EUR * 3% * year^-1 * 2 year"));
        QCOMPARE(Ai::unmask("N1 EUR * N2% * N3 year", {"12000", "3", "2"}), QString("12000 EUR * 3% * 2 year"));
        QCOMPARE(Ai::unmask("N1 km * year^-1", {"12000"}), QString("12000 km * year^-1"));
    }

    // F-018: an amount in parentheses that holds its own minus keeps it
    // once: the discount comes off "(-N1 + N2)" as typed.
    void aDiscountOffABracketedNegativeAmount() {
        BundledRates rates;
        const QString line = "Konto (-N1 + N2) € −N3%";
        for (const char *right : {"(-N1 + N2) EUR * (1 - N3%)", "(-N1 EUR + N2 EUR) * (1 - N3%)",
                                  "(N2 + (-N1)) EUR * (1 - N3%)"}) {
            QString error;
            QVERIFY2(Ai::signsKept(line, QString::fromUtf8(right), {}, &error), qPrintable(QString::fromUtf8(right) + ": " + error));
        }
        for (const char *wrong : {"(-N1 + N2) EUR * (1 + N3%)", "(-N1 + N2) EUR * N3%", "2 * (-N1 + N2) EUR * (1 - N3%)"}) {
            QString error;
            QVERIFY2(!Ai::signsKept(line, QString::fromUtf8(wrong), {}, &error), wrong);
        }
        // Without parentheses the typed minus still counts.
        QVERIFY(Ai::signsKept("Konto -N1 € −N2%", "-N1 EUR * (1 - N2%)", {}));
        QVERIFY(Ai::signsKept("Konto (N2 -N1) € −N3%", "(N2 + (-N1)) EUR * (1 - N3%)", {}));
    }
};

CALC_TEST(AiTests)

// The AI fallback in the notepad, against a stand-in for OpenRouter.
class AiNotepadTests : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;

    struct Setup {
        FakeServer server;
        AiClient client;
        Notepad pad;
        Setup(const QString &dir, int status, const QByteArray &body, const QString &key = "k")
            : server(status, body), client(server.url()), pad(dir + "/settings.json") {
            pad.setKeyStore([key] { return key; }, [](const QString &) { return true; });
            pad.setAi(&client);
        }
        QVariantMap line(int i) const { return pad.lines().value(i).toMap(); }
        QString sent() const { return server.body()["messages"].toArray()[1].toObject()["content"].toString(); }
    };

    static QByteArray says(const QString &expression) {
        return completion(QStringLiteral(R"({"understood": true, "expression": "%1"})").arg(expression));
    }

private slots:
    // The app starts calc's calculator (with its currencies) before the
    // notepad reads a line; so do these tests, whichever runs first.
    // Without it, the first line read in this process finds no currency
    // ("No exchange rate for “Euro”") and is not one the AI may mend (CEN-6).
    void initTestCase() { Qalc::instance(); }
    // settings.json is shared by the tests of this class: a test that
    // failed half way (the AI left switched off, an answer remembered) must
    // not decide how the next one runs.
    void init() {
        QFile::remove(m_dir.filePath("ai-cache.json"));
        QFile::remove(m_dir.filePath("settings.json"));
    }

    void nothingGoesOutWhileTyping() {
        Setup s(m_dir.path(), 200, says("N2 * N1%"));
        s.pad.setText("19 Prozent Mehrwertsteuer auf 240");
        s.pad.setCursorLine(0);
        QTest::qWait(300);
        QCOMPARE(s.server.requests, 0);
        QCOMPARE(s.line(0)["state"].toString(), QString("error"));
        QVERIFY(s.line(0)["aiHint"].toBool());
    }

    void leavingTheLineAsksAndCalcCalculates() {
        Setup s(m_dir.path(), 200, says("N2 * N1%"));
        s.pad.setText("19 Prozent Mehrwertsteuer auf 240\n");
        s.pad.setCursorLine(1);
        QCOMPARE(s.line(0)["state"].toString(), QString("asking"));
        QTRY_COMPARE(s.line(0)["state"].toString(), QString("ok"));
        QCOMPARE(s.line(0)["result"].toString(), QString("45.6"));
        QVERIFY(s.line(0)["ai"].toBool());
        QCOMPARE(s.line(0)["aiLine"].toString(), QString("240 * 19%"));
        QCOMPARE(s.server.requests, 1);
        // Only the wording went out, no digit of the line.
        QCOMPARE(s.sent(), QString("N1 Prozent Mehrwertsteuer auf N2"));
        QVERIFY(!s.server.body().toVariantMap().isEmpty());
        // The replacement puts calc's own line in place of the sentence.
        const QVariantMap r = s.pad.aiReplacement(0);
        QCOMPARE(r["start"].toInt(), 0);
        QCOMPARE(r["end"].toInt(), 33);
        QCOMPARE(r["text"].toString(), QString("240 * 19%"));
    }

    void theSameWordingIsAskedOnlyOnce() {
        {
            Setup s(m_dir.path(), 200, says("N2 * N1%"));
            s.pad.setText("19 Prozent Mehrwertsteuer auf 240\n");
            s.pad.setCursorLine(1);
            QTRY_COMPARE(s.line(0)["state"].toString(), QString("ok"));
            s.pad.setText("19 Prozent Mehrwertsteuer auf 240\n7 Prozent Mehrwertsteuer auf 300\n");
            s.pad.setCursorLine(2);
            QCOMPARE(s.line(1)["state"].toString(), QString("ok")); // from the cache at once
            QCOMPARE(s.line(1)["result"].toString(), QString("21"));
            QCOMPARE(s.server.requests, 1);
        }
        // After a restart the answer is still known.
        Setup again(m_dir.path(), 200, says("N1"));
        again.pad.setText("5 Prozent Mehrwertsteuer auf 100\n");
        again.pad.setCursorLine(1);
        QCOMPARE(again.line(0)["result"].toString(), QString("5"));
        QTest::qWait(200);
        QCOMPARE(again.server.requests, 0);
    }

    void namesGoOutButNotTheirValues() {
        Setup s(m_dir.path(), 200, says("Miete * 6"));
        s.pad.setText("Miete = 850\nMiete für ein halbes Jahr\n");
        s.pad.setCursorLine(2);
        QTRY_COMPARE(s.line(1)["state"].toString(), QString("ok"));
        QCOMPARE(s.line(1)["result"].toString(), QString("5,100"));
        QCOMPARE(s.sent(), QString("Miete für ein halbes Jahr\n(names: Miete)"));
        QVERIFY(!QJsonDocument(s.server.body()).toJson().contains("850"));
    }

    void badAnswersNeverGiveANumber_data() {
        QTest::addColumn<QByteArray>("body");
        QTest::addColumn<QString>("message");
        QTest::newRow("lost number") << says("N1 * 19%") << "did not work";
        QTest::newRow("invented placeholder") << says("N1 * N3") << "did not work";
        QTest::newRow("unknown word") << says("N2 hallo N1") << "did not work";
        QTest::newRow("not json") << completion("45.6") << "AI error";
        QTest::newRow("no calculation") << completion(R"({"understood": false, "expression": ""})") << "no calculation";
        // A cut-off answer is "partial" for calc: no number for it.
        QTest::newRow("dangling operator") << says("N2 EUR * N1% +") << "did not work";
        QTest::newRow("invented exponent") << says("N2 * N1% * 9e9") << "did not work";
        QTest::newRow("invented decimal comma") << says("N2 * N1% * 3,7") << "did not work";
    }

    void badAnswersNeverGiveANumber() {
        QFETCH(QByteArray, body);
        QFETCH(QString, message);
        Setup s(m_dir.path(), 200, body);
        s.pad.setText("19 Prozent Mehrwertsteuer auf 240\n");
        s.pad.setCursorLine(1);
        QTRY_COMPARE(s.line(0)["state"].toString(), QString("error"));
        QVERIFY(s.line(0)["result"].toString().isEmpty());
        QVERIFY2(s.line(0)["message"].toString().contains(message), qPrintable(s.line(0)["message"].toString()));
        // The short form for the result column says the same.
        const QString note = s.line(0)["aiNote"].toString();
        const QString expected = message == "did not work" ? "AI reading failed"
                               : message == "no calculation" ? "AI: no calculation" : "AI error";
        QVERIFY2(note.startsWith(expected), qPrintable(note));
    }

    // Every AI outcome without a number has a short note for the result
    // column, so it is seen without the cursor in the line (G92).
    void everyOutcomeHasANote() {
        {
            Setup s(m_dir.path(), 200, says("N2 * N1%"));
            s.pad.setText("19 Prozent Mehrwertsteuer auf 240\n");
            s.pad.setCursorLine(1);
            QCOMPARE(s.line(0)["state"].toString(), QString("asking"));
            QCOMPARE(s.line(0)["aiNote"].toString(), QString("asking the AI"));
            QTRY_COMPARE(s.line(0)["state"].toString(), QString("ok"));
            QVERIFY(s.line(0)["aiNote"].toString().isEmpty()); // the line shows aiLine instead
            QCOMPARE(s.line(0)["aiLine"].toString(), QString("240 * 19%"));
        }
        QFile::remove(m_dir.filePath("ai-cache.json"));
        {
            Setup s(m_dir.path(), 200, says("N1"), QString());
            s.pad.setText("19 Prozent Mehrwertsteuer auf 240\n");
            s.pad.setCursorLine(1);
            QCOMPARE(s.line(0)["aiNote"].toString(), QString("no AI key"));
        }
        {
            Setup s(m_dir.path(), 200, says("N1 * 2"));
            s.pad.setText("Rechnung A4711 über 50 Euro\n");
            s.pad.setCursorLine(1);
            QCOMPARE(s.line(0)["aiNote"].toString(), QString("not sent to the AI"));
        }
        {
            Setup s(m_dir.path(), 500, QByteArray("{}"));
            s.pad.setText("Trinkgeld 10 Prozent auf 47 Euro\n");
            s.pad.setCursorLine(1);
            QTRY_COMPARE(s.line(0)["state"].toString(), QString("error"));
            QVERIFY2(s.line(0)["aiNote"].toString().startsWith("AI error"), qPrintable(s.line(0)["aiNote"].toString()));
        }
        {
            // While typing there is no note: nothing has gone out.
            Setup s(m_dir.path(), 200, says("N1"));
            s.pad.setText("19 Prozent Mehrwertsteuer auf 240");
            s.pad.setCursorLine(0);
            QVERIFY(s.line(0)["aiNote"].toString().isEmpty());
        }
    }

    void failuresSayWhy() {
        {
            Setup s(m_dir.path(), 200, says("N1"), QString());
            s.pad.setText("19 Prozent Mehrwertsteuer auf 240\n");
            s.pad.setCursorLine(1);
            QVERIFY(s.line(0)["message"].toString().contains("no OpenRouter key"));
            QTest::qWait(200);
            QCOMPARE(s.server.requests, 0);
        }
        {
            Setup s(m_dir.path(), 402, R"({"error": {"message": "limit"}})");
            s.pad.setText("19 Prozent Mehrwertsteuer auf 240\n");
            s.pad.setCursorLine(1);
            QTRY_VERIFY(s.line(0)["message"].toString().contains("limit reached"));
            QCOMPARE(s.line(0)["state"].toString(), QString("error"));
        }
        {
            const ClosedPort closed;
            QVERIFY(closed.port());
            AiClient client(QUrl(QStringLiteral("http://127.0.0.1:%1/x").arg(closed.port())));
            Notepad pad(m_dir.filePath("settings.json"));
            pad.setKeyStore([] { return QString("k"); }, [](const QString &) { return true; });
            pad.setAi(&client);
            pad.setText("19 Prozent Mehrwertsteuer auf 240\n5 + 3\n");
            pad.setCursorLine(1);
            QTRY_VERIFY(pad.lines().value(0).toMap()["message"].toString().contains("offline"));
            // The rest of the pad calculates as always.
            QCOMPARE(pad.lines().value(1).toMap()["result"].toString(), QString("8"));
        }
    }

    // Enter at the start of a sentence moves it one line down, onto the
    // cursor: it is being typed and nothing goes out. setText and then
    // setCursorLine (the old order of the editor) and edit() alike.
    void theLineUnderTheCursorIsNeverSent() {
        {
            Setup s(m_dir.path(), 200, says("N2 * N1%"));
            s.pad.setText("19 Prozent Mehrwertsteuer auf 240");
            s.pad.setCursorLine(0);
            s.pad.setText("\n19 Prozent Mehrwertsteuer auf 240");
            s.pad.setCursorLine(1);
            QTest::qWait(300);
            QCOMPARE(s.server.requests, 0);
            QVERIFY(s.line(1)["aiHint"].toBool());
            // Leaving it asks.
            s.pad.setCursorLine(0);
            QTRY_COMPARE(s.line(1)["state"].toString(), QString("ok"));
            QCOMPARE(s.server.requests, 1);
        }
        QFile::remove(m_dir.filePath("ai-cache.json"));
        {
            Setup s(m_dir.path(), 200, says("N2 * N1%"));
            s.pad.edit("19 Prozent Mehrwertsteuer auf 240", 33);
            s.pad.edit("\n19 Prozent Mehrwertsteuer auf 240", 1);
            QCOMPARE(s.pad.cursorLine(), 1);
            QVERIFY(s.line(1)["aiHint"].toBool());
            // Enter in the middle: the second half is on the cursor.
            s.pad.edit("\nMwSt 19 Prozent\nauf 240 Euro bitte", 17);
            QCOMPARE(s.pad.cursorLine(), 2);
            QTest::qWait(300);
            QCOMPARE(s.line(2)["state"].toString(), QString("error"));
            QVERIFY(s.line(2)["aiHint"].toBool());
            // Joining two lines (Backspace at a line start) with more below.
            s.pad.edit("\nMwSt 19 Prozent auf 240 Euro bitte\n5 + 3", 17);
            QCOMPARE(s.pad.cursorLine(), 1);
            QTest::qWait(300);
            QCOMPARE(s.server.requests, 1); // only "MwSt 19 Prozent", which was left
            QVERIFY(!s.sent().contains("bitte"));
            // Typing Enter at the end of a sentence finishes it.
            s.pad.edit("\nMwSt 19 Prozent auf 240 Euro bitte\n\n5 + 3", 36);
            QTRY_COMPARE(s.server.requests, 2);
            QCOMPARE(s.sent(), QString("MwSt N1 Prozent auf N2 Euro bitte"));
        }
    }

    // A line that uses the lines above ("+ 20 %", "Summe") is calc's own:
    // it never goes to the AI, even when calc cannot read the rest of it.
    void aLineUsingTheLinesAboveIsNeverSent() {
        Setup s(m_dir.path(), 200, says("N1"));
        s.pad.setText("5\n+ Quatschwort\nprev Quatschwort *\n");
        s.pad.setCursorLine(3);
        for (int i : {1, 2}) {
            QCOMPARE(s.line(i)["state"].toString(), QString("error"));
            QVERIFY(!s.line(i)["aiHint"].toBool());
        }
        QCoreApplication::processEvents();
        QCOMPARE(s.server.requests, 0);
    }

    // A queued question waits behind a slow one; when the cursor comes
    // back to its line in the meantime, it is not sent.
    void aQueuedLineTheCursorReturnsToIsNotSent() {
        FakeServer server;
        server.setReplies({{200, says("N2 * N1%"), 600, {}}});
        AiClient client(server.url());
        Notepad pad(m_dir.filePath("settings.json"));
        pad.setKeyStore([] { return QString("k"); }, [](const QString &) { return true; });
        pad.setAi(&client);
        const QString text = "19 Prozent Mehrwertsteuer auf 240\nTrinkgeld 10 Prozent auf 47 Euro\n";
        pad.edit(text, int(text.size())); // both left by Enter, asked in order
        QTRY_COMPARE(server.requests, 1);
        pad.setCursorLine(1); // back into the second sentence
        QTRY_COMPARE(pad.lines().value(0).toMap()["state"].toString(), QString("ok"));
        QTest::qWait(300);
        QCOMPARE(server.requests, 1);
        QVERIFY(pad.lines().value(1).toMap()["aiHint"].toBool());
        pad.setCursorLine(2);
        QTRY_COMPARE(server.requests, 2);
        QCOMPARE(server.body()["messages"].toArray()[1].toObject()["content"].toString(),
                 QString("Trinkgeld N1 Prozent auf N2 Euro"));
    }

    // Digits calc cannot hide keep the line at home.
    void hiddenDigitsAreNeverSent() {
        Setup s(m_dir.path(), 200, says("N1 * 2"));
        s.pad.setText("Rechnung A4711 über 50 Euro\nPasswort hunter2 und 5 Versuche\nKonto2 = 850\nKonto2 für ein halbes Jahr\n");
        s.pad.setCursorLine(4);
        QTest::qWait(300);
        QCOMPARE(s.server.requests, 0);
        for (int i : {0, 1, 3}) {
            QCOMPARE(s.line(i)["state"].toString(), QString("error"));
            QVERIFY2(s.line(i)["message"].toString().contains("not sent to the AI"), qPrintable(s.line(i)["message"].toString()));
        }
        QFile cache(m_dir.filePath("ai-cache.json"));
        if (cache.open(QIODevice::ReadOnly)) {
            const QByteArray all = cache.readAll();
            QVERIFY(!all.contains("4711") && !all.contains("hunter2") && !all.contains("Konto2"));
        }
    }

    // A "this time" answer to a number question also holds for the line
    // the AI wrote for it.
    void thisTimeAnswersHoldForTheAiLine() {
        Setup s(m_dir.path(), 200, says("N1 EUR * 6"));
        s.pad.setText("Rechnung 1,000 Euro für ein halbes Jahr\n");
        s.pad.setCursorLine(1);
        const QVariantList questions = s.line(0)["questions"].toList();
        QVERIFY2(!questions.isEmpty(), qPrintable(s.line(0)["state"].toString() + " " + s.line(0)["message"].toString()));
        const QVariantMap q = questions.first().toMap();
        const QVariantList options = q["options"].toList();
        QVERIFY(!options.isEmpty());
        s.pad.answer(0, q["key"].toString(), options.first().toString(), false);
        QTRY_VERIFY2(s.line(0)["state"].toString() == QString("ok"),
                     qPrintable(s.line(0)["state"].toString() + " " + s.line(0)["message"].toString()));
        QVERIFY(s.line(0)["ai"].toBool());
        QCOMPARE(s.server.requests, 1);
    }

    // The cache: answers of another model are not used, the same wording
    // with and without a name are two questions, and it stays small.
    void theCacheKnowsItsModelNamesAndSize() {
        {
            QFile file(m_dir.filePath("ai-cache.json"));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(QJsonDocument(QJsonObject{{"version", 1}, {"model", "other/model"},
                                                 {"entries", QJsonObject{{"N1 Prozent Mehrwertsteuer auf N2",
                                                                          QJsonObject{{"understood", true}, {"expression", "N1"}}}}}})
                           .toJson());
        }
        {
            Setup s(m_dir.path(), 200, says("N2 * N1%"));
            s.pad.setText("19 Prozent Mehrwertsteuer auf 240\n");
            s.pad.setCursorLine(1);
            QTRY_COMPARE(s.line(0)["result"].toString(), QString("45.6"));
            QCOMPARE(s.server.requests, 1);
        }
        QFile::remove(m_dir.filePath("ai-cache.json"));
        {
            Setup s(m_dir.path(), 200, says("N1"));
            s.pad.setText("Miete für 6 Monate\n");
            s.pad.setCursorLine(1);
            QTRY_COMPARE(s.server.requests, 1);
            QCOMPARE(s.sent(), QString("Miete für N1 Monate"));
            QTRY_VERIFY(s.line(0)["state"].toString() != QString("asking"));
            s.pad.setText("Miete = 850\nMiete für 6 Monate\n");
            s.pad.setCursorLine(2);
            QTRY_COMPARE(s.server.requests, 2);
            QCOMPARE(s.sent(), QString("Miete für N1 Monate\n(names: Miete)"));
        }
        QFile::remove(m_dir.filePath("ai-cache.json"));
        {
            QJsonObject entries;
            for (int i = 0; i < 2100; ++i)
                entries.insert(QStringLiteral("Satz Nummer N1 Variante %1").arg(QString(QChar(i % 26 + 97)) + QChar(i / 26 % 26 + 97) + QChar(i / 676 + 97)),
                               QJsonObject{{"understood", false}, {"expression", ""}});
            QFile file(m_dir.filePath("ai-cache.json"));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(QJsonDocument(QJsonObject{{"version", 1}, {"model", Ai::defaultModel()}, {"entries", entries}}).toJson());
        }
        {
            Setup s(m_dir.path(), 200, says("N2 * N1%"));
            s.pad.setText("19 Prozent Mehrwertsteuer auf 240\n");
            s.pad.setCursorLine(1);
            QTRY_COMPARE(s.line(0)["result"].toString(), QString("45.6"));
        }
        QFile file(m_dir.filePath("ai-cache.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(QJsonDocument::fromJson(file.readAll()).object()["entries"].toObject().size() <= 2000);
    }

    // The key goes to the keyring trimmed, to the client as it is, and into
    // no file; an empty key is refused, removing has its own call.
    void theKeyIsStoredOnlyInTheKeyring() {
        FakeServer server(200, says("N2 * N1%"));
        AiClient client(server.url());
        Notepad pad(m_dir.filePath("settings.json"));
        QStringList stored;
        bool accept = true;
        QString kept; // looked up again before a line goes out
        pad.setKeyStore([&] { return kept; }, [&](const QString &k) {
            stored << k;
            if (accept)
                kept = k;
            return accept;
        });
        pad.setAi(&client);
        QVERIFY(!pad.aiHasKey());
        QVERIFY(!pad.setAiKey(""));
        QVERIFY(!pad.setAiKey("   "));
        QVERIFY(stored.isEmpty());
        QVERIFY(pad.setAiKey("  sk-or-secret-xyz  "));
        QCOMPARE(stored, QStringList{"sk-or-secret-xyz"});
        QVERIFY(pad.aiHasKey());
        pad.setText("19 Prozent Mehrwertsteuer auf 240\n");
        pad.setCursorLine(1);
        QTRY_COMPARE(server.requests, 1);
        QVERIFY(QString::fromLatin1(server.headers()).contains("Authorization: Bearer sk-or-secret-xyz\r", Qt::CaseInsensitive)
                || server.headers().endsWith("Bearer sk-or-secret-xyz"));
        QTRY_COMPARE(pad.lines().value(0).toMap()["state"].toString(), QString("ok"));
        pad.setAiEnabled(false);
        pad.setAiEnabled(true);
        // In no file of calc: neither the key nor a typed number.
        for (const QFileInfo &f : QDir(m_dir.path()).entryInfoList(QDir::Files)) {
            QFile file(f.absoluteFilePath());
            QVERIFY(file.open(QIODevice::ReadOnly));
            const QByteArray all = file.readAll();
            QVERIFY2(!all.contains("sk-or-secret"), qPrintable(f.fileName()));
            if (f.fileName() == "ai-cache.json")
                QVERIFY(!all.contains("240") && !all.contains("19 "));
        }
        // The keyring refuses: nothing changes.
        accept = false;
        QVERIFY(!pad.setAiKey("other"));
        QVERIFY(pad.aiHasKey());
        accept = true;
        QVERIFY(pad.removeAiKey());
        QCOMPARE(stored.last(), QString());
        QVERIFY(!pad.aiHasKey());
    }

    // A comment in the answer would hide a number from the calculation, a
    // name in it would change what later lines mean (ROB-2, ROB-3).
    void answersWithCommentsOrNamesAreRefused() {
        for (const QString &answer : {QString("N1 m # * (1 + N2%)"), QString("N1 m // N2%")}) {
            QFile::remove(m_dir.filePath("ai-cache.json"));
            Setup s(m_dir.path(), 200, says(answer));
            s.pad.setText("Preis 100 Meter plus 19 Prozent Zuschlag\n");
            s.pad.setCursorLine(1);
            QTRY_COMPARE(s.line(0)["state"].toString(), QString("error"));
            QVERIFY(s.line(0)["result"].toString().isEmpty());
            QCOMPARE(s.line(0)["aiNote"].toString(), QString("AI reading failed"));
        }
        QFile::remove(m_dir.filePath("ai-cache.json"));
        {
            Setup s(m_dir.path(), 200, says("Miete = Miete * N1"));
            s.pad.setText("Miete = 500\nMiete für 6 Monate\nMiete + 100\n");
            s.pad.setCursorLine(3);
            QTRY_COMPARE(s.line(1)["state"].toString(), QString("error"));
            QCOMPARE(s.line(1)["aiNote"].toString(), QString("AI reading failed"));
            QVERIFY(s.line(1)["name"].toString().isEmpty());
            QCOMPARE(s.line(2)["result"].toString(), QString("600"));
        }
        QFile::remove(m_dir.filePath("ai-cache.json"));
        {
            // A label the model writes would only be wording; it is refused all the same.
            Setup s(m_dir.path(), 200, says("Preis: N1 m * (1 + N2%)"));
            s.pad.setText("Preis 100 Meter plus 19 Prozent Zuschlag\n");
            s.pad.setCursorLine(1);
            QTRY_COMPARE(s.line(0)["state"].toString(), QString("error"));
            QCOMPARE(s.line(0)["aiNote"].toString(), QString("AI reading failed"));
        }
        QFile::remove(m_dir.filePath("ai-cache.json"));
        {
            // The typed line's own label and comment stay around the answer.
            Setup s(m_dir.path(), 200, says("N1 m * (1 + N2%)"));
            s.pad.setText("Zaun: Preis 100 Meter plus 19 Prozent Zuschlag # Garten\n");
            s.pad.setCursorLine(1);
            QTRY_COMPARE(s.line(0)["state"].toString(), QString("ok"));
            QCOMPARE(s.line(0)["result"].toString(), QString("119 m"));
        }
    }

    // Only the names sent with the line may be in the answer, and each one
    // sent must be (AIF-2).
    void answersUseExactlyTheSentNames() {
        {
            Setup s(m_dir.path(), 200, says("Strom * 12"));
            s.pad.setText("Miete = 850\nStrom = 60\nMiete für ein Jahr bitte\n");
            s.pad.setCursorLine(3);
            QTRY_COMPARE(s.line(2)["state"].toString(), QString("error"));
            QCOMPARE(s.sent(), QString("Miete für ein Jahr bitte\n(names: Miete)"));
            QVERIFY(s.line(2)["result"].toString().isEmpty());
            QCOMPARE(s.line(2)["aiNote"].toString(), QString("AI reading failed"));
        }
        QFile::remove(m_dir.filePath("ai-cache.json"));
        {
            Setup s(m_dir.path(), 200, says("Miete * 12"));
            s.pad.setText("Miete = 850\nStrom = 60\nMiete und Strom für ein Jahr bitte\n");
            s.pad.setCursorLine(3);
            QTRY_COMPARE(s.line(2)["state"].toString(), QString("error"));
            QCOMPARE(s.line(2)["aiNote"].toString(), QString("AI reading failed"));
        }
        QFile::remove(m_dir.filePath("ai-cache.json"));
        {
            Setup s(m_dir.path(), 200, says("Miete * 12"));
            s.pad.setText("Miete = 850\nStrom = 60\nMiete für ein Jahr bitte\n");
            s.pad.setCursorLine(3);
            QTRY_COMPARE(s.line(2)["state"].toString(), QString("ok"));
            QCOMPARE(s.line(2)["result"].toString(), QString("10,200"));
        }
    }

    // A minus typed before a number that the answer drops gives no number
    // (AIF-4).
    void aLostMinusGivesNoNumber() {
        {
            Setup s(m_dir.path(), 200, says("N1 m + N2 m"));
            s.pad.setText("Pegel -5 Meter plus 2 Meter bitte\n");
            s.pad.setCursorLine(1);
            QTRY_COMPARE(s.line(0)["state"].toString(), QString("error"));
            QCOMPARE(s.sent(), QString("Pegel -N1 Meter plus N2 Meter bitte"));
            QCOMPARE(s.line(0)["aiNote"].toString(), QString("AI reading failed"));
        }
        QFile::remove(m_dir.filePath("ai-cache.json"));
        {
            Setup s(m_dir.path(), 200, says("-N1 m + N2 m"));
            s.pad.setText("Pegel -5 Meter plus 2 Meter bitte\n");
            s.pad.setCursorLine(1);
            QTRY_COMPARE(s.line(0)["state"].toString(), QString("ok"));
            QCOMPARE(s.line(0)["aiLine"].toString(), QString("-5 m + 2 m"));
        }
    }

    // AI ✓ puts calc's own line in place of the sentence with the answers
    // given for it (AIF-5).
    void theReplacedLineKeepsItsAnswers() {
        Setup s(m_dir.path(), 200, says("N1 EUR * 6"));
        const QString text = "Miete: 1.000 Euro für ein halbes Jahr # Juni\n5 + 3";
        s.pad.setText(text);
        s.pad.setCursorLine(1);
        QCOMPARE(s.line(0)["state"].toString(), QString("question"));
        s.pad.answer(0, "dot3", "thousands", false);
        QTRY_COMPARE(s.line(0)["state"].toString(), QString("ok"));
        QVERIFY(s.line(0)["ai"].toBool());
        const QString result = s.line(0)["result"].toString();
        QVERIFY2(result.startsWith("6,000"), qPrintable(result));
        const QVariantMap r = s.pad.aiReplacement(0);
        QCOMPARE(r["text"].toString(), QString("1.000 EUR * 6"));
        const QString replaced = text.left(r["start"].toInt()) + r["text"].toString() + text.mid(r["end"].toInt());
        QCOMPARE(replaced.section('\n', 0, 0), QString("Miete: 1.000 EUR * 6 # Juni"));
        s.pad.edit(replaced, r["cursor"].toInt());
        QCOMPARE(s.line(0)["state"].toString(), QString("ok"));
        QCOMPARE(s.line(0)["result"].toString(), result);
        QVERIFY(!s.line(0)["ai"].toBool()); // calc's own line now
        QCOMPARE(s.line(1)["result"].toString(), QString("8"));
    }

    // A model's "no calculation" holds for this session only; readings
    // are kept (AIF-6).
    void aDeclineIsNotKeptAcrossSessions() {
        {
            Setup s(m_dir.path(), 200, completion(R"({"understood": false, "expression": ""})"));
            s.pad.setText("19 Prozent Mehrwertsteuer auf 240\n");
            s.pad.setCursorLine(1);
            QTRY_COMPARE(s.line(0)["aiNote"].toString(), QString("AI: no calculation"));
            // Not asked again in this session.
            s.pad.setText("19 Prozent Mehrwertsteuer auf 240\n7 Prozent Mehrwertsteuer auf 300\n");
            s.pad.setCursorLine(2);
            QCOMPARE(s.line(1)["aiNote"].toString(), QString("AI: no calculation"));
            QTest::qWait(200);
            QCOMPARE(s.server.requests, 1);
        }
        QFile cache(m_dir.filePath("ai-cache.json"));
        if (cache.open(QIODevice::ReadOnly)) {
            QVERIFY(!cache.readAll().contains("Mehrwertsteuer"));
            cache.close();
        }
        {
            // The next session asks again.
            Setup s(m_dir.path(), 200, says("N2 * N1%"));
            s.pad.setText("19 Prozent Mehrwertsteuer auf 240\n");
            s.pad.setCursorLine(1);
            QTRY_COMPARE(s.line(0)["result"].toString(), QString("45.6"));
            QCOMPARE(s.server.requests, 1);
        }
        // A decline in an older file is dropped when it is read, a reading kept.
        {
            QFile file(m_dir.filePath("ai-cache.json"));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(QJsonDocument(QJsonObject{{"version", 1}, {"model", Ai::defaultModel()},
                                                 {"entries", QJsonObject{{"Trinkgeld N1 Prozent auf N2 Euro",
                                                                          QJsonObject{{"understood", false}, {"expression", ""}}},
                                                                         {"N1 Prozent Mehrwertsteuer auf N2",
                                                                          QJsonObject{{"understood", true}, {"expression", "N2 * N1%"}}}}}})
                           .toJson());
        }
        {
            Setup s(m_dir.path(), 200, says("N2 * N1%"));
            s.pad.setText("7 Prozent Mehrwertsteuer auf 300\nTrinkgeld 10 Prozent auf 50 Euro\n");
            s.pad.setCursorLine(2);
            QCOMPARE(s.line(0)["result"].toString(), QString("21")); // from the file
            QTRY_COMPARE(s.line(1)["result"].toString(), QString("5"));
            QCOMPARE(s.server.requests, 1);
            QCOMPARE(s.sent(), QString("Trinkgeld N1 Prozent auf N2 Euro"));
        }
        QFile file(m_dir.filePath("ai-cache.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QJsonObject entries = QJsonDocument::fromJson(file.readAll()).object()["entries"].toObject();
        QCOMPARE(entries.size(), 2);
        QVERIFY(entries["Trinkgeld N1 Prozent auf N2 Euro"].toObject()["understood"].toBool());
    }

    // A failure says why in a short form (AIF-8).
    void failuresKeepTheirDetail() {
        {
            Setup s(m_dir.path(), 404, R"({"error": {"message": "No endpoints found that support the parameters"}})");
            s.pad.setText("19 Prozent Mehrwertsteuer auf 240\n");
            s.pad.setCursorLine(1);
            QTRY_COMPARE(s.line(0)["state"].toString(), QString("error"));
            QVERIFY2(s.line(0)["message"].toString().contains("(AI error 404: No endpoints found"),
                     qPrintable(s.line(0)["message"].toString()));
            QCOMPARE(s.line(0)["aiNote"].toString(), QString("AI error 404"));
        }
        {
            FakeServer server(200, says("N2 * N1%"));
            AiClient client(server.url());
            Notepad pad(m_dir.filePath("settings.json"));
            pad.setKeyStore([] { return QString("k"); }, [](const QString &) { return true; });
            pad.setAi(&client);
            Ai::Options o = client.options();
            o.providers.clear();
            client.setOptions(o);
            pad.setText("19 Prozent Mehrwertsteuer auf 240\n");
            pad.setCursorLine(1);
            QTRY_COMPARE(pad.lines().value(0).toMap()["state"].toString(), QString("error"));
            const QVariantMap line = pad.lines().value(0).toMap();
            QVERIFY2(line["message"].toString().contains("no allowed providers"), qPrintable(line["message"].toString()));
            QVERIFY2(line["aiNote"].toString().contains("no allowed providers"), qPrintable(line["aiNote"].toString()));
            QCOMPARE(server.requests, 0);
        }
        {
            Setup s(m_dir.path(), 200, completion("45.6"));
            s.pad.setText("19 Prozent Mehrwertsteuer auf 240\n");
            s.pad.setCursorLine(1);
            QTRY_COMPARE(s.line(0)["state"].toString(), QString("error"));
            QVERIFY2(s.line(0)["message"].toString().contains("AI error: answer"), qPrintable(s.line(0)["message"].toString()));
        }
    }

    // A full cache keeps the newest answers (AIF-9).
    void aFullCacheKeepsTheNewest() {
        {
            QJsonObject entries;
            for (int i = 0; i < 4000; ++i)
                entries.insert(QStringLiteral("Alter Satz N1 Nummer %1").arg(QString(QChar(i % 26 + 97)) + QChar(i / 26 % 26 + 97) + QChar(i / 676 + 97)),
                               QJsonObject{{"understood", true}, {"expression", "N1"}});
            QFile file(m_dir.filePath("ai-cache.json"));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(QJsonDocument(QJsonObject{{"version", 1}, {"model", Ai::defaultModel()}, {"entries", entries}}).toJson());
        }
        const QStringList words{"alpha", "beta", "gamma", "delta", "epsilon", "zeta"};
        {
            Setup s(m_dir.path(), 200, says("N2 * N1%"));
            QString text;
            for (const QString &w : words)
                text += QStringLiteral("Frage %1 19 Prozent auf 240\n").arg(w);
            s.pad.setText(text);
            s.pad.setCursorLine(int(words.size()));
            QTRY_COMPARE(s.server.requests, int(words.size()));
            // Every line, not only the last: the first line is asked last
            // (the cursor stood in it when the text came), so its answer is
            // the one still on its way when the others are done.
            for (int i = 0; i < int(words.size()); ++i)
                QTRY_COMPARE(s.line(i)["state"].toString(), QString("ok"));
        }
        QFile file(m_dir.filePath("ai-cache.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QJsonObject entries = QJsonDocument::fromJson(file.readAll()).object()["entries"].toObject();
        QCOMPARE(entries.size(), 2000);
        for (const QString &w : words)
            QVERIFY2(entries.contains(QStringLiteral("Frage %1 N1 Prozent auf N2").arg(w)), qPrintable(w));
        // A second session keeps them too: the order is in the file.
        {
            Setup s(m_dir.path(), 200, says("N2 * N1%"));
            s.pad.setText("Frage omega 19 Prozent auf 240\n");
            s.pad.setCursorLine(1);
            QTRY_COMPARE(s.line(0)["state"].toString(), QString("ok"));
        }
        QFile again(m_dir.filePath("ai-cache.json"));
        QVERIFY(again.open(QIODevice::ReadOnly));
        const QJsonObject later = QJsonDocument::fromJson(again.readAll()).object()["entries"].toObject();
        QCOMPARE(later.size(), 2000);
        for (const QString &w : words + QStringList{"omega"})
            QVERIFY2(later.contains(QStringLiteral("Frage %1 N1 Prozent auf N2").arg(w)), qPrintable(w));
    }

    // Number signs calc cannot hide keep the line at home, unit spellings
    // with a digit do not (ROB-6, AIF-7, AIF-10).
    void numberSignsStayAndUnitsGoOut() {
        {
            Setup s(m_dir.path(), 200, says("N1 * 0.5"));
            // The last line is clean and asked: the AI path works here, so
            // nothing going out for the others is the check's doing.
            s.pad.setText("½ von 300\n① plus 2\nⅫ mal 3\n10⁶ Meter in km bitte\nPreis 10³ Euro plus Steuer\n"
                          "PIN ²²³³ für 5 Karten bitte\nKonto 𝟷𝟸𝟹 plus 3 bitte\nTrinkgeld 10 Prozent auf 47 Euro\n");
            s.pad.setCursorLine(8);
            QTRY_COMPARE(s.server.requests, 1);
            QCOMPARE(s.sent(), QString("Trinkgeld N1 Prozent auf N2 Euro"));
            QTest::qWait(300);
            QCOMPARE(s.server.requests, 1);
            for (int i = 0; i < 7; ++i) {
                QCOMPARE(s.line(i)["state"].toString(), QString("error"));
                QVERIFY2(s.line(i)["aiNote"].toString() == QString("not sent to the AI"),
                         qPrintable(QString::number(i) + " " + s.line(i)["message"].toString()));
            }
        }
        {
            Setup s(m_dir.path(), 200, says("N1 m^2 * N2 EUR/m^2"));
            s.pad.setText("Wohnung 85 m2 zu 11 Euro pro m2\n");
            s.pad.setCursorLine(1);
            QTRY_COMPARE(s.server.requests, 1);
            QCOMPARE(s.sent(), QString("Wohnung N1 m2 zu N2 Euro pro m2"));
        }
    }

    // A name is sent and counted only where it stands on its own, as calc
    // reads the line: "Miete" inside "Miete Juni" is not Miete (RAI-1).
    void aNameInsideALongerOneIsNotThatName() {
        const QString text = "Miete = 500\nMiete Juni = 700\nMiete Juni und die normale Miete zusammen bitte\n";
        {
            Setup s(m_dir.path(), 200, says("Miete Juni * 2"));
            s.pad.setText(text);
            s.pad.setCursorLine(3);
            QTRY_COMPARE(s.line(2)["state"].toString(), QString("error"));
            QCOMPARE(s.sent(), QString("Miete Juni und die normale Miete zusammen bitte\n(names: Miete, Miete Juni)"));
            QVERIFY(s.line(2)["result"].toString().isEmpty());
            QCOMPARE(s.line(2)["aiNote"].toString(), QString("AI reading failed"));
        }
        QFile::remove(m_dir.filePath("ai-cache.json"));
        {
            Setup s(m_dir.path(), 200, says("Miete Juni + Miete"));
            s.pad.setText(text);
            s.pad.setCursorLine(3);
            QTRY_COMPARE(s.line(2)["state"].toString(), QString("ok"));
            QCOMPARE(s.line(2)["result"].toString(), QString("1,200"));
        }
        QFile::remove(m_dir.filePath("ai-cache.json"));
        {
            // Only the longer name stands in the line: only it goes out.
            Setup s(m_dir.path(), 200, says("Miete Juni * 2"));
            s.pad.setText("Miete = 500\nMiete Juni = 700\nMiete Juni doppelt bitte\n");
            s.pad.setCursorLine(3);
            QTRY_COMPARE(s.line(2)["state"].toString(), QString("ok"));
            QCOMPARE(s.sent(), QString("Miete Juni doppelt bitte\n(names: Miete Juni)"));
            QCOMPARE(s.line(2)["result"].toString(), QString("1,400"));
        }
    }

    // A sent name the answer spells as one of calc's words ("e" for the
    // name E) is calc's word when calculated: no number then (RNP-1). A
    // name the line only spells that way is not sent.
    void aNameSpelledAsCalcsWordIsNotTheName() {
        {
            Setup s(m_dir.path(), 200, says("e * 2"));
            s.pad.setText("E = 5\nE verdoppelt bitte\n");
            s.pad.setCursorLine(2);
            QTRY_COMPARE(s.line(1)["state"].toString(), QString("error"));
            QCOMPARE(s.sent(), QString("E verdoppelt bitte\n(names: E)"));
            QVERIFY(s.line(1)["result"].toString().isEmpty());
            QCOMPARE(s.line(1)["aiNote"].toString(), QString("AI reading failed"));
        }
        QFile::remove(m_dir.filePath("ai-cache.json"));
        {
            Setup s(m_dir.path(), 200, says("E * 2"));
            s.pad.setText("E = 5\nE verdoppelt bitte\n");
            s.pad.setCursorLine(2);
            QTRY_COMPARE(s.line(1)["state"].toString(), QString("ok"));
            QCOMPARE(s.line(1)["result"].toString(), QString("10"));
        }
        QFile::remove(m_dir.filePath("ai-cache.json"));
        {
            Setup s(m_dir.path(), 200, says("N1 m * N2 EUR/m"));
            s.pad.setText("M = 5\n3 m Stoff zu je 2 Euro bitte\n");
            s.pad.setCursorLine(2);
            QTRY_COMPARE(s.server.requests, 1);
            QCOMPARE(s.sent(), QString("N1 m Stoff zu je N2 Euro bitte"));
            QTRY_COMPARE(s.line(1)["state"].toString(), QString("ok"));
            QCOMPARE(s.line(1)["result"].toString(), QString("6 €"));
        }
    }

    // Money per year in any spelling gives no number; a time multiplied
    // before the year takes it back (CAU-1, RAI-3, RAI-6).
    void moneyPerYearInAnySpellingGivesNoNumber() {
        for (const QString &answer : {QString("N2 Euro * N1% / 1 year * N3"), QString("N2 * N1% / 1 year * N3"),
                                      QString("N2 eur * N1% / 1 year")}) {
            QFile::remove(m_dir.filePath("ai-cache.json"));
            Setup s(m_dir.path(), 200, says(answer));
            s.pad.setText("Zinsen 3 Prozent auf 12000 Euro für 5 Monate bitte\n");
            s.pad.setCursorLine(1);
            QTRY_COMPARE(s.line(0)["state"].toString(), QString("error"));
            QVERIFY2(s.line(0)["result"].toString().isEmpty(), qPrintable(answer));
            QCOMPARE(s.line(0)["aiNote"].toString(), QString("AI reading failed"));
        }
        QFile::remove(m_dir.filePath("ai-cache.json"));
        Setup s(m_dir.path(), 200, says("N2 EUR * N1% * N3 month / year"));
        s.pad.setText("Zinsen 3 Prozent jährlich auf 1000 Euro für 6 Monate bitte\n");
        s.pad.setCursorLine(1);
        QTRY_COMPARE(s.line(0)["state"].toString(), QString("ok"));
        QCOMPARE(s.line(0)["result"].toString(), QString("15 €"));
    }

    // A spaced minus after an amount with its currency subtracts (CAU-3);
    // a second sign on a negative number takes it back (RAI-2, KOT-4).
    void theMinusIsReadAsTyped() {
        {
            Setup s(m_dir.path(), 200, says("N1 EUR - N1 EUR * N2%"));
            s.pad.setText("Jacke 80 € - 25 % Rabatt, was zahle ich\n");
            s.pad.setCursorLine(1);
            QTRY_COMPARE(s.line(0)["state"].toString(), QString("ok"));
            QCOMPARE(s.line(0)["result"].toString(), QString("60 €"));
        }
        for (const QString &answer : {QString("N2 - +-N1"), QString("-(-N1) + N2"), QString("-1 * -N1 EUR + N2 EUR"),
                                      QString("abs(-N1 EUR) + N2 EUR")}) {
            QFile::remove(m_dir.filePath("ai-cache.json"));
            Setup s(m_dir.path(), 200, says(answer));
            s.pad.setText("Kontostand -500 Euro plus 200 Euro Eingang bitte\n");
            s.pad.setCursorLine(1);
            QTRY_COMPARE(s.line(0)["state"].toString(), QString("error"));
            QVERIFY2(s.line(0)["result"].toString().isEmpty(), qPrintable(answer));
            QCOMPARE(s.line(0)["aiNote"].toString(), QString("AI reading failed"));
        }
        // A minus glued to the next amount is its sign (QAI-3, KOT-5): an
        // answer that adds it as typed is 2 €, one that drops it no number.
        QFile::remove(m_dir.filePath("ai-cache.json"));
        {
            Setup s(m_dir.path(), 200, says("N1 EUR + N2 EUR"));
            s.pad.setText("Konto 5 Euro -3 Euro bitte\n");
            s.pad.setCursorLine(1);
            QTRY_COMPARE(s.line(0)["state"].toString(), QString("error"));
            QCOMPARE(s.line(0)["aiNote"].toString(), QString("AI reading failed"));
        }
        QFile::remove(m_dir.filePath("ai-cache.json"));
        {
            Setup s(m_dir.path(), 200, says("N1 EUR + (-N2 EUR)"));
            s.pad.setText("Konto 5 Euro -3 Euro bitte\n");
            s.pad.setCursorLine(1);
            QTRY_COMPARE(s.line(0)["state"].toString(), QString("ok"));
            QCOMPARE(s.line(0)["result"].toString(), QString("2 €"));
        }
        // Subtracting a negative number is its difference (QAI-4).
        QFile::remove(m_dir.filePath("ai-cache.json"));
        {
            Setup s(m_dir.path(), 200, says("N2 - (-N1)"));
            s.pad.setText("Temperatur von -5 auf 8 Grad gestiegen, um wie viel\n");
            s.pad.setCursorLine(1);
            QTRY_COMPARE(s.line(0)["state"].toString(), QString("ok"));
            QCOMPARE(s.line(0)["result"].toString(), QString("13"));
        }
    }

    // A named percentage is a name like any other on the AI path (QNP-1,
    // QAI-2, KNP-10): it goes out with the line, the answer must use it, and
    // calc reads it as the percentage it stands for.
    void aNamedPercentageIsSentAndKept() {
        {
            Setup s(m_dir.path(), 200, says("Preis - Rabatt"));
            s.pad.setText("Preis = 200 €\nRabatt = 15 %\nPreis abzüglich Rabatt bitte\n");
            s.pad.setCursorLine(3);
            QTRY_COMPARE(s.line(2)["state"].toString(), QString("ok"));
            QCOMPARE(s.sent(), QString("Preis abzüglich Rabatt bitte\n(names: Preis, Rabatt)"));
            QCOMPARE(s.line(2)["result"].toString(), QString("170 €"));
            QCOMPARE(s.line(2)["aiLine"].toString(), QString("Preis - Rabatt"));
        }
        QFile::remove(m_dir.filePath("ai-cache.json"));
        {
            Setup s(m_dir.path(), 200, says("Preis"));
            s.pad.setText("Preis = 200 €\nRabatt = 15 %\nPreis abzüglich Rabatt bitte\n");
            s.pad.setCursorLine(3);
            QTRY_COMPARE(s.line(2)["state"].toString(), QString("error"));
            QVERIFY(s.line(2)["result"].toString().isEmpty());
            QCOMPARE(s.line(2)["aiNote"].toString(), QString("AI reading failed"));
        }
        QFile::remove(m_dir.filePath("ai-cache.json"));
        {
            Setup s(m_dir.path(), 200, says("Preis * (1 - Rabatt) + N1 EUR"));
            s.pad.setText("Preis = 200 €\nRabatt = 15 %\nPreis abzüglich Rabatt und dann noch 5 Euro Versand dazu bitte\n");
            s.pad.setCursorLine(3);
            QTRY_COMPARE(s.line(2)["state"].toString(), QString("ok"));
            QCOMPARE(s.line(2)["result"].toString(), QString("175 €"));
        }
        QFile::remove(m_dir.filePath("ai-cache.json"));
        {
            Setup s(m_dir.path(), 200, says("Preis + N1 EUR"));
            s.pad.setText("Preis = 200 €\nRabatt = 15 %\nPreis abzüglich Rabatt und dann noch 5 Euro Versand dazu bitte\n");
            s.pad.setCursorLine(3);
            QTRY_COMPARE(s.line(2)["state"].toString(), QString("error"));
            QCOMPARE(s.line(2)["aiNote"].toString(), QString("AI reading failed"));
        }
        // The model sees only the name, not that it is a percentage. An
        // answer that divides it by 100 or marks it as a percent again
        // gave 199.70 € here; it is refused. The right forms stay.
        for (const char *wrong : {"Preis * (1 - Rabatt / 100)", "Preis - Preis * Rabatt / 100", "Preis - Rabatt%",
                                  "Preis * (1 - Rabatt%)", "Preis * (1 - (Rabatt) percent)", "Preis - Preis * Rabatt * 0.01"}) {
            QFile::remove(m_dir.filePath("ai-cache.json"));
            Setup s(m_dir.path(), 200, says(wrong));
            s.pad.setText("Preis = 200 €\nRabatt = 15 %\nPreis abzüglich Rabatt bitte\n");
            s.pad.setCursorLine(3);
            QTRY_COMPARE(s.line(2)["state"].toString(), QString("error"));
            QVERIFY2(s.line(2)["result"].toString().isEmpty(), wrong);
            QCOMPARE(s.line(2)["aiNote"].toString(), QString("AI reading failed"));
        }
        for (const char *right : {"Preis * (1 - Rabatt)", "Preis - Preis * Rabatt", "Preis - Rabatt"}) {
            QFile::remove(m_dir.filePath("ai-cache.json"));
            Setup s(m_dir.path(), 200, says(right));
            s.pad.setText("Preis = 200 €\nRabatt = 15 %\nPreis abzüglich Rabatt bitte\n");
            s.pad.setCursorLine(3);
            QTRY_COMPARE(s.line(2)["state"].toString(), QString("ok"));
            QVERIFY2(s.line(2)["result"].toString() == QString("170 €"), right);
        }
    }

    // A number typed as a word does not go out and is checked like digits.
    void numberWordsStayHome() {
        {
            Setup s(m_dir.path(), 200, says("N1 * N2 + N3"));
            s.pad.setText("zwei mal dreißig Karten plus 5 bitte\n");
            s.pad.setCursorLine(1);
            QTRY_COMPARE(s.line(0)["state"].toString(), QString("ok"));
            QCOMPARE(s.sent(), QString("N1 mal N2 Karten plus N3 bitte"));
            QCOMPARE(s.line(0)["result"].toString(), QString("65"));
            QCOMPARE(s.line(0)["aiLine"].toString(), QString("2 * 30 + 5"));
        }
        for (const char *wrong : {"N1 * 30 + N3", "2 * N2 + N3", "N2 + N3"}) {
            QFile::remove(m_dir.filePath("ai-cache.json"));
            Setup s(m_dir.path(), 200, says(wrong));
            s.pad.setText("zwei mal dreißig Karten plus 5 bitte\n");
            s.pad.setCursorLine(1);
            QTRY_COMPARE(s.line(0)["state"].toString(), QString("error"));
            QVERIFY2(s.line(0)["result"].toString().isEmpty(), wrong);
        }
        // With a name that is a number word.
        QFile::remove(m_dir.filePath("ai-cache.json"));
        Setup s(m_dir.path(), 200, says("Zwölf * N1 + N2"));
        s.pad.setText("Zwölf = 7\nZwölf mal drei plus 5 bitte\n");
        s.pad.setCursorLine(2);
        QTRY_COMPARE(s.line(1)["state"].toString(), QString("ok"));
        QCOMPARE(s.sent(), QString("Zwölf mal N1 plus N2 bitte\n(names: Zwölf)"));
        QCOMPARE(s.line(1)["result"].toString(), QString("26"));
    }

    // "Jacke 80 € −20%" is 64 €, and no other reading is shown.
    void aDiscountIsAMinus() {
        for (const char *right : {"N1 EUR * (1 - N2%)", "N1 EUR - N2%", "N1 EUR - N1 EUR * N2%"}) {
            QFile::remove(m_dir.filePath("ai-cache.json"));
            Setup s(m_dir.path(), 200, says(right));
            s.pad.setText("Jacke 80 € −20%\n");
            s.pad.setCursorLine(1);
            QTRY_VERIFY2(s.line(0)["state"].toString() == QString("ok"), qPrintable(s.line(0)["message"].toString() + right));
            QCOMPARE(s.sent(), QString("Jacke N1 € −N2%"));
            QCOMPARE(s.line(0)["result"].toString(), QString("64 €"));
        }
        for (const char *wrong : {"N1 EUR * (1 + N2%)", "N1 EUR * N2%", "N1 EUR / (1 - N2%)", "N1 EUR * -N2%"}) {
            QFile::remove(m_dir.filePath("ai-cache.json"));
            Setup s(m_dir.path(), 200, says(wrong));
            s.pad.setText("Jacke 80 € −20%\n");
            s.pad.setCursorLine(1);
            QTRY_COMPARE(s.line(0)["state"].toString(), QString("error"));
            QVERIFY2(s.line(0)["result"].toString().isEmpty(), wrong);
        }
        // F-007: 80.8 for "Jacke 80 -20%" is never shown, nor 128.
        for (const char *wrong : {"N1 + (1 - N2%)", "(1 - N2%) + N1", "(N1 + N1) * (1 - N2%)"}) {
            QFile::remove(m_dir.filePath("ai-cache.json"));
            Setup s(m_dir.path(), 200, says(wrong));
            s.pad.setText("Jacke 80 -20%\n");
            s.pad.setCursorLine(1);
            QTRY_COMPARE(s.line(0)["state"].toString(), QString("error"));
            QCOMPARE(s.sent(), QString("Jacke N1 -N2%"));
            QVERIFY2(s.line(0)["result"].toString().isEmpty(), wrong);
        }
        QFile::remove(m_dir.filePath("ai-cache.json"));
        Setup s(m_dir.path(), 200, says("N1 * (1 - N2%)"));
        s.pad.setText("Jacke 80 -20%\n");
        s.pad.setCursorLine(1);
        QTRY_COMPARE(s.line(0)["state"].toString(), QString("ok"));
        QCOMPARE(s.line(0)["result"].toString(), QString("64"));
    }

    // F-008: without a key there is nothing to ask again with; the button
    // goes, a click changes nothing and sends nothing, and the remembered
    // outcome stays on screen.
    void askAgainNeedsAKey() {
        Setup s(m_dir.path(), 200, says("N1 * 2"));
        s.pad.setText("19 Prozent Mehrwertsteuer auf 240\n");
        s.pad.setCursorLine(1);
        QTRY_COMPARE(s.line(0)["aiNote"].toString(), QString("AI reading failed"));
        QVERIFY(s.line(0)["aiAgain"].toBool());
        QVERIFY(s.pad.removeAiKey());
        QVERIFY(!s.line(0)["aiAgain"].toBool());
        QVERIFY(!s.pad.askAgain(0));
        QCOMPARE(s.line(0)["aiNote"].toString(), QString("AI reading failed"));
        QVERIFY2(s.line(0)["message"].toString().contains("did not work"), qPrintable(s.line(0)["message"].toString()));
        QTest::qWait(200);
        QCOMPARE(s.line(0)["aiNote"].toString(), QString("AI reading failed"));
        QVERIFY(!s.line(0)["message"].toString().contains("key"));
        QCOMPARE(s.server.requests, 1);
        // With a key again, the button is back.
        QVERIFY(s.pad.setAiKey("k2"));
        QVERIFY(s.line(0)["aiAgain"].toBool());
        // A failed request is remembered the same way.
        s.server.setReplies({{500, "{}", 0, {}}});
        QVERIFY(s.pad.askAgain(0));
        QTRY_VERIFY2(s.line(0)["aiNote"].toString().startsWith("AI error"), qPrintable(s.line(0)["aiNote"].toString()));
        QVERIFY(s.line(0)["aiAgain"].toBool());
        QVERIFY(s.pad.removeAiKey());
        QVERIFY(!s.line(0)["aiAgain"].toBool());
        QVERIFY(!s.pad.askAgain(0));
        QTest::qWait(200);
        QCOMPARE(s.server.requests, 2);
    }

    // A rejected answer is remembered; askAgain() sends the sentence once
    // more, and only then.
    void askAgainSendsOnlyOnDemand() {
        const QByteArray wrong = says("N1 * 2"), right = says("N2 * N1%");
        Setup s(m_dir.path(), 200, wrong);
        s.server.setReplies({{200, wrong, 0, {}}, {200, wrong, 0, {}}, {200, right, 0, {}}});
        s.pad.setText("19 Prozent Mehrwertsteuer auf 240\n5 + 3\n");
        s.pad.setCursorLine(1);
        QCOMPARE(s.line(0)["aiAgain"].toBool(), false); // still asking
        QVERIFY(!s.pad.askAgain(0));
        QTRY_COMPARE(s.line(0)["aiNote"].toString(), QString("AI reading failed"));
        QVERIFY(s.line(0)["aiAgain"].toBool());
        QVERIFY(!s.line(1)["aiAgain"].toBool());
        QVERIFY(!s.pad.askAgain(1));
        QVERIFY(!s.pad.askAgain(-1));
        QVERIFY(!s.pad.askAgain(7));
        // Moving through the line and recalculating sends nothing.
        s.pad.setCursorLine(0);
        QVERIFY(s.line(0)["aiAgain"].toBool());
        s.pad.setCursorLine(1);
        s.pad.ratesChanged();
        QTest::qWait(200);
        QCOMPARE(s.server.requests, 1);
        // On demand, with the cursor in the line (where the button is).
        s.pad.setCursorLine(0);
        QVERIFY(s.pad.askAgain(0));
        QCOMPARE(s.line(0)["state"].toString(), QString("asking"));
        QVERIFY(!s.pad.askAgain(0)); // one request per click
        QTRY_COMPARE(s.line(0)["aiNote"].toString(), QString("AI reading failed"));
        QCOMPARE(s.server.requests, 2);
        QCOMPARE(s.sent(), QString("N1 Prozent Mehrwertsteuer auf N2"));
        QVERIFY(s.line(0)["aiAgain"].toBool());
        QTest::qWait(200);
        QCOMPARE(s.server.requests, 2);
        QVERIFY(s.pad.askAgain(0));
        QTRY_COMPARE(s.line(0)["state"].toString(), QString("ok"));
        QCOMPARE(s.line(0)["result"].toString(), QString("45.6"));
        QCOMPARE(s.server.requests, 3);
        QVERIFY(!s.line(0)["aiAgain"].toBool());
        QVERIFY(!s.pad.askAgain(0));
    }

    // Also a "no calculation" and a failed request can be asked again; a
    // line that may not go out cannot.
    void askAgainAfterEveryRememberedOutcome() {
        const QByteArray declined = completion(R"({"understood": false, "expression": ""})");
        {
            Setup s(m_dir.path(), 200, declined);
            s.server.setReplies({{200, declined, 0, {}}, {500, "{}", 0, {}}, {200, says("N2 * N1%"), 0, {}}});
            s.pad.setText("19 Prozent Mehrwertsteuer auf 240\n");
            s.pad.setCursorLine(1);
            QTRY_COMPARE(s.line(0)["aiNote"].toString(), QString("AI: no calculation"));
            QVERIFY(s.pad.askAgain(0));
            QTRY_VERIFY2(s.line(0)["aiNote"].toString().startsWith("AI error"), qPrintable(s.line(0)["aiNote"].toString()));
            QVERIFY(s.pad.askAgain(0));
            QTRY_COMPARE(s.line(0)["result"].toString(), QString("45.6"));
            QCOMPARE(s.server.requests, 3);
        }
        Setup s(m_dir.path(), 200, says("N1 * 2"));
        s.pad.setText("Rechnung A4711 über 50 Euro\n");
        s.pad.setCursorLine(1);
        QCOMPARE(s.line(0)["aiNote"].toString(), QString("not sent to the AI"));
        QVERIFY(!s.line(0)["aiAgain"].toBool());
        QVERIFY(!s.pad.askAgain(0));
        QTest::qWait(200);
        QCOMPARE(s.server.requests, 0);
    }

    // Asking again waits its turn; a line edited or the AI switched off
    // meanwhile takes the click back, and the rejection stays remembered.
    void askAgainIsTakenBackByEditing() {
        Setup s(m_dir.path(), 200, says("N1 * 2"));
        s.server.setReplies({{200, says("N1 * 2"), 0, {}}, {200, says("N2 * N1%"), 400, {}}});
        s.pad.setText("19 Prozent Mehrwertsteuer auf 240\n");
        s.pad.setCursorLine(1);
        QTRY_COMPARE(s.line(0)["aiNote"].toString(), QString("AI reading failed"));
        // Another line's request is under way.
        s.pad.setText("19 Prozent Mehrwertsteuer auf 240\nTrinkgeld 10 Prozent auf 47\n");
        s.pad.setCursorLine(2);
        QTRY_COMPARE(s.server.requests, 2);
        s.pad.setCursorLine(0);
        QVERIFY(s.pad.askAgain(0));
        QCOMPARE(s.line(0)["state"].toString(), QString("asking"));
        const QString rest = "\nTrinkgeld 10 Prozent auf 47\n";
        s.pad.edit("19 Prozent Mehrwertsteuer auf 240 x" + rest, 35);
        s.pad.edit("19 Prozent Mehrwertsteuer auf 240" + rest, 33);
        QCOMPARE(s.line(0)["aiNote"].toString(), QString("AI reading failed"));
        QTRY_COMPARE(s.line(1)["result"].toString(), QString("4.7"));
        QTest::qWait(300);
        QCOMPARE(s.server.requests, 2);
        // Switched off while it is under way.
        s.server.setReplies({{200, says("N2 * N1%"), 400, {}}});
        QVERIFY(s.pad.askAgain(0));
        QTRY_COMPARE(s.server.requests, 3);
        s.pad.setAiEnabled(false);
        QVERIFY(!s.line(0)["aiAgain"].toBool());
        QVERIFY(!s.pad.askAgain(0));
        s.pad.setAiEnabled(true);
        s.pad.setCursorLine(2);
        QCOMPARE(s.line(0)["aiNote"].toString(), QString("AI reading failed"));
        QTest::qWait(600);
        QCOMPARE(s.server.requests, 3);
    }

    // A new answer replaces the rejected one for good.
    void askAgainKeepsTheNewAnswer() {
        {
            Setup s(m_dir.path(), 200, says("N1 * 2"));
            s.server.setReplies({{200, says("N1 * 2"), 0, {}}, {200, says("N2 * N1%"), 0, {}}});
            s.pad.setText("19 Prozent Mehrwertsteuer auf 240\n");
            s.pad.setCursorLine(1);
            QTRY_COMPARE(s.line(0)["aiNote"].toString(), QString("AI reading failed"));
            QVERIFY(s.pad.askAgain(0));
            QTRY_COMPARE(s.line(0)["result"].toString(), QString("45.6"));
        }
        Setup again(m_dir.path(), 200, says("N1"));
        again.pad.setText("19 Prozent Mehrwertsteuer auf 240\n");
        again.pad.setCursorLine(1);
        QCOMPARE(again.line(0)["result"].toString(), QString("45.6"));
        QTest::qWait(200);
        QCOMPARE(again.server.requests, 0);
    }

    void switchedOffNothingGoesOut() {
        Setup s(m_dir.path(), 200, says("N2 * N1%"));
        // settings.json is shared by the tests; init() removes it as well.
        const auto switchBackOn = qScopeGuard([&s] { s.pad.setAiEnabled(true); });
        s.pad.setAiEnabled(false);
        s.pad.setText("19 Prozent Mehrwertsteuer auf 240\n");
        s.pad.setCursorLine(1);
        QTest::qWait(300);
        QCOMPARE(s.server.requests, 0);
        QCOMPARE(s.line(0)["state"].toString(), QString("error"));
    }

    // 0.12.1 (F-019): two windows (calc and "calc --new-window") share the
    // settings file. Switching the AI off in one holds for the other at
    // once: nothing it asks goes out, and its switch shows off.
    void switchingOffInOneWindowHoldsForTheOther() {
        QTemporaryDir dir;
        const QString settings = dir.filePath("settings.json");
        Setup main(dir.path(), 200, says("N2 * N1%"));
        Setup scratch(dir.path(), 200, says("N2 * N1%"));
        QVERIFY(main.pad.aiEnabled());
        QVERIFY(scratch.pad.aiEnabled());
        main.pad.setAiEnabled(false);
        scratch.pad.setText("19 Prozent Mehrwertsteuer auf 240\n");
        scratch.pad.setCursorLine(1);
        QTest::qWait(300);
        QCOMPARE(scratch.server.requests, 0);
        QVERIFY(!scratch.pad.aiEnabled());
        QCOMPARE(scratch.line(0)["state"].toString(), QString("error"));
        QVERIFY(QFile::exists(settings));
    }

    // 0.12.1 (F-019): saving another setting in the other window ("always"
    // for a question) never writes its old "on" back, and the "always"
    // answers of both windows are kept.
    void anotherSettingNeverTurnsTheAiBackOn() {
        QTemporaryDir dir;
        const QString settings = dir.filePath("settings.json");
        Notepad main(settings);
        Notepad scratch(settings);
        main.setAiEnabled(false);
        main.setText("1.000 + 1");
        main.answer(0, "dot3", "thousands", true);
        scratch.setText("1,000 + 1");
        scratch.answer(0, "comma3", "decimal", true);
        QVERIFY(!scratch.aiEnabled());
        Notepad next(settings);
        QVERIFY(!next.aiEnabled());
        QCOMPARE(next.rememberedKeys(), QStringList({"comma3", "dot3"}));
        // Forgetting in one window takes back only that answer.
        main.forget("dot3");
        Notepad last(settings);
        QCOMPARE(last.rememberedKeys(), QStringList({"comma3"}));
        QVERIFY(!last.aiEnabled());
    }

    // Pull request 5 (cubic, CodeRabbit): reading the file, changing one
    // setting and writing it is one step under a lock file, so two windows
    // saving at the same moment never write an old state over each other.
    // While another window holds the lock nothing is written; the next
    // save that gets it writes what is still owed.
    void aSaveWaitsForTheOtherWindowsSave() {
        QTemporaryDir dir;
        const QString settings = dir.filePath("settings.json");
        Notepad main(settings);
        main.setAiEnabled(false);
        const auto fileSays = [&settings] {
            QFile file(settings);
            return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
        };
        QCOMPARE(fileSays().value("ai").toObject().value("enabled"), QJsonValue(false));
        Notepad scratch(settings);
        const int wait = Notepad::settingsLockWait();
        Notepad::setSettingsLockWait(0);
        // Put back also when a check below fails: the wait is global.
        auto restoreWait = qScopeGuard([wait] { Notepad::setSettingsLockWait(wait); });
        {
            // The other window is in the middle of its save.
            QLockFile other(settings + ".lock");
            QVERIFY(other.tryLock(0));
            scratch.setText("1,000 + 1");
            scratch.answer(0, "comma3", "decimal", true);
            QVERIFY(!scratch.settingsSaved());
            QVERIFY(!fileSays().value("freetext").toObject().value("always").toObject().contains("comma3"));
        }
        restoreWait.dismiss();
        Notepad::setSettingsLockWait(wait);
        scratch.setText("1.000 + 1");
        scratch.answer(0, "dot3", "thousands", true);
        QVERIFY(scratch.settingsSaved());
        QCOMPARE(fileSays().value("ai").toObject().value("enabled"), QJsonValue(false));
        // No lock file stays behind.
        QVERIFY(!QFile::exists(settings + ".lock"));
    }

    // Pull request 5 (CodeRabbit): a switch that became unreadable while
    // this window was on ("false" in quotes, typed by hand) is never
    // written back as "on" by a save of something else: it might mean
    // "off". Switching on in the settings still does it.
    void aBrokenSwitchIsNeverRepairedToOn_data() {
        QTest::addColumn<QByteArray>("file");
        QTest::newRow("in quotes") << QByteArray(R"({"ai": {"enabled": "false"}, "version": 1})");
        QTest::newRow("no object") << QByteArray(R"({"ai": false, "version": 1})");
        QTest::newRow("no JSON") << QByteArray("{\"ai\": {\"enabled\": fal");
    }
    void aBrokenSwitchIsNeverRepairedToOn() {
        QFETCH(QByteArray, file);
        QTemporaryDir dir;
        const QString settings = dir.filePath("settings.json");
        Notepad pad(settings);
        QVERIFY(pad.aiEnabled());
        {
            QFile out(settings);
            QVERIFY(out.open(QIODevice::WriteOnly | QIODevice::Truncate));
            QCOMPARE(out.write(file), file.size());
        }
        const auto switchInFile = [&settings] {
            QFile in(settings);
            return in.open(QIODevice::ReadOnly)
                       ? QJsonDocument::fromJson(in.readAll()).object().value("ai").toObject().value("enabled")
                       : QJsonValue();
        };
        pad.setText("1,000 + 1");
        pad.answer(0, "comma3", "decimal", true);
        QCOMPARE(switchInFile(), QJsonValue(false));
        QVERIFY(!pad.aiEnabled());
        pad.setAiEnabled(true);
        QCOMPARE(switchInFile(), QJsonValue(true));
        QVERIFY(pad.aiEnabled());
    }

    // 0.12.1 (F-020): a further window keeps nothing when it closes, also
    // no AI answer: they stay in its memory, the cache file is not written.
    void aFurtherWindowWritesNoAiCache() {
        QTemporaryDir dir;
        {
            Setup s(dir.path(), 200, says("N2 * N1%"));
            s.pad.setAiCacheKept(false);
            s.pad.setText("19 Prozent Mehrwertsteuer auf 240\n");
            s.pad.setCursorLine(1);
            QTRY_COMPARE(s.line(0)["state"].toString(), QString("ok"));
            // The same wording again is answered from memory.
            s.pad.setText("19 Prozent Mehrwertsteuer auf 240\n19 Prozent Mehrwertsteuer auf 240\n");
            s.pad.setCursorLine(2);
            QTRY_COMPARE(s.line(1)["state"].toString(), QString("ok"));
            QCOMPARE(s.server.requests, 1);
        }
        QVERIFY(!QFile::exists(dir.filePath("ai-cache.json")));
    }
};

CALC_TEST(AiNotepadTests)
#include "test_ai.moc"
