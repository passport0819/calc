#include <QtTest>

#include <QClipboard>
#include <QFileInfo>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QScopeGuard>

#include "testregistry.h"
#include "uiwindow.h"

// 0.12.0, gates G210 to G213: the sheets of Simple, Scientific, Programmer,
// Date calculation and Finance, and the converter's list, in the real QML
// window, offscreen, driven by clicks and keys. A window of its own
// (tests/uiwindow.h), opened in Simple. Every QML warning fails the test
// that caused it.
class SheetUiTests : public UiWindow {
    Q_OBJECT

    static QStringList tabModes() { return {"simple", "scientific", "programmer", "date", "finance"}; }

    SheetList *listOf(const QString &mode) const { return m_sheets->forMode(mode); }

    void doubleClick(QQuickItem *item) {
        QVERIFY(item);
        QTest::mouseDClick(m_window, Qt::LeftButton, Qt::NoModifier,
                           item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint());
        settle();
    }

    // One finished calculation in the mode shown, the way the user makes
    // it there: "=" on a keypad, "Add to list" where there is none.
    void calculate(const QString &mode, int n) {
        if (mode == "simple" || mode == "scientific") {
            m_calc->press("C");
            clickKeys({QString::number(n), "+", "1", "="});
        } else if (mode == "programmer") {
            m_programmer->press("C");
            clickKeys({QString::number(n), "+", "1", "="});
        } else if (mode == "date") {
            m_datecalc->setDifferenceMode(true);
            m_datecalc->setFromDate(QDate(2026, 1, 1));
            m_datecalc->setToDate(QDate(2026, 1, 1).addDays(n));
            clickKey("keep");
        } else if (mode == "finance") {
            m_finance->setCalculation(Finance::Loan);
            m_finance->setInput("loan.amount", QString::number(1000 * n));
            m_finance->setInput("loan.rate", "0");
            m_finance->setInput("loan.years", "1");
            clickKey("keep");
        } else if (mode == "converter") {
            m_converter->press("CE");
            type(qPrintable(QString::number(n)));
            clickKey("keep");
        }
    }

    QString entryResult(int index) const {
        QQuickItem *row = find(QStringLiteral("sheetEntry_%1").arg(index));
        if (!row)
            return QStringLiteral("<no entry %1>").arg(index);
        for (QQuickItem *child : row->childItems())
            if (child->objectName() == "sheetEntryResult")
                return child->property("text").toString();
        return QStringLiteral("<no result>");
    }

    QObject *saveDialog() const {
        QQuickItem *bar = find("sheetBar");
        return bar ? bar->findChild<QObject *>("saveDialog") : nullptr;
    }

private slots:
    void initTestCase() { openWindow("simple"); }

    void cleanupTestCase() { closeWindow(); }

    // Every test starts in a narrow Simple window, every list with one
    // empty sheet, the engines cleared.
    void init() {
        startTest();
        setMode("simple");
        m_sheets->restoreState({});
        m_notepad->restoreState({});
        m_calc->press("C");
        m_calc->clearHistory();
        m_programmer->press("C");
        m_programmer->setRadix(10);
        m_finance->clear();
        settle();
    }

    void cleanup() { endTest(); }

