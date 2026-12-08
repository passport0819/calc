#include <QtTest>

#include <QAccessible>

#include "testregistry.h"
#include "uiwindow.h"

// 0.15.0: calc with a screen reader. A screen reader learns what is on the
// screen through Qt's accessibility interfaces and the events Qt sends
// through them; these tests switch accessibility on the way a screen reader
// does (after the window is open), record every event, and read the
// interfaces of what has the keyboard. Orca itself is not part of the test:
// it only shows what calc hands to it.
//
// What each test proves:
//  - results and errors are announced (an Announcement event, polite) after
//    Enter or once the result settles, and not on every key;
//  - the keyboard is never on something nameless;
//  - the notepad's questions are answered with the keyboard (F6), Tab still
//    types a tab in the notepad;
//  - popups have a name and take the keyboard while open, and give it back;
//  - error and question lines of the notepad are read with their text;
//  - the "show as" menu of a result opens with the Menu key and Shift+F10;
//  - toggles and choices say whether they are on.
class ScreenReaderUiTests : public UiWindow {
    Q_OBJECT

    struct Event {
        QAccessible::Event type;
        QString message;
        int politeness;
    };
    static inline QList<Event> s_events;
    static inline QAccessible::UpdateHandler s_previousHandler = nullptr;

    static void updateHandler(QAccessibleEvent *event) {
        Event e{event->type(), QString(), -1};
        if (event->type() == QAccessible::Announcement) {
            auto *a = static_cast<QAccessibleAnnouncementEvent *>(event);
            e.message = a->message();
            e.politeness = int(a->politeness());
        }
        s_events << e;
    }

    // The announcements since the events were last cleared.
    static QStringList announcements() {
        QStringList out;
        for (const Event &e : std::as_const(s_events))
            if (e.type == QAccessible::Announcement)
                out << e.message;
        return out;
    }
    static bool allPolite() {
        for (const Event &e : std::as_const(s_events))
            if (e.type == QAccessible::Announcement && e.politeness != int(QAccessible::AnnouncementPoliteness::Polite))
                return false;
        return true;
    }
    static QString joined() { return announcements().join(" | "); }

    QAccessibleInterface *focusInterface() const {
        QQuickItem *item = m_window->activeFocusItem();
        return item ? QAccessible::queryAccessibleInterface(item) : nullptr;
    }
    QString focusAccessibleName() const {
        QAccessibleInterface *i = focusInterface();
        return i ? i->text(QAccessible::Name) : QStringLiteral("<no interface>");
    }
    QAccessible::State stateOf(QQuickItem *item) const {
        QAccessibleInterface *i = item ? QAccessible::queryAccessibleInterface(item) : nullptr;
        return i ? i->state() : QAccessible::State();
    }
    QString nameOf(QQuickItem *item) const {
        QAccessibleInterface *i = item ? QAccessible::queryAccessibleInterface(item) : nullptr;
        return i ? i->text(QAccessible::Name) : QStringLiteral("<no interface>");
    }

    // The popup the keyboard is in (its item right below the overlay), or
    // nullptr when the keyboard is in the window's own content.
    QQuickItem *focusLayer() const { return layerOf(m_window->activeFocusItem()); }

    // A popup has opened: the keyboard went into it, what has the keyboard
    // there has a name, and it or what it lies in within the popup (what a
    // screen reader reads out with it) names the popup. (Qt takes no
    // Accessible.name on a Popup itself.)
    void checkFocusInPopup(const QString &label, const QString &expectedName) {
        QTRY_VERIFY2(focusLayer(), qPrintable(label + ": the keyboard stayed outside, on " + focusName()));
        QQuickItem *layer = focusLayer();
        QVERIFY2(!focusAccessibleName().isEmpty() && focusAccessibleName() != "<no interface>",
                 qPrintable(QString("%1: the keyboard is on %2, named \"%3\"").arg(label, focusName(), focusAccessibleName())));
        QStringList names;
        for (QQuickItem *item = m_window->activeFocusItem(); item; item = item->parentItem()) {
            if (QAccessibleInterface *i = QAccessible::queryAccessibleInterface(item))
                names << i->text(QAccessible::Name);
            if (item == layer)
                break;
        }
        QVERIFY2(names.join(" / ").contains(expectedName),
                 qPrintable(QString("%1: read out as \"%2\"").arg(label, names.join(" / "))));
    }

private slots:
    void initTestCase() {
        openWindow("simple");
        if (QTest::currentTestFailed())
            return;
        // As a screen reader does it: after the window is there.
        s_previousHandler = QAccessible::installUpdateHandler(updateHandler);
        QAccessible::setActive(true);
        QVERIFY(QAccessible::isActive());
    }

