#include <QtTest>

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUrl>

#include <memory>

#include "calcengine.h"
#include "freetext.h"
#include "notepad.h"
#include "qalc.h"
#include "ratetable.h"
#include "testregistry.h"

// Findings of the reviews of 0.16.0 in the notepad: the keys on a line that
// carries on from the line above, opening a saved text file on a later day,
// results from the history, names glued to a number, "this time" answers,
// and a line whose reading ran out of its time.
class NotepadFixTests : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;
    QDate m_today; // the day the tests are run as
    int m_count = 0;

    // A settings file of its own for each notepad.
    QString settings() { return m_dir.filePath(QStringLiteral("%1/settings.json").arg(++m_count)); }

    static QVariantMap at(const Notepad &pad, int i) { return pad.lines().value(i).toMap(); }
    // The result of a line, or its state and message.
    static QString shown(const Notepad &pad, int i) {
        const QVariantMap map = at(pad, i);
        const QString state = map.value("state").toString();
        return state == QLatin1String("ok")
                   ? map.value("result").toString()
                   : QStringLiteral("<%1 %2>").arg(state, map.value("message").toString()).replace(QStringLiteral(" >"), QStringLiteral(">"));
    }
    static QString last(const Notepad &pad) { return shown(pad, int(pad.lines().size()) - 1); }

    static QString applied(QString text, const QVariantMap &edit) {
        const int start = edit.value("start").toInt();
        return text.replace(start, edit.value("end").toInt() - start, edit.value("text").toString());
    }
    // A key at the end of the text: its last line and result afterwards.
    static QStringList press(Notepad &pad, const QString &command) {
        const QVariantMap edit = pad.applyKey(command, int(pad.text().size()));
        if (edit.isEmpty())
            return {QStringLiteral("(nothing)"), last(pad)};
        pad.setText(applied(pad.text(), edit));
        return {pad.text().section('\n', -1), last(pad)};
    }

    // Exchange rates from files in a folder of its own, never the network.
    static std::unique_ptr<RateTable> rates(const QString &dir, const QString &date, double dollars) {
        QDir().mkpath(dir);
        const QString fetched = QDateTime(RateTable::today(), QTime(12, 0), QTimeZone::UTC).toString(Qt::ISODate);
        const auto write = [&](const QString &name, const QJsonObject &root) {
            QFile file(dir + QLatin1Char('/') + name);
            if (file.open(QIODevice::WriteOnly | QIODevice::Truncate))
                file.write(QJsonDocument(root).toJson());
        };
        write("rates.json", {{"amount", 1.0}, {"base", "EUR"}, {"date", date}, {"fetched", fetched},
                             {"rates", QJsonObject{{"USD", dollars}}}});
        write("rates-market.json", {{"date", date}, {"fetched", fetched}, {"eur", QJsonObject{{"afn", 80}}}});
        return std::make_unique<RateTable>(dir, QUrl::fromLocalFile(dir + "/unreachable.json"),
                                           QUrl::fromLocalFile(dir + "/unreachable-market.json"), QString());
    }

    QUrl written(const QString &name, const QString &text) {
        const QString path = m_dir.filePath(name);
        QFile file(path);
        if (file.open(QIODevice::WriteOnly | QIODevice::Truncate))
            file.write(text.toUtf8());
        return QUrl::fromLocalFile(path);
    }

    static void readAsAlways() {
        FreeText::setUnitRatio([](const QString &a, const QString &b) { return Qalc::instance().unitRatio(a, b); });
        FreeText::setPlainRoot([](const QString &unit, int degree) { return Qalc::instance().rootIsPlain(unit, degree); });
    }

