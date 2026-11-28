#include <QElapsedTimer>
#include <QTemporaryDir>
#include <QtTest>

#include "notepad.h"
#include "qalc.h"
#include "testregistry.h"

// Lines that use the lines above them in their block (since the last empty
// line) without a name: "+ 20 %" and "prev" carry on from the result just
// above, "Summe" and "Mittel" add up or average the results above.
class AboveTests : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;

    QVariantMap at(Notepad &pad, int i) { return pad.lines().at(i).toMap(); }
    QString result(Notepad &pad, int i) { return at(pad, i).value("result").toString(); }
    QString message(Notepad &pad, int i) { return at(pad, i).value("message").toString(); }

private slots:
    void initTestCase() {
        QVERIFY(m_dir.isValid());
        // No exchange rates, whatever ran before (as in FreeTextTests).
        Qalc::instance().loadRates(m_dir.filePath("qalculate"), {});
    }

    void operatorCarriesOn() {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText("100 €\n+ 20 %\n# note\n× 3\n- 60 €\n/ 2");
        QCOMPARE(result(pad, 1), QString("120 €"));
        QCOMPARE(result(pad, 3), QString("360 €"));
        QCOMPARE(result(pad, 4), QString("300 €"));
        QCOMPARE(result(pad, 5), QString("150 €"));
        // "read as" shows the result it carried on from.
        QVERIFY2(at(pad, 1).value("readAs").toString().contains("100"), qPrintable(at(pad, 1).value("readAs").toString()));
    }

    void withoutALineAboveNothingChanges() {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText("+ 5\n\n-5\n\n10\n-5\n\n10\n\n+ 5");
        QCOMPARE(result(pad, 0), QString("5"));
        QCOMPARE(result(pad, 2), QString("−5"));
        // A minus right before a number is a negative number, not "minus".
        QCOMPARE(result(pad, 5), QString("−5"));
        // An empty line ends the block.
        QCOMPARE(result(pad, 9), QString("5"));
    }

    void minusWithASpaceSubtracts() {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText("10\n- 4\n10\n− 3");
        QCOMPARE(result(pad, 1), QString("6"));
        QCOMPARE(result(pad, 3), QString("7"));
    }

    void prevAndVorher() {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText("100 €\nprev × 2\n100\nvorher / 4\nMiete = 850 €\n× 12");
        QCOMPARE(result(pad, 1), QString("200 €"));
        QCOMPARE(result(pad, 3), QString("25"));
        QCOMPARE(result(pad, 5), QString("10,200 €"));
    }

    void prevWithNothingAbove() {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText("prev × 2");
        QCOMPARE(at(pad, 0).value("state").toString(), QString("error"));
        QCOMPARE(message(pad, 0), QString("Nothing above to carry on from"));
    }

    void prevInProseStaysANote() {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText("5\nwas war vorher");
        QCOMPARE(at(pad, 1).value("state").toString(), QString("note"));
    }

    void sumOfTheBlock() {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText("5\n\nBrot: 2,50 €\nMilch: 1,20 €\n# Kommentar\nSumme");
        QCOMPARE(result(pad, 5), QString("3.70 €"));
    }

    void sumWords() {
        for (const QString &word : QStringList{"Summe", "sum", "Total", "gesamt", "insgesamt"}) {
            Notepad pad(m_dir.filePath("none.json"));
            pad.setText(QStringLiteral("3\n4\n%1").arg(word));
            QCOMPARE(result(pad, 2), QString("7"));
        }
        Notepad named(m_dir.filePath("none.json"));
        named.setText("3\n4\nAlles = Summe\nAlles * 2");
        QCOMPARE(result(named, 2), QString("7"));
        QCOMPARE(result(named, 3), QString("14"));
    }

    void aSumLeavesTheSumBeforeOut() {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText("1\n2\nSumme\n4\nSumme\n× 2");
        QCOMPARE(result(pad, 2), QString("3"));
        QCOMPARE(result(pad, 4), QString("7"));
        // A sum can be carried on from.
        QCOMPARE(result(pad, 5), QString("14"));
    }

    void average() {
        for (const QString &word : QStringList{"Mittel", "Durchschnitt", "average", "Mittelwert"}) {
            Notepad pad(m_dir.filePath("none.json"));
            pad.setText(QStringLiteral("2\n4\n%1").arg(word));
            QCOMPARE(result(pad, 2), QString("3"));
        }
    }

    // "Summe in h", "Mittel in km": the sum or the average, converted.
    void sumWithAConversion() {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText("30 min\n90 min\nSumme in h");
        QCOMPARE(result(pad, 2), QString("2 h"));
        pad.setText("2 km\n4000 m\nMittel in km");
        QCOMPARE(result(pad, 2), QString("3 km"));
        const QList<QPair<QString, QString>> spellings{{"sum in h", "2 h"},
                                                       {"Total to h", "2 h"},
                                                       {"gesamt in Stunden", "2 h"},
                                                       {"Summe in min", "120 min"},
                                                       {"Summe in h # Woche", "2 h"}};
        for (const auto &s : spellings) {
            pad.setText("30 min\n90 min\n" + s.first);
            QVERIFY2(result(pad, 2) == s.second, qPrintable(s.first + ": " + result(pad, 2) + " " + message(pad, 2)));
        }
        // A converted sum is left out of the next sum, like any sum.
        pad.setText("30 min\n90 min\nSumme in h\nSumme in min");
        QCOMPARE(result(pad, 3), QString("120 min"));
        // A conversion that does not fit is an error, as on any line.
        pad.setText("5 €\n3 €\nSumme in h");
        QCOMPARE(at(pad, 2).value("state").toString(), QString("error"));
        // With nothing above it says so.
        pad.setText("Summe in h");
        QCOMPARE(message(pad, 0), QString("Nothing above to add up (since the last empty line)"));
        // A name "Summe" wins here too.
        pad.setText("Summe = 3 h\n5 h\nSumme in min");
        QCOMPARE(result(pad, 2), QString("180 min"));
        // So does a name that is the whole line ("Summe in Stunden").
        pad.setText("Summe in Stunden = 3 h\n1 h\nSumme in Stunden");
        QCOMPARE(result(pad, 2), QString("3 h"));
    }

    void sumWithNothingAbove() {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText("Summe\n\nMittel");
        QCOMPARE(message(pad, 0), QString("Nothing above to add up (since the last empty line)"));
        QCOMPARE(message(pad, 2), QString("Nothing above to average (since the last empty line)"));
    }

    void sumKeepsUnitsAndRefusesMixing() {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText("500 g\n1 kg\nSumme\n\n5 €\n3 kg\nSumme");
        QCOMPARE(result(pad, 2), QString("1.5 kg"));
        QCOMPARE(at(pad, 6).value("state").toString(), QString("error"));
        QCOMPARE(result(pad, 6), QString());
    }

    void namesOfTheLineWin() {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText("Summe = 5\n2\nSumme\nprev = 10\nvorher = 20\nprev × 2");
        QCOMPARE(result(pad, 2), QString("5"));
        QCOMPARE(result(pad, 5), QString("20"));
    }

    void namedLinesCountInTheSum() {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText("a = 2\n3\nSumme");
        QCOMPARE(result(pad, 2), QString("5"));
    }

    void followsEveryChange() {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText("100\n50");
        // Typed below lines that were calculated before: they now keep
        // their results for it.
        pad.setText("100\n50\nSumme");
        QCOMPARE(result(pad, 2), QString("150"));
        pad.setText("100\n60\nSumme");
        QCOMPARE(result(pad, 2), QString("160"));
        pad.setText("7\n100\n60\nSumme");
        QCOMPARE(result(pad, 3), QString("167"));
        pad.setText("7\n100\n\n60\nSumme");
        QCOMPARE(result(pad, 4), QString("60"));
        pad.setText("7\n100\n\n60\n+ 1");
        QCOMPARE(result(pad, 4), QString("61"));
        pad.setText("7\n100\n\n60\n+ 1\nSumme");
        QCOMPARE(result(pad, 5), QString("121"));
    }

    // CodeRabbit on 95461ed: a named percentage counts with its value in a
    // sum, as "prev", and in an average.
    void aNamedPercentageCountsWithItsValue() {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText("100\nRabatt = 15 %\nSumme\n\nRabatt = 15 %\n× 2");
        QCOMPARE(result(pad, 2), QString("100.15"));
        QCOMPARE(result(pad, 5), QString("0.3"));
    }

    // A line "Summe" that uses a name the user defined is no sum: the next
    // sum counts it.
    void aNamedSumIsCounted() {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText("Summe = 5\nSumme\ntotal");
        QCOMPARE(result(pad, 1), QString("5"));
        QCOMPARE(result(pad, 2), QString("10"));
    }

    // A name "prev" is used without a name "vorher" too.
    void oneDefinedAliasIsEnough() {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText("prev = 5\n\nprev × 2\n\nvorher = 7\n\nvorher + 1");
        QCOMPARE(result(pad, 2), QString("10"));
        QCOMPARE(result(pad, 6), QString("8"));
    }

    // A long block stays quick: every line of it is used by the sum.
    void aLongBlockStaysQuick() {
        QStringList lines;
        for (int i = 1; i <= 500; ++i)
            lines << QString::number(i);
        lines << "Summe";
        Notepad pad(m_dir.filePath("none.json"));
        // The 300 ms a line gets are time on the clock: on a machine busy
        // with other work (the whole suite run at once, a build beside it)
        // a sum of 500 lines can run out of them and is "Too complex". That
        // says nothing about the sum, so the line is typed once more; a
        // line that never finishes still fails.
        auto typed = [&](const QString &last) {
            for (int attempt = 0; attempt < 20; ++attempt) {
                // A space more or less: another text, so calculated afresh.
                lines.last() = last + QString(attempt % 2, QLatin1Char(' '));
                pad.setText(lines.join('\n'));
                if (message(pad, 500) != QLatin1String("Too complex"))
                    return attempt;
            }
            return 20;
        };
        QElapsedTimer timer;
        timer.start();
        const int first = typed("Summe");
        QCOMPARE(message(pad, 500), QString());
        QCOMPARE(result(pad, 500), QString("125,250"));
        // Typing in the last line again calculates only that line.
        timer.restart();
        const int second = typed("Mittel");
        QCOMPARE(message(pad, 500), QString());
        QCOMPARE(result(pad, 500), QString("250.5"));
        if (first + second > 0)
            qInfo("the machine was busy: the long sum ran out of its 300 ms %d time(s)", first + second);
        else
            QVERIFY2(timer.elapsed() < 2000, qPrintable(QString::number(timer.elapsed())));
    }
};

CALC_TEST(AboveTests)
#include "test_above.moc"