    void cleanupTestCase() {
        closeWindow();
        // The other test classes of the run go on without a screen reader.
        QAccessible::installUpdateHandler(s_previousHandler);
        QAccessible::setActive(false);
    }

    void init() {
        startTest();
        resize(900, 700);
        setMode("simple");
        m_calc->press("C");
        settle();
        s_events.clear();
    }

    void cleanup() { endTest(); }

    // Gap 1: Enter in Simple says the result, an error says the error; the
    // digits typed before say nothing (the screen reader echoes keys itself).
    void announcesResultInSimple() {
        type("12+30");
        QCOMPARE(announcements().size(), 0);
        press(Qt::Key_Return);
        QTRY_VERIFY2(joined().contains("42"), qPrintable(joined()));
        QCOMPARE(announcements().size(), 1);
        QVERIFY(allPolite());
        s_events.clear();
        type("1/0");
        press(Qt::Key_Return);
        QTRY_VERIFY2(joined().contains("Cannot divide by zero"), qPrintable(joined()));
    }

    void announcesResultInScientificAndProgrammer() {
        setMode("scientific");
        s_events.clear();
        type("2+3*4");
        press(Qt::Key_Return);
        QTRY_VERIFY2(joined().contains("14"), qPrintable(joined()));
        QCOMPARE(announcements().size(), 1);
        setMode("programmer");
        m_programmer->press("C");
        settle();
        s_events.clear();
        type("5+3");
        press(Qt::Key_Return);
        QTRY_VERIFY2(joined().contains("8"), qPrintable(joined()));
        QCOMPARE(announcements().size(), 1);
    }

    // Finance and Date have no Enter for a result: it is said once it has
    // settled, once, however many keys led to it.
    void announcesSettledResultInFinanceAndDate() {
        setMode("finance");
        s_events.clear();
        // Four keys, four different results ("1", "10", "100", "1000"):
        // without the wait for the result to settle each would be said.
        type("1000");
        QTRY_COMPARE(announcements().size(), 1);
        const QString said = announcements().constFirst();
        // The whole text: the label and the value, or why there is none.
        const QString label = m_finance->property("mainLabel").toString();
        const QString value = m_finance->property("ok").toBool() ? m_finance->property("mainValue").toString()
                                                                  : m_finance->property("reason").toString();
        QVERIFY(!label.isEmpty() && !value.isEmpty());
        QCOMPARE(said, label + " " + value);
        // Nothing more once the 700 ms wait of the page is long over.
        QTest::qWait(1000);
        QCOMPARE(announcements().size(), 1);
        QVERIFY(allPolite());

        setMode("date");
        m_datecalc->setProperty("differenceMode", true);
        settle();
        s_events.clear();
        QQuickItem *to = find("key_to");
        QVERIFY(to);
        to->forceActiveFocus(Qt::TabFocusReason);
        settle();
        press(Qt::Key_Up);
        QTRY_VERIFY2(!announcements().isEmpty(), "no announcement after the date changed");
        const QString difference = m_datecalc->property("differenceText").toString();
        QVERIFY2(joined().contains(difference), qPrintable(joined() + " / " + difference));
    }