    // G210 to G212: the sheets of every mode work as the notepad's do: "+"
    // and Ctrl+T add one, a double-click renames, Ctrl+PgUp/PgDn go round,
    // Ctrl+W closes (asking when it has calculations), Ctrl+Shift+T brings
    // it back; each mode has its own sheets.
    void sheetsInEveryMode() {
        for (const QString &mode : tabModes()) {
            setMode(mode);
            SheetList *list = listOf(mode);
            QVERIFY2(find("sheetBar"), qPrintable(mode));
            QCOMPARE(textOf("sheetTab_0"), QString("Sheet 1"));
            clickKey("sheetadd");
            QCOMPARE(list->sheets().size(), 2);
            QVERIFY(find("sheetTab_1"));
            press(Qt::Key_T, Qt::ControlModifier);
            QCOMPARE(list->sheets(), QStringList({"Sheet 1", "Sheet 2", "Sheet 3"}));
            QCOMPARE(list->currentSheet(), 2);
            press(Qt::Key_PageUp, Qt::ControlModifier);
            QCOMPARE(list->currentSheet(), 1);
            press(Qt::Key_PageDown, Qt::ControlModifier);
            press(Qt::Key_PageDown, Qt::ControlModifier);
            QCOMPARE(list->currentSheet(), 0);

            // Rename by double-click; Enter takes it.
            doubleClick(find("sheetTab_0"));
            QTRY_VERIFY(find("sheetRenameField"));
            press(Qt::Key_A, Qt::ControlModifier);
            type("Trip");
            press(Qt::Key_Return);
            QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
            QCOMPARE(list->sheets().at(0), QString("Trip"));

            // A sheet with a calculation asks before it closes.
            calculate(mode, 4);
            QCOMPARE(list->entries().size(), 1);
            press(Qt::Key_W, Qt::ControlModifier);
            QTRY_VERIFY(find("sheetCloseQuestion"));
            QVERIFY2(textOf("sheetCloseQuestion").contains("Trip"), qPrintable(textOf("sheetCloseQuestion")));
            press(Qt::Key_Return);
            QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
            QCOMPARE(list->sheets(), QStringList({"Sheet 2", "Sheet 3"}));
            // An empty one closes at once.
            press(Qt::Key_W, Qt::ControlModifier);
            QVERIFY(!overlayBusy());
            QCOMPARE(list->sheets(), QStringList({"Sheet 3"}));
            // The last one stays.
            press(Qt::Key_W, Qt::ControlModifier);
            QCOMPARE(list->sheets(), QStringList({"Sheet 3"}));
            press(Qt::Key_T, Qt::ControlModifier | Qt::ShiftModifier);
            QCOMPARE(list->sheets(), QStringList({"Trip", "Sheet 3"}));
            QCOMPARE(list->currentSheet(), 0);
            QCOMPARE(list->entries().size(), 1);
            // Only this mode's sheets changed.
            for (const QString &other : tabModes())
                if (other != mode)
                    QVERIFY2(listOf(other)->sheets().size() <= 2, qPrintable(other));
            QCOMPARE(m_notepad->sheets().size(), 1);
        }
        // The converter has no sheets: Ctrl+T does nothing there.
        setMode("converter", 1);
        QVERIFY(!find("sheetTab_0"));
        QVERIFY(find("sheetListTitle"));
        press(Qt::Key_T, Qt::ControlModifier);
        QCOMPARE(listOf("converter")->sheets().size(), 1);
        QVERIFY(!find("sheetTab_0"));
    }

