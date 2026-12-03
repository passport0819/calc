#include <QtTest>

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>

#include "calcengine.h"
#include "converter.h"
#include "datecalc.h"
#include "finance.h"
#include "modesheets.h"
#include "programmer.h"
#include "sheetlist.h"
#include "testregistry.h"

// 0.12.0 (G210 to G213): the tabs of Simple, Scientific, Programmer, Date
// and Finance, and the converter's list. A tab is a list of finished
// calculations; "Copy with results", "Save as …" and "Save all sheets as …"
// write it as the notepad's sheets are written.
class SheetListTests : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;

    static QString readFile(const QString &path) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
            return QStringLiteral("<cannot read %1>").arg(path);
        return QString::fromUtf8(file.readAll());
    }

    static QStringList titles(const SheetList &list) { return list.sheets(); }
    static QString expressionAt(const SheetList &list, int i) {
        return list.entries().value(i).toMap().value("expression").toString();
    }

private slots:
    void initTestCase() { QVERIFY(m_dir.isValid()); }

    void startsWithOneEmptySheet() {
        SheetList list("simple");
        QCOMPARE(titles(list), QStringList{"Sheet 1"});
        QCOMPARE(list.currentSheet(), 0);
        QVERIFY(list.entries().isEmpty());
        QVERIFY(list.tabs());
        QVERIFY(list.sheetIsEmpty(0));
        QVERIFY(!list.sheetIsEmpty(1));
        QVERIFY(!list.canReopenSheet());
    }

    void addRenameSwitchAndLimit() {
        SheetList list("scientific");
        QSignalSpy state(&list, &SheetList::stateChanged);
        QCOMPARE(list.addSheet(), 1);
        QCOMPARE(titles(list), (QStringList{"Sheet 1", "Sheet 2"}));
        QCOMPARE(list.currentSheet(), 1);
        QVERIFY(list.renameSheet(0, "  Rent \n  and  bills "));
        QCOMPARE(list.sheets().at(0), QString("Rent and bills"));
        QVERIFY(!list.renameSheet(0, "   "));
        QCOMPARE(list.sheets().at(0), QString("Rent and bills"));
        QVERIFY(list.renameSheet(1, QString(60, 'x')));
        QCOMPARE(list.sheets().at(1).size(), SheetList::MaxTitleLength);
        // The smallest free number.
        QVERIFY(list.renameSheet(0, "Sheet 3"));
        QCOMPARE(list.addSheet(), 2);
        QCOMPARE(list.sheets().at(2), QString("Sheet 1"));
        QVERIFY(list.switchSheet(0));
        QVERIFY(!list.switchSheet(0));
        QVERIFY(!list.switchSheet(7));
        QCOMPARE(list.currentSheet(), 0);
        while (list.sheets().size() < SheetList::MaxSheets)
            QVERIFY(list.addSheet() >= 0);
        QCOMPARE(list.addSheet(), -1);
        QCOMPARE(list.sheets().size(), 20);
        QVERIFY(state.count() > 0);
    }

    void entriesBelongToTheirSheet() {
        SheetList list("simple");
        QVERIFY(list.addEntry("2 + 3 =", "5"));
        // The same twice in a row is kept once; again after another is fine.
        QVERIFY(!list.addEntry("2 + 3 =", "5"));
        QVERIFY(list.addEntry("5 + 3", "8"));
        QVERIFY(list.addEntry("2 + 3", "5"));
        QVERIFY(!list.addEntry("", "5"));
        QVERIFY(!list.addEntry("4", ""));
        QCOMPARE(list.entries().size(), 3);
        // The "=" of the expression line is not part of the calculation.
        QCOMPARE(expressionAt(list, 0), QString("2 + 3"));
        QCOMPARE(list.entryText(0), QString("2 + 3 = 5"));
        QCOMPARE(list.entryText(1), QString("5 + 3 = 8"));
        QVERIFY(!list.sheetIsEmpty(0));
        list.addSheet();
        QVERIFY(list.entries().isEmpty());
        QVERIFY(list.addEntry("1 + 1", "2"));
        list.switchSheet(0);
        QCOMPARE(list.entries().size(), 3);
        QVERIFY(list.removeEntry(1));
        QCOMPARE(list.entryText(1), QString("2 + 3 = 5"));
        QVERIFY(!list.removeEntry(5));
        list.clearEntries();
        QVERIFY(list.entries().isEmpty());
        list.switchSheet(1);
        QCOMPARE(list.entryText(0), QString("1 + 1 = 2"));
    }

    void oldestEntriesGoFirst() {
        SheetList list("simple");
        for (int i = 0; i < SheetList::MaxEntries + 5; ++i)
            list.addEntry(QStringLiteral("%1 + 0").arg(i), QString::number(i));
        QCOMPARE(list.entries().size(), SheetList::MaxEntries);
        QCOMPARE(expressionAt(list, 0), QString("5 + 0"));
        SheetList converter("converter");
        QVERIFY(!converter.tabs());
        QCOMPARE(converter.addSheet(), -1);
        for (int i = 0; i < 60; ++i)
            converter.addEntry(QStringLiteral("%1 km").arg(i), QStringLiteral("%1 mi").arg(i));
        QCOMPARE(converter.entries().size(), SheetList::MaxConversions);
        QCOMPARE(expressionAt(converter, 0), QString("10 km"));
        QCOMPARE(converter.entryText(0), QString("10 km = 10 mi"));
    }

    void closeAndReopen() {
        SheetList list("programmer");
        QVERIFY(!list.closeSheet(0)); // the last one stays
        list.addEntry("5 + 3", "8", "DEC");
        list.renameSheet(0, "Bits");
        list.addSheet();            // "Sheet 1" is free again: empty
        list.addSheet();            // Sheet 2
        list.addEntry("F + 1", "10", "HEX");
        QVERIFY(list.closeSheet(1)); // empty: nothing kept
        QVERIFY(!list.canReopenSheet());
        QCOMPARE(list.currentSheet(), 1);
        QVERIFY(list.closeSheet(1)); // the one shown, at the end: the one before
        QCOMPARE(list.currentSheet(), 0);
        QCOMPARE(titles(list), QStringList{"Bits"});
        QVERIFY(list.canReopenSheet());
        QCOMPARE(list.reopenSheet(), 1);
        QCOMPARE(titles(list), (QStringList{"Bits", "Sheet 2"}));
        QCOMPARE(list.entryText(0), QString("F + 1 = 10"));
        QCOMPARE(list.entries().value(0).toMap().value("note").toString(), QString("HEX"));
        QCOMPARE(list.reopenSheet(), -1);
        // Closing one before the one shown keeps the one shown.
        QVERIFY(list.closeSheet(0));
        QCOMPARE(list.currentSheet(), 0);
        QCOMPARE(titles(list), QStringList{"Sheet 2"});
    }

    void textMarkdownAndCsv() {
        SheetList list("programmer");
        list.addEntry("5 + 3 =", "8", "DEC");
        list.addEntry("-1 | 4", "-1", "DEC");
        list.addEntry("A | B", "B", "HEX");
        QCOMPARE(list.exportText("text"),
                 QString("5 + 3   8  (DEC)\n-1 | 4  -1  (DEC)\nA | B   B  (HEX)\n"));
        QCOMPARE(list.exportText("markdown"),
                 QString("| Calculation | Result | Note |\n| --- | ---: | --- |\n"
                         "| `5 + 3` | 8 | DEC |\n| `-1 \\| 4` | -1 | DEC |\n| `A \\| B` | B | HEX |\n"));
        // A spreadsheet runs nothing: "-1 | 4" gets an apostrophe.
        QCOMPARE(list.exportText("csv"),
                 QString("Calculation,Result,Note\r\n5 + 3,8,DEC\r\n'-1 | 4,'-1,DEC\r\nA | B,B,HEX\r\n"));
        SheetList plain("simple");
        plain.addEntry("2 + 3", "5");
        QCOMPARE(plain.exportText("csv"), QString("Calculation,Result\r\n2 + 3,5\r\n"));
        QCOMPARE(plain.exportText("markdown"), QString("| Calculation | Result |\n| --- | ---: |\n| `2 + 3` | 5 |\n"));
    }

    void savesFilesWholeAndAllSheets() {
        SheetList list("simple");
        list.renameSheet(0, "Rent*");
        list.addEntry("850 × 12", "10,200");
        list.addSheet(); // empty: not in the file of all sheets
        list.addSheet();
        list.addEntry("1 + 1", "2");
        const QString csv = m_dir.filePath("list.csv");
        QCOMPARE(list.saveExport(QUrl::fromLocalFile(csv)), QString());
        QCOMPARE(readFile(csv), QString("Calculation,Result\r\n1 + 1,2\r\n"));
        QVERIFY(list.fileExists(QUrl::fromLocalFile(csv)));
        QVERIFY(!list.fileExists(QUrl::fromLocalFile(m_dir.filePath("none.csv"))));
        const QString md = m_dir.filePath("all.md");
        QCOMPARE(list.saveAllExport(QUrl::fromLocalFile(md)), QString());
        QCOMPARE(readFile(md), QString("## Rent\\*\n\n| Calculation | Result |\n| --- | ---: |\n| `850 × 12` | 10,200 |\n"
                                       "\n## Sheet 2\n\n| Calculation | Result |\n| --- | ---: |\n| `1 + 1` | 2 |\n"));
        QVERIFY(!list.saveExport(QUrl("https://example.org/x.txt")).isEmpty());
        QVERIFY(list.saveExport(QUrl::fromLocalFile(m_dir.filePath("no/such/folder/x.txt"))).startsWith("Could not save"));
    }

    void stateRoundTripAndLenientReading() {
        SheetList list("finance");
        list.renameSheet(0, "House");
        list.addEntry("Loan payment: Loan amount 200000", "Monthly payment 1,000.00", "Total paid 300,000.00");
        list.addSheet();
        list.setWithPlans(true);
        const QJsonObject state = list.saveState();
        SheetList back("finance");
        back.restoreState(state);
        QCOMPARE(back.sheets(), list.sheets());
        QCOMPARE(back.currentSheet(), 1);
        QVERIFY(back.withPlans());
        back.switchSheet(0);
        QCOMPARE(back.entryText(0), QString("Loan payment: Loan amount 200000 = Monthly payment 1,000.00"));

        SheetList lenient("simple");
        lenient.restoreState(QJsonDocument::fromJson(R"({"sheets": [7, {"title": "", "entries": [3, {"expression": "1 + 1", "result": "2"}, {"expression": "", "result": "4"}]},
                                                       {"title": "Two"}], "current": 9})").object());
        QCOMPARE(lenient.sheets(), (QStringList{"Sheet 1", "Two"}));
        QCOMPARE(lenient.currentSheet(), 1);
        lenient.switchSheet(0);
        QCOMPARE(lenient.entries().size(), 1);
        SheetList empty("simple");
        empty.restoreState(QJsonObject{{"sheets", QJsonArray{}}});
        QCOMPARE(empty.sheets(), QStringList{"Sheet 1"});
    }

    // Simple's and Scientific's "=" go into the tab shown of that mode, a
    // notepad line into neither; Programmer's with its number base.
    void keypadCalculationsGoIntoTheirMode() {
        CalcEngine calc;
        ProgrammerEngine programmer;
        DateCalc date;
        Finance finance;
        Converter converter(m_dir.filePath("rates"), QUrl::fromLocalFile(m_dir.filePath("none.json")),
                            QUrl::fromLocalFile(m_dir.filePath("none-market.json")), QString());
        ModeSheets sheets(&calc, &programmer, &date, &finance, &converter);
        for (const QString &key : {"2", "+", "3", "="})
            calc.press(key);
        QCOMPARE(sheets.simple()->entryText(0), QString("2 + 3 = 5"));
        QVERIFY(sheets.scientific()->entries().isEmpty());
        calc.setScientific(true);
        for (const QString &key : {"2", "+", "3", "*", "4", "="})
            calc.press(key);
        QCOMPARE(sheets.scientific()->entryText(0), QString("2 + 3 × 4 = 14"));
        QCOMPARE(sheets.simple()->entries().size(), 1);
        calc.addNotepadEntry("Rent * 12", "10,200", "10200");
        QCOMPARE(sheets.simple()->entries().size(), 1);
        QCOMPARE(sheets.scientific()->entries().size(), 1);
        programmer.setRadix(16);
        for (const QString &key : {"F", "+", "1", "="})
            programmer.press(key);
        QCOMPARE(sheets.programmer()->entryText(0), QString("F + 1 = 10"));
        QCOMPARE(sheets.programmer()->entries().value(0).toMap().value("note").toString(), QString("HEX"));
        // PR #5 review: a binary result as the display shows it, padded to
        // whole groups of four.
        programmer.setRadix(2);
        for (const QString &key : {"1", "0", "1", "+", "1", "="})
            programmer.press(key);
        QCOMPARE(programmer.display(), QString("0110"));
        QCOMPARE(sheets.programmer()->entries().value(1).toMap().value("result").toString(), programmer.display());
        QCOMPARE(sheets.forMode("simple"), sheets.simple());
        QCOMPARE(sheets.forMode("converter"), sheets.converter());
        QCOMPARE(sheets.forMode("standard"), nullptr);
        QVERIFY(!sheets.keep("simple"));
    }

    void dateEntries() {
        CalcEngine calc;
        ProgrammerEngine programmer;
        DateCalc date;
        Finance finance;
        Converter converter(m_dir.filePath("rates"), QUrl::fromLocalFile(m_dir.filePath("none.json")),
                            QUrl::fromLocalFile(m_dir.filePath("none-market.json")), QString());
        ModeSheets sheets(&calc, &programmer, &date, &finance, &converter);
        date.setDifferenceMode(true);
        date.setFromDate(QDate(2026, 11, 30));
        date.setToDate(QDate(2026, 12, 24));
        QVERIFY(sheets.keep("date"));
        QVERIFY(!sheets.keep("date"));
        QCOMPARE(sheets.date()->entryText(0),
                 QString("From Monday, November 30, 2026 to Thursday, December 24, 2026 = 3 weeks, 3 days (24 days)"));
        date.setDifferenceMode(false);
        date.setStartDate(QDate(2026, 11, 30));
        date.setYears(1);
        date.setDays(2);
        QVERIFY(sheets.keep("date"));
        QCOMPARE(sheets.date()->entryText(1), QString("Monday, November 30, 2026 + 1 year, 2 days = Thursday, December 2, 2027"));
        date.setSubtract(true);
        date.setYears(0);
        date.setDays(1);
        QVERIFY(sheets.keep("date"));
        QCOMPARE(sheets.date()->entryText(2), QString("Monday, November 30, 2026 − 1 day = Sunday, November 29, 2026"));
    }

    void financeEntriesAndPlans() {
        CalcEngine calc;
        ProgrammerEngine programmer;
        DateCalc date;
        Finance finance;
        Converter converter(m_dir.filePath("rates"), QUrl::fromLocalFile(m_dir.filePath("none.json")),
                            QUrl::fromLocalFile(m_dir.filePath("none-market.json")), QString());
        ModeSheets sheets(&calc, &programmer, &date, &finance, &converter);
        finance.setCalculation(Finance::Loan);
        QVERIFY(!sheets.keep("finance")); // no result yet
        finance.setInput("loan.amount", "12000");
        finance.setInput("loan.rate", "0");
        finance.setInput("loan.years", "2");
        QVERIFY(sheets.keep("finance"));
        SheetList *list = sheets.finance();
        QCOMPARE(list->entryText(0),
                 QString("Loan payment: Loan amount 12000, Annual rate (%) 0, Term (years) 2 = Monthly payment 500.00"));
        const QString note = list->entries().value(0).toMap().value("note").toString();
        QVERIFY2(note.contains("Total paid 12,000.00"), qPrintable(note));
        // Without plans the export is the table alone.
        QVERIFY(!list->exportText("text").contains("Balance"));
        list->setWithPlans(true);
        const QString text = list->exportText("text");
        QVERIFY2(text.contains("Year") && text.contains("Balance") && text.contains("6,000.00"), qPrintable(text));
        const QString md = list->exportText("markdown");
        QVERIFY2(md.contains("\n**1. Loan payment") && md.contains("| Year |"), qPrintable(md));
        const QString csv = list->exportText("csv");
        QVERIFY2(csv.startsWith("Calculation,Result,Note\r\n") && csv.contains("\r\n\r\n\"1. Loan payment") && csv.contains("Year,"),
                 qPrintable(csv));
        // The fields typed later do not change what the entry says.
        finance.setInput("loan.amount", "24000");
        QVERIFY(list->exportText("text").contains("6,000.00"));
        // Compound interest says how often interest is added.
        finance.setCalculation(Finance::Compound);
        finance.setInput("compound.principal", "1000");
        finance.setInput("compound.rate", "5");
        finance.setInput("compound.years", "1");
        finance.setCompounding(3);
        QVERIFY(sheets.keep("finance"));
        QVERIFY2(list->entryText(1).contains("Compounding Monthly"), qPrintable(list->entryText(1)));
        // A restart keeps the inputs, so the plan is there again.
        SheetList back("finance");
        back.restoreState(list->saveState());
        QVERIFY(back.exportText("text").contains("6,000.00"));
    }

    void converterEntries() {
        CalcEngine calc;
        ProgrammerEngine programmer;
        DateCalc date;
        Finance finance;
        Converter converter(m_dir.filePath("rates"), QUrl::fromLocalFile(m_dir.filePath("none.json")),
                            QUrl::fromLocalFile(m_dir.filePath("none-market.json")), QString());
        ModeSheets sheets(&calc, &programmer, &date, &finance, &converter);
        const int length = converter.categories().indexOf("Length");
        QVERIFY(length >= 0);
        converter.setCategory(length);
        const QVariantList units = converter.currentUnits();
        int km = -1, mi = -1;
        for (int i = 0; i < units.size(); ++i) {
            const QString name = units.at(i).toMap().value("name").toString();
            if (name == "Kilometers")
                km = i;
            if (name == "Miles")
                mi = i;
        }
        QVERIFY(km >= 0 && mi >= 0);
        converter.setFromUnit(km);
        converter.setToUnit(mi);
        converter.press("5");
        QVERIFY(sheets.keep("converter"));
        QVERIFY(!sheets.keep("converter"));
        QCOMPARE(sheets.converter()->entryText(0), QString("5 km = %1 mi").arg(converter.toValue()));
        // Typed into the lower field: that one is the calculation.
        converter.setActiveField(1);
        converter.press("1");
        QVERIFY(sheets.keep("converter"));
        QCOMPARE(sheets.converter()->entryText(1), QString("1 mi = %1 km").arg(converter.fromValue()));
    }

    // 0.12.1 (F-012): a kept currency conversion notes "offline" or
    // "outdated" beside the date of its rates, as on screen and in the
    // notepad's export.
    void keptCurrencyConversionSaysOffline() {
        QTemporaryDir dir, shipped;
        QFile xml(shipped.filePath("eurofxref-daily.xml"));
        QVERIFY(xml.open(QIODevice::WriteOnly));
        xml.write("<?xml version=\"1.0\"?><gesmes:Envelope><Cube><Cube time='2026-09-28'>"
                  "<Cube currency='USD' rate='1.1378'/></Cube></Cube></gesmes:Envelope>");
        xml.close();
        CalcEngine calc;
        ProgrammerEngine programmer;
        DateCalc date;
        Finance finance;
        Converter converter(dir.path(), QUrl::fromLocalFile(dir.filePath("unreachable.json")),
                            QUrl::fromLocalFile(dir.filePath("unreachable-market.json")), shipped.path());
        QTRY_VERIFY_WITH_TIMEOUT(!converter.ratesLoading(), 5000);
        ModeSheets sheets(&calc, &programmer, &date, &finance, &converter);
        converter.setCategory(Converter::Currency);
        const QVariantList units = converter.currentUnits();
        int eur = -1, usd = -1;
        for (int i = 0; i < units.size(); ++i) {
            const QString code = units.at(i).toMap().value("abbreviation").toString();
            if (code == "EUR")
                eur = i;
            if (code == "USD")
                usd = i;
        }
        QVERIFY(eur >= 0 && usd >= 0);
        converter.setFromUnit(eur);
        converter.setToUnit(usd);
        converter.press("5");
        QVERIFY(converter.ratesStatus().startsWith("Offline"));
        QVERIFY(sheets.keep("converter"));
        const QString note = sheets.converter()->entries().value(0).toMap().value("note").toString();
        QCOMPARE(note, QString("Updated Sep 28, 2026, offline"));
        QVERIFY(sheets.converter()->exportText("markdown").contains("Updated Sep 28, 2026, offline"));
    }

    void modeSheetsStateRoundTrip() {
        CalcEngine calc;
        ProgrammerEngine programmer;
        DateCalc date;
        Finance finance;
        Converter converter(m_dir.filePath("rates"), QUrl::fromLocalFile(m_dir.filePath("none.json")),
                            QUrl::fromLocalFile(m_dir.filePath("none-market.json")), QString());
        ModeSheets sheets(&calc, &programmer, &date, &finance, &converter);
        QSignalSpy changed(&sheets, &ModeSheets::stateChanged);
        sheets.simple()->addEntry("1 + 1", "2");
        sheets.date()->renameSheet(0, "Holidays");
        sheets.converter()->addEntry("5 km", "3.107 mi");
        QVERIFY(changed.count() >= 3);
        const QJsonObject state = sheets.saveState();
        ModeSheets back(&calc, &programmer, &date, &finance, &converter);
        back.restoreState(state);
        QCOMPARE(back.simple()->entryText(0), QString("1 + 1 = 2"));
        QCOMPARE(back.date()->sheets(), QStringList{"Holidays"});
        QCOMPARE(back.converter()->entryText(0), QString("5 km = 3.107 mi"));
        // Nothing saved yet: every mode has one empty sheet.
        ModeSheets fresh(&calc, &programmer, &date, &finance, &converter);
        fresh.restoreState({});
        QCOMPARE(fresh.finance()->sheets(), QStringList{"Sheet 1"});
    }
};

CALC_TEST(SheetListTests)
#include "test_sheetlist.moc"
