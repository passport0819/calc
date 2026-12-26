#include <QtTest>

#include <QAccessible>
#include <QClipboard>
#include <QGuiApplication>

#include "testregistry.h"
#include "uiwindow.h"

// Audit of 07.12.2026, package E: what each mode's page offers only to the
// mouse, reached by keyboard (and named for a screen reader).
//  - R23: Programmer's shift modes and the bit keypad (Tab stops, the arrows
//    in the shift flyout and on the bits, Space or Enter presses).
//  - R25: the converter's field typed into, switched with F6.
//  - R26: Finance scrolls with PgUp/PgDn.
//  - R27: Finance copies its plan with Ctrl+Shift+C.
//  - R35: Scientific's tanh, atanh (Alt+T, Alt+Shift+T) and →deg (Shift+M).
//  - R42: the open unit list names the entry the arrows reach.
//  - R43: the converter's fields are named by role and say which is typed in.
//  - R44: "Update rates" is a Tab stop.
// Accessibility is switched on as a screen reader does, so names, states and
// announcements are what a reader would get.
class AuditEUiTests : public UiWindow {
    Q_OBJECT

    static inline QStringList s_announcements;
    static inline QAccessible::UpdateHandler s_previousHandler = nullptr;

    static void updateHandler(QAccessibleEvent *event) {
        if (event->type() == QAccessible::Announcement)
            s_announcements << static_cast<QAccessibleAnnouncementEvent *>(event)->message();
    }

    QString nameOf(QQuickItem *item) const {
        QAccessibleInterface *i = item ? QAccessible::queryAccessibleInterface(item) : nullptr;
        return i ? i->text(QAccessible::Name) : QStringLiteral("<no interface>");
    }
    QAccessible::State stateOf(QQuickItem *item) const {
        QAccessibleInterface *i = item ? QAccessible::queryAccessibleInterface(item) : nullptr;
        return i ? i->state() : QAccessible::State();
    }
    QString focusAccessibleName() const { return nameOf(m_window->activeFocusItem()); }

    // Puts the keyboard back on the window's key handler.
    void unfocus() {
        if (QQuickItem *handler = find("keyHandler"))
            handler->forceActiveFocus();
        settle();
        QCOMPARE(focusName(), QString("keyHandler"));
    }

    // Presses Tab until the keyboard is on `name`; false after a round.
    bool tabTo(const QString &name) {
        for (int i = 0; i < 20; ++i) {
            QTest::keyClick(m_window, Qt::Key_Tab);
            settle();
            if (focusName() == name)
                return true;
        }
        return false;
    }

private slots:
    void initTestCase() {
        openWindow("programmer");
        if (QTest::currentTestFailed())
            return;
        s_previousHandler = QAccessible::installUpdateHandler(updateHandler);
        QAccessible::setActive(true);
        QVERIFY(QAccessible::isActive());
    }

    void cleanupTestCase() {
        closeWindow();
        QAccessible::installUpdateHandler(s_previousHandler);
        QAccessible::setActive(false);
    }

    void init() {
        startTest();
        s_announcements.clear();
    }

    void cleanup() {
        closePopups();
        endTest();
    }

