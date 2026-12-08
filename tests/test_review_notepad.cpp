#include <QtTest>

#include <QAccessible>

#include "testregistry.h"
#include "uiwindow.h"

// Review of PR #9 (release 0.16.0) by the automated reviewer: the findings
// about the notepad's speech, the template picker and the history and
// memory lists that were confirmed. Each test is named after what it proves.
class ReviewNotepadUiTests : public UiWindow {
    Q_OBJECT

    struct Event {
        QAccessible::Event type;
        QString message;
    };
    static inline QList<Event> s_events;
    static inline QAccessible::UpdateHandler s_previousHandler = nullptr;

    static void updateHandler(QAccessibleEvent *event) {
        Event e{event->type(), QString()};
        if (event->type() == QAccessible::Announcement)
            e.message = static_cast<QAccessibleAnnouncementEvent *>(event)->message();
        s_events << e;
    }
    static QString joined() {
        QStringList out;
        for (const Event &e : std::as_const(s_events))
            if (e.type == QAccessible::Announcement)
                out << e.message;
        return out.join(" | ");
    }

    QString nameOf(QQuickItem *item) const {
        QAccessibleInterface *i = item ? QAccessible::queryAccessibleInterface(item) : nullptr;
        return i ? i->text(QAccessible::Name) : QStringLiteral("<no interface>");
    }
    QString descriptionOf(QQuickItem *item) const {
        QAccessibleInterface *i = item ? QAccessible::queryAccessibleInterface(item) : nullptr;
        return i ? i->text(QAccessible::Description) : QStringLiteral("<no interface>");
    }
    QString focusName() const {
        QQuickItem *focus = m_window->activeFocusItem();
        return focus ? focus->objectName() : QString();
    }
    QQuickItem *standardPage() const { return find("standardPage"); }
    QQuickItem *editor() const { return find("notepad"); }
    // For a use right away: a missing notepad fails the test instead of
    // crashing the whole run.
    QQuickItem *notepadItem() { return need("notepad"); }
    void clearNotepad() {
        while (m_notepad->sheets().size() > 1)
            QVERIFY(m_notepad->closeSheet(int(m_notepad->sheets().size()) - 1));
        if (QQuickItem *e = editor())
            e->setProperty("text", "");
        settle();
    }
    // Says the line being typed now, as the settle timer would.
    void speakNow() { QVERIFY(QMetaObject::invokeMethod(standardPage(), "speakTypedLine")); }

private slots:
    void initTestCase() {
        openWindow("simple");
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
        setMode("simple");
        m_calc->press("C");
        m_calc->clearHistory();
        m_calc->memoryAction("MC", -1);
        settle();
        s_events.clear();
    }

    void cleanup() { endTest(); }

    // A line cleared and typed again exactly as before, on the same sheet
    // and line, is a new calculation: it is said again.
    void retypedLineIsSaidAgain() {
        setMode("standard");
        clearNotepad();
        type("2+2");
        QTRY_VERIFY2(joined().contains("Line 1 is 4"), qPrintable(joined()));
        speakNow();
        // The line emptied and settled: nothing to say.
        notepadItem()->setProperty("text", "");
        settle();
        speakNow();
        s_events.clear();
        type("2+2");
        QTRY_VERIFY2(joined().contains("Line 1 is 4"), qPrintable(joined()));
        clearNotepad();
    }

    // The template picker closed before its search settled says nothing
    // afterwards: its settle timer stops with it.
    void closedTemplatePickerSaysNothing() {
        setMode("standard");
        clearNotepad();
        QVERIFY(QMetaObject::invokeMethod(standardPage(), "openTemplates"));
        QObject *picker = standardPage()->findChild<QObject *>("templatePicker");
        QVERIFY(picker);
        QTRY_VERIFY(picker->property("visible").toBool());
        QObject *settled = picker->findChild<QObject *>("templateSettled");
        QVERIFY(settled);
        type("v");
        QVERIFY(settled->property("running").toBool());
        press(Qt::Key_Escape);
        QTRY_VERIFY(!picker->property("visible").toBool());
        QVERIFY(!settled->property("running").toBool());

        // Accepted with Enter too.
        QVERIFY(QMetaObject::invokeMethod(standardPage(), "openTemplates"));
        QTRY_VERIFY(picker->property("visible").toBool());
        type("v");
        QVERIFY(settled->property("running").toBool());
        press(Qt::Key_Return);
        QTRY_VERIFY(!picker->property("visible").toBool());
        QVERIFY(!settled->property("running").toBool());
        clearNotepad();
    }

