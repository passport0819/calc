#include <QtTest>

#include <QClipboard>
#include <QGuiApplication>
#include <QScopeGuard>
#include <QUrl>

#include "envguard.h"
#include "testregistry.h"
#include "accessiblewindow.h"

// 0.17.0: bugs of the window that reviewers proved on 0.16.0. The keyboard
// on something nobody sees (keys then toggled an invisible bit or deleted an
// invisible history entry), lists that lost their place, menus that marked
// entries not shown, text shown as markup, and parts of the page that were
// built and kept up to date although nothing showed them. Each test names
// what it proves; accessibility is on, as with a screen reader.
class FixUiTests : public AccessibleUiWindow {
    Q_OBJECT

    // Puts the keyboard back on the window's key handler.
    void unfocus() {
        need("keyHandler")->forceActiveFocus();
        settle();
        QCOMPARE(focusName(), QString("keyHandler"));
    }

    // Presses Tab until the keyboard is on `name`; false after a round.
    bool tabTo(const QString &name) {
        for (int i = 0; i < 25; ++i) {
            press(Qt::Key_Tab);
            if (focusName() == name)
                return true;
        }
        return false;
    }

    // The visible item with this text in an open popup.
    QQuickItem *inPopup(const QString &text) const {
        for (QQuickItem *item : allItems())
            if (item->isVisible() && layerOf(item) && item->property("text").toString() == text)
                return item;
        return nullptr;
    }

    // Chooses an entry of a drop-down with the mouse.
    void choose(const QString &picker, const QString &entry) {
        click(need(picker));
        QTRY_VERIFY2(inPopup(entry), qPrintable(entry));
        QTRY_VERIFY(popupOf(picker)->property("opened").toBool());
        click(inPopup(entry));
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        settle();
    }

    QObject *popupOf(const QString &picker) {
        QObject *popup = need(picker)->property("popup").value<QObject *>();
        return popup ? popup : m_missing;
    }

    // An object of the page or window by name, popups too.
    QObject *object(const QString &name) const {
        if (QObject *o = root()->findChild<QObject *>(name))
            return o;
        for (QQuickItem *item : allItems())
            if (QObject *o = item->findChild<QObject *>(name))
                return o;
        return nullptr;
    }

    // How far the end of a list lies below its view.
    static qreal belowView(QQuickItem *list) {
        return list->property("originY").toReal() + list->property("contentHeight").toReal() - list->height()
            - list->property("contentY").toReal();
    }

    QString notepadText() { return need("notepad")->property("text").toString(); }

    void freshNotepad() {
        setMode("standard");
        while (m_notepad->sheets().size() > 1)
            QVERIFY(m_notepad->closeSheet(int(m_notepad->sheets().size()) - 1));
        m_notepad->renameSheet(0, "Sheet 1");
        need("notepad")->setProperty("text", "");
        settle();
        QCOMPARE(focusName(), QString("notepad"));
    }

    // Whether the line with the notepad's cursor is in view.
    bool caretInView() {
        const QRectF caret = need("notepad")->property("caretRect").toRectF();
        QQuickItem *flick = need("notepadFlick");
        const qreal top = flick->property("contentY").toReal();
        return caret.top() >= top - 0.5 && caret.bottom() <= top + flick->height() + 0.5;
    }

    // Opens the "⋯" menu with F10 and says which entries the arrow reaches.
    QStringList menuByArrows() {
        QStringList reached;
        press(Qt::Key_F10);
        QObject *menu = object("sheetMenu");
        if (!menu || !QTest::qWaitFor([&] { return menu->property("opened").toBool(); }, 10000))
            return {"<no menu>"};
        settle();
        for (int i = 0; i < 12; ++i) {
            QQuickItem *item = m_window->activeFocusItem();
            const QString name = item ? item->objectName() + (item->isVisible() ? "" : " (hidden)") : "<none>";
            if (!reached.isEmpty() && reached.constLast() == name)
                break;
            reached << name;
            press(Qt::Key_Down);
        }
        return reached;
    }

private slots:
    void initTestCase() { openAccessibleWindow("simple"); }
    void cleanupTestCase() { closeAccessibleWindow(); }

    void init() {
        startInClearedSimple();
        m_sheets->restoreState({});
        m_programmer->press("C");
        m_programmer->memoryAction("MC", -1);
        m_finance->clear();
        m_finance->setCalculation(Finance::Compound);
        m_datecalc->setDifferenceMode(true);
        settle();
    }
    void cleanup() {
        closePopups();
        endTest();
    }

    // ui-pages-1 A: the bits had the keyboard and were hidden by a click on
    // "Full keypad": Enter then toggled the bit instead of calculating.
    void hiddenBitsLoseTheKeyboard() {
        setMode("programmer");
        unfocus();
        clickKey("bitpad");
        QVERIFY2(tabTo("bitGrid"), qPrintable(focusName()));
        press(Qt::Key_Up);
        press(Qt::Key_Space);
        QCOMPARE(m_programmer->dec(), QString("65,536"));
        press(Qt::Key_Escape);
        clickKey("fullpad");
        QTRY_VERIFY2(focusName() != "bitGrid", qPrintable(focusName()));
        type("5+3");
        press(Qt::Key_Return);
        QCOMPARE(m_programmer->dec(), QString("8"));
        // Back on the bits, the keyboard starts at the bit it had reached.
        clickKey("bitpad");
        QVERIFY2(tabTo("bitGrid"), qPrintable(focusName()));
        QVERIFY2(nameOf(m_window->activeFocusItem()).contains("Bit 16"), qPrintable(nameOf(m_window->activeFocusItem())));
        QVERIFY(ringOf(find("key_bit16")));
        clickKey("fullpad");
    }