    // R23: the shift modes without a mouse. Tab reaches "Bit shift", Space
    // opens its flyout, the arrows move in it (each entry is named), Enter
    // picks; 0x81 in BYTE then rotates with "<" (RoL(81) = 3).
    void programmerShiftModesByKeyboard() {
        setMode("programmer");
        m_programmer->press("C");
        m_programmer->setShiftMode("arithmetic");
        unfocus();
        QVERIFY2(tabTo("key_bitshift"), qPrintable(focusName()));
        QVERIFY(ringOf(find("key_bitshift")));
        press(Qt::Key_Space);
        QTRY_VERIFY(find("key_shift_logical"));
        const QString first = focusAccessibleName();
        QVERIFY2(first.contains("Arithmetic shift"), qPrintable(first));
        press(Qt::Key_Down);
        QVERIFY2(focusAccessibleName().contains("Logical shift"), qPrintable(focusAccessibleName()));
        QVERIFY(ringOf(find("key_shift_logical")));
        press(Qt::Key_Down);
        press(Qt::Key_Return);
        QTRY_VERIFY(!overlayBusy());
        QCOMPARE(m_programmer->shiftMode(), QString("rotate"));
        // The keyboard is back on the button, which says the mode.
        QCOMPARE(focusName(), QString("key_bitshift"));
        QVERIFY2(focusAccessibleName().contains("Rotate circular shift"), qPrintable(focusAccessibleName()));
        // Enter on a stop presses it; it is no "=".
        press(Qt::Key_Return);
        QTRY_VERIFY(find("key_shift_logical"));
        press(Qt::Key_Up);
        press(Qt::Key_Space);
        QTRY_VERIFY(!overlayBusy());
        QCOMPARE(m_programmer->shiftMode(), QString("logical"));
        // Esc closes it with nothing chosen.
        press(Qt::Key_Space);
        QTRY_VERIFY(find("key_shift_logical"));
        press(Qt::Key_Down);
        press(Qt::Key_Escape);
        QTRY_VERIFY(!overlayBusy());
        QCOMPARE(m_programmer->shiftMode(), QString("logical"));
        QCOMPARE(focusName(), QString("key_bitshift"));
        press(Qt::Key_Space);
        QTRY_VERIFY(find("key_shift_logical"));
        press(Qt::Key_Down);
        press(Qt::Key_Return);
        QTRY_VERIFY(!overlayBusy());
        QCOMPARE(m_programmer->shiftMode(), QString("rotate"));

        // The audit's case: typed digits still reach the number.
        press(Qt::Key_F4);
        press(Qt::Key_F5);
        type("81");
        type("<");
        QCOMPARE(m_programmer->hex(), QString("3"));
        m_programmer->press("C");
        m_programmer->setShiftMode("arithmetic");
        m_programmer->press("QWORD");
        m_programmer->press("DEC");
        unfocus();
    }

    // R23: the bit keypad without a mouse: Tab to the keypad key, Space
    // shows the bits, Tab to them; the arrows choose a bit (named with its
    // state), Space or Enter toggles it.
    void programmerBitPadByKeyboard() {
        setMode("programmer");
        m_programmer->press("C");
        unfocus();
        QVERIFY2(tabTo("key_bitpad"), qPrintable(focusName()));
        press(Qt::Key_Space);
        QTRY_VERIFY(find("key_bit0"));
        QVERIFY(stateOf(find("key_bitpad")).checked);
        QVERIFY2(tabTo("bitGrid"), qPrintable(focusName()));
        QVERIFY(ringOf(find("key_bit0")));
        QVERIFY2(focusAccessibleName().contains("Bit 0"), qPrintable(focusAccessibleName()));
        press(Qt::Key_Space);
        QCOMPARE(m_programmer->dec(), QString("1"));
        QVERIFY2(focusAccessibleName().contains("set"), qPrintable(focusAccessibleName()));
        // ← is the next bit up, ↑ sixteen bits up.
        press(Qt::Key_Left);
        QVERIFY(ringOf(find("key_bit1")));
        QVERIFY(!ringOf(find("key_bit0")));
        press(Qt::Key_Return);
        QCOMPARE(m_programmer->dec(), QString("3"));
        press(Qt::Key_Up);
        QVERIFY2(focusAccessibleName().contains("Bit 17"), qPrintable(focusAccessibleName()));
        press(Qt::Key_Space);
        QCOMPARE(m_programmer->dec(), QString("131,075"));
        press(Qt::Key_Down);
        press(Qt::Key_Right);
        QVERIFY2(focusAccessibleName().contains("Bit 0"), qPrintable(focusAccessibleName()));
        // Not below bit 0, not above the word size.
        press(Qt::Key_Right);
        press(Qt::Key_Down);
        QVERIFY2(focusAccessibleName().contains("Bit 0"), qPrintable(focusAccessibleName()));
        press(Qt::Key_F4);
        for (int i = 0; i < 10; ++i)
            press(Qt::Key_Left);
        QVERIFY2(focusAccessibleName().contains("Bit 7"), qPrintable(focusAccessibleName()));
        press(Qt::Key_F12);
        // Typing still reaches the number, and Esc clears it.
        press(Qt::Key_Escape);
        type("12");
        QCOMPARE(m_programmer->dec(), QString("12"));
        QCOMPARE(focusName(), QString("bitGrid"));
        // Back to the full keypad by keyboard.
        QVERIFY2(tabTo("key_fullpad"), qPrintable(focusName()));
        press(Qt::Key_Return);
        QTRY_VERIFY(find("key_7"));
        QCOMPARE(m_programmer->dec(), QString("12"));
        m_programmer->press("C");
        unfocus();
    }