private slots:
    void initTestCase() {
        m_today = RateTable::today();
        QVERIFY(m_dir.isValid());
        Qalc::instance().loadRates(m_dir.filePath("qalculate"), {});
        Notepad::setRetryDelay(0);
    }
    void cleanup() {
        readAsAlways();
        Qalc::setTimeLimit(Qalc::TimeoutMs);
        Qalc::setReadingOutOfTime(false);
        RateTable::setToday(m_today);
        Notepad::setRetryDelay(0);
    }
    void cleanupTestCase() {
        Notepad::setRetryDelay(-1);
        Qalc::instance().loadRates(m_dir.filePath("qalculate"), {});
    }

    // notepad-1: a line that carries on from the line above. The keys work
    // on what it calculates.
    void keysOnALineThatCarriesOn_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("key");
        QTest::addColumn<QString>("line");
        QTest::addColumn<QString>("result");
        const auto row = [](const char *text, const char *key, const char *line, const char *result) {
            QTest::addRow("%s, %s", text, key) << QString(text) << QString(key) << QString(line) << QString(result);
        };
        row("100\n+ 20 %", "square", "(prev + 20 %)²", "14,400");
        row("100\n+ 20 %", "sqrt", "√(prev + 20 %)", "10.95445115010332");
        row("100\n+ 20 %", "negate", "−(prev + 20 %)", "−120");
        row("100\n+ 20 %", "inverse", "1 ÷ (prev + 20 %)", "0.008333333333333333");
        row("100\n- 60", "negate", "−(prev - 60)", "−40");
        row("100\n× 3", "square", "(prev × 3)²", "90,000");
        row("100\n/ 2", "inverse", "1 ÷ (prev / 2)", "0.02");
        row("10\n^ 2", "negate", "−(prev ^ 2)", "−100");
        row("45 min\n+ 30 min in h", "negate", "−(prev + 30 min) in h", "−1.25 h");
        row("5 h\n+ 1:15 h", "negate", "−(prev + 1:15 h)", "−6.25 h");
        row("100\nTip: + 20 % # for two", "negate", "Tip: −(prev + 20 %) # for two", "−120");
        row("100\ntotal = + 20 % =", "square", "total = (prev + 20 %)² =", "14,400");
        // The line's own word for the line above, and a name that has it.
        row("100\nprev × 3", "negate", "−(prev × 3)", "−300");
        row("prev = 5\n100\n+ 20 %", "negate", "−(vorher + 20 %)", "−120");
        row("prev = 5\nvorher = 6\n100\n+ 20 %", "negate", "(nothing)", "120");
        // A sum or an average has no such form.
        row("12\n30\nSumme", "negate", "(nothing)", "42");
        row("12\n30\nSumme", "inverse", "(nothing)", "42");
        row("12\n30\nMittel", "square", "(nothing)", "21");
        row("45 min\n15 min\nSumme in h", "negate", "(nothing)", "1 h");
        row("Summe = 5\nSumme", "negate", "−Summe", "−5");
        // With nothing above the line is what it always was.
        row("100\n\n+ 5", "negate", "−(+ 5)", "−5");
        row("- 60", "negate", "−(- 60)", "60");
        // What it comes to has no reading: the key does nothing.
        row("100 €\n+ 20 %", "sqrt", "(nothing)", "120 €");
        row("100\n- 160", "sqrt", "(nothing)", "−60");
        // Neighbours that begin with a sign but carry on from nothing.
        row("100\n-5", "negate", "5", "5");
        row("100\n-5", "square", "(-5)²", "25");
        row("100\n20 %", "negate", "−(20 %)", "−0.2");
    }
    void keysOnALineThatCarriesOn() {
        QFETCH(QString, text);
        QFETCH(QString, key);
        Notepad pad(settings());
        pad.setText(text);
        QFETCH(QString, line);
        QFETCH(QString, result);
        QCOMPARE(press(pad, key), QStringList({line, result}));
    }

    void keysOnALineThatCarriesOnGoBack() {
        Notepad pad(settings());
        pad.setText("80 €\n+ 10 %\n/ 4");
        QCOMPARE(shown(pad, 2), QString("22 €"));
        const int cursor = int(QString("80 €\n+ 10 %").size());
        pad.setText(applied(pad.text(), pad.applyKey("negate", cursor)));
        QCOMPARE(shown(pad, 1), QString("−88 €"));
        // The line below goes on from that.
        QCOMPARE(shown(pad, 2), QString("−22 €"));
        // ± once more takes the sign away again.
        pad.setText("100\n−(prev + 20 %)");
        QCOMPARE(press(pad, "negate"), QStringList({"prev + 20 %", "120"}));
        // With nothing above it takes "−(…)" off as ever.
        pad.setText("−(- 5)");
        QCOMPARE(press(pad, "negate"), QStringList({"- 5", "−5"}));
        // Taking off "−(…)" never makes a line that carries on.
        pad.setText("100\n−(- 5)");
        QCOMPARE(press(pad, "negate"), QStringList({"−(−(- 5))", "−5"}));
    }

    // No key leaves a line calc cannot read, whatever the line.
    void keysNeverBreakALine_data() {
        QTest::addColumn<QString>("text");
        for (const char *text : {"Groceries", "5 +", "10^(10^6)", "today", "5 kg + 3 m", "0xYZ", "100 €", "100\nheute", "0"})
            QTest::newRow(text) << QString(text);
    }
    void keysNeverBreakALine() {
        QFETCH(QString, text);
        for (const char *key : {"negate", "inverse", "square", "sqrt"}) {
            Notepad pad(settings());
            pad.setText(text);
            const QStringList after = press(pad, key);
            QVERIFY2(after.constFirst() == QLatin1String("(nothing)") || !after.constLast().startsWith('<'),
                     qPrintable(QString("%1: %2").arg(key, after.join(" = "))));
        }
        // On an empty line they begin a calculation.
        Notepad pad(settings());
        for (const auto &[key, line] : {std::pair("negate", "−"), std::pair("inverse", "1 ÷ "), std::pair("sqrt", "√")}) {
            pad.setText("100\n");
            QCOMPARE(press(pad, key).constFirst(), QString(line));
        }
        // A line that asks keeps asking.
        pad.setText("1,234");
        QCOMPARE(press(pad, "negate").constFirst(), QString("−1,234"));
    }

    // notepad-2: a saved text file opened when the rates are others.
    void savedRatesComeBackOnALaterDay() {
        const QString text = "Preis = 100 $ in €\nPreis × 2\nPreis + 19 %\nDoppelt = Preis × 2\nDoppelt / 4\n2 + 2\nSumme";
        const QUrl file = QUrl::fromLocalFile(m_dir.filePath("rates.txt"));
        {
            const auto table = rates(m_dir.filePath("day1"), "2026-11-11", 1.25);
            Notepad pad(settings());
            pad.setText(text);
            QCOMPARE(shown(pad, 1), QString("160 €"));
            QCOMPARE(pad.saveExport(file), QString());
        }
        const auto table = rates(m_dir.filePath("day2"), "2026-11-12", 1.1);
        Notepad pad(settings());
        QCOMPARE(pad.openFile(file), QString());
        QCOMPARE(pad.text(), text);
        // Calculated with the rate of that day, not the 160 € of the file.
        QCOMPARE(shown(pad, 1), QString("181.82 €"));
    }

    void ownNumbersBesideRatesStay() {
        const auto table = rates(m_dir.filePath("day3"), "2026-11-12", 1.1);
        Notepad pad(settings());
        // Not of the kind the line gives, and beside lines that use no rate.
        const QString rest = "Preis × 3  7 kg\nPreis × 4  12\n2 + 2  10\n5 € × 2  11 €";
        QCOMPARE(pad.openFile(written("own.txt", "Preis = 100 $ in €  80 €  (ECB rates of Nov 11, 2026)\n" + rest)), QString());
        QCOMPARE(pad.text(), "Preis = 100 $ in €\n" + rest);
        // The name means another line by then.
        const QString again = "Preis = 5 €\nPreis × 2  11 €";
        QCOMPARE(pad.openFile(written("again.txt", "Preis = 100 $ in €  80 €  (ECB rates of Nov 11, 2026)\n" + again)), QString());
        QCOMPARE(pad.text(), "Preis = 100 $ in €\n" + again);
        // An empty line ends what a sum adds up.
        const QString apart = "\n5 €\nSumme  6 €";
        QCOMPARE(pad.openFile(written("apart.txt", "100 $ in €  80 €  (ECB rates of Nov 11, 2026)\n" + apart)), QString());
        QCOMPARE(pad.text(), "100 $ in €\n" + apart);
    }

    void savedDaysComeBackOnALaterDay() {
        const QString text = "Rest = 24.12.2027 - heute\nRest × 50 €\nRest / 365,25\n\n24.12.2027 - heute\n× 2";
        const QUrl file = QUrl::fromLocalFile(m_dir.filePath("days.txt"));
        RateTable::setToday(QDate(2026, 12, 25));
        {
            Notepad pad(settings());
            pad.setText(text);
            QCOMPARE(shown(pad, 1), QString("18,200 €"));
            QCOMPARE(pad.saveExport(file), QString());
        }
        RateTable::setToday(QDate(2026, 12, 26));
        Notepad pad(settings());
        QCOMPARE(pad.openFile(file), QString());
        QCOMPARE(pad.text(), text);
        QCOMPARE(shown(pad, 1), QString("18,150 €"));
        // On the day itself nothing has moved on: a number beside it stays.
        const QString own = "Rest = 24.12.2027 - 24.12.2026\nRest × 50 €  7 €";
        QCOMPARE(pad.openFile(written("fixed.txt", own)), QString());
        QCOMPARE(pad.text(), own);
    }

    // Lines that use one only the AI can read: calc has no result for them.
    void savedAiLinesComeBack() {
        Notepad pad(settings());
        const QString saved = "Obst = drei Dutzend Birnen zu 2 €  72 €  (AI read as: 36 × 2 €)\n"
                              "Obst × 2                           144 €\n"
                              "Obst × 2                           a gift\n"
                              "\n"
                              "10 €                               10 €\n"
                              "drei Dutzend Birnen zu 2 €         72 €  (AI read as: 36 × 2 €)\n"
                              "+ 50 %                             108 €\n"
                              "Summe                              190 €";
        QCOMPARE(pad.openFile(written("ai.txt", saved)), QString());
        QCOMPARE(pad.text(), QString("Obst = drei Dutzend Birnen zu 2 €\nObst × 2\n"
                                     "Obst × 2                           a gift\n\n10 €\n"
                                     "drei Dutzend Birnen zu 2 €\n+ 50 %\nSumme"));
    }

    // notepad-6: a result from the history, in a form the notepad reads.
    void historyValuesReadBack_data() {
        QTest::addColumn<QString>("line");
        QTest::addColumn<QString>("inserted");
        QTest::addColumn<QString>("result");
        QTest::newRow("hex") << "255 in hex" << "255" << "255";
        QTest::newRow("64 bits") << "2^64 - 1 in hex" << "18446744073709551615" << "1.844674407370955e+19";
        QTest::newRow("negative hex") << "-255 in hex" << "(−255)" << "−255";
        QTest::newRow("binary") << "5 in binary" << "5" << "5";
        QTest::newRow("fourth power") << "16 m² * 16 m²" << "256 m^4" << "256 m⁴";
        QTest::newRow("power and rate") << "(5 m²)² / 1 s²" << "25 m^4/s²" << "25 m⁴/s²";
        QTest::newRow("tenth power") << "(2 m)^10" << "1024 m^10" << "1,024 m^10";
        QTest::newRow("square") << "4 m * 4 m" << "16 m²" << "16 m²";
        QTest::newRow("plain") << "5 + 3" << "8" << "8";
    }
    void historyValuesReadBack() {
        QFETCH(QString, line);
        QFETCH(QString, inserted);
        QFETCH(QString, result);
        CalcEngine calc;
        Notepad pad(settings());
        pad.setCalculator(&calc);
        pad.setText(line);
        calc.addNotepadEntry(line, last(pad), QString());
        QSignalSpy spy(&pad, &Notepad::insertRequested);
        QVERIFY(pad.insertHistory(0));
        QCOMPARE(spy.constFirst().constFirst().toString(), inserted);
        pad.setText(inserted);
        QCOMPARE(last(pad), result);
    }

    // A fraction is one value wherever it is put.
    void historyFractionIsOneValue() {
        CalcEngine calc;
        Notepad pad(settings());
        pad.setCalculator(&calc);
        pad.setText("0.75 as fraction");
        calc.addNotepadEntry("0.75 as fraction", last(pad), QString());
        QSignalSpy spy(&pad, &Notepad::insertRequested);
        QVERIFY(pad.insertHistory(0));
        pad.setText("6 / " + spy.constFirst().constFirst().toString());
        QCOMPARE(last(pad), QString("8"));
    }

    // notepad-7: a name glued to a number, as the suggestion list writes it.
    void nameGluedToANumber_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("result");
        const auto row = [](const char *text, const char *result) { QTest::newRow(text) << QString(text) << QString(result); };
        row("Miete = 850\n3Miete", "2,550");
        row("Miete = 850\n1,5Miete + 1", "1,276");
        row("Miete Mai = 850\n2Miete Mai", "1,700");
        row("x1 = 5\n2x1", "10");
        row("Rabatt = 15 %\n2Rabatt", "0.3");
        row("100\n2prev + 1", "201");
        // As before: numbers, calc's own words, other words.
        row("e5 = 3\n1e5", "100,000");
        row("E = 5\n1E-5", "0.00001");
        row("E = 5\n1E+5", "100,000");
        row("M = 5\n3m", "3 m");
        row("Miete = 850\n3 Miete", "2,550");
        row("Miete = 850\nA3Miete", "<note>");
        row("b101 = 2\n0b101", "<error not understood: “b101”>");
        row("Stunden = 8\n3Stunden", "3 h");
    }
    void nameGluedToANumber() {
        QFETCH(QString, text);
        Notepad pad(settings());
        pad.setText(text);
        QTEST(last(pad), "result");
    }

    void suggestedNameGluedToANumberCalculates() {
        Notepad pad(settings());
        pad.setText("Miete = 850\n3Mie");
        const QVariantMap list = pad.completions(int(pad.text().size()));
        QCOMPARE(list.value("items").toList().constFirst().toMap().value("text").toString(), QString("Miete"));
        // It follows the name when that changes.
        pad.setText("Miete = 850\n3Miete");
        QCOMPARE(last(pad), QString("2,550"));
        pad.setText("Miete = 900\n3Miete");
        QCOMPARE(last(pad), QString("2,700"));
    }

    // notepad-8: a "this time" answer holds for every line of that text.
    void answerHoldsForTheSameLineAbove() {
        Notepad pad(settings());
        pad.setText("1,000 m\n5\n1,000 m\n1,000 m in cm");
        pad.answer(2, "comma3", "thousands", false);
        QCOMPARE(shown(pad, 2), QString("1 km"));
        QCOMPARE(shown(pad, 0), QString("1 km"));
        QCOMPARE(shown(pad, 3), QString("<question>"));
        pad.unanswer(2, "comma3");
        QCOMPARE(shown(pad, 2), QString("<question>"));
        QCOMPARE(shown(pad, 0), QString("<question>"));
    }

    // The same when "Show as" takes the answer over to the line it writes.
    void answerTakenOverHoldsForTheSameLineAbove() {
        Notepad pad(settings());
        pad.setText("1,000 m in mm\n1,000 m");
        pad.answer(1, "comma3", "thousands", false);
        QVariantMap mm;
        for (const QVariant &entry : pad.showAs(1))
            if (entry.toMap().value("label").toString() == QLatin1String("mm"))
                mm = entry.toMap();
        QVERIFY(!mm.isEmpty());
        pad.setText(applied(pad.text(), pad.useShowAs(1, mm)));
        QCOMPARE(pad.text(), QString("1,000 m in mm\n1,000 m in mm"));
        QCOMPARE(shown(pad, 1), QString("1,000,000 mm"));
        QCOMPARE(shown(pad, 0), QString("1,000,000 mm"));
    }

    // notepad-9: ⌫ deletes a character outside the BMP as a whole.
    void backDeletesAWholeCharacter() {
        Notepad pad(settings());
        const QString pizza = QString::fromUcs4(U"\U0001F355");
        pad.setText("5 # " + pizza);
        pad.setText(applied(pad.text(), pad.applyKey("back", int(pad.text().size()))));
        QCOMPARE(pad.text(), QString("5 # "));
        const QVariantMap one = pad.applyKey("back", 4);
        QCOMPARE(one.value("end").toInt() - one.value("start").toInt(), 1);
    }

    // The menu of a line that carries on and converts finds its conversion.
    void showAsOnALineThatCarriesOn() {
        Notepad pad(settings());
        pad.setText("45 min\n+ 30 min in h");
        QCOMPARE(last(pad), QString("1.25 h"));
        QString seconds;
        for (const QVariant &entry : pad.showAs(1))
            if (entry.toMap().value("label").toString() == QLatin1String("s"))
                seconds = applied(pad.text(), entry.toMap());
        QCOMPARE(seconds, QString("45 min\n+ 30 min in s"));
    }

    // reuse-1: a question asked while a line is read that runs out of time
    // once. The line says so and is calculated again; it never keeps what
    // it was read as without the answer.
    void readingOutOfTimeIsReadAgain_data() {
        QTest::addColumn<QString>("line");
        QTest::addColumn<QString>("result");
        const auto row = [](const char *line, const char *result) { QTest::newRow(line) << QString(line) << QString(result); };
        row("√16 m²", "4 m");
        row("Wurzel aus 100 m²", "10 m");
        row("2 kg 500 g", "2.5 kg");
        row("1 h 30 min * 2", "180 min");
        row("20 in cm", "<question>");
        row("5 € 50 cent", "5.50 €");
    }
    void readingOutOfTimeIsReadAgain() {
        QFETCH(QString, line);
        QFETCH(QString, result);
        int late = 1;
        FreeText::setUnitRatio([&late](const QString &a, const QString &b) {
            if (late-- > 0) {
                Qalc::setReadingOutOfTime(true);
                return 0.0;
            }
            return Qalc::instance().unitRatio(a, b);
        });
        FreeText::setPlainRoot([&late](const QString &unit, int degree) {
            if (late-- > 0) {
                Qalc::setReadingOutOfTime(true);
                return false;
            }
            return Qalc::instance().rootIsPlain(unit, degree);
        });
        Notepad pad(settings());
        pad.setText("wert = " + line + "\nwert");
        QCOMPARE(shown(pad, 0), QString("<error Too complex>"));
        QVERIFY(at(pad, 0).value("outOfTime").toBool());
        QVERIFY(pad.retryPending());
        QTRY_COMPARE(shown(pad, 0), result);
        QVERIFY(!pad.retryPending());
        // The next line is not taken for late, too.
        pad.setText("2 + 3");
        QCOMPARE(shown(pad, 0), QString("5"));
    }

    // The two questions say so themselves, and forget nothing they knew.
    void questionsWithoutTimeSaySo() {
        Qalc &qalc = Qalc::instance();
        QVERIFY(!Qalc::readingOutOfTime());
        Qalc::setTimeLimit(0);
        QCOMPARE(qalc.unitRatio("furlong", "foot"), 0.0);
        QVERIFY(Qalc::readingOutOfTime());
        Qalc::setReadingOutOfTime(false);
        QVERIFY(!qalc.rootIsPlain("furlong^2", 2));
        QVERIFY(Qalc::readingOutOfTime());
        Qalc::setTimeLimit(Qalc::TimeoutMs);
        Qalc::setReadingOutOfTime(false);
        QVERIFY(qalc.unitRatio("furlong", "foot") > 659);
        QVERIFY(qalc.rootIsPlain("furlong^2", 2));
        // Not of one kind is an answer.
        QCOMPARE(qalc.unitRatio("furlong", "kg"), 0.0);
        QVERIFY(!Qalc::readingOutOfTime());
    }

    // A key and "Show as" while a reading runs out of time: nothing is
    // written on the strength of it.
    void keysWaitForAReadingInTime() {
        Notepad pad(settings());
        pad.setText("2 kg 500 g in lb");
        QVERIFY(!pad.applyKey("negate", 5).isEmpty());
        FreeText::setUnitRatio([](const QString &, const QString &) {
            Qalc::setReadingOutOfTime(true);
            return 0.0;
        });
        QVERIFY(pad.applyKey("negate", 5).isEmpty());
        QVERIFY(pad.showAs(0).isEmpty());
    }

    // The number of days of a date line is stored for the lines below; out
    // of time it is no value, and the line must not look finished.
    void daysOutOfTimeAreCountedAgain() {
        Notepad pad(settings());
        Qalc::setTimeLimit(0);
        pad.setText("Rest = 24.12.2027 - 1.12.2027\nRest × 2");
        Qalc::setTimeLimit(Qalc::TimeoutMs);
        QVERIFY(pad.retryPending());
        QTRY_COMPARE(shown(pad, 1), QString("46"));
        QCOMPARE(shown(pad, 0), QString("23 days"));
    }

    // However short its time, a line shows its result or says that it ran
    // out: also one calculated twice, whose clock time comes in hours.
    void aLineCutShortSaysSo() {
        for (int hours = 1; hours <= 30; ++hours) {
            const QString line = QString("%1:30 h * 3 / 7 + 1:15 h").arg(hours);
            Qalc::setTimeLimit(Qalc::TimeoutMs);
            Notepad pad(settings());
            pad.setText(line);
            if (at(pad, 0).value("outOfTime").toBool())
                continue; // a machine as busy as that
            QVERIFY2(last(pad).endsWith(" h"), qPrintable(last(pad)));
            for (int ms = 0; ms <= 4; ++ms) {
                Qalc::setTimeLimit(ms);
                Notepad hurried(settings());
                hurried.setText(line);
                if (!at(hurried, 0).value("outOfTime").toBool())
                    QCOMPARE(last(hurried), last(pad));
            }
        }
    }

    // reuse-2: the same answer for one line and for always. ✕ takes back
    // the one of the line, and the line then says "always".
    void ownAnswerIsTakenBackBesideTheSameForAlways() {
        Notepad pad(settings());
        pad.setText("1,234 + 1\n2,345");
        pad.answer(0, "comma3", "decimal", false);
        pad.answer(1, "comma3", "decimal", true);
        const auto once = [&pad] {
            const QVariantList remembered = at(pad, 0).value("remembered").toList();
            return remembered.size() == 1 ? QVariant(remembered.constFirst().toMap().value("once").toBool()) : QVariant();
        };
        QCOMPARE(once(), QVariant(true));
        pad.unanswer(0, "comma3");
        QCOMPARE(shown(pad, 0), QString("2.234"));
        QCOMPARE(once(), QVariant(false));
        // And that one can be taken back, too.
        pad.forget("comma3");
        QCOMPARE(shown(pad, 0), QString("<question>"));
    }
};

CALC_TEST(NotepadFixTests)
#include "test_fix_notepad.moc"
