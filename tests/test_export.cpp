#include <QtTest>

#include <QFile>
#include <QTemporaryDir>
#include <QUrl>

#include "notepad.h"
#include "notepadexport.h"
#include "testregistry.h"

// G160: a notepad with its results as text, Markdown or CSV. Only a finished
// result is exported; a line the window shows no number for has none in the
// file either.
class ExportTests : public QObject {
    Q_OBJECT

    using Row = NotepadExport::Row;
    using Format = NotepadExport::Format;

private slots:
    void formatByName() {
        QCOMPARE(NotepadExport::formatOf("text"), Format::Text);
        QCOMPARE(NotepadExport::formatOf("markdown"), Format::Markdown);
        QCOMPARE(NotepadExport::formatOf("Markdown"), Format::Markdown);
        QCOMPARE(NotepadExport::formatOf("csv"), Format::Csv);
        QCOMPARE(NotepadExport::formatOf(""), Format::Text);
        QCOMPARE(NotepadExport::formatOf("pdf"), Format::Text);
    }

    void formatByFileName() {
        QCOMPARE(NotepadExport::formatForFile("rent.md"), Format::Markdown);
        QCOMPARE(NotepadExport::formatForFile("RENT.MARKDOWN"), Format::Markdown);
        QCOMPARE(NotepadExport::formatForFile("rent.csv"), Format::Csv);
        QCOMPARE(NotepadExport::formatForFile("rent.txt"), Format::Text);
        QCOMPARE(NotepadExport::formatForFile("rent"), Format::Text);
        QCOMPARE(NotepadExport::formatForFile("rent.csv.bak"), Format::Text);
    }

    void textHasTwoColumns() {
        const QList<Row> rows = {{"Rent = 850", "850", ""}, {"# a note", "", ""}, {"", "", ""}, {"Rent × 12", "10,200", ""}};
        QCOMPARE(NotepadExport::render(rows, Format::Text),
                 QString("Rent = 850  850\n# a note\n\nRent × 12   10,200\n"));
    }

    void textWithoutAnyResult() {
        QCOMPARE(NotepadExport::render({{"Groceries", "", ""}, {"milk", "", ""}}, Format::Text),
                 QString("Groceries\nmilk\n"));
        QCOMPARE(NotepadExport::render({}, Format::Text), QString());
    }

    // A very long line does not push every result off the page.
    void textColumnHasALimit() {
        const QString longLine = QString(200, QLatin1Char('1')) + " + 1";
        const QString out = NotepadExport::render({{"1 + 1", "2", ""}, {longLine, "x", ""}}, Format::Text);
        const QStringList lines = out.split('\n');
        QCOMPARE(lines.at(0), QString("1 + 1").leftJustified(60) + "  2");
        QCOMPARE(lines.at(1), longLine + "  x");
    }

    void textShowsNotes() {
        QCOMPARE(NotepadExport::render({{"100 € in $", "125 $", "ECB rates of Nov 11, 2026"}}, Format::Text),
                 QString("100 € in $  125 $  (ECB rates of Nov 11, 2026)\n"));
    }

    void markdownIsATable() {
        const QList<Row> rows = {{"Rent = 850", "850", ""}, {"", "", ""}, {"2*3*4", "24", ""}};
        QCOMPARE(NotepadExport::render(rows, Format::Markdown),
                 QString("| Line | Result |\n| --- | ---: |\n| `Rent = 850` | 850 |\n|  |  |\n| `2*3*4` | 24 |\n"));
    }

    // Nothing typed can break the table or turn into formatting.
    void markdownEscapes() {
        const QList<Row> rows = {{"a | b", "1", ""}, {"tick ` here", "2", ""}, {"`start", "3", ""}, {"x", "5 kg*m", "see [1] <b>"}};
        const QString out = NotepadExport::render(rows, Format::Markdown);
        const QStringList lines = out.split('\n');
        QCOMPARE(lines.at(0), QString("| Line | Result | Note |"));
        QCOMPARE(lines.at(1), QString("| --- | ---: | --- |"));
        QCOMPARE(lines.at(2), QString("| `a \\| b` | 1 |  |"));
        QCOMPARE(lines.at(3), QString("| ``tick ` here`` | 2 |  |"));
        QCOMPARE(lines.at(4), QString("| `` `start `` | 3 |  |"));
        QCOMPARE(lines.at(5), QString("| `x` | 5 kg\\*m | see \\[1\\] \\<b\\> |"));
    }

    void csvFollowsRfc4180() {
        const QList<Row> rows = {{"Rent = 850", "850", ""}, {"a, b", "10,200", ""}, {"say \"hi\"", "", ""}, {"", "", ""}, {" lead", "1", ""}};
        QCOMPARE(NotepadExport::render(rows, Format::Csv),
                 QString("Line,Result\r\nRent = 850,850\r\n\"a, b\",\"10,200\"\r\n\"say \"\"hi\"\"\",\r\n,\r\n\" lead\",1\r\n"));
    }

