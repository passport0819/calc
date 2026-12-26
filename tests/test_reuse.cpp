#include <QtTest>

#include <QRandomGenerator>
#include <QTemporaryDir>

#include "notepad.h"
#include "qalc.h"
#include "ratetable.h"
#include "testregistry.h"

// 0.17.0: a line of the notepad keeps its result and the slot of its value
// while nothing it depends on changes, also when it moves down because a line
// was put in above it, and while another sheet is shown. The tests count the
// lines that were calculated and compare every kept result with what a new
// notepad shows for the same text.
class ReuseTests : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_dir;
    int m_count = 0;

    // A settings file of its own for each notepad.
    QString settings() { return m_dir.filePath(QStringLiteral("%1/settings.json").arg(++m_count)); }

    static QStringList manyLines() {
        QStringList lines{"Miete = 850 €", "Rabatt = 15 %"};
        for (int i = 0; i < 10; ++i)
            lines << QString("Posten%1 = %1 €").arg(i + 1) << "Miete - Rabatt" << "5 km in mi" << "";
        lines << "100" << "20" << "+ 20 %" << "Summe";
        return lines;
    }

    static QString difference(const Notepad &pad, const Notepad &fresh) {
        const QVariantList a = pad.lines(), b = fresh.lines();
        for (int i = 0; i < qMax(a.size(), b.size()); ++i)
            if (a.value(i) != b.value(i))
                return QStringLiteral("line %1 kept “%2”, calculated anew “%3” in:\n%4")
                    .arg(i)
                    .arg(a.value(i).toMap().value("result").toString(), b.value(i).toMap().value("result").toString(),
                         pad.text());
        return {};
    }

