#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include "notepad.h"
#include "qalc.h"
#include "testregistry.h"

// G155: two spellings that have two readings ask instead of guessing or
// refusing. "5 in cm": a number, "in", one unit of length, where the "in"
// may be inches (5 in = 12.7 cm). "1/2/2026" and "2026-02-01": two divisions
// or subtractions, or a date, which the notepad does not calculate.
class ReadingsTests : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;
    int m_files = 0;

    // A notepad with settings of its own, so an "always" stays in its test.
    QString settings() { return m_dir.filePath(QStringLiteral("settings%1.json").arg(++m_files)); }

    static QVariantMap at(const Notepad &pad, int i) { return pad.lines().at(i).toMap(); }
    static QString state(const Notepad &pad, int i = 0) { return at(pad, i).value("state").toString(); }
    static QString result(const Notepad &pad, int i = 0) { return at(pad, i).value("result").toString(); }
    static QString message(const Notepad &pad, int i = 0) { return at(pad, i).value("message").toString(); }
    static QVariantMap question(const Notepad &pad, int i = 0) {
        return at(pad, i).value("questions").toList().value(0).toMap();
    }

private slots:
    void initTestCase() {
        QVERIFY(m_dir.isValid());
        // No exchange rates, whatever ran before (as in FreeTextTests).
        Qalc::instance().loadRates(m_dir.filePath("qalculate"), {});
    }

    // ---- "5 in cm" ----

    void inchIsAsked() {
        Notepad pad(settings());
        pad.setText("5 in cm");
        QCOMPARE(state(pad), QString("question"));
        QCOMPARE(result(pad), QString());
        const QVariantMap q = question(pad);
        QCOMPARE(q.value("key").toString(), QString("inch"));
        QCOMPARE(q.value("subject").toString(), QString("“5 in”"));
        QCOMPARE(q.value("options").toStringList(), QStringList({"inches", "number"}));
        QCOMPARE(q.value("labels").toStringList(), QStringList({"5 inches", "5 without a unit"}));

        pad.answer(0, "inch", "inches", false);
        QCOMPARE(state(pad), QString("ok"));
        QCOMPARE(result(pad), QString("12.7 cm"));
        // "this time" is for this line only.
        pad.setText("5 in cm\n12 in mm");
        QCOMPARE(result(pad, 0), QString("12.7 cm"));
        QCOMPARE(state(pad, 1), QString("question"));
    }

    void inchAnsweredAsANumber() {
        Notepad pad(settings());
        pad.setText("5 in cm");
        pad.answer(0, "inch", "number", false);
        // As before 0.10.0: a number without a unit is not converted.
        QCOMPARE(state(pad), QString("error"));
        QCOMPARE(message(pad), QString("Cannot convert: no unit to convert from"));
    }

    void inchAlways() {
        const QString file = settings();
        {
            Notepad pad(file);
            pad.setText("5 in cm\n12 in mm\n10 in ft");
            pad.answer(0, "inch", "inches", true);
            QCOMPARE(result(pad, 0), QString("12.7 cm"));
            QCOMPARE(result(pad, 1), QString("304.8 mm"));
            QCOMPARE(result(pad, 2), QString("0.8333333333333333 ft"));
            QCOMPARE(pad.rememberedKeys(), QStringList({"inch"}));
            const QVariantList remembered = at(pad, 1).value("remembered").toList();
            QCOMPARE(remembered.size(), 1);
            QCOMPARE(remembered.at(0).toMap().value("label").toString(),
                     QString("a number before “in” and a length is in inches"));
        }
        // Kept in the settings, and taken back with forget().
        Notepad again(file);
        again.setText("20 in cm");
        QCOMPARE(result(again), QString("50.8 cm"));
        again.forget("inch");
        QCOMPARE(state(again), QString("question"));
        again.answer(0, "inch", "number", true);
        QCOMPARE(state(again), QString("error"));
        QCOMPARE(at(again, 0).value("remembered").toList().at(0).toMap().value("label").toString(),
                 QString("a number before “in” and a length has no unit"));
    }

    // 0.11.4: a "this time" answer shows at its line like an "always" one
    // and is taken back there; the question comes back for that line only.
    void thisTimeAnswerIsTakenBack() {
        Notepad pad(settings());
        QSignalSpy changed(&pad, &Notepad::stateChanged);
        pad.setText("5 in cm\n12 in mm");
        pad.answer(0, "inch", "number", false);
        pad.answer(1, "inch", "inches", false);
        QCOMPARE(state(pad, 0), QString("error"));
        QCOMPARE(result(pad, 1), QString("304.8 mm"));
        const QVariantList shown = at(pad, 0).value("remembered").toList();
        QCOMPARE(shown.size(), 1);
        QCOMPARE(shown.at(0).toMap().value("key").toString(), QString("inch"));
        QCOMPARE(shown.at(0).toMap().value("once").toBool(), true);
        QCOMPARE(shown.at(0).toMap().value("label").toString(),
                 QString("this line: a number before “in” and a length has no unit"));
        QCOMPARE(at(pad, 1).value("remembered").toList().at(0).toMap().value("label").toString(),
                 QString("this line: a number before “in” and a length is in inches"));

        // A key the line has no answer for: nothing happens.
        const int before = changed.count();
        pad.unanswer(0, "date");
        pad.unanswer(7, "inch");
        QCOMPARE(changed.count(), before);
        QCOMPARE(state(pad, 0), QString("error"));

        pad.unanswer(0, "inch");
        QCOMPARE(changed.count(), before + 1); // the session saves
        QCOMPARE(state(pad, 0), QString("question"));
        QCOMPARE(at(pad, 0).value("remembered").toList().size(), 0);
        QCOMPARE(result(pad, 1), QString("304.8 mm"));
        // Asked again, the other answer can be given.
        pad.answer(0, "inch", "inches", false);
        QCOMPARE(result(pad, 0), QString("12.7 cm"));

        // An "always" answer is not "once"; a line with an answer of its
        // own shows that one, and without it the "always" one decides.
        pad.unanswer(0, "inch");
        pad.answer(0, "inch", "number", true);
        QCOMPARE(at(pad, 0).value("remembered").toList().at(0).toMap().value("once").toBool(), false);
        QCOMPARE(at(pad, 1).value("remembered").toList().at(0).toMap().value("once").toBool(), true);
        QCOMPARE(result(pad, 1), QString("304.8 mm"));
        pad.unanswer(1, "inch");
        QCOMPARE(state(pad, 1), QString("error"));
        QCOMPARE(at(pad, 1).value("remembered").toList().at(0).toMap().value("label").toString(),
                 QString("a number before “in” and a length has no unit"));
    }

    // Only where the two readings are: one typed number, "in", one length.
    void inchNotAsked_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("state");
        QTest::addColumn<QString>("shown"); // the result, or the message of an error
        QTest::newRow("inches alone") << "5 in" << "ok" << "5 in";
        QTest::newRow("inches typed") << "5 in in cm" << "ok" << "12.7 cm";
        QTest::newRow("a sum of lengths") << "5 in + 3 cm" << "ok" << "157 mm";
        QTest::newRow("a conversion") << "5 m in cm" << "ok" << "500 cm";
        QTest::newRow("another kind") << "5 kg in lb" << "ok" << "11.02311310924388 lb";
        QTest::newRow("no length") << "5 in kg" << "error" << "Cannot convert: no unit to convert from";
        QTest::newRow("an area") << "10 in m²" << "error" << "Cannot convert: no unit to convert from";
        QTest::newRow("a speed") << "5 in km/h" << "error" << "Cannot convert: no unit to convert from";
        QTest::newRow("a calculation before") << "2 + 3 in cm" << "error" << "Cannot convert: no unit to convert from";
        QTest::newRow("a percentage") << "0,25 in %" << "ok" << "25 %";
        QTest::newRow("another word") << "5 to cm" << "error" << "Cannot convert: no unit to convert from";
        QTest::newRow("German") << "5 nach cm" << "error" << "Cannot convert: no unit to convert from";
    }
    void inchNotAsked() {
        QFETCH(QString, text);
        QFETCH(QString, state);
        QFETCH(QString, shown);
        Notepad pad(settings());
        pad.setText(text);
        QCOMPARE(ReadingsTests::state(pad), state);
        QCOMPARE(state == "ok" ? result(pad) : message(pad), shown);
    }

    // A name is no typed number: "a in cm" is a conversion as before.
    void inchNotAskedForAName() {
        Notepad pad(settings());
        pad.setText("a = 5\na in cm\nb = 5 m\nb in cm");
        QCOMPARE(state(pad, 1), QString("error"));
        QCOMPARE(message(pad, 1), QString("Cannot convert: no unit to convert from"));
        QCOMPARE(result(pad, 3), QString("500 cm"));
    }

    // ---- "1/2/2026", "2026-02-01" ----

    void dateIsAsked_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("subject");
        QTest::addColumn<QString>("calculation"); // the label of the first answer
        QTest::addColumn<QString>("result");      // of that answer
        QTest::newRow("day first") << "1/2/2026" << "“1/2/2026”" << "1 ÷ 2 ÷ 2026" << "0.000246791707798618";
        QTest::newRow("with zeros") << "01/02/2026" << "“01/02/2026”" << "01 ÷ 02 ÷ 2026" << "0.000246791707798618";
        QTest::newRow("only day first") << "31/12/2026" << "“31/12/2026”" << "31 ÷ 12 ÷ 2026" << "0.001275090490292859";
        QTest::newRow("only month first") << "12/31/2026" << "“12/31/2026”" << "12 ÷ 31 ÷ 2026" << "0.0001910645479731236";
        QTest::newRow("ISO") << "2026-02-01" << "“2026-02-01”" << "2026 − 02 − 01" << "2,023";
        QTest::newRow("after a label") << "Termin: 1/2/2026" << "“1/2/2026”" << "1 ÷ 2 ÷ 2026" << "0.000246791707798618";
        QTest::newRow("in parentheses") << "(2026-02-01)" << "“2026-02-01”" << "2026 − 02 − 01" << "2,023";
    }
    void dateIsAsked() {
        QFETCH(QString, text);
        QFETCH(QString, subject);
        QFETCH(QString, calculation);
        QFETCH(QString, result);
        Notepad pad(settings());
        pad.setText(text);
        QCOMPARE(state(pad), QString("question"));
        const QVariantMap q = question(pad);
        QCOMPARE(q.value("key").toString(), QString("date"));
        QCOMPARE(q.value("subject").toString(), subject);
        QCOMPARE(q.value("options").toStringList(), QStringList({"calculation", "date"}));
        QCOMPARE(q.value("labels").toStringList(), QStringList({calculation, "a date"}));
        // The calculation it was before 0.10.0.
        pad.answer(0, "date", "calculation", false);
        QCOMPARE(state(pad), QString("ok"));
        QCOMPARE(ReadingsTests::result(pad), result);
    }

    // A date has no value in the notepad: never a number, and the message
    // says where dates are calculated. Nothing for the AI to mend.
    void dateAnsweredAsADate() {
        Notepad pad(settings());
        pad.setText("1/2/2026\n2026-02-01 + 5");
        pad.answer(0, "date", "date", false);
        QCOMPARE(state(pad, 0), QString("error"));
        QCOMPARE(result(pad, 0), QString());
        QCOMPARE(message(pad, 0),
                 QString("“1/2/2026” is a date: dates are calculated in Date calculation (Alt+4), not in the notepad"));
        QVERIFY(!at(pad, 0).contains("aiHint"));
        QVERIFY(!at(pad, 0).contains("aiNote"));
        QCOMPARE(state(pad, 1), QString("question"));
        pad.answer(1, "date", "date", true);
        QCOMPARE(message(pad, 1),
                 QString("“2026-02-01” is a date: dates are calculated in Date calculation (Alt+4), not in the notepad"));
        QCOMPARE(at(pad, 1).value("remembered").toList().at(0).toMap().value("label").toString(),
                 QString("day/month/year and year-month-day are dates"));
        pad.forget("date");
        QCOMPARE(state(pad, 1), QString("question"));
        pad.answer(1, "date", "calculation", true);
        QCOMPARE(result(pad, 1), QString("2,028"));
        QCOMPARE(at(pad, 1).value("remembered").toList().at(0).toMap().value("label").toString(),
                 QString("day/month/year and year-month-day are calculations"));
    }

    // Only the tight spellings a date has, with a day, a month and a year
    // that exist; everything else divides and subtracts as always.
    void dateNotAsked_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("result");
        QTest::newRow("spaces") << "1 / 2 / 2026" << "0.000246791707798618";
        QTest::newRow("spaces, ISO") << "2026 - 02 - 01" << "2,023";
        QTest::newRow("no year") << "1/2/3" << "0.1666666666666667";
        QTest::newRow("two parts") << "12/2026" << "0.005923000987166831";
        QTest::newRow("no such month") << "13/13/2026" << "0.0004935834155972359";
        QTest::newRow("no such day") << "32/1/2026" << "0.01579466929911155";
        QTest::newRow("day zero") << "0/5/2026" << "0";
        QTest::newRow("too early") << "1/2/1899" << "0.0002632964718272775";
        QTest::newRow("too late") << "1/2/2101" << "0.0002379819133745835";
        QTest::newRow("it goes on") << "1/2/2026/2" << "0.000123395853899309";
        QTest::newRow("it began before") << "8/1/2/2026" << "0.001974333662388944";
        QTest::newRow("ISO, no such month") << "2026-13-01" << "2,012";
        QTest::newRow("ISO, one digit") << "2026-2-1" << "2,023";
        QTest::newRow("ISO, it goes on") << "2026-02-01-5" << "2,018";
        QTest::newRow("ISO, too early") << "1800-02-01" << "1,797";
        QTest::newRow("a product") << "2026*02*01" << "4,052";
        QTest::newRow("the other minus") << "2026−02−01" << "2,023";
        QTest::newRow("a colon") << "1:2:2026" << "0.000246791707798618";
    }
    void dateNotAsked() {
        QFETCH(QString, text);
        QFETCH(QString, result);
        Notepad pad(settings());
        pad.setText(text);
        QCOMPARE(state(pad), QString("ok"));
        QCOMPARE(ReadingsTests::result(pad), result);
    }

    // Both questions in one notepad keep their own answers.
    void eachQuestionItsOwnAnswer() {
        Notepad pad(settings());
        pad.setText("5 in cm\n1/2/2026");
        pad.answer(0, "inch", "inches", true);
        QCOMPARE(result(pad, 0), QString("12.7 cm"));
        QCOMPARE(state(pad, 1), QString("question"));
        QCOMPARE(question(pad, 1).value("key").toString(), QString("date"));
    }
};

CALC_TEST(ReadingsTests)
#include "test_readings.moc"