    // Review of PR #9: a bit clicked while the keypad has the keyboard is
    // the bit the ring shows and the next Space toggles, not the one the
    // arrows had reached before.
    void programmerBitClickMovesKeyboardBit() {
        setMode("programmer");
        m_programmer->press("C");
        unfocus();
        QVERIFY2(tabTo("key_bitpad"), qPrintable(focusName()));
        press(Qt::Key_Space);
        QTRY_VERIFY(find("key_bit0"));
        QVERIFY2(tabTo("bitGrid"), qPrintable(focusName()));
        QVERIFY(!ringOf(find("key_bit5")));
        clickKey("bit5");
        QCOMPARE(m_programmer->dec(), QString("32"));
        QCOMPARE(focusName(), QString("bitGrid"));
        QVERIFY(ringOf(find("key_bit5")));
        QVERIFY2(focusAccessibleName().contains("Bit 5"), qPrintable(focusAccessibleName()));
        press(Qt::Key_Space);
        QCOMPARE(m_programmer->dec(), QString("0"));
        QVERIFY2(tabTo("key_fullpad"), qPrintable(focusName()));
        press(Qt::Key_Return);
        QTRY_VERIFY(find("key_7"));
        m_programmer->press("C");
        unfocus();
    }

    // Review of PR #9: the open shift flyout takes only the unmodified
    // arrows, Space and Enter; Shift+Enter still evaluates, as it does with
    // the flyout closed, and Shift+arrows move nothing in it.
    void programmerShiftFlyoutLeavesModifiedKeys() {
        setMode("programmer");
        m_programmer->press("C");
        m_programmer->setShiftMode("arithmetic");
        unfocus();
        type("5+3");
        QVERIFY2(tabTo("key_bitshift"), qPrintable(focusName()));
        press(Qt::Key_Space);
        QTRY_VERIFY(find("key_shift_logical"));
        press(Qt::Key_Down, Qt::ShiftModifier);
        press(Qt::Key_Return, Qt::ShiftModifier);
        QCOMPARE(m_programmer->shiftMode(), QString("arithmetic"));
        QCOMPARE(m_programmer->dec(), QString("8"));
        QVERIFY(find("key_shift_logical"));
        // The unmodified keys still choose, from the first entry.
        press(Qt::Key_Down);
        press(Qt::Key_Return);
        QTRY_VERIFY(!overlayBusy());
        QCOMPARE(m_programmer->shiftMode(), QString("logical"));
        m_programmer->press("C");
        m_programmer->setShiftMode("arithmetic");
        unfocus();
    }

    // R25: F6 switches the field typed into, wherever the keyboard is on
    // the converter page, and says which one it is now.
    void converterFieldSwitchByKeyboard() {
        setMode("converter", Converter::Length);
        m_converter->setActiveField(0);
        m_converter->press("CE");
        unfocus();
        press(Qt::Key_F6);
        QCOMPARE(m_converter->activeField(), 1);
        QVERIFY2(!s_announcements.isEmpty(), "F6 said nothing");
        type("30");
        QCOMPARE(m_converter->toValue(), QString("30"));
        // From a unit list too.
        QVERIFY(tabTo("key_unit0"));
        press(Qt::Key_F6);
        QCOMPARE(m_converter->activeField(), 0);
        QCOMPARE(focusName(), QString("key_unit0"));
        m_converter->press("CE");
        unfocus();
    }