    // The notepad says the result of the line being typed once it settles,
    // an error with its message, a question with what it asks.
    void announcesNotepadLine() {
        setMode("standard");
        QQuickItem *editor = find("notepad");
        QVERIFY(editor);
        editor->setProperty("text", "");
        settle();
        s_events.clear();
        type("2+3");
        QTRY_VERIFY2(joined().contains("5"), qPrintable(joined()));
        QCOMPARE(announcements().size(), 1);
        QVERIFY(allPolite());
        // Enter: the line just finished is not said again. The page's
        // speech timer runs once more after the new line; it has run when
        // speechPending is false again, and it said nothing.
        QObject *page = root()->findChild<QObject *>("standardPage");
        QVERIFY(page);
        s_events.clear();
        press(Qt::Key_Return);
        QTRY_VERIFY(!page->property("speechPending").toBool());
        QVERIFY2(announcements().isEmpty(), qPrintable(joined()));
        s_events.clear();
        type("31.02.2026 - heute");
        QTRY_VERIFY2(joined().contains(m_notepad->current().value("message").toString())
                         && !m_notepad->current().value("message").toString().isEmpty(),
                     qPrintable(joined()));
        press(Qt::Key_Return);
        s_events.clear();
        type("2026-12-04 + 1 day");
        QTRY_VERIFY2(joined().contains("What does"), qPrintable(joined()));
        QVERIFY2(joined().contains("F6"), qPrintable(joined()));
        editor->setProperty("text", "");
        settle();
    }

    // Review F-003: switching the date calculation says the result now
    // shown, also when the switch changes no date.
    void dateModeSwitchSaysResult() {
        setMode("date");
        m_datecalc->setProperty("differenceMode", true);
        QTest::qWait(900);
        s_events.clear();
        m_datecalc->setProperty("differenceMode", false);
        const QString result = m_datecalc->property("resultText").toString();
        QVERIFY(!result.isEmpty());
        QTRY_VERIFY2(joined().contains(result), qPrintable(joined() + " / " + result));
        m_datecalc->setProperty("differenceMode", true);
        const QString difference = m_datecalc->property("differenceText").toString();
        QTRY_VERIFY2(joined().contains(difference), qPrintable(joined() + " / " + difference));
    }

    // Review F-002: a line typed and then left for another sheet at once is
    // not followed by the other sheet's line being said.
    void sheetSwitchSaysNoOtherLine() {
        setMode("standard");
        QQuickItem *editor = find("notepad");
        QVERIFY(editor);
        editor->setProperty("text", "");
        settle();
        type("100+1");
        press(Qt::Key_Return);
        type("200+2");
        QTRY_VERIFY2(joined().contains("202"), qPrintable(joined()));
        press(Qt::Key_Home, Qt::ControlModifier); // the cursor on "100+1": not said
        s_events.clear();
        press(Qt::Key_T, Qt::ControlModifier); // a new sheet
        QTRY_COMPARE(m_notepad->sheets().size(), 2);
        type("2+3");
        press(Qt::Key_PageUp, Qt::ControlModifier); // back, before the result settles
        QTRY_COMPARE(m_notepad->cursorLine(), 0);
        QTest::qWait(1200);
        QVERIFY2(!joined().contains("101"), qPrintable(joined()));
        // Back to one empty sheet.
        while (m_notepad->sheets().size() > 1)
            QVERIFY(m_notepad->closeSheet(int(m_notepad->sheets().size()) - 1));
        editor->setProperty("text", "");
        settle();
    }

    // Gap 2: in Simple, Scientific and Programmer the keyboard rests on the
    // key handler; it has a role and a name (the mode and the number).
    void focusHolderHasName() {
        for (const char *m : {"simple", "scientific", "programmer"}) {
            setMode(m);
            QCOMPARE(focusName(), QString("keyHandler"));
            QAccessibleInterface *i = focusInterface();
            QVERIFY2(i, m);
            QVERIFY2(i->role() != QAccessible::NoRole && i->role() != QAccessible::Client, m);
            QVERIFY2(i->text(QAccessible::Name).contains(textOf("modeTitle")), qPrintable(i->text(QAccessible::Name)));
            QVERIFY2(i->text(QAccessible::Name).contains(display()), qPrintable(i->text(QAccessible::Name)));
            QVERIFY(i->state().focusable);
            QAccessibleInterface *w = QAccessible::queryAccessibleInterface(m_window);
            QVERIFY(w && w->focusChild());
        }
    }