    // A calculation that arrives while the history list has the keyboard
    // does not move the choice to another entry: Enter puts back the
    // entry that was chosen.
    void historyChoiceFollowsItsEntry() {
        type("2+3=");
        type("7*8=");
        QCOMPARE(m_calc->history().size(), 2);
        press(Qt::Key_H, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(focusName(), QString("historyKeys"));
        press(Qt::Key_Down);
        QTRY_VERIFY2(nameOf(m_window->activeFocusItem()).contains("2 + 3"), qPrintable(nameOf(m_window->activeFocusItem())));
        // Typed keys go on to the number; "=" adds a new entry at the top.
        type("4*4=");
        QCOMPARE(m_calc->history().size(), 3);
        QCOMPARE(focusName(), QString("historyKeys"));
        QVERIFY2(nameOf(m_window->activeFocusItem()).contains("2 + 3"), qPrintable(nameOf(m_window->activeFocusItem())));
        press(Qt::Key_Return);
        QCOMPARE(display(), QString("5"));
        // Delete still deletes the entry chosen, and the next takes its place.
        press(Qt::Key_H, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(focusName(), QString("historyKeys"));
        press(Qt::Key_End);
        press(Qt::Key_Delete);
        QTRY_COMPARE(m_calc->history().size(), 2);
        QVERIFY2(nameOf(m_window->activeFocusItem()).contains("7 × 8") || nameOf(m_window->activeFocusItem()).contains("7 * 8"),
                 qPrintable(nameOf(m_window->activeFocusItem())));
        press(Qt::Key_Escape);
        QTRY_COMPARE(focusName(), QString("keyHandler"));
    }

    // What help, README and SPEC now say: in Standard's narrow window the
    // history sheet covers the notepad and takes no typing; from the side
    // pane a typed character goes back into the notepad.
    void standardHistoryTypingAsDocumented() {
        resize(900, 700);
        setMode("standard");
        clearNotepad();
        press(Qt::Key_H, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(focusName(), QString("historyKeys"));
        type("7");
        QTRY_COMPARE(focusName(), QString("notepad"));
        QCOMPARE(notepadItem()->property("text").toString(), QString("7"));
        clearNotepad();
        resize(400, 640);
        settle();
        press(Qt::Key_H, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(focusName(), QString("historyKeys"));
        type("7");
        QCOMPARE(focusName(), QString("historyKeys"));
        QCOMPARE(notepadItem()->property("text").toString(), QString());
        press(Qt::Key_Escape);
        QTRY_COMPARE(focusName(), QString("notepad"));
        clearNotepad();
    }

    // The memory list names every key it takes, Ctrl+R and Ctrl+L too.
    void memoryListNamesAllKeys() {
        type("5");
        press(Qt::Key_M, Qt::ControlModifier);
        press(Qt::Key_M, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(focusName(), QString("memoryKeys"));
        QQuickItem *keys = m_window->activeFocusItem();
        const QString description = descriptionOf(keys);
        for (const char *key : {"Ctrl+R", "Ctrl+P", "Ctrl+Q", "Ctrl+L"})
            QVERIFY2(description.contains(key), qPrintable(description));
        press(Qt::Key_Escape);
        QTRY_COMPARE(focusName(), QString("keyHandler"));
    }
};

CALC_TEST(ReviewNotepadUiTests)
#include "test_review_notepad.moc"