    // R43: the field typed into is the input, by name and state, wherever
    // it is; so are the unit lists.
    void converterNamesFollowTheFieldTypedInto() {
        setMode("converter", Converter::Length);
        m_converter->setActiveField(0);
        settle();
        QQuickItem *top = find("key_field0");
        QQuickItem *bottom = find("key_field1");
        QVERIFY(top && bottom);
        QVERIFY2(nameOf(top).startsWith("Input value"), qPrintable(nameOf(top)));
        QVERIFY2(nameOf(bottom).startsWith("Output value"), qPrintable(nameOf(bottom)));
        QVERIFY(stateOf(top).checkable && stateOf(top).checked);
        QVERIFY(!stateOf(bottom).checked);
        QCOMPARE(nameOf(find("key_unit0")), QString("Input unit"));
        m_converter->setActiveField(1);
        settle();
        QVERIFY2(nameOf(top).startsWith("Output value"), qPrintable(nameOf(top)));
        QVERIFY2(nameOf(bottom).startsWith("Input value"), qPrintable(nameOf(bottom)));
        QVERIFY(!stateOf(top).checked);
        QVERIFY(stateOf(bottom).checked);
        QCOMPARE(nameOf(find("key_unit0")), QString("Output unit"));
        QCOMPARE(nameOf(find("key_unit1")), QString("Input unit"));
        m_converter->setActiveField(0);
        settle();
    }

    // R42: the open unit list says the entry the arrows have reached.
    void unitListNamesTheMarkedEntry() {
        setMode("converter", Converter::Length);
        QQuickItem *unit = find("key_unit0");
        QVERIFY(unit);
        unit->forceActiveFocus(Qt::TabFocusReason);
        settle();
        // The pointer rests away from the list (see converterWorksWithTab).
        QTest::mouseMove(m_window, QPoint(m_window->width() / 2, 2));
        press(Qt::Key_Space);
        QObject *popup = unit->property("popup").value<QObject *>();
        QTRY_VERIFY(popup->property("opened").toBool());
        const QString before = focusAccessibleName();
        press(Qt::Key_Down);
        const QString after = focusAccessibleName();
        QVERIFY2(after != before, qPrintable(after));
        const int marked = unit->property("highlightedIndex").toInt();
        QString text;
        QMetaObject::invokeMethod(unit, "textAt", Q_RETURN_ARG(QString, text), Q_ARG(int, marked));
        QVERIFY2(after.contains(text) && after.contains("Input unit"), qPrintable(after + " / " + text));
        press(Qt::Key_Escape);
        QTRY_VERIFY(!overlayBusy());
        // The keyboard goes back to the drop-down from the event loop
        // (PopupKeys.giveBack), so only after that somewhere else.
        settle();
        QCOMPARE(focusName(), QString("key_unit0"));
        unfocus();
    }

    // R44: "Update rates" is a Tab stop in Currency; Enter fetches.
    void updateRatesByKeyboard() {
        setMode("converter", Converter::Currency);
        unfocus();
        QVERIFY2(tabTo("key_updaterates"), qPrintable(focusName()));
        QVERIFY(ringOf(find("key_updaterates")));
        QSignalSpy rates(m_converter, &Converter::ratesChanged);
        press(Qt::Key_Return);
        QTRY_VERIFY(rates.count() > 0);
        QTRY_VERIFY(!m_converter->ratesLoading());
        // The keyboard stays there.
        QCOMPARE(focusName(), QString("key_updaterates"));
        setMode("converter", Converter::Length);
        unfocus();
    }