    // Found by the probe: renaming and closing through the "⋯" menu. The
    // menu closes after the popup opened, and the keyboard must stay in the
    // popup, not go back to the calculator behind it.
    void menuPopupsKeepTheKeyboard() {
        clickKeys({"2", "+", "3", "="});
        clickKey("sheetmenu");
        QTRY_VERIFY(find("sheetMenuRename"));
        click(find("sheetMenuRename"));
        QTRY_VERIFY(find("sheetRenameField"));
        QTRY_VERIFY(!find("sheetMenuRename"));
        QTRY_COMPARE(focusName(), QString("sheetRenameField"));
        press(Qt::Key_A, Qt::ControlModifier);
        type("Shopping");
        press(Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(listOf("simple")->sheets(), QStringList{"Shopping"});
        QCOMPARE(display(), QString("5"));
        QCOMPARE(listOf("simple")->entries().size(), 1);

        clickKey("sheetadd");
        clickKeys({"4", "+", "4", "="});
        clickKey("sheetmenu");
        QTRY_VERIFY(find("sheetMenuClose"));
        click(find("sheetMenuClose"));
        QTRY_VERIFY(find("sheetCloseQuestion"));
        QTRY_VERIFY(!find("sheetMenuClose"));
        press(Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(listOf("simple")->sheets(), QStringList{"Shopping"});
        QCOMPARE(listOf("simple")->entries().size(), 1);
        QCOMPARE(focusName(), QString("keyHandler"));
    }

    // G210: "=" puts the calculation into the sheet shown of that mode;
    // Simple and Scientific share the engine but not the sheets.
    void keypadCalculationsAreListed() {
        clickKeys({"2", "+", "3", "="});
        QCOMPARE(entryResult(0), QString("5"));
        QCOMPARE(listOf("simple")->entryText(0), QString("2 + 3 = 5"));
        // A switch of sheets keeps the number and a calculation going on.
        clickKeys({"+", "4"});
        clickKey("sheetadd");
        QCOMPARE(display(), QString("4"));
        clickKey("=");
        QCOMPARE(listOf("simple")->entryText(0), QString("5 + 4 = 9"));
        QCOMPARE(listOf("simple")->currentSheet(), 1);
        listOf("simple")->switchSheet(0);
        settle();
        QCOMPARE(listOf("simple")->entries().size(), 1);

        setMode("scientific");
        QVERIFY(!find("sheetEntry_0"));
        QVERIFY(find("sheetTapeHint"));
        m_calc->press("C");
        clickKeys({"2", "+", "3", "*", "4", "="});
        QCOMPARE(listOf("scientific")->entryText(0), QString("2 + 3 × 4 = 14"));
        QCOMPARE(entryResult(0), QString("14"));
        // E5: Ctrl+T is a new sheet here, not tanh.
        press(Qt::Key_T, Qt::ControlModifier);
        QCOMPARE(listOf("scientific")->sheets().size(), 2);
        QCOMPARE(display(), QString("14"));

        setMode("programmer");
        m_programmer->press("C");
        clickKeys({"7", "*", "6", "="});
        QCOMPARE(listOf("programmer")->entryText(0), QString("7 × 6 = 42"));
        QCOMPARE(entryResult(0), QString("42 DEC"));
        // A screen reader hears the number base the row shows (PR #5 review).
        QQuickItem *row = find("sheetEntry_0");
        QVERIFY(row);
        QCOMPARE(QQmlProperty(row, "Accessible.name", qmlContext(row)).read().toString(), QString("7 × 6 = 42 DEC"));
    }

    // G210: "Copy with results" and "Save as …" write the sheet shown;
    // "Save all sheets as …" every sheet with calculations, as Markdown.
    void copyAndSave() {
        clickKeys({"2", "+", "3", "="});
        clickKeys({"C", "5", "*", "4", "="});
        clickKey("sheetmenu");
        QTRY_VERIFY(find("sheetMenuCopy"));
        click(find("sheetMenuCopy"));
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("2 + 3  5\n5 × 4  20\n"));
        QCOMPARE(textOf("sheetTapeStatus"), QString("Copied with results"));

        QQuickItem *bar = find("sheetBar");
        QVERIFY(QDir(m_dir.path()).mkpath("out"));
        // A name without an ending gets the one of the kind chosen (CSV).
        QVERIFY(QMetaObject::invokeMethod(bar, "saveWithResults",
                                          Q_ARG(QVariant, QUrl::fromLocalFile(m_dir.filePath("out/shopping"))),
                                          Q_ARG(QVariant, 2)));
        settle();
        QFile csv(m_dir.filePath("out/shopping.csv"));
        QVERIFY(csv.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(csv.readAll()), QString("Calculation,Result\r\n2 + 3,5\r\n5 × 4,20\r\n"));
        csv.close();
        QCOMPARE(textOf("sheetTapeStatus"), QString("Saved as shopping.csv"));
        // Asked before the file is replaced; Enter replaces it.
        clickKeys({"C", "1", "+", "1", "="});
        QVERIFY(QMetaObject::invokeMethod(bar, "saveWithResults",
                                          Q_ARG(QVariant, QUrl::fromLocalFile(m_dir.filePath("out/shopping.csv"))),
                                          Q_ARG(QVariant, 0)));
        QTRY_VERIFY(find("replaceQuestion"));
        press(Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QVERIFY(csv.open(QIODevice::ReadOnly));
        QVERIFY(QString::fromUtf8(csv.readAll()).endsWith("1 + 1,2\r\n"));

        // All sheets: Markdown, one heading per sheet with calculations.
        clickKey("sheetadd");
        clickKeys({"C", "9", "-", "1", "="});
        QObject *dialog = saveDialog();
        QVERIFY(dialog);
        dialog->setProperty("allSheets", true);
        QVERIFY(QMetaObject::invokeMethod(bar, "saveWithResults",
                                          Q_ARG(QVariant, QUrl::fromLocalFile(m_dir.filePath("out/all"))),
                                          Q_ARG(QVariant, 0)));
        settle();
        dialog->setProperty("allSheets", false);
        QFile md(m_dir.filePath("out/all.md"));
        QVERIFY(md.open(QIODevice::ReadOnly));
        const QString all = QString::fromUtf8(md.readAll());
        QVERIFY2(all.startsWith("## Sheet 1\n\n| Calculation | Result |") && all.contains("## Sheet 2\n\n")
                     && all.contains("| `9 − 1` | 8 |"),
                 qPrintable(all));
        // A file that cannot be written says why, in the error colour.
        QVERIFY(QMetaObject::invokeMethod(bar, "saveWithResults",
                                          Q_ARG(QVariant, QUrl::fromLocalFile(m_dir.filePath("no/such/x.txt"))),
                                          Q_ARG(QVariant, 0)));
        settle();
        QVERIFY2(textOf("sheetTapeStatus").startsWith("Could not save"), qPrintable(textOf("sheetTapeStatus")));
        QCOMPARE(need("sheetTapeStatus")->property("color").value<QColor>(), m_theme->error());
        // The right-click menu of an entry copies or deletes it.
        rightClick(find("sheetEntry_0"));
        QTRY_VERIFY(find("sheetEntryCopy"));
        click(find("sheetEntryCopy"));
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("9 − 1 = 8"));
        rightClick(find("sheetEntry_0"));
        QTRY_VERIFY(find("sheetEntryDelete"));
        click(find("sheetEntryDelete"));
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QVERIFY(listOf("simple")->entries().isEmpty());
    }

    // G211: Date has no "=": "Add to list", Ctrl+Enter or Enter keep the
    // calculation shown, with its dates and its result; copying does too.
    void dateKeepsWhatItShows() {
        setMode("date");
        m_datecalc->setDifferenceMode(true);
        m_datecalc->setFromDate(QDate(2026, 11, 30));
        m_datecalc->setToDate(QDate(2026, 12, 24));
        settle();
        QVERIFY(find("sheetTapeHint"));
        press(Qt::Key_Return, Qt::ControlModifier);
        QCOMPARE(listOf("date")->entryText(0),
                 QString("From Monday, November 30, 2026 to Thursday, December 24, 2026 = 3 weeks, 3 days (24 days)"));
        // Not twice the same.
        clickKey("keep");
        QCOMPARE(listOf("date")->entries().size(), 1);
        m_datecalc->setToDate(QDate(2026, 12, 31));
        settle();
        QCOMPARE(focusName(), QString("keyHandler"));
        press(Qt::Key_Return);
        QCOMPARE(listOf("date")->entries().size(), 2);
        m_datecalc->setToDate(QDate(2027, 1, 6));
        settle();
        press(Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(listOf("date")->entries().size(), 3);
        QVERIFY(find("sheetEntry_2"));
    }

    // G212: Finance keeps the calculation with its inputs and result; Enter
    // in a field does it too. "Include plans" adds the plan to the output.
    void financeKeepsWithInputsAndPlan() {
        setMode("finance");
        m_finance->setCalculation(Finance::Loan);
        settle();
        QQuickItem *amount = find("field_loan_amount");
        QVERIFY(amount);
        click(amount);
        type("12000");
        press(Qt::Key_Tab);
        type("0");
        press(Qt::Key_Tab);
        type("2");
        press(Qt::Key_Return);
        QCOMPARE(listOf("finance")->entries().size(), 1);
        QCOMPARE(listOf("finance")->entryText(0),
                 QString("Loan payment: Loan amount 12000, Annual rate (%) 0, Term (years) 2 = Monthly payment 500.00"));
        QCOMPARE(entryResult(0), QString("Monthly payment 500.00"));
        // The keyboard stays in the field.
        QVERIFY2(focusName().startsWith("field_loan"), qPrintable(focusName()));
        clickKey("sheetmenu");
        QTRY_VERIFY(find("sheetMenuPlans"));
        click(find("sheetMenuPlans"));
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QVERIFY(listOf("finance")->withPlans());
        clickKey("sheetmenu");
        QTRY_VERIFY(find("sheetMenuCopy"));
        click(find("sheetMenuCopy"));
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        const QString copied = QGuiApplication::clipboard()->text();
        QVERIFY2(copied.contains("1. Loan payment") && copied.contains("Balance") && copied.contains("6,000.00"),
                 qPrintable(copied));
        // No result: nothing is kept.
        m_finance->clearShown();
        settle();
        clickKey("keep");
        QCOMPARE(listOf("finance")->entries().size(), 1);
    }

    // G213: the converter has no sheets but a list of the last conversions,
    // kept with Enter, "Add to list" or by copying, with Copy and Save as.
    void converterListsConversions() {
        const int length = m_converter->categories().indexOf("Length");
        QVERIFY(length >= 0);
        setMode("converter", length);
        QVERIFY(!find("sheetTab_0"));
        QVERIFY(!find("key_sheetadd"));
        QCOMPARE(textOf("sheetListTitle"), QString("Recent conversions"));
        const QVariantList units = m_converter->currentUnits();
        int km = -1, mi = -1;
        for (int i = 0; i < units.size(); ++i) {
            const QString name = units.at(i).toMap().value("name").toString();
            km = name == "Kilometers" ? i : km;
            mi = name == "Miles" ? i : mi;
        }
        m_converter->setFromUnit(km);
        m_converter->setToUnit(mi);
        m_converter->setActiveField(0);
        m_converter->press("CE");
        type("5");
        press(Qt::Key_Return);
        QCOMPARE(listOf("converter")->entryText(0), QString("5 km = %1 mi").arg(m_converter->toValue()));
        press(Qt::Key_C, Qt::ShiftModifier | Qt::ControlModifier);
        QCOMPARE(listOf("converter")->entries().size(), 1);
        type("0");
        press(Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("50"));
        QCOMPARE(listOf("converter")->entries().size(), 2);
        clickKey("sheetmenu");
        QTRY_VERIFY(find("sheetMenuCopy"));
        QVERIFY(!find("sheetMenuRename"));
        QVERIFY(!find("sheetMenuSaveAll"));
        click(find("sheetMenuCopy"));
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QVERIFY2(QGuiApplication::clipboard()->text().startsWith("5 km   "), qPrintable(QGuiApplication::clipboard()->text()));
        clickKey("sheetmenu");
        QTRY_VERIFY(find("sheetMenuClear"));
        click(find("sheetMenuClear"));
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QVERIFY(listOf("converter")->entries().isEmpty());
    }

    // G210: a restart brings every mode's sheets back as they were.
    void sheetsSurviveARestart() {
        clickKeys({"6", "*", "7", "="});
        listOf("simple")->renameSheet(0, "Answers");
        clickKey("sheetadd");
        setMode("date");
        m_datecalc->setDifferenceMode(true);
        m_datecalc->setFromDate(QDate(2026, 1, 1));
        m_datecalc->setToDate(QDate(2026, 1, 8));
        clickKey("keep");
        setMode("simple");
        reopenWindow();
        QCOMPARE(mode(), QString("simple"));
        QCOMPARE(listOf("simple")->sheets(), QStringList({"Answers", "Sheet 1"}));
        QCOMPARE(listOf("simple")->currentSheet(), 1);
        QCOMPARE(textOf("sheetTab_0"), QString("Answers"));
        listOf("simple")->switchSheet(0);
        settle();
        QCOMPARE(entryResult(0), QString("42"));
        QCOMPARE(listOf("date")->entryText(0).section(" = ", 1), QString("1 week (7 days)"));
        resize(400, 640);
    }

    // Nothing overlaps or leaves the window, narrow and wide, in every mode
    // with sheets and a full list; the list shows at least one row.
    // 0.12.1 (F-011): the right-click menu of an entry belongs to that
    // entry. When the sheet changes under it (Ctrl+PgDn, a click on a tab)
    // it closes, and "Delete" never removes an entry of another sheet.
    void entryMenuClosesWithItsSheet() {
        SheetList *list = listOf("simple");
        clickKeys({"2", "+", "3", "="});
        clickKey("sheetadd");
        clickKeys({"C", "7", "+", "1", "="});
        QCOMPARE(list->currentSheet(), 1);
        list->switchSheet(0);
        settle();
        rightClick(find("sheetEntry_0"));
        QTRY_VERIFY(find("sheetEntryDelete"));
        press(Qt::Key_PageDown, Qt::ControlModifier);
        list->switchSheet(1);
        settle();
        QTRY_VERIFY(!find("sheetEntryDelete"));
        QCOMPARE(list->entries().size(), 1);
        QCOMPARE(list->entryText(0), QString("7 + 1 = 8"));
        // A deleted entry under the menu: "Delete" removes nothing else.
        clickKeys({"C", "9", "+", "1", "="});
        rightClick(find("sheetEntry_1"));
        QTRY_VERIFY(find("sheetEntryDelete"));
        list->removeEntry(1);
        settle();
        QTRY_VERIFY(!find("sheetEntryDelete"));
        QCOMPARE(list->entries().size(), 1);
    }

    // PR #5 review: a sheet's title is shown as typed, not as rich text.
    void titlesAreShownAsTyped() {
        const QString title = "<b>Work</b>";
        for (const QString &mode : {QString("simple"), QString("standard")}) {
            setMode(mode);
            if (mode == "standard")
                m_notepad->renameSheet(0, title);
            else
                listOf(mode)->renameSheet(0, title);
            settle();
            QQuickItem *tab = find("sheetTab_0");
            QVERIFY2(tab, qPrintable(mode));
            QQuickItem *label = tab->property("contentItem").value<QQuickItem *>();
            QVERIFY(label);
            const QFontMetricsF metrics(label->property("font").value<QFont>());
            QVERIFY2(label->implicitWidth() >= metrics.horizontalAdvance(title) - 1,
                     qPrintable(QStringLiteral("%1: %2 < %3").arg(mode).arg(label->implicitWidth())
                                    .arg(metrics.horizontalAdvance(title))));
        }
    }

    // 0.12.1 (F-013): "Save all sheets as …" only when a sheet has
    // calculations, else it would write an empty file.
    void saveAllNeedsACalculation() {
        clickKey("sheetadd");
        clickKey("sheetmenu");
        QTRY_VERIFY(find("sheetMenuSaveAll"));
        QVERIFY(need("sheetMenuSaveAll")->isVisible());
        QVERIFY(!need("sheetMenuSaveAll")->property("enabled").toBool());
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        clickKeys({"2", "+", "3", "="});
        clickKey("sheetmenu");
        QTRY_VERIFY(find("sheetMenuSaveAll"));
        QVERIFY(need("sheetMenuSaveAll")->property("enabled").toBool());
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        // The notepad: two sheets, nothing written in them.
        setMode("standard");
        m_notepad->addSheet();
        settle();
        clickKey("sheetmenu");
        QTRY_VERIFY(find("sheetMenuSaveAll"));
        QVERIFY(!need("sheetMenuSaveAll")->property("enabled").toBool());
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        m_notepad->setText("2 + 3");
        settle();
        clickKey("sheetmenu");
        QTRY_VERIFY(find("sheetMenuSaveAll"));
        QVERIFY(need("sheetMenuSaveAll")->property("enabled").toBool());
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
    }

    // 0.12.1 (F-015): behind the history sheet of a narrow window the
    // sheet keys do nothing, and Ctrl+T is not Windows's tanh either.
    void sheetKeysRestBehindTheHistorySheet() {
        setMode("scientific");
        m_calc->press("C");
        clickKeys({"1", "="});
        press(Qt::Key_H, Qt::ControlModifier);
        QTRY_VERIFY(overlayBusy() && find("history_0"));
        // Typing still goes to the number, which stays in view.
        type("5");
        QCOMPARE(display(), QString("5"));
        press(Qt::Key_T, Qt::ControlModifier);
        QCOMPARE(display(), QString("5"));
        press(Qt::Key_T, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(display(), QString("5"));
        for (const Qt::Key key : {Qt::Key_W, Qt::Key_PageDown, Qt::Key_PageUp})
            press(key, Qt::ControlModifier);
        QCOMPARE(display(), QString("5"));
        QCOMPARE(listOf("scientific")->sheets().size(), 1);
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
    }

    // 0.12.1 (F-015): F10 opens the "⋯" menu, so copying, saving and
    // renaming work without a mouse, in every mode with a list.
    void f10OpensTheSheetMenu() {
        for (const QString &mode : QStringList{"standard", "simple", "date", "converter"}) {
            setMode(mode, mode == "converter" ? 0 : -1);
            press(Qt::Key_F10);
            QTRY_VERIFY2(find("sheetMenuCopy"), qPrintable(mode));
            press(Qt::Key_Escape);
            QTRY_VERIFY2_WITH_TIMEOUT(!overlayBusy(), qPrintable(mode), OverlayExitMs);
        }
        // Into the rename field with the keyboard alone.
        setMode("simple");
        press(Qt::Key_F10);
        QTRY_VERIFY(find("sheetMenuRename"));
        QQuickItem *rename = find("sheetMenuRename");
        rename->forceActiveFocus();
        press(Qt::Key_Return);
        QTRY_VERIFY(find("sheetRenameField"));
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
    }

    // 0.12.1 (F-021): when the session cannot be written (a full or
    // read-only disk) the window says so, and closing asks first.
    void unsavedSessionIsShownAndAskedBeforeClosing() {
        const QString state = m_dir.filePath("state");
        QVERIFY(m_session->flush());
        settle();
        QVERIFY(!find("saveFailedNote"));
        QVERIFY(QFile::setPermissions(state, QFileDevice::ReadOwner | QFileDevice::ExeOwner));
        // Writable again also when a check below fails, so the folder can be
        // removed and the next test saves as usual.
        const auto writable = qScopeGuard([&state] {
            QFile::setPermissions(state, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        });
        // root ignores file permissions: the save would not fail.
        if (QFileInfo(state).isWritable())
            QSKIP("the folder stays writable (root ignores file permissions)");
        clickKeys({"2", "+", "3", "="});
        QVERIFY(!m_session->flush());
        settle();
        QVERIFY(find("saveFailedNote"));
        // The mode title ends before the note instead of running under it.
        {
            QQuickItem *title = find("modeTitle");
            QQuickItem *note = find("saveFailedNote");
            QVERIFY(title && note);
            const QRectF t = title->mapRectToScene(QRectF(0, 0, title->width(), title->height()));
            const QRectF n = note->mapRectToScene(QRectF(0, 0, note->width(), note->height()));
            QVERIFY2(t.right() <= n.left() + 0.5, qPrintable(QStringLiteral("%1 > %2").arg(t.right()).arg(n.left())));
        }
        // Closing tries once more, then asks; Esc keeps the window open.
        m_window->close();
        QTRY_VERIFY(find("closeUnsavedQuestion"));
        QVERIFY(m_window->isVisible());
        QVERIFY(find("key_closeUnsavedYes"));
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QVERIFY(m_window->isVisible());
        // Space is back: the next save clears the note, closing would not ask.
        QFile::setPermissions(state, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        QVERIFY(m_session->flush());
        settle();
        QVERIFY(!find("saveFailedNote"));
        s_warnings.removeIf([](const QString &w) { return w.contains("cannot save"); });
    }

    // 04.12.2026: Programmer has six rows of keys; in the smallest window
    // its list gets one row (one per 250 pixels), the others two (200).
    void programmerKeysGetRoom() {
        resize(320, 500);
        for (const QString &mode : {QStringLiteral("simple"), QStringLiteral("scientific"), QStringLiteral("programmer")}) {
            setMode(mode);
            QQuickItem *tape = find("sheetTape");
            QVERIFY2(tape, qPrintable(mode));
            QCOMPARE(tape->property("rows").toInt(), mode == "programmer" ? 1 : 2);
        }
        resize(400, 640);
        setMode("simple");
    }

    void fitsTheWindow() {
        for (const QString &mode : tabModes() + QStringList{"converter"}) {
            setMode(mode, mode == "converter" ? 0 : -1);
            for (int i = 0; i < 6; ++i)
                calculate(mode, i + 2);
            if (mode != "converter")
                for (int i = 0; i < 4; ++i)
                    clickKey("sheetadd");
            for (const QSize &size : {QSize(320, 500), QSize(1100, 800), QSize(400, 640)}) {
                resize(size.width(), size.height());
                const QString label = QStringLiteral("%1 %2x%3").arg(mode).arg(size.width()).arg(size.height());
                checkKeys(label, 3);
                if (QTest::currentTestFailed())
                    return;
                QQuickItem *tape = find("sheetTape");
                QVERIFY2(tape, qPrintable(label));
                const QRectF r = tape->mapRectToScene(QRectF(0, 0, tape->width(), tape->height()));
                QVERIFY2(r.height() >= tape->property("rowHeight").toReal(), qPrintable(label));
                QVERIFY2(r.bottom() <= m_window->height() + 0.5 && r.right() <= m_window->width() + 0.5,
                         qPrintable(label));
            }
        }
    }
};

CALC_TEST(SheetUiTests)
#include "test_ui_sheets.moc"