    // A spreadsheet runs a cell that starts with one of these as a formula.
    void csvNeverStartsAFormula_data() {
        QTest::addColumn<QString>("line");
        QTest::addColumn<QString>("field");
        QTest::newRow("plus") << "+ 20 %" << "'+ 20 %";
        QTest::newRow("minus") << "-5" << "'-5";
        QTest::newRow("equals") << "=1+1" << "'=1+1";
        QTest::newRow("at") << "@SUM(1)" << "'@SUM(1)";
        QTest::newRow("tab") << "\t=1" << "'\t=1";
        QTest::newRow("with a comma") << "=1,5+1" << "\"'=1,5+1\"";
        QTest::newRow("calc's minus sign is no formula") << "−5" << "−5";
        QTest::newRow("a digit") << "5 - 3" << "5 - 3";
    }
    void csvNeverStartsAFormula() {
        QFETCH(QString, line);
        QFETCH(QString, field);
        QCOMPARE(NotepadExport::render({{line, "", ""}}, Format::Csv), "Line,Result\r\n" + field + ",\r\n");
    }

    void csvHasANoteColumnWhenNeeded() {
        QCOMPARE(NotepadExport::render({{"100 € in $", "125 $", "ECB rates of Nov 11, 2026"}, {"1 + 1", "2", ""}}, Format::Csv),
                 QString("Line,Result,Note\r\n100 € in $,125 $,\"ECB rates of Nov 11, 2026\"\r\n1 + 1,2,\r\n"));
    }

    // Straight from a notepad: only finished results, never a number the
    // window does not show.
    void onlyFinishedResults() {
        QTemporaryDir dir;
        Notepad pad(dir.filePath("settings.json"));
        pad.setText("Rent = 850\nRent × 12\n# comment\nGroceries\n\n5 +\n5 / 0\nhallo 5\n1,000\n\n\n");
        QCOMPARE(pad.lines().at(5).toMap().value("state").toString(), QString("partial"));
        QCOMPARE(pad.lines().at(6).toMap().value("state").toString(), QString("error"));
        QCOMPARE(pad.lines().at(8).toMap().value("state").toString(), QString("question"));
        QCOMPARE(pad.exportText("text"),
                 QString("Rent = 850  850\nRent × 12   10,200\n# comment\nGroceries\n\n5 +\n5 / 0\nhallo 5\n1,000\n"));
        QCOMPARE(pad.exportText("csv"),
                 QString("Line,Result\r\nRent = 850,850\r\nRent × 12,\"10,200\"\r\n# comment,\r\nGroceries,\r\n,\r\n5 +,\r\n"
                         "5 / 0,\r\nhallo 5,\r\n\"1,000\",\r\n"));
        QVERIFY(pad.exportText("markdown").startsWith("| Line | Result |\n| --- | ---: |\n| `Rent = 850` | 850 |\n"));
    }

    void emptyNotepad() {
        QTemporaryDir dir;
        Notepad pad(dir.filePath("settings.json"));
        QCOMPARE(pad.exportText("text"), QString());
        QCOMPARE(pad.exportText("csv"), QString("Line,Result\r\n"));
    }

    // Saved as UTF-8, in the format the file's name asks for.
    void savesByFileName() {
        QTemporaryDir dir;
        Notepad pad(dir.filePath("settings.json"));
        pad.setText("Preis = 5 €\nPreis × 3");
        const struct {
            const char *name;
            const char *format;
        } cases[] = {{"notes.txt", "text"}, {"notes.md", "markdown"}, {"notes.csv", "csv"}, {"notes", "text"}};
        for (const auto &c : cases) {
            const QString path = dir.filePath(c.name);
            QCOMPARE(pad.saveExport(QUrl::fromLocalFile(path)), QString());
            QFile file(path);
            QVERIFY(file.open(QIODevice::ReadOnly));
            QCOMPARE(QString::fromUtf8(file.readAll()), pad.exportText(c.format));
        }
        QFile csv(dir.filePath("notes.csv"));
        QVERIFY(csv.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(csv.readAll()), QString("Line,Result\r\nPreis = 5 €,5 €\r\nPreis × 3,15 €\r\n"));
    }

    // A file that cannot be written says so and leaves nothing half-written.
    void unwritableFileSaysWhy() {
        QTemporaryDir dir;
        Notepad pad(dir.filePath("settings.json"));
        pad.setText("1 + 1");
        const QString missing = dir.filePath("no/such/folder/notes.txt");
        const QString error = pad.saveExport(QUrl::fromLocalFile(missing));
        QVERIFY2(error.startsWith("Could not save “notes.txt”"), qPrintable(error));
        QVERIFY(!QFile::exists(missing));
        // Not a local file: nothing calc writes to.
        QVERIFY(!pad.saveExport(QUrl("https://example.org/notes.txt")).isEmpty());
        QVERIFY(!pad.saveExport(QUrl()).isEmpty());
    }

    // Saving again replaces the file whole.
    void savingAgainReplaces() {
        QTemporaryDir dir;
        Notepad pad(dir.filePath("settings.json"));
        const QUrl url = QUrl::fromLocalFile(dir.filePath("notes.txt"));
        pad.setText("1 + 1\n2 + 2\n3 + 3");
        QCOMPARE(pad.saveExport(url), QString());
        pad.setText("9");
        QCOMPARE(pad.saveExport(url), QString());
        QFile file(url.toLocalFile());
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(file.readAll()), QString("9  9\n"));
    }
};

CALC_TEST(ExportTests)
#include "test_export.moc"