    // Gap 3: F6 goes from the notepad to the question's answers; the arrows
    // and Tab move between them and "always", Space or Enter answers, Esc
    // goes back. Tab in the notepad still types a tab.
    void answersQuestionByKeyboard() {
        setMode("standard");
        QQuickItem *editor = find("notepad");
        QVERIFY(editor);
        editor->setProperty("text", "");
        settle();
        type("2026-12-04 + 1 day");
        QTRY_COMPARE(m_notepad->current().value("state").toString(), QString("question"));
        QVERIFY(find("key_answer_date"));
        press(Qt::Key_F6);
        QVERIFY2(focusName().startsWith("key_answer_"), qPrintable(focusName()));
        const QString first = focusName();
        QVERIFY(!focusAccessibleName().isEmpty());
        press(Qt::Key_Right);
        QVERIFY2(focusName() != first, qPrintable(focusName()));
        press(Qt::Key_Left);
        QCOMPARE(focusName(), first);
        // Tab cycles through the answers and "always", never into the text.
        QStringList seen;
        for (int i = 0; i < 4; ++i) {
            press(Qt::Key_Tab);
            seen << focusName();
        }
        QVERIFY2(seen.contains("answerAlways"), qPrintable(seen.join(", ")));
        QVERIFY2(!editor->property("text").toString().contains('\t'), "Tab typed into the notepad");
        // Esc: back into the notepad, the question still open.
        press(Qt::Key_Escape);
        QCOMPARE(focusName(), QString("notepad"));
        QCOMPARE(m_notepad->current().value("state").toString(), QString("question"));
        // Answer "a date" with Enter.
        press(Qt::Key_F6);
        for (int i = 0; i < 4 && focusName() != "key_answer_date"; ++i)
            press(Qt::Key_Right);
        QCOMPARE(focusName(), QString("key_answer_date"));
        press(Qt::Key_Return);
        QTRY_VERIFY(m_notepad->current().value("state").toString() != "question");
        QCOMPARE(focusName(), QString("notepad"));
        // Tab in the notepad itself still types a tab.
        editor->setProperty("text", "");
        settle();
        press(Qt::Key_Tab);
        QVERIFY(editor->property("text").toString().contains('\t'));
        editor->setProperty("text", "");
        settle();
        // No question: F6 stays in the notepad.
        press(Qt::Key_F6);
        QCOMPARE(focusName(), QString("notepad"));
        // The help names both keys in the notepad's list.
        QObject *help = root()->findChild<QObject *>("help");
        QVERIFY(help);
        QStringList keys;
        for (const QVariant &section : help->property("sections").toList())
            if (section.toMap().value("title").toString() == "Standard (notepad)")
                for (const QVariant &row : section.toMap().value("rows").toList())
                    keys << row.toList().value(0).toString();
        QVERIFY2(keys.contains("F6"), qPrintable(keys.join(", ")));
        QVERIFY2(keys.contains("Menu / Shift+F10"), qPrintable(keys.join(", ")));
    }

