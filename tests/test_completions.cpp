#include <QTemporaryDir>
#include <QtTest>

#include "freetext.h"
#include "notepad.h"
#include "qalc.h"
#include "testregistry.h"

// G157: the suggestions under the cursor while a word is typed in the
// notepad (Notepad::completions). The lookup only reads the text; it never
// calculates and never changes the notepad.
class CompletionTests : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;

    // The suggestions with the cursor at the end of text.
    QVariantMap at(Notepad &pad, const QString &text) {
        pad.setText(text);
        return pad.completions(int(text.size()));
    }
    static QStringList texts(const QVariantMap &c) {
        QStringList out;
        for (const QVariant &item : c.value("items").toList())
            out << item.toMap().value("text").toString();
        return out;
    }
    static QStringList kinds(const QVariantMap &c) {
        QStringList out;
        for (const QVariant &item : c.value("items").toList())
            out << item.toMap().value("kind").toString();
        return out;
    }

private slots:
    void initTestCase() {
        QVERIFY(m_dir.isValid());
        Qalc::instance().loadRates(m_dir.filePath("qalculate"), {});
    }

    // The names of the sheet come first, as they were typed.
    void namesFirst() {
        Notepad pad(m_dir.filePath("none.json"));
        const QVariantMap c = at(pad, "Miete = 850\nMiezen = 3\n5 + Mi");
        const QStringList t = texts(c);
        QVERIFY2(t.size() >= 3, qPrintable(t.join('|')));
        QCOMPARE(t.mid(0, 2), QStringList({"Miete", "Miezen"}));
        QCOMPARE(kinds(c).mid(0, 2), QStringList({"name", "name"}));
        QCOMPARE(kinds(c).at(2), QString("unit"));
        QCOMPARE(c.value("prefix").toString(), QString("Mi"));
        QCOMPARE(c.value("start").toInt(), int(QString("Miete = 850\nMiezen = 3\n5 + ").size()));
    }

    // Names are found by any case and keep their spelling; a name
    // defined in the line being typed is not offered.
    void namesKeepTheirSpelling() {
        Notepad pad(m_dir.filePath("none.json"));
        QCOMPARE(texts(at(pad, "Miete = 850\n2 × mie")), QStringList({"Miete"}));
        QCOMPARE(texts(at(pad, "Miete = 850\nMIET")), QStringList({"Miete"}));
        QCOMPARE(texts(at(pad, "Kosten = 5 + Kos")), QStringList());
    }

    // Behind a number, ")", "%", a unit, a conversion word or "pro" the
    // units come first.
    void unitsAfterAnAmount() {
        Notepad pad(m_dir.filePath("none.json"));
        QVariantMap c = at(pad, "Kilowert = 3\n5 Kilom");
        QCOMPARE(texts(c), QStringList({"Kilometer", "kilometers"}));
        QCOMPARE(kinds(c), QStringList({"unit", "unit"}));
        c = at(pad, "Meins = 3\n5 km in Mei");
        QCOMPARE(texts(c), QStringList({"Meilen", "Meile", "Meins"}));
        QCOMPARE(kinds(c), QStringList({"unit", "unit", "name"}));
        c = at(pad, "Stundenlohn = 20\n100 km pro Stu");
        QCOMPARE(texts(c).mid(0, 2), QStringList({"Stunden", "Stunde"}));
        c = at(pad, "(2 + 3) Stu");
        QCOMPARE(texts(c).first(), QString("Stunden"));
        c = at(pad, "20 % Mi");
        QCOMPARE(kinds(c).first(), QString("unit"));
        c = at(pad, "5 Kilometer to mile");
        QCOMPARE(texts(c).first(), QString("miles"));
        c = at(pad, "5 € Ce");
        QCOMPARE(texts(c).first(), QString("Cent"));
    }

    // At the start of the calculation, behind an operator or "(" the names
    // and functions come first.
    void namesAndFunctionsAfterAnOperator() {
        Notepad pad(m_dir.filePath("none.json"));
        QVariantMap c = at(pad, "sinus = 2\n3 + (si");
        QCOMPARE(texts(c).first(), QString("sinus"));
        QCOMPARE(kinds(c).at(1), QString("function"));
        QVERIFY2(texts(c).contains("sin") && texts(c).contains("sinh"), qPrintable(texts(c).join('|')));
        c = at(pad, "Sekundenzahl = 3\nx = Sek");
        QCOMPARE(texts(c).first(), QString("Sekundenzahl"));
        QCOMPARE(kinds(c).at(1), QString("unit"));
        c = at(pad, "2 × wu");
        QCOMPARE(texts(c), QStringList({"Wurzel aus"}));
        QCOMPARE(kinds(c), QStringList({"function"}));
        c = at(pad, "2 mal Wu");
        QCOMPARE(texts(c), QStringList({"Wurzel aus"}));
    }

    // A lower-case function only for a prefix typed in lower case: a German
    // noun starting with "Si" does not bring up "sin".
    void functionsOnlyInLowerCase() {
        Notepad pad(m_dir.filePath("none.json"));
        QVariantMap c = at(pad, "5 + Si");
        QVERIFY2(!kinds(c).contains("function"), qPrintable(texts(c).join('|')));
        c = at(pad, "5 + sq");
        QCOMPARE(texts(c), QStringList({"sqrt"}));
    }

    // "Summe", "Mittel" and their other forms only where they work: as the
    // whole calculation of a line that names its result. "prev" in any
    // calculation.
    void calcWords() {
        Notepad pad(m_dir.filePath("none.json"));
        QVariantMap c = at(pad, "Mittag = 12\nAlles = Mi");
        QCOMPARE(texts(c).mid(0, 3), QStringList({"Mittag", "Mittel", "Mittelwert"}));
        QCOMPARE(kinds(c).mid(0, 3), QStringList({"name", "word", "word"}));
        c = at(pad, "Gesamtpreis = Su");
        QCOMPARE(texts(c).first(), QString("Summe"));
        c = at(pad, "5 + Su");
        QVERIFY2(!texts(c).contains("Summe"), qPrintable(texts(c).join('|')));
        c = at(pad, "1\n2 × pr");
        QCOMPARE(texts(c).first(), QString("prev"));
        QCOMPARE(kinds(c).first(), QString("word"));
        c = at(pad, "1\n2 × vo");
        QCOMPARE(texts(c).first(), QString("vorher"));
    }

    // At most six suggestions.
    void atMostSix() {
        Notepad pad(m_dir.filePath("none.json"));
        const QVariantMap c = at(pad, "5 Mi");
        QCOMPARE(texts(c).size(), 6);
        QCOMPARE(texts(c).removeDuplicates(), 0);
    }

    // No list in a comment, in a name or label, inside a word, for one
    // letter, and when the only suggestion is what stands there.
    void noList() {
        Notepad pad(m_dir.filePath("none.json"));
        QVERIFY(at(pad, "5 + 3 # 5 Mi").isEmpty());
        QVERIFY(at(pad, "5 + 3 // 5 Ki").isEmpty());
        QVERIFY(at(pad, "5 #Ki").isEmpty());
        QVERIFY(at(pad, "5 K").isEmpty());
        QVERIFY(at(pad, "5 Ä").isEmpty());
        QVERIFY(at(pad, "Miete = 850\nMiete").isEmpty());
        QVERIFY(at(pad, "Miete = 850\n2 × miete").isEmpty());
        QVERIFY(at(pad, "5 Kilometer").size() > 0); // more than the word itself
        pad.setText("5 Kilometer");
        QVERIFY(pad.completions(4).isEmpty());   // inside the word
        QVERIFY(pad.completions(-3).isEmpty());
        QVERIFY(pad.completions(500).isEmpty());
        pad.setText("Mi = 850");
        QVERIFY(pad.completions(2).isEmpty());   // the name being defined
        pad.setText("Kilometer: 5");
        QVERIFY(pad.completions(9).isEmpty());   // the label
        QVERIFY(at(pad, "").isEmpty());
    }

    // A note (a line without a digit, an operator or "=") gets no list;
    // only its first word, while it is the whole line, gets the names of
    // the sheet.
    void notesGetNoList() {
        Notepad pad(m_dir.filePath("none.json"));
        QVERIFY(at(pad, "Groceries").isEmpty());
        QVERIFY(at(pad, "Gr").isEmpty());
        QVERIFY(at(pad, "Mi").isEmpty());
        QVERIFY(at(pad, "Einkaufen mit Mi").isEmpty());
        QVERIFY(at(pad, "Su").isEmpty());
        QVERIFY(at(pad, "Rent: Ki").isEmpty());
        QCOMPARE(texts(at(pad, "Miete = 850\nMi")), QStringList({"Miete"}));
        QCOMPARE(kinds(at(pad, "Miete = 850\nMi")), QStringList({"name"}));
        QVERIFY(at(pad, "Miete = 850\nEinkauf Mi").isEmpty());
        // With a number, an operator or a name the line is a calculation.
        QVERIFY(!at(pad, "Strom 5 Ki").isEmpty());
        QVERIFY(!at(pad, "Strom + Ki").isEmpty());
        QVERIFY(!at(pad, "Strom = Ki").isEmpty());
        // A number later in the line counts as well.
        pad.setText("Mi 5");
        QCOMPARE(pad.completions(2).value("prefix").toString(), QString("Mi"));
    }

    // A word glued to a number ("5Ki") is completed from its first letter.
    void wordAfterDigits() {
        Notepad pad(m_dir.filePath("none.json"));
        const QVariantMap c = at(pad, "5Kilom");
        QCOMPARE(c.value("start").toInt(), 1);
        QCOMPARE(c.value("prefix").toString(), QString("Kilom"));
        QCOMPARE(texts(c).first(), QString("Kilometer"));
    }

    // completions() is a lookup only: the text and the results stay.
    void changesNothing() {
        Notepad pad(m_dir.filePath("none.json"));
        pad.setText("Miete = 850\n5 + Mi");
        const QVariantList before = pad.lines();
        QSignalSpy changed(&pad, &Notepad::linesChanged);
        QVERIFY(!pad.completions(int(pad.text().size())).isEmpty());
        QCOMPARE(pad.text(), QString("Miete = 850\n5 + Mi"));
        QCOMPARE(pad.lines(), before);
        QCOMPARE(changed.count(), 0);
    }

    // calc reads every word it suggests: a unit or currency behind a
    // number, a function in front of one, and its own words in the lines
    // where they work.
    void everySuggestedWordIsRead() {
        const QVariantList words = Notepad::completionWords();
        QVERIFY(words.size() > 50);
        QSet<QString> seen;
        for (const QVariant &v : words) {
            const QString word = v.toMap().value("text").toString();
            const QString kind = v.toMap().value("kind").toString();
            QVERIFY2(!seen.contains(word.toLower()), qPrintable(word + " twice"));
            seen.insert(word.toLower());
            // No abbreviations: too short to be worth a list.
            QVERIFY2(word.size() >= 3, qPrintable(word));
            QString line;
            if (kind == "unit")
                line = "5 " + word;
            else if (kind == "function")
                line = word.endsWith(" aus") ? word + " 16" : word + "(16)";
            else if (kind == "form")
                line = "3 als " + word;
            else
                QCOMPARE(kind, QString("word"));
            if (!line.isEmpty()) {
                const FreeText::Translation t = FreeText::translate(line);
                // This test has no exchange rates: a currency calc reads is
                // named as the one without a rate (currency), not unknown.
                QVERIFY2(t.unknownWord.isEmpty() || (t.currency && t.unknownWord == word),
                         qPrintable(line + ": " + t.unknownWord));
                QVERIFY2(t.questions.isEmpty(), qPrintable(line + " asks"));
                QVERIFY2(!t.partial, qPrintable(line + " is partial"));
                QVERIFY2(!t.english.isEmpty(), qPrintable(line));
                continue;
            }
            Notepad pad(m_dir.filePath("none.json"));
            const bool previous = word == "prev" || word == "vorher";
            pad.setText(previous ? "4\n" + word + " × 2" : "4\n6\n" + word);
            const QVariantMap last = pad.lines().constLast().toMap();
            QVERIFY2(last.value("state").toString() == "ok",
                     qPrintable(word + ": " + last.value("state").toString() + " " + last.value("message").toString()));
            QCOMPARE(last.value("result").toString(), QString(previous ? "8" : word.startsWith("Su") || word == "total"
                                                                                     || word.contains("esamt") ? "10" : "5"));
        }
        // The ways to show a result (G156) are among them.
        for (const char *w : {"fraction", "Bruch", "hexadecimal", "hexadezimal", "binary", "binär", "duration", "Dauer"})
            QVERIFY2(seen.contains(QString::fromUtf8(w).toLower()), w);
    }

    // "as fraction", "als Dauer", "in hexadezimal" (G156): offered where
    // they work, as the target of a conversion, and nowhere else.
    void formsAfterAConversionWord() {
        Notepad pad(m_dir.filePath("none.json"));
        QCOMPARE(texts(at(pad, "0,75 als Br")), QStringList({"Bruch"}));
        QCOMPARE(kinds(at(pad, "0,75 als Br")), QStringList({"form"}));
        // Behind "as" the ways to show it first, then the units ("Franken").
        QCOMPARE(texts(at(pad, "0,75 as fr")), QStringList({"fraction", "Franken"}));
        QCOMPARE(texts(at(pad, "255 in hex")), QStringList({"hexadezimal", "hexadecimal"}));
        QCOMPARE(texts(at(pad, "5 in bin")), QStringList({"binär", "binary"}));
        QVERIFY(texts(at(pad, "1,5 h als Da")).contains("Dauer"));
        // Behind "as" and "als" the ways to show a result come first, behind
        // "in" the units ("1,5 h in Da" is rather "days").
        QCOMPARE(texts(at(pad, "1,5 h als Da")).constFirst(), QString("Dauer"));
        QCOMPARE(texts(at(pad, "90 min as du")).constFirst(), QString("duration"));
        QCOMPARE(texts(at(pad, "1,5 h in Da")).constFirst(), QString("days"));
        QVERIFY(texts(at(pad, "90 min to du")).contains("duration"));
        // Units still come first behind a conversion word.
        const QStringList target = texts(at(pad, "5 km in Me"));
        QVERIFY2(target.value(0) == "Meter", qPrintable(target.join('|')));
        // Not behind a number, an operator or at the start.
        QVERIFY(!texts(at(pad, "5 Br")).contains("Bruch"));
        QVERIFY(!texts(at(pad, "5 + Da")).contains("Dauer"));
        QVERIFY(!texts(at(pad, "x = fr")).contains("fraction"));
        QVERIFY(!texts(at(pad, "5 pro Da")).contains("Dauer"));
    }
};

CALC_TEST(CompletionTests)
#include "test_completions.moc"