    // R26: PgDn and PgUp scroll the finance page, from a field and from
    // the window's key handler, to the end of a long plan and back.
    void financeScrollsByKeyboard() {
        setMode("finance");
        m_finance->clear();
        m_finance->setCalculation(Finance::Loan);
        m_finance->setInput("loan.amount", "200000");
        m_finance->setInput("loan.rate", "3.5");
        m_finance->setInput("loan.years", "30");
        settle();
        QQuickItem *flick = find("financeFlick");
        QVERIFY(flick);
        flick->setProperty("contentY", 0);
        QVERIFY(flick->property("interactive").toBool());
        QQuickItem *field = find("field_loan_amount");
        QVERIFY(field);
        field->forceActiveFocus(Qt::TabFocusReason);
        settle();
        const qreal last = flick->property("contentHeight").toReal() - flick->height();
        press(Qt::Key_PageDown);
        QVERIFY2(flick->property("contentY").toReal() > 0, "PgDn did not scroll");
        QCOMPARE(focusName(), QString("field_loan_amount"));
        for (int i = 0; i < 40; ++i)
            press(Qt::Key_PageDown);
        QCOMPARE(flick->property("contentY").toReal(), last);
        press(Qt::Key_PageUp);
        QVERIFY(flick->property("contentY").toReal() < last);
        unfocus();
        for (int i = 0; i < 40; ++i)
            press(Qt::Key_PageUp);
        QCOMPARE(flick->property("contentY").toReal(), 0.0);
        press(Qt::Key_PageDown);
        QVERIFY2(flick->property("contentY").toReal() > 0, "PgDn on the key handler did not scroll");
        flick->setProperty("contentY", 0);
        m_finance->clear();
        unfocus();
    }

    // R27: Ctrl+Shift+C copies the plan, from a field and from the key
    // handler.
    void financeCopiesPlanByKeyboard() {
        setMode("finance");
        m_finance->clear();
        m_finance->setCalculation(Finance::Loan);
        m_finance->setInput("loan.amount", "10000");
        m_finance->setInput("loan.rate", "12");
        m_finance->setInput("loan.years", "2");
        settle();
        QVERIFY(!m_finance->planText().isEmpty());
        QQuickItem *field = find("field_loan_amount");
        QVERIFY(field);
        field->forceActiveFocus(Qt::TabFocusReason);
        settle();
        QGuiApplication::clipboard()->clear();
        press(Qt::Key_C, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(QGuiApplication::clipboard()->text(), m_finance->planText());
        QVERIFY(find("financePlanNote"));
        unfocus();
        QGuiApplication::clipboard()->clear();
        press(Qt::Key_C, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(QGuiApplication::clipboard()->text(), m_finance->planText());
        QGuiApplication::clipboard()->clear();
        m_finance->clear();
        unfocus();
    }

    // R35: tanh (Alt+T), atanh (Alt+Shift+T) and →deg (Shift+M) in
    // Scientific; Ctrl+T is still the sheet key.
    void scientificHyperbolicTangentAndDegreesByKeyboard() {
        setMode("scientific");
        m_calc->press("C");
        unfocus();
        type("0.5");
        press(Qt::Key_T, Qt::AltModifier);
        QVERIFY2(display().startsWith("0.46211715726"), qPrintable(display()));
        m_calc->press("C");
        type("0.5");
        press(Qt::Key_T, Qt::AltModifier | Qt::ShiftModifier);
        QVERIFY2(display().startsWith("0.54930614433"), qPrintable(display()));
        m_calc->press("C");
        type("1.3");
        press(Qt::Key_M, Qt::ShiftModifier);
        QCOMPARE(display(), QString("1.5"));
        // M alone is still →dms.
        m_calc->press("C");
        type("1.5");
        press(Qt::Key_M);
        QCOMPARE(display(), QString("1.3"));
        m_calc->press("C");
        unfocus();
    }
};

CALC_TEST(AuditEUiTests)
#include "test_audit_e.moc"