private slots:
    void initTestCase() {
        QVERIFY(m_dir.isValid());
        // Made at its first use, and results from before that are not kept.
        Qalc::instance();
    }

    void movedLinesAreNotCalculatedAgain() {
        Notepad pad(settings());
        const QString text = manyLines().join('\n');
        pad.setText(text);
        QCOMPARE(pad.lines().constLast().toMap().value("result").toString(), QString("144"));
        pad.linesCalculated(true);
        // An empty line above everything: only that line is new.
        pad.edit("\n" + text, 1);
        QVERIFY2(pad.linesCalculated(true) <= 1, "lines that only moved were calculated again");
        Notepad fresh(settings());
        fresh.setText("\n" + text);
        QCOMPARE(difference(pad, fresh), QString());
        // And away again.
        pad.linesCalculated(true);
        pad.edit(text, 0);
        QCOMPARE(pad.linesCalculated(true), 0);
        // A line put in between the lines that use a name of the first one.
        QStringList lines = manyLines();
        lines.insert(9, "2 + 2");
        pad.edit(lines.join('\n'), 0);
        QCOMPARE(pad.linesCalculated(true), 1);
    }

    void changedNameCalculatesItsUsersOnly() {
        Notepad pad(settings());
        QStringList lines = manyLines();
        pad.setText(lines.join('\n'));
        pad.linesCalculated(true);
        lines[0] = "Miete = 900 €";
        pad.setText(lines.join('\n'));
        // The line itself and the ten "Miete - Rabatt".
        QCOMPARE(pad.linesCalculated(true), 11);
        QCOMPARE(pad.lines().at(3).toMap().value("result").toString(), QString("765 €"));
    }

    void sheetComesBackAsItWas() {
        Notepad pad(settings());
        const QString text = manyLines().join('\n');
        pad.setText(text);
        const QVariantList before = pad.lines();
        QCOMPARE(pad.addSheet(), 1);
        pad.setText("Miete = 1\nMiete * 2");
        pad.linesCalculated(true);
        QVERIFY(pad.switchSheet(0));
        QCOMPARE(pad.linesCalculated(true), 0);
        QCOMPARE(pad.lines(), before);
        QVERIFY(pad.switchSheet(1));
        QCOMPARE(pad.linesCalculated(true), 0);
        QCOMPARE(pad.lines().at(1).toMap().value("result").toString(), QString("2"));
    }

    // What a hidden sheet depends on may change meanwhile.
    void hiddenSheetFollowsAnswersAndDays() {
        const QDate day = RateTable::today();
        Notepad pad(settings());
        pad.setText("1,234\ntoday + 1 day");
        QCOMPARE(pad.lines().at(0).toMap().value("state").toString(), QString("question"));
        pad.addSheet();
        pad.setText("2,345");
        pad.answer(0, "comma3", "decimal", true);
        QCOMPARE(pad.lines().at(0).toMap().value("result").toString(), QString("2.345"));
        RateTable::setToday(day.addDays(1));
        pad.switchSheet(0);
        const QVariantList lines = pad.lines();
        RateTable::setToday(day);
        QCOMPARE(lines.at(0).toMap().value("result").toString(), QString("1.234"));
        QCOMPARE(lines.at(1).toMap().value("date").toString(), day.addDays(2).toString(Qt::ISODate));
    }

    // Two lines with the same text have a value of their own each.
    void linesWithTheSameTextKeepApart() {
        Notepad pad(settings());
        pad.setText("a = 5\na = 5\na * 2");
        QVERIFY(pad.referenceSlot(0) >= 0);
        QVERIFY(pad.referenceSlot(1) >= 0);
        QVERIFY(pad.referenceSlot(0) != pad.referenceSlot(1));
        QCOMPARE(pad.referenceSlot(2), -1);
        pad.setText("a = 5\na = 7\na * 2");
        QCOMPARE(pad.lines().at(2).toMap().value("result").toString(), QString("14"));
        pad.setText("a = 5\na * 2");
        QCOMPARE(pad.lines().at(1).toMap().value("result").toString(), QString("10"));
    }

    // Slots are given back: typing on and on, or closing sheets, needs no
    // more of them than the lines there are.
    void slotsAreGivenBack() {
        Notepad pad(settings());
        int most = 0;
        for (int i = 0; i < 200; ++i) {
            pad.setText(QString("a = %1\nb = a * 2\nb + 1").arg(i));
            if (i == 20)
                most = qMax(pad.referenceSlot(0), pad.referenceSlot(1));
            QCOMPARE(pad.lines().at(2).toMap().value("result").toString(), QString::number(i * 2 + 1));
        }
        QVERIFY(qMax(pad.referenceSlot(0), pad.referenceSlot(1)) <= most + 2);
        const int held = Qalc::instance().typedFormsHeld();
        for (int i = 0; i < 10; ++i) {
            QCOMPARE(pad.addSheet(), 1);
            pad.setText("c = 5 km\nc * 2");
            QCOMPARE(pad.lines().at(1).toMap().value("result").toString(), QString("10 km"));
            QVERIFY(pad.closeSheet(1));
        }
        QCOMPARE(Qalc::instance().typedFormsHeld(), held);
        // The sheet shown lost nothing by it.
        pad.setText(pad.text() + "\na");
        QCOMPARE(pad.lines().at(3).toMap().value("result").toString(), QString("199"));
    }

    // Any series of edits comes to what the text alone comes to.
    void randomEditsEqualAFreshNotepad_data() {
        QTest::addColumn<int>("seed");
        for (int seed = 1; seed <= 4; ++seed)
            QTest::newRow(qPrintable(QString::number(seed))) << seed;
    }

    void randomEditsEqualAFreshNotepad() {
        QFETCH(int, seed);
        const QStringList pool{"a = 5", "a = 7 €", "b = a * 2", "a + b", "Summe", "Mittel", "+ 20 %", "× 3", "prev * 2",
                               "", "", "", "note", "Rabatt = 15 %", "200 - Rabatt", "h = 8", "h * 2", "c = 5 km",
                               "c in m", "d = today + 3 days", "d + 1 week", "1.234 + 1", "5 +", "t = 20 °C",
                               "t + 5 K", "4 € + 1", "e1 = 1/0", "e1 + 1", "Summe = 9", "g = 100 $", "g + 50 ct"};
        QRandomGenerator random{quint32(seed)};
        Notepad pad(settings());
        QList<QStringList> sheets{{QString()}, {QString()}};
        pad.addSheet();
        int shown = 1;
        for (int step = 0; step < 250; ++step) {
            QStringList &lines = sheets[shown];
            const int at = int(random.bounded(quint32(lines.size())));
            const QString line = pool.at(int(random.bounded(quint32(pool.size()))));
            switch (random.bounded(8)) {
            case 0:
            case 1:
            case 2:
                lines.insert(at, line);
                break;
            case 3:
                lines[at] = line;
                break;
            case 4:
                lines.insert(at, lines.at(at));
                break;
            case 5:
                lines.move(at, int(random.bounded(quint32(lines.size()))));
                break;
            case 6:
                if (lines.size() > 1)
                    lines.removeAt(at);
                while (lines.size() > 16)
                    lines.removeLast();
                break;
            default:
                shown = 1 - shown;
                QVERIFY(pad.switchSheet(shown));
            }
            const QString text = sheets.at(shown).join('\n');
            pad.edit(text, int(random.bounded(quint32(text.size() + 1))));
            if (step % 5 == 0) {
                Notepad fresh(settings());
                fresh.setText(text);
                const QString wrong = difference(pad, fresh);
                QVERIFY2(wrong.isEmpty(), qPrintable(wrong));
            }
        }
    }
};

CALC_TEST(ReuseTests)
#include "test_reuse.moc"