    // Gap 4: each popup has a name, takes the keyboard while open and
    // gives it back when it closes.
    void popupsTakeTheKeyboard() {
        setMode("simple");
        press(Qt::Key_F1);
        checkFocusInPopup("help", "Keyboard shortcuts");
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(focusName(), QString("keyHandler"));

        click(find("key_nav"));
        checkFocusInPopup("navigation", "Navigation");
        // The arrows still choose in it, Enter takes the choice.
        press(Qt::Key_Down);
        press(Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(mode(), QString("scientific"));
        QCOMPARE(focusName(), QString("keyHandler"));

        click(find("key_trig"));
        checkFocusInPopup("trigonometry", "Trigonometry");
        // Typing still reaches the calculator.
        type("7");
        QCOMPARE(display(), QString("7"));
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(focusName(), QString("keyHandler"));

        click(find("key_func"));
        checkFocusInPopup("function", "Function");
        closePopups();

        setMode("programmer");
        click(find("key_bitwise"));
        checkFocusInPopup("bitwise", "Bitwise");
        closePopups();
        click(find("key_bitshift"));
        checkFocusInPopup("bit shift", "Bit shift");
        closePopups();

        press(Qt::Key_F10);
        checkFocusInPopup("sheet menu", "Sheet menu");
        closePopups();

        // The calendar: opened from the date field by keyboard, the arrows
        // still move in it, and the keyboard returns to the field.
        setMode("date");
        QQuickItem *from = find("key_from");
        QVERIFY(from);
        from->forceActiveFocus(Qt::TabFocusReason);
        settle();
        press(Qt::Key_Space);
        checkFocusInPopup("calendar", "Calendar");
        const QString before = focusAccessibleName();
        press(Qt::Key_Right);
        QVERIFY2(focusAccessibleName() != before, qPrintable(focusAccessibleName()));
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(focusName(), QString("key_from"));

        // The unit list of the converter.
        setMode("converter", 2);
        QQuickItem *unit = find("key_unit0");
        QVERIFY(unit);
        unit->forceActiveFocus(Qt::TabFocusReason);
        settle();
        press(Qt::Key_Space);
        checkFocusInPopup("unit list", "Input unit");
        const int was = unit->property("highlightedIndex").toInt();
        const QString unitBefore = focusAccessibleName();
        press(Qt::Key_Down);
        QCOMPARE(unit->property("highlightedIndex").toInt(), was + 1);
        // As in the calendar: the entry reached is what the reader hears.
        // Known gap (audit of 07.12.2026, R42); remove the mark with the fix.
        QEXPECT_FAIL("", "R42: the unit list does not name the entry the arrows reach", Continue);
        QVERIFY2(focusAccessibleName() != unitBefore, qPrintable(focusAccessibleName()));
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(focusName(), QString("key_unit0"));
    }

    // Gap 4, the dialogs: the template list, the rename field, the
    // questions before closing a sheet, replacing a file and closing with
    // nothing saved take the keyboard, and what has it there has a name.
    void dialogsTakeTheKeyboard() {
        setMode("standard");
        QObject *page = root()->findChild<QObject *>("standardPage");
        QVERIFY(page);
        // Known gaps of 0.15.0 (audit of 07.12.2026, R34 and R40): what has
        // the keyboard in these dialogs has no name yet. Marked as expected
        // failures, so the test turns red (XPASS) the moment the fix lands
        // and the mark must go.
        const QHash<QString, const char *> knownNameless{
            {"sheetRename", "R40: the rename field has no accessible name"},
            {"sheetCloseConfirm", "R40: the question before closing a sheet has no accessible name"},
            {"replaceConfirm", "R40: the question before replacing a file has no accessible name"},
            {"unsavedClose", "R34: the focus item of the dialog has no role and no name"},
        };
        const QList<QPair<QObject *, QString>> dialogs{
            {page, "templatePicker"}, {page, "sheetRename"}, {page, "sheetCloseConfirm"},
            {page, "replaceConfirm"}, {root(), "unsavedClose"}};
        for (const auto &[parent, name] : dialogs) {
            QObject *dialog = parent->findChild<QObject *>(name);
            QVERIFY2(dialog, qPrintable(name));
            QVERIFY(QMetaObject::invokeMethod(dialog, "open"));
            QTRY_VERIFY2(focusLayer(), qPrintable(name + ": the keyboard stayed outside, on " + focusName()));
            const QString said = focusAccessibleName();
            if (knownNameless.contains(name))
                QEXPECT_FAIL("", knownNameless.value(name), Continue);
            QVERIFY2(!said.isEmpty() && said != "<no interface>",
                     qPrintable(QString("%1: the keyboard is on %2, named \"%3\"").arg(name, focusName(), said)));
            closePopups();
        }
    }

    // Gap 6: an error line and a question line are read with their text.
    void notepadLinesReadWithText() {
        setMode("standard");
        QQuickItem *editor = find("notepad");
        QVERIFY(editor);
        editor->setProperty("text", "31.02.2026 - heute\n2026-11-03 + 1 day\n");
        settle();
        QTRY_COMPARE(m_notepad->linesFrom(1, 1).value(0).toMap().value("state").toString(), QString("question"));
        QQuickItem *error = find("result_0");
        QQuickItem *question = find("result_1");
        QVERIFY(error && question);
        const QString message = m_notepad->linesFrom(0, 1).value(0).toMap().value("message").toString();
        QVERIFY(!message.isEmpty());
        QVERIFY2(nameOf(error).contains(message), qPrintable(nameOf(error)));
        QVERIFY2(nameOf(error).contains("Line 1"), qPrintable(nameOf(error)));
        QVERIFY2(nameOf(question).contains("What does"), qPrintable(nameOf(question)));
        QVERIFY2(nameOf(question).contains("Line 2"), qPrintable(nameOf(question)));
        editor->setProperty("text", "");
        settle();
    }

    // Gap 7: the Menu key and Shift+F10 open the "show as" menu of the line
    // with the cursor; Enter on an entry writes it into the line.
    void resultMenuByKeyboard() {
        setMode("standard");
        QQuickItem *editor = find("notepad");
        QVERIFY(editor);
        editor->setProperty("text", "");
        settle();
        type("5 km in m");
        QTRY_COMPARE(m_notepad->current().value("state").toString(), QString("ok"));
        QObject *menu = m_root->findChild<QObject *>("resultMenu");
        QVERIFY(menu);
        press(Qt::Key_Menu);
        QTRY_VERIFY(menu->property("visible").toBool());
        checkFocusInPopup("result menu", "5");
        closePopups();
        QCOMPARE(focusName(), QString("notepad"));
        press(Qt::Key_F10, Qt::ShiftModifier);
        QTRY_VERIFY(menu->property("visible").toBool());
        closePopups();
        // On a line without a result there is nothing to show another way.
        press(Qt::Key_Return);
        press(Qt::Key_Menu);
        settle();
        QVERIFY(!menu->property("visible").toBool());
        editor->setProperty("text", "");
        settle();
    }

    // Gap 8: what is on says so.
    void togglesSayTheirState() {
        setMode("programmer");
        // The radix being typed in.
        for (const char *r : {"radixHEX", "radixDEC", "radixOCT", "radixBIN"}) {
            QQuickItem *row = find(QString("key_") + r);
            QVERIFY2(row, r);
            const QAccessible::State s = stateOf(row);
            QVERIFY2(s.checkable, r);
            QCOMPARE(bool(s.checked), QString(r) == "radixDEC");
        }
        clickKey("radixHEX");
        QTRY_VERIFY(stateOf(find("key_radixHEX")).checked);
        QVERIFY(!stateOf(find("key_radixDEC")).checked);
        clickKey("radixDEC");
        // Full keypad or bits.
        QVERIFY(stateOf(find("key_fullpad")).checkable);
        QVERIFY(stateOf(find("key_fullpad")).checked);
        QVERIFY(!stateOf(find("key_bitpad")).checked);
        clickKey("bitpad");
        QTRY_VERIFY(stateOf(find("key_bitpad")).checked);
        QVERIFY(!stateOf(find("key_fullpad")).checked);
        clickKey("fullpad");
        QVERIFY(stateOf(find("key_fullpad")).checked);
        // A click on the keypad already shown leaves it on, for the reader too.
        clickKey("fullpad");
        QVERIFY(stateOf(find("key_fullpad")).checked);
        QVERIFY(!stateOf(find("key_bitpad")).checked);

        setMode("scientific");
        QVERIFY(stateOf(find("key_F-E")).checkable);
        QVERIFY(!stateOf(find("key_F-E")).checked);
        clickKey("F-E");
        QTRY_VERIFY(stateOf(find("key_F-E")).checked);
        clickKey("F-E");
        QTRY_VERIFY(!stateOf(find("key_F-E")).checked);
        QVERIFY(stateOf(find("key_second")).checkable);
        QVERIFY(!stateOf(find("key_second")).checked);
        clickKey("second");
        QTRY_VERIFY(stateOf(find("key_second")).checked);
        clickKey("second");
        click(find("key_trig"));
        QTRY_VERIFY(find("key_hyp"));
        QVERIFY(stateOf(find("key_hyp")).checkable);
        QVERIFY(!stateOf(find("key_hyp")).checked);
        clickKey("hyp");
        QTRY_VERIFY(stateOf(find("key_hyp")).checked);
        QVERIFY(stateOf(find("key_trig2nd")).checkable);
        clickKey("hyp");
        closePopups();

        // The day of the date field, in its calendar.
        setMode("date");
        click(find("key_from"));
        QTRY_VERIFY(overlayBusy());
        int selected = 0;
        for (QQuickItem *item : allItems()) {
            if (!item->isVisible() || !item->objectName().startsWith("day_"))
                continue;
            if (stateOf(item).selected) {
                ++selected;
                QVERIFY2(item->property("selected").toBool(), qPrintable(item->objectName()));
            }
        }
        QCOMPARE(selected, 1);
        closePopups();

        // The unit chosen, in the converter's list.
        setMode("converter", 2);
        QQuickItem *unit = find("key_unit0");
        QVERIFY(unit);
        click(unit);
        QTRY_VERIFY(overlayBusy());
        const int current = unit->property("currentIndex").toInt();
        QQuickItem *list = find("choices");
        QVERIFY(list);
        int selectedUnits = 0;
        for (QQuickItem *item : allItems()) {
            if (!item->isVisible() || !list->isAncestorOf(item))
                continue;
            QAccessibleInterface *i = QAccessible::queryAccessibleInterface(item);
            if (!i || i->text(QAccessible::Name).isEmpty() || i->role() == QAccessible::List)
                continue;
            if (i->state().selected) {
                ++selectedUnits;
                QCOMPARE(item->property("index").toInt(), current);
            }
        }
        QCOMPARE(selectedUnits, 1);
        closePopups();
    }

    // Review F-001: every entry of a drop-down shows and says its text,
    // also for a plain list of words (calculation mode) and for a count
    // (years, months, days), which have no text role.
    void dropDownEntriesHaveText() {
        const QList<QPair<QString, QString>> pickers = {
            {"key_datemode", "Add or subtract days"},
            {"key_years", "3"},
            {"key_unit0", ""},
        };
        for (const auto &[name, expected] : pickers) {
            if (name == "key_unit0")
                setMode("converter", 2);
            else
                setMode("date");
            if (name == "key_years") {
                // The counts show in the "add or subtract" mode.
                QQuickItem *mode = find("key_datemode");
                QVERIFY(mode);
                QMetaObject::invokeMethod(mode, "activated", Q_ARG(int, 1));
                QTRY_VERIFY(find(name) && find(name)->isVisible());
            }
            QQuickItem *picker = find(name);
            QVERIFY2(picker, qPrintable(name));
            click(picker);
            QTRY_VERIFY(overlayBusy());
            QQuickItem *list = find("choices");
            QVERIFY(list);
            QStringList texts;
            int entries = 0;
            for (QQuickItem *item : allItems()) {
                if (!item->isVisible() || !list->isAncestorOf(item) || !item->property("index").isValid()
                    || !item->property("highlighted").isValid())
                    continue;
                ++entries;
                const QString text = item->property("text").toString();
                QVERIFY2(!text.isEmpty(), qPrintable(name + " entry " + item->property("index").toString()));
                QAccessibleInterface *i = QAccessible::queryAccessibleInterface(item);
                QVERIFY(i);
                QCOMPARE(i->text(QAccessible::Name), text);
                texts << text;
            }
            QVERIFY2(entries > 1, qPrintable(name));
            if (!expected.isEmpty())
                QVERIFY2(texts.contains(expected), qPrintable(name + ": " + texts.join(", ")));
            closePopups();
        }
    }
};

CALC_TEST(ScreenReaderUiTests)
#include "test_ui_screenreader.moc"