    // ui-pages-1 B, ui-notepad-1 (d): the side pane goes when the window gets
    // narrow, and the keyboard with it.
    void narrowedWindowTakesTheKeyboardFromTheList() {
        resize(800, 600);
        type("1+1=");
        type("2+2=");
        press(Qt::Key_H, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(focusName(), QString("historyKeys"));
        resize(400, 600);
        QTRY_COMPARE(focusName(), QString("keyHandler"));
        type("5+6");
        press(Qt::Key_Return);
        QCOMPARE(display(), QString("11"));
        QCOMPARE(m_calc->history().size(), 3);
        press(Qt::Key_Delete);
        QCOMPARE(m_calc->history().size(), 3);
        QCOMPARE(display(), QString("0"));

        // Programmer's memory in the same way.
        setMode("programmer");
        resize(800, 600);
        type("7");
        press(Qt::Key_M, Qt::ControlModifier);
        press(Qt::Key_M, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(focusName(), QString("memoryKeys"));
        resize(400, 600);
        QTRY_COMPARE(focusName(), QString("keyHandler"));
        press(Qt::Key_Escape);
        type("95+6");
        press(Qt::Key_Return);
        QCOMPARE(m_programmer->dec(), QString("101"));

        // The notepad gets its caret back.
        freshNotepad();
        type("8");
        press(Qt::Key_Return);
        resize(800, 600);
        const qsizetype entries = m_calc->history().size();
        press(Qt::Key_H, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(focusName(), QString("historyKeys"));
        resize(400, 600);
        QTRY_COMPARE(focusName(), QString("notepad"));
        press(Qt::Key_Delete);
        QCOMPARE(m_calc->history().size(), entries);
        QCOMPARE(notepadText(), QString("8\n"));
    }

    // ui-notepad-1 (a), (b): the history has the keyboard in Scientific, and
    // Programmer, which has none, is opened.
    void otherModeTakesTheKeyboardFromTheList() {
        resize(800, 600);
        setMode("scientific");
        type("2+3=");
        type("4*4=");
        press(Qt::Key_H, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(focusName(), QString("historyKeys"));
        press(Qt::Key_3, Qt::AltModifier);
        QCOMPARE(mode(), QString("programmer"));
        QTRY_COMPARE(focusName(), QString("keyHandler"));
        type("5+3");
        press(Qt::Key_Return);
        QCOMPARE(m_programmer->dec(), QString("8"));
        press(Qt::Key_Delete);
        QCOMPARE(m_calc->history().size(), 2);

        // While the list stays in view the keyboard stays in it.
        setMode("scientific");
        press(Qt::Key_H, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(focusName(), QString("historyKeys"));
        resize(820, 620);
        QCOMPARE(focusName(), QString("historyKeys"));
        press(Qt::Key_Down);
        press(Qt::Key_Delete);
        QCOMPARE(m_calc->history().size(), 1);
        QCOMPARE(focusName(), QString("historyKeys"));
    }

    // ui-notepad-1 (c): a click on the side pane's other tab.
    void otherTabTakesTheKeyboardFromTheList() {
        resize(800, 600);
        type("9-1=");
        press(Qt::Key_H, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(focusName(), QString("historyKeys"));
        clickKey("tabmemory");
        QTRY_COMPARE(focusName(), QString("keyHandler"));
        press(Qt::Key_Delete);
        QCOMPARE(m_calc->history().size(), 1);
        clickKey("tabhistory");
        QCOMPARE(focusName(), QString("keyHandler"));
    }

    // ui-pages-1 C, D, E: a date field, a drop-down and "Update rates" that
    // are no longer shown.
    void hiddenStopsLoseTheKeyboard() {
        setMode("date");
        m_datecalc->setToDate(QDate(2026, 1, 20));
        unfocus();
        QVERIFY2(tabTo("key_to"), qPrintable(focusName()));
        choose("key_datemode", "Add or subtract days");
        QVERIFY(!m_datecalc->differenceMode());
        press(Qt::Key_Up);
        press(Qt::Key_Up);
        QCOMPARE(m_datecalc->toDate(), QDate(2026, 1, 20));

        setMode("finance");
        unfocus();
        QVERIFY2(tabTo("key_compounding"), qPrintable(focusName()));
        const int compounding = m_finance->property("compounding").toInt();
        choose("key_fincalc", "Loan payment");
        press(Qt::Key_Down);
        press(Qt::Key_Down);
        QCOMPARE(m_finance->property("compounding").toInt(), compounding);

        setMode("converter", Converter::Currency);
        unfocus();
        QVERIFY2(tabTo("key_updaterates"), qPrintable(focusName()));
        setMode("converter", Converter::Length);
        const QString status = m_converter->property("ratesStatus").toString();
        m_converter->press("CE");
        type("5");
        press(Qt::Key_Return);
        QCOMPARE(m_converter->property("ratesStatus").toString(), status);
        QCOMPARE(m_sheets->forMode("converter")->entries().size(), 1);
        // A stop still in view keeps the keyboard when the category changes.
        QVERIFY2(tabTo("key_unit0"), qPrintable(focusName()));
        setMode("converter", Converter::Area);
        QCOMPARE(focusName(), QString("key_unit0"));
    }

    // ui-pages-2: Tab closes an open unit list and goes on, as it does with
    // the calendar and the shift flyout.
    void tabClosesAnOpenList() {
        setMode("converter", Converter::Length);
        unfocus();
        QVERIFY2(tabTo("key_unit0"), qPrintable(focusName()));
        const int from = m_converter->fromUnit();
        press(Qt::Key_Space);
        QTRY_VERIFY(popupOf("key_unit0")->property("opened").toBool());
        press(Qt::Key_Down);
        press(Qt::Key_Tab);
        QTRY_VERIFY_WITH_TIMEOUT(!popupOf("key_unit0")->property("visible").toBool(), OverlayExitMs);
        settle();
        QCOMPARE(focusName(), QString("key_unit1"));
        // Nothing was chosen, as with Esc.
        QCOMPARE(m_converter->fromUnit(), from);
        press(Qt::Key_Return);
        QTRY_VERIFY(popupOf("key_unit1")->property("opened").toBool());
        press(Qt::Key_Backtab, Qt::ShiftModifier);
        QTRY_VERIFY_WITH_TIMEOUT(!popupOf("key_unit1")->property("visible").toBool(), OverlayExitMs);
        settle();
        QCOMPARE(focusName(), QString("key_unit0"));

        setMode("finance");
        type("1000");
        press(Qt::Key_Backtab, Qt::ShiftModifier);
        QCOMPARE(focusName(), QString("key_fincalc"));
        press(Qt::Key_Space);
        QTRY_VERIFY(popupOf("key_fincalc")->property("opened").toBool());
        press(Qt::Key_Tab);
        QTRY_VERIFY_WITH_TIMEOUT(!popupOf("key_fincalc")->property("visible").toBool(), OverlayExitMs);
        settle();
        QVERIFY2(focusName().startsWith("field_"), qPrintable(focusName()));
        // Esc still closes it with the keyboard back on the drop-down.
        press(Qt::Key_Backtab, Qt::ShiftModifier);
        press(Qt::Key_Space);
        QTRY_VERIFY(popupOf("key_fincalc")->property("opened").toBool());
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QTRY_COMPARE(focusName(), QString("key_fincalc"));
    }

    // ui-pages-3: "Rename sheet …" from the menu has the old title selected,
    // so typing replaces it, by mouse and by keyboard.
    void renameFromTheMenuReplacesTheTitle() {
        for (const QString &mode : {QString("simple"), QString("date"), QString("standard")}) {
            if (mode == "standard")
                freshNotepad();
            else
                setMode(mode);
            for (const bool byKey : {false, true}) {
                if (byKey)
                    press(Qt::Key_F10);
                else
                    clickKey("sheetmenu");
                QTRY_VERIFY(find("sheetMenuRename"));
                QObject *menu = object("sheetMenu");
                QVERIFY(menu);
                QTRY_VERIFY(menu->property("opened").toBool());
                click(need("sheetMenuRename"));
                QTRY_VERIFY(find("sheetRenameField"));
                QTRY_VERIFY_WITH_TIMEOUT(!menu->property("visible").toBool(), OverlayExitMs);
                settle();
                QCOMPARE(focusName(), QString("sheetRenameField"));
                type(byKey ? "Trip" : "Holidays");
                press(Qt::Key_Return);
                QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
                QCOMPARE(textOf("sheetTab_0"), QString(byKey ? "Trip" : "Holidays"));
            }
        }
        freshNotepad();
    }

    // ui-pages-4: a calculation finished while the keyboard is on the list
    // leaves it on the entry it was on.
    void newCalculationKeepsTheEntryChosen() {
        for (const char *line : {"1+1=", "2+2=", "3+3=", "4+4="})
            type(line);
        SheetList *list = m_sheets->forMode("simple");
        QCOMPARE(list->entries().size(), 4);
        press(Qt::Key_F10);
        QTRY_VERIFY(find("sheetMenuEntries"));
        click(need("sheetMenuEntries"));
        QTRY_COMPARE(focusName(), QString("sheetEntryKeysFocus"));
        press(Qt::Key_Up);
        const auto spoken = [&] { return nameOf(m_window->activeFocusItem()); };
        QVERIFY2(spoken().contains("3 + 3"), qPrintable(spoken()));
        type("5+5");
        press(Qt::Key_Return);
        QCOMPARE(list->entries().size(), 5);
        QCOMPARE(focusName(), QString("sheetEntryKeysFocus"));
        QVERIFY2(spoken().contains("3 + 3"), qPrintable(spoken()));
        // And it is still in view.
        QQuickItem *row = need("sheetEntry_2");
        QQuickItem *view = need("sheetTapeList");
        const qreal y = row->mapToItem(view, QPointF(0, 0)).y();
        QVERIFY2(y >= -0.5 && y + row->height() <= view->height() + 0.5, qPrintable(QString::number(y)));
        press(Qt::Key_Delete);
        QCOMPARE(list->entries().size(), 4);
        QCOMPARE(list->entries().at(1).toMap().value("expression").toString(), QString("2 + 2"));
        QCOMPARE(list->entries().at(2).toMap().value("expression").toString(), QString("4 + 4"));
        QVERIFY2(spoken().contains("4 + 4"), qPrintable(spoken()));
        press(Qt::Key_Escape);
        QTRY_COMPARE(focusName(), QString("keyHandler"));

        // At the most entries a sheet keeps, the oldest goes and the others
        // move up by one: the mark moves with its entry.
        for (int i = int(list->entries().size()); i < 500; ++i)
            list->addEntry(QStringLiteral("%1 + 0").arg(i), QString::number(i));
        QCOMPARE(list->entries().size(), 500);
        settle();
        press(Qt::Key_F10);
        QTRY_VERIFY(find("sheetMenuEntries"));
        click(need("sheetMenuEntries"));
        QTRY_COMPARE(focusName(), QString("sheetEntryKeysFocus"));
        press(Qt::Key_Up);
        QVERIFY2(spoken().contains("498 + 0"), qPrintable(spoken()));
        type("6+6");
        press(Qt::Key_Return);
        QCOMPARE(list->entries().size(), 500);
        QVERIFY2(spoken().contains("498 + 0"), qPrintable(spoken()));
        press(Qt::Key_Escape);
        QTRY_COMPARE(focusName(), QString("keyHandler"));
    }

    // ui-pages-5: characters typed quickly one after the other look for one
    // entry of a drop-down together.
    void typedNumberInAList() {
        setMode("date");
        m_datecalc->setDifferenceMode(false);
        m_datecalc->setYears(0);
        m_datecalc->setMonths(0);
        m_datecalc->setDays(0);
        settle();
        unfocus();
        QVERIFY2(tabTo("key_years"), qPrintable(focusName()));
        type("12");
        QCOMPARE(m_datecalc->years(), 12);
        // The next list starts anew.
        press(Qt::Key_Tab);
        QCOMPARE(focusName(), QString("key_months"));
        press(Qt::Key_Space);
        QTRY_VERIFY(popupOf("key_months")->property("opened").toBool());
        type("25");
        QCOMPARE(m_datecalc->months(), 0);
        press(Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(m_datecalc->months(), 25);
        // An arrow in between ends the number.
        press(Qt::Key_Tab);
        QCOMPARE(focusName(), QString("key_days"));
        type("3");
        QCOMPARE(m_datecalc->days(), 3);
        press(Qt::Key_Down);
        QCOMPARE(m_datecalc->days(), 4);
        type("7");
        QCOMPARE(m_datecalc->days(), 7);
        // Nothing starts with this: the choice stays.
        type("x");
        QCOMPARE(m_datecalc->days(), 7);
        m_datecalc->setYears(0);
        m_datecalc->setMonths(0);
        m_datecalc->setDays(0);
        m_datecalc->setDifferenceMode(true);
    }

    // The converter: letters look for a unit, digits still go to the number.
    void typedLettersInAUnitList() {
        setMode("converter", Converter::Length);
        const QVariantList units = m_converter->currentUnits();
        const auto unitName = [&](int i) { return units.value(i).toMap().value("name").toString(); };
        m_converter->press("CE");
        unfocus();
        QVERIFY2(tabTo("key_unit0"), qPrintable(focusName()));
        type("mil");
        QVERIFY2(unitName(m_converter->fromUnit()).startsWith("Mil"), qPrintable(unitName(m_converter->fromUnit())));
        type("12");
        QCOMPARE(m_converter->fromValue(), QString("12"));
        QVERIFY(unitName(m_converter->fromUnit()).startsWith("Mil"));
    }

    // ui-pages-6: the newest calculation is in view in Finance and Date, whose
    // entries wrap, after a mode switch, a restart and a narrower window.
    void newestEntryStaysInView() {
        setMode("finance");
        for (const char *years : {"10", "100", "12"}) {
            m_finance->setInput("compound.principal", "1000");
            m_finance->setInput("compound.rate", "5");
            m_finance->setInput("compound.years", years);
            settle();
            clickKey("keep");
        }
        QCOMPARE(m_sheets->forMode("finance")->entries().size(), 3);
        QTRY_VERIFY(belowView(need("sheetTapeList")) <= 1);
        setMode("simple");
        setMode("finance");
        QTRY_VERIFY2(belowView(need("sheetTapeList")) <= 1, qPrintable(QString::number(belowView(need("sheetTapeList")))));

        setMode("date");
        resize(700, 640);
        for (int i = 0; i < 12; ++i) {
            m_datecalc->setFromDate(QDate(2026, 1, 1));
            m_datecalc->setToDate(QDate(2026, 1, 1).addDays(100 + i));
            clickKey("keep");
        }
        QCOMPARE(m_sheets->forMode("date")->entries().size(), 12);
        QTRY_VERIFY(belowView(need("sheetTapeList")) <= 1);
        resize(400, 640);
        QTRY_VERIFY2(belowView(need("sheetTapeList")) <= 1, qPrintable(QString::number(belowView(need("sheetTapeList")))));
        setMode("simple");
        setMode("date");
        QTRY_VERIFY2(belowView(need("sheetTapeList")) <= 1, qPrintable(QString::number(belowView(need("sheetTapeList")))));

        // While the keyboard is on an entry, that one stays in view.
        resize(700, 640);
        press(Qt::Key_F10);
        QTRY_VERIFY(find("sheetMenuEntries"));
        click(need("sheetMenuEntries"));
        QTRY_COMPARE(focusName(), QString("sheetEntryKeysFocus"));
        for (int i = 0; i < 6; ++i)
            press(Qt::Key_Up);
        for (const QSize size : {QSize(400, 640), QSize(700, 640), QSize(400, 500)}) {
            resize(size.width(), size.height());
            const auto entryInView = [&] {
                QQuickItem *row = find("sheetEntry_5"), *view = need("sheetTapeList");
                const qreal y = row ? row->mapToItem(view, QPointF(0, 0)).y() : -1000;
                return y >= -0.5 && y + qMin(row ? row->height() : 0, view->height()) <= view->height() + 0.5;
            };
            QTRY_VERIFY2(entryInView(), qPrintable(QString("at width %1").arg(size.width())));
        }
        press(Qt::Key_Escape);
        QTRY_COMPARE(focusName(), QString("keyHandler"));

        // A restart in Finance.
        setMode("finance");
        reopenWindow();
        QCOMPARE(mode(), QString("finance"));
        QCOMPARE(m_sheets->forMode("finance")->entries().size(), 3);
        QTRY_VERIFY2(belowView(need("sheetTapeList")) <= 1, qPrintable(QString::number(belowView(need("sheetTapeList")))));
    }

    // ui-pages-7: after a step or a year chosen with the mouse, the keys act
    // on the month shown.
    void calendarKeysFollowTheMouse() {
        setMode("date");
        m_datecalc->setFromDate(QDate(2026, 1, 31));
        settle();
        clickKey("from");
        QTRY_VERIFY(find("calendar_title"));
        // A month on: the last day February has.
        click(need("calendar_next"));
        QCOMPARE(textOf("calendar_title"), QString("February 2026"));
        QVERIFY(find("day_2026_2_28"));
        QVERIFY(ringOf(find("day_2026_2_28")));
        QVERIFY2(nameOf(m_window->activeFocusItem()).contains("February 28, 2026"),
                 qPrintable(nameOf(m_window->activeFocusItem())));
        click(need("calendar_title"));
        const int page = 2020;
        QVERIFY(find(QString("year_%1").arg(page)));
        click(need("calendar_next"));
        click(need("year_2045"));
        QCOMPARE(textOf("calendar_title"), QString("February 2045"));
        press(Qt::Key_Return);
        QCOMPARE(m_datecalc->fromDate(), QDate(2045, 2, 28));

        // A page of years far away: PgDn goes on from it.
        clickKey("from");
        QTRY_VERIFY(find("calendar_title"));
        click(need("calendar_title"));
        click(need("calendar_next_year"));
        const QString there = textOf("calendar_title");
        QVERIFY2(there.startsWith("2140"), qPrintable(there));
        press(Qt::Key_PageDown);
        QVERIFY2(textOf("calendar_title").startsWith("2160"), qPrintable(textOf("calendar_title")));
        press(Qt::Key_PageUp);
        QCOMPARE(textOf("calendar_title"), there);
        press(Qt::Key_Escape);
        QCOMPARE(m_datecalc->fromDate(), QDate(2045, 2, 28));

        // Opened again it is at the date, in the month view; a click on a
        // day of the month reached picks that day.
        clickKey("from");
        QTRY_VERIFY(find("calendar_title"));
        QCOMPARE(textOf("calendar_title"), QString("February 2045"));
        click(need("calendar_previous_year"));
        click(need("day_2044_2_10"));
        QCOMPARE(m_datecalc->fromDate(), QDate(2044, 2, 10));

        // Another page of years looked at and left by the title: the month
        // shown is the one from before, and the keys pick in it.
        clickKey("from");
        QTRY_VERIFY(find("calendar_title"));
        click(need("calendar_title"));
        click(need("calendar_next"));
        click(need("calendar_title"));
        QCOMPARE(textOf("calendar_title"), QString("February 2044"));
        QVERIFY(ringOf(find("day_2044_2_10")));
        press(Qt::Key_Return);
        QCOMPARE(m_datecalc->fromDate(), QDate(2044, 2, 10));

        // Never past the last date.
        m_datecalc->setFromDate(QDate(9999, 12, 15));
        clickKey("from");
        QTRY_VERIFY(find("calendar_title"));
        click(need("calendar_previous"));
        click(need("calendar_next_year"));
        QCOMPARE(textOf("calendar_title"), QString("December 9999"));
        press(Qt::Key_Escape);
        m_datecalc->setFromDate(QDate(2026, 1, 1));
    }

    // ui-pages-8: a day whose midnight does not exist, because summer time
    // starts then, is picked like any other.
    void dayWithoutMidnight_data() {
        QTest::addColumn<QByteArray>("zone");
        QTest::addColumn<QDate>("day");
        QTest::newRow("Cairo") << QByteArray("Africa/Cairo") << QDate(2026, 4, 24);
        QTest::newRow("Santiago") << QByteArray("America/Santiago") << QDate(2026, 9, 6);
        QTest::newRow("Sao Paulo") << QByteArray("America/Sao_Paulo") << QDate(2018, 11, 4);
        QTest::newRow("Berlin") << QByteArray("Europe/Berlin") << QDate(2026, 3, 29);
        QTest::newRow("Apia") << QByteArray("Pacific/Apia") << QDate(2026, 3, 29);
        QTest::newRow("Los Angeles") << QByteArray("America/Los_Angeles") << QDate(2026, 3, 8);
    }
    void dayWithoutMidnight() {
        QFETCH(QByteArray, zone);
        QFETCH(QDate, day);
        setMode("date");
        {
            // The window is built in the zone, and again in the old one.
            const EnvGuard guard("TZ", zone);
            tzset();
            reopenWindow();
            m_datecalc->setToDate(day.addDays(-1));
            unfocus();
            QVERIFY2(tabTo("key_to"), qPrintable(focusName()));
            press(Qt::Key_Up);
            const QDate stepped = m_datecalc->toDate();
            m_datecalc->setToDate(day.addDays(-1));
            settle();
            clickKey("to");
            QTRY_VERIFY(find("calendar_title"));
            click(need(QStringLiteral("day_%1_%2_%3").arg(day.year()).arg(day.month()).arg(day.day())));
            const QDate clicked = m_datecalc->toDate();
            QCOMPARE(stepped, day);
            QCOMPARE(clicked, day);
            // The day the open calendar says is the one marked.
            clickKey("to");
            QTRY_VERIFY(find("calendar_title"));
            const QString spoken = nameOf(m_window->activeFocusItem());
            QVERIFY2(spoken.contains(QLocale(QLocale::English).toString(day, "MMMM d, yyyy")), qPrintable(spoken));
            QQuickItem *cell = need(QStringLiteral("day_%1_%2_%3").arg(day.year()).arg(day.month()).arg(day.day()));
            QVERIFY2(nameOf(cell).contains(QLocale(QLocale::English).toString(day, "MMMM d, yyyy")), qPrintable(nameOf(cell)));
            press(Qt::Key_Escape);
        }
        tzset();
        reopenWindow();
    }

    // ui-pages-9: what is not shown is not there: the bits, the calendars and
    // the history and memory lists (which the window has twice) are made at
    // their first use, with the keyboard and the names as before.
    void hiddenPartsAreNotBuilt() {
        setMode("programmer");
        QVERIFY(!object("bitGrid"));
        clickKey("bitpad");
        QVERIFY(find("bitGrid"));
        QVERIFY(find("key_bit63"));
        clickKey("fullpad");
        QVERIFY(!find("bitGrid"));

        setMode("date");
        for (const char *field : {"key_from", "key_to"}) {
            QVERIFY(!need(field)->findChild<QObject *>("calendar_title"));
            click(need(field));
            QTRY_VERIFY(find("calendar_title"));
            QCOMPARE(nameOf(m_window->activeFocusItem()).section(',', 0, 0), QString("Calendar"));
            press(Qt::Key_Escape);
            QTRY_VERIFY(!overlayBusy());
        }

        // A window that has shown neither list yet.
        setMode("simple");
        reopenWindow();
        type("1+1=");
        QVERIFY(!object("historyList"));
        QVERIFY(!object("memoryList"));
        // The sheet of the narrow window: the keyboard is in it at once.
        press(Qt::Key_H, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(focusName(), QString("historyKeys"));
        QVERIFY2(nameOf(m_window->activeFocusItem()).startsWith("History, 1 of 1"),
                 qPrintable(nameOf(m_window->activeFocusItem())));
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QTRY_COMPARE(focusName(), QString("keyHandler"));
        reopenWindow();
        // The side pane of a wide one: first the tab shown, the other when
        // it is asked for.
        resize(800, 640);
        QVERIFY(find("historyList"));
        QVERIFY(!object("memoryList"));
        press(Qt::Key_M, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(focusName(), QString("memoryKeys"));
        QCOMPARE(nameOf(m_window->activeFocusItem()), QString("Memory, empty"));
        press(Qt::Key_H, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(focusName(), QString("historyKeys"));
        press(Qt::Key_Escape);
        QTRY_COMPARE(focusName(), QString("keyHandler"));
    }

    // ui-pages-10: the arrows in the "⋯" menu reach the entries shown and no
    // others, and every entry can be read.
    void sheetMenuReachesWhatIsShown() {
        const QStringList modes{"simple", "scientific", "programmer", "date", "finance", "converter", "standard"};
        for (const QString &mode : modes) {
            if (mode == "standard") {
                freshNotepad();
                type("5 km");
            } else {
                setMode(mode, mode == "converter" ? int(Converter::Length) : -1);
                m_sheets->forMode(mode)->addEntry("1 + 1", "2");
            }
            settle();
            QStringList enabled;
            const QStringList reached = menuByArrows();
            for (QQuickItem *item : allItems()) {
                if (!item->objectName().startsWith("sheetMenu") || !item->isVisible() || !item->property("text").isValid())
                    continue;
                if (item->isEnabled())
                    enabled << item->objectName();
                QQuickItem *label = item->property("contentItem").value<QQuickItem *>();
                QVERIFY(label);
                QVERIFY2(label->implicitWidth() <= label->width() + 0.5,
                         qPrintable(QString("%1: %2 needs %3, has %4").arg(mode, item->objectName())
                                        .arg(label->implicitWidth()).arg(label->width())));
            }
            QVERIFY2(!enabled.isEmpty(), qPrintable(mode));
            QCOMPARE(reached, enabled);
            closePopups();
        }
        QCOMPARE(m_sheets->forMode("programmer")->property("withPlans").toBool(), false);
        // In the smallest window the menu fits too.
        resize(320, 500);
        setMode("finance");
        press(Qt::Key_F10);
        QTRY_VERIFY(find("sheetMenuPlans"));
        QTRY_VERIFY(object("sheetMenu")->property("opened").toBool());
        for (const char *name : {"sheetMenuPlans", "sheetMenuEntries", "sheetMenuSaveAll"}) {
            QQuickItem *item = need(name);
            const QRectF r = item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
            QVERIFY2(r.left() >= 0 && r.right() <= 320 && r.top() >= 0 && r.bottom() <= 500, name);
        }
        closePopups();
        freshNotepad();
    }

    // ui-notepad-2: the question before a sheet closes has the keyboard, also
    // when a menu was open.
    void closeQuestionHasTheKeyboard() {
        const auto twoSheets = [&] {
            freshNotepad();
            press(Qt::Key_T, Qt::ControlModifier);
            type("5 km");
            QCOMPARE(m_notepad->sheets().size(), 2);
        };
        const auto enterCloses = [&] {
            QTRY_VERIFY(find("sheetCloseQuestion"));
            for (const char *menu : {"sheetMenu", "resultMenu"})
                if (QObject *o = object(menu))
                    QTRY_VERIFY_WITH_TIMEOUT(!o->property("visible").toBool(), OverlayExitMs);
            settle();
            press(Qt::Key_Return);
            QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
            QCOMPARE(m_notepad->sheets().size(), 1);
            QTRY_COMPARE(focusName(), QString("notepad"));
        };
        twoSheets();
        clickKey("sheetmenu");
        QTRY_VERIFY(object("sheetMenu") && object("sheetMenu")->property("opened").toBool());
        click(need("sheetMenuClose"));
        enterCloses();
        // Ctrl+W with the menu open, and with the result's menu open.
        twoSheets();
        press(Qt::Key_F10);
        QTRY_VERIFY(object("sheetMenu")->property("opened").toBool());
        press(Qt::Key_W, Qt::ControlModifier);
        enterCloses();
        twoSheets();
        rightClick(need("result_0"));
        QTRY_VERIFY(object("resultMenu") && object("resultMenu")->property("opened").toBool());
        press(Qt::Key_W, Qt::ControlModifier);
        enterCloses();
        // Without a question the keyboard goes back to the text.
        press(Qt::Key_F10);
        QTRY_VERIFY(object("sheetMenu")->property("opened").toBool());
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QTRY_COMPARE(focusName(), QString("notepad"));
        freshNotepad();
    }

    // ui-notepad-3: the line being typed stays in view when the notepad gets
    // lower; a view scrolled away from it stays where it is.
    void typedLineStaysInView() {
        resize(400, 500);
        freshNotepad();
        for (int i = 1; i <= 9; ++i) {
            type(qPrintable(QString::number(i)));
            press(Qt::Key_Return);
        }
        type("5 Pfund");
        press(Qt::Key_Escape);
        QTRY_VERIFY(find("answerAlways"));
        QTRY_VERIFY(caretInView());

        freshNotepad();
        QStringList lines;
        for (int i = 0; i < 300; ++i)
            lines << QString::number(i);
        QQuickItem *editor = need("notepad");
        editor->setProperty("text", lines.join('\n'));
        editor->setProperty("cursorPosition", editor->property("length"));
        resize(1200, 900);
        QTRY_VERIFY(caretInView());
        resize(1200, 500);
        QTRY_VERIFY(caretInView());
        // Scrolled to the top, away from the cursor: the view stays there.
        QQuickItem *flick = need("notepadFlick");
        flick->setProperty("contentY", 0.0);
        settle();
        QVERIFY(!caretInView());
        resize(1200, 700);
        QCOMPARE(flick->property("contentY").toReal(), 0.0);
        resize(1200, 500);
        QCOMPARE(flick->property("contentY").toReal(), 0.0);
        freshNotepad();
    }

    // ui-notepad-4, ui-extra-1: what was typed or what the AI wrote is shown
    // as text, never as markup; no image in it is loaded (a QML warning would
    // say so and fail the test).
    void typedMarkupIsText() {
        resize(800, 640);
        freshNotepad();
        type("5 + 3 # <img src=\"file:///nonexistent/pixel.png\"> <b>fett</b>");
        press(Qt::Key_Return);
        QTRY_COMPARE(m_calc->history().size(), 1);
        QVERIFY(find("history_0"));
        setMode("scientific");
        press(Qt::Key_H, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(focusName(), QString("historyKeys"));
        press(Qt::Key_Return);
        QCOMPARE(display(), QString("8"));
        settle();
        // Every text on the page and in the side pane that holds the tag.
        int shown = 0;
        for (QQuickItem *item : allItems()) {
            if (!item->isVisible() || !item->property("textFormat").isValid()
                || !item->property("text").toString().contains("<b>fett"))
                continue;
            ++shown;
            QCOMPARE(item->property("textFormat").toInt(), int(Qt::PlainText));
        }
        QVERIFY2(shown >= 2, qPrintable(QString::number(shown)));
        freshNotepad();
    }

    // ui-extra-1: a key's caption is plain text, and none relies on markup.
    void keyCaptionsArePlainText() {
        freshNotepad();
        for (const QString &mode : {QString("standard"), QString("simple"), QString("scientific"), QString("programmer")}) {
            setMode(mode);
            int captions = 0;
            for (QQuickItem *item : allItems()) {
                if (item->objectName() != "keylabel" || !item->property("textFormat").isValid())
                    continue;
                ++captions;
                QCOMPARE(item->property("textFormat").toInt(), int(Qt::PlainText));
            }
            QVERIFY(captions > 10);
        }
        // The tooltip of "AI ✓" holds the AI's line.
        setMode("standard");
        QQuickItem *key = nullptr;
        for (QQuickItem *item : allItems())
            if (item->objectName() == "useAiLine")
                key = item;
        QVERIFY(key);
        QObject *tip = nullptr;
        for (QObject *o : key->findChildren<QObject *>())
            if (o->objectName() == "useAiLineTip")
                tip = o;
        QVERIFY(tip);
        QCOMPARE(tip->property("textFormat").toInt(), int(Qt::PlainText));
    }

    // ui-notepad-5: Ctrl+Z after more was typed takes back only that; the
    // suggestion, ± or "show as" is a step of its own.
    void typingAfterCalcsOwnStepIsAnotherStep() {
        freshNotepad();
        type("5 Kilom");
        QTRY_VERIFY(find("suggestion_0"));
        press(Qt::Key_Tab);
        QCOMPARE(notepadText(), QString("5 Kilometer"));
        QSignalSpy changes(need("notepad"), SIGNAL(textChanged()));
        type(" + 3 km");
        press(Qt::Key_Escape);
        QCOMPARE(notepadText(), QString("5 Kilometer + 3 km"));
        QCOMPARE(changes.size(), 7);
        press(Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(notepadText(), QString("5 Kilometer"));
        press(Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(notepadText(), QString("5 Kilom"));
        QCOMPARE(need("notepad")->property("cursorPosition").toInt(), 7);
        press(Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(notepadText(), QString());
        press(Qt::Key_Escape);

        freshNotepad();
        type("12");
        clickKey("negate");
        const QString negated = notepadText();
        type("345");
        press(Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(notepadText(), negated);
        press(Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(notepadText(), QString("12"));
        // And forward again the same way.
        press(Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(notepadText(), negated);
        press(Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(notepadText(), negated + "345");
        freshNotepad();
    }

    // ui-notepad-6: a key works out the lines in view once, not for a moment
    // for other lines and then again.
    void aKeyAsksForTheLinesOnce() {
        freshNotepad();
        QStringList lines;
        for (int i = 0; i < 200; ++i)
            lines << QStringLiteral("%1 km + 3 km").arg(i);
        QQuickItem *editor = need("notepad");
        editor->setProperty("text", lines.join('\n'));
        settle();
        editor->setProperty("cursorPosition", m_notepad->lineStart(100) + 3);
        settle();
        QQuickItem *results = need("result_100")->parentItem();
        QVERIFY(results);
        QSignalSpy range(results, SIGNAL(rangeChanged()));
        QSignalSpy shown(results, SIGNAL(shownChanged()));
        QVERIFY(range.isValid() && shown.isValid());
        for (int i = 0; i < 5; ++i) {
            type("7");
            press(Qt::Key_Escape);
        }
        QVERIFY2(range.isEmpty(), qPrintable(QString::number(range.size())));
        QVERIFY2(shown.size() <= 5, qPrintable(QString::number(shown.size())));
        freshNotepad();
    }

    // ui-notepad-7: the navigation pane opened over a notepad menu has the
    // keyboard.
    void navigationOverAMenuTakesTheKeys() {
        for (const bool resultMenu : {false, true}) {
            freshNotepad();
            type("5 km");
            press(Qt::Key_Escape);
            QObject *menu = nullptr;
            if (resultMenu) {
                rightClick(need("result_0"));
                menu = object("resultMenu");
            } else {
                press(Qt::Key_F10);
                menu = object("sheetMenu");
            }
            QVERIFY(menu);
            QTRY_VERIFY(menu->property("opened").toBool());
            press(Qt::Key_0, Qt::AltModifier);
            QTRY_VERIFY(object("navigation")->property("opened").toBool());
            QTRY_VERIFY_WITH_TIMEOUT(!menu->property("visible").toBool(), OverlayExitMs);
            settle();
            press(Qt::Key_Down);
            press(Qt::Key_Return);
            QTRY_COMPARE(mode(), QString("simple"));
            QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
            QTRY_COMPARE(focusName(), QString("keyHandler"));
        }
        // Closed with nothing chosen: the keyboard types into the text again.
        freshNotepad();
        press(Qt::Key_0, Qt::AltModifier);
        QTRY_VERIFY(object("navigation")->property("opened").toBool());
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QTRY_COMPARE(focusName(), QString("notepad"));
        type("7");
        QCOMPARE(notepadText(), QString("7"));
        freshNotepad();
    }

    // ui-notepad-8: a title cut to 40 never ends in half a character, and the
    // file name made from it can be written.
    void titleNeverEndsInHalfACharacter() {
        const QString typed = QString(39, 'a') + QString::fromUtf8("😀 Urlaub");
        for (const QString &mode : {QString("standard"), QString("simple")}) {
            if (mode == "standard")
                freshNotepad();
            else
                setMode(mode);
            QGuiApplication::clipboard()->setText(typed);
            press(Qt::Key_F10);
            QTRY_VERIFY(find("sheetMenuRename"));
            QObject *menu = object("sheetMenu");
            QTRY_VERIFY(menu->property("opened").toBool());
            click(need("sheetMenuRename"));
            QTRY_VERIFY(find("sheetRenameField"));
            QTRY_VERIFY_WITH_TIMEOUT(!menu->property("visible").toBool(), OverlayExitMs);
            settle();
            press(Qt::Key_A, Qt::ControlModifier);
            press(Qt::Key_V, Qt::ControlModifier);
            press(Qt::Key_Return);
            QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
            const QString title = mode == "standard" ? m_notepad->sheets().constFirst()
                                                     : m_sheets->forMode(mode)->sheets().constFirst();
            QCOMPARE(title, QString(39, 'a'));
        }
        // A title saved by an older calc is mended when it is read.
        const QString half = QString(39, 'a') + QChar(0xD83D);
        QJsonObject sheet{{"title", half}, {"text", "1"}};
        m_notepad->restoreState(QJsonObject{{"sheets", QJsonArray{sheet}}, {"current", 0}});
        QCOMPARE(m_notepad->sheets().constFirst(), QString(39, 'a'));
        m_notepad->renameSheet(0, QString::fromUtf8("Rom 😀"));
        QCOMPARE(m_notepad->sheets().constFirst(), QString::fromUtf8("Rom 😀"));
        freshNotepad();
    }

    // ui-notepad-9: an answer button never has the keyboard behind the
    // history sheet of a narrow window.
    void answerBehindTheSheetIsNotPressed() {
        freshNotepad();
        type("5 Pfund");
        press(Qt::Key_Escape);
        press(Qt::Key_F6);
        QVERIFY2(focusName().startsWith("key_answer_"), qPrintable(focusName()));
        press(Qt::Key_H, Qt::ControlModifier);
        QTRY_VERIFY(object("sheet")->property("opened").toBool());
        press(Qt::Key_Return);
        press(Qt::Key_Space);
        QCOMPARE(m_notepad->property("current").toMap().value("state").toString(), QString("question"));
        QCOMPARE(notepadText(), QString("5 Pfund"));
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QTRY_COMPARE(focusName(), QString("notepad"));
        // Without the sheet F6 and Enter answer as before.
        press(Qt::Key_F6);
        QVERIFY2(focusName().startsWith("key_answer_"), qPrintable(focusName()));
        press(Qt::Key_Return);
        QTRY_COMPARE(m_notepad->property("current").toMap().value("state").toString(), QString("ok"));
        freshNotepad();
    }

    // ui-notepad-10: the info bar is under the notepad, and its button is
    // called what stands on it.
    void helpPlacesTheInfoBar() {
        const QVariant sections = object("help")->property("sections");
        const QString all = QString::fromUtf8(
            QJsonDocument::fromVariant(sections.value<QJSValue>().toVariant()).toJson(QJsonDocument::Compact));
        QVERIFY(!all.isEmpty());
        QVERIFY(!all.contains("info bar above the notepad"));
        QVERIFY2(all.contains("buttons under the notepad (AI ✓"), qPrintable(all.mid(all.indexOf("With no question"), 160)));
    }
};

CALC_TEST(FixUiTests)
#include "test_fix_ui.moc"
