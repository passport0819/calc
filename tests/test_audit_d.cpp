#include <QtTest>

#include <QAccessible>

#include "testregistry.h"
#include "uiwindow.h"

// Audit of 07.12.2026, package D: the window, the history and memory lists
// and the help, with the keyboard alone and with a screen reader. Like
// ScreenReaderUiTests, accessibility is switched on the way a screen reader
// does it and Qt's events are recorded; Orca itself is not part of the test.
//
// What each test proves (the audit's numbers):
//  - R12: the AI settings do not pull the keyboard out of the question
//    before closing, and Esc answers that question first;
//  - R22: the history and the memory list work with the keyboard alone
//    (Ctrl+Shift+H, Ctrl+Shift+M), and typing still reaches the number;
//  - R28: the help scrolls with the arrows, PgUp/PgDn, Home and End;
//  - R29: Programmer says "Display is …" only after "=";
//  - R30: the converter says what came out;
//  - R31: Alt+0 opens the navigation pane from every mode;
//  - R32: a failed save is said, and the note explains itself;
//  - R33: the navigation pane says the state of Keep on top and the current
//    mode, and says the state once switched;
//  - R34: "Close anyway" is reached with Tab, the question is read out;
//  - R45: the number's menu and a history entry's menu have names;
//  - R46: the side pane's open tab is selected for a screen reader.
class AuditDUiTests : public UiWindow {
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

    static QStringList announcements() {
        QStringList out;
        for (const Event &e : std::as_const(s_events))
            if (e.type == QAccessible::Announcement)
                out << e.message;
        return out;
    }
    static QString joined() { return announcements().join(" | "); }

    QString nameOf(QQuickItem *item) const {
        QAccessibleInterface *i = item ? QAccessible::queryAccessibleInterface(item) : nullptr;
        return i ? i->text(QAccessible::Name) : QStringLiteral("<no interface>");
    }
    QString descriptionOf(QQuickItem *item) const {
        QAccessibleInterface *i = item ? QAccessible::queryAccessibleInterface(item) : nullptr;
        return i ? i->text(QAccessible::Description) : QStringLiteral("<no interface>");
    }
    QString focusAccessibleName() const { return nameOf(m_window->activeFocusItem()); }
    // What a screen reader reads with the keyboard's item: its name and the
    // names of what it lies in.
    QString focusPath() const {
        QStringList names;
        for (QQuickItem *item = m_window->activeFocusItem(); item; item = item->parentItem()) {
            if (QAccessibleInterface *i = QAccessible::queryAccessibleInterface(item))
                names << i->text(QAccessible::Name) << i->text(QAccessible::Description);
        }
        names.removeAll(QString());
        return names.join(" / ");
    }
    bool focusInside(QQuickItem *item) const {
        for (QQuickItem *p = m_window->activeFocusItem(); p; p = p->parentItem())
            if (p == item)
                return true;
        return false;
    }

    QObject *popup(const char *name) const { return root()->findChild<QObject *>(name); }
    bool shown(const char *name) const {
        QObject *p = popup(name);
        return p && p->property("visible").toBool();
    }

    // The session file cannot be written: its folder is read-only.
    void breakSaving() {
        QFile::setPermissions(m_dir.filePath("state"), QFileDevice::ReadOwner | QFileDevice::ExeOwner);
        clickKeys({"2", "+", "3", "="});
        QVERIFY(!m_session->flush());
        settle();
        QVERIFY(m_session->saveFailed());
    }
    void restorePermissions() {
        QFile::setPermissions(m_dir.filePath("state"),
                              QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    }
    void repairSaving() {
        restorePermissions();
        QVERIFY(m_session->flush());
        settle();
        s_warnings.removeIf([](const QString &w) { return w.contains("cannot save"); });
    }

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

    // A test that failed between breakSaving() and repairSaving() must not
    // leave the session unsaveable for every test after it.
    void cleanup() {
        restorePermissions();
        if (m_session && m_session->saveFailed())
            m_session->flush();
        endTest();
    }

    // R12: closing while the AI settings are open and the session cannot be
    // saved: the question keeps the keyboard, Esc answers it first.
    void r12QuestionKeepsKeyboardOverAiSettings() {
        breakSaving();
        QMetaObject::invokeMethod(popup("aiSettings"), "open");
        QTRY_VERIFY(shown("aiSettings"));
        QTRY_COMPARE(focusName(), QString("aiKeyField"));
        m_window->close();
        QTRY_VERIFY(find("closeUnsavedQuestion"));
        QQuickItem *question = find("closeUnsavedQuestion")->parentItem();
        QTRY_VERIFY2(focusInside(question), qPrintable("the keyboard is on " + focusName()));
        // And stays there once restoreKeyFocus has run (Qt.callLater).
        settle();
        settle();
        QVERIFY2(focusInside(question), qPrintable("the keyboard is on " + focusName()));
        press(Qt::Key_Escape);
        QTRY_VERIFY(!shown("unsavedClose"));
        QVERIFY(shown("aiSettings"));
        QVERIFY(m_window->isVisible());
        QTRY_COMPARE(focusName(), QString("aiKeyField"));
        press(Qt::Key_Escape);
        QTRY_VERIFY(!overlayBusy());
        repairSaving();
    }

    // R34: the question before closing is read out, both answers are
    // reached with Tab, and typing does not reach the number behind it.
    void r34UnsavedCloseByKeyboard() {
        type("7");
        breakSaving();
        type("4");
        const QString before = display();
        m_window->close();
        QTRY_VERIFY(find("closeUnsavedQuestion"));
        QTRY_COMPARE(focusName(), QString("key_closeUnsavedKeep"));
        QVERIFY2(focusPath().contains("Calc cannot save right now"), qPrintable(focusPath()));
        type("9");
        QCOMPARE(display(), before);
        press(Qt::Key_Tab);
        QTRY_COMPARE(focusName(), QString("key_closeUnsavedYes"));
        press(Qt::Key_Backtab, Qt::ShiftModifier);
        QTRY_COMPARE(focusName(), QString("key_closeUnsavedKeep"));
        press(Qt::Key_Return);
        QTRY_VERIFY(!shown("unsavedClose"));
        QVERIFY(m_window->isVisible());
        QTRY_VERIFY(!overlayBusy());
        repairSaving();
    }

    // R22: the history with the keyboard alone, in the narrow window's sheet.
    void r22HistoryByKeyboardInSheet() {
        type("2+3=");
        type("7*8=");
        QCOMPARE(m_calc->history().size(), 2);
        press(Qt::Key_H, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_VERIFY(shown("sheet"));
        QTRY_COMPARE(focusName(), QString("historyKeys"));
        QVERIFY2(focusAccessibleName().contains("56"), qPrintable(focusAccessibleName()));
        press(Qt::Key_Down);
        QTRY_VERIFY2(focusAccessibleName().contains("2 + 3"), qPrintable(focusAccessibleName()));
        press(Qt::Key_Return);
        QTRY_VERIFY(!shown("sheet"));
        QCOMPARE(display(), QString("5"));
        QTRY_COMPARE(focusName(), QString("keyHandler"));

        // Delete removes the entry chosen; typing still reaches the number.
        press(Qt::Key_H, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(focusName(), QString("historyKeys"));
        press(Qt::Key_End);
        press(Qt::Key_Delete);
        QTRY_COMPARE(m_calc->history().size(), 1);
        QCOMPARE(display(), QString("5"));
        type("9");
        QCOMPARE(display(), QString("9"));
        QCOMPARE(focusName(), QString("historyKeys"));
        press(Qt::Key_Escape);
        QTRY_VERIFY(!shown("sheet"));
        QTRY_COMPARE(focusName(), QString("keyHandler"));
        QCOMPARE(display(), QString("9"));
    }

    // R22: in the wide window the side pane's list takes the keyboard; Esc
    // goes back without clearing the number.
    void r22HistoryByKeyboardInPane() {
        resize(900, 700);
        type("2+3=");
        type("4");
        press(Qt::Key_H, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(focusName(), QString("historyKeys"));
        QVERIFY(find("sidePane"));
        settle();
        QCOMPARE(focusName(), QString("historyKeys"));
        press(Qt::Key_Escape);
        QTRY_COMPARE(focusName(), QString("keyHandler"));
        QCOMPARE(display(), QString("4"));
        press(Qt::Key_H, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(focusName(), QString("historyKeys"));
        press(Qt::Key_Space);
        QCOMPARE(display(), QString("5"));
        QTRY_COMPARE(focusName(), QString("keyHandler"));
    }

    // R22: in Standard the side pane's list hands a typed character back to
    // the notepad's text, which takes the keyboard again.
    void r22NotepadTypingLeavesTheList() {
        resize(900, 700);
        setMode("standard");
        QQuickItem *editor = find("notepad");
        QVERIFY(editor);
        editor->setProperty("text", "");
        settle();
        press(Qt::Key_H, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(focusName(), QString("historyKeys"));
        QCOMPARE(focusAccessibleName(), QString("History, empty"));
        press(Qt::Key_Escape);
        QTRY_COMPARE(focusName(), QString("notepad"));
        press(Qt::Key_H, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(focusName(), QString("historyKeys"));
        type("7");
        QTRY_COMPARE(focusName(), QString("notepad"));
        QCOMPARE(editor->property("text").toString(), QString("7"));
        editor->setProperty("text", "");
        settle();
    }

    // R22: the memory list with the keyboard alone: choose, recall, and
    // MC, M+, M− for the value chosen.
    void r22MemoryByKeyboard() {
        type("5");
        press(Qt::Key_M, Qt::ControlModifier);
        press(Qt::Key_Escape);
        type("7");
        press(Qt::Key_M, Qt::ControlModifier);
        QCOMPARE(m_calc->memory().size(), 2);
        press(Qt::Key_M, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_VERIFY(shown("sheet"));
        QTRY_COMPARE(focusName(), QString("memoryKeys"));
        QVERIFY2(focusAccessibleName().contains("7"), qPrintable(focusAccessibleName()));
        press(Qt::Key_Down);
        QTRY_VERIFY2(focusAccessibleName().contains("5"), qPrintable(focusAccessibleName()));
        // M+ adds the number shown (7) to the value chosen (5).
        press(Qt::Key_P, Qt::ControlModifier);
        QTRY_COMPARE(m_calc->memory().value(1).toString(), QString("12"));
        press(Qt::Key_Q, Qt::ControlModifier);
        QTRY_COMPARE(m_calc->memory().value(1).toString(), QString("5"));
        QCOMPARE(m_calc->memory().value(0).toString(), QString("7"));
        press(Qt::Key_Return);
        QTRY_VERIFY(!shown("sheet"));
        QCOMPARE(display(), QString("5"));
        press(Qt::Key_M, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(focusName(), QString("memoryKeys"));
        press(Qt::Key_Delete);
        QTRY_COMPARE(m_calc->memory().size(), 1);
        QCOMPARE(m_calc->memory().value(0).toString(), QString("5"));
        press(Qt::Key_Escape);
        QTRY_VERIFY(!shown("sheet"));

        // Programmer has its memory list too.
        setMode("programmer");
        m_programmer->memoryAction("MC", -1);
        type("6");
        press(Qt::Key_M, Qt::ControlModifier);
        press(Qt::Key_M, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(focusName(), QString("memoryKeys"));
        press(Qt::Key_Delete);
        QTRY_COMPARE(m_programmer->memory().size(), 0);
        press(Qt::Key_Escape);
        QTRY_VERIFY(!shown("sheet"));
    }

    // R28: the help scrolls with the keyboard.
    void r28HelpScrollsByKeyboard() {
        press(Qt::Key_F1);
        QTRY_VERIFY(shown("help"));
        QQuickItem *content = find("helpContent");
        QVERIFY(content);
        QTRY_VERIFY(content->property("contentHeight").toReal() > content->height());
        const qreal top = content->property("contentY").toReal();
        press(Qt::Key_Down);
        QTRY_VERIFY(content->property("contentY").toReal() > top);
        press(Qt::Key_PageDown);
        const qreal paged = content->property("contentY").toReal();
        QVERIFY(paged > top + content->height() / 2);
        press(Qt::Key_End);
        const qreal end = content->property("contentHeight").toReal() - content->height()
                        + content->property("originY").toReal();
        QTRY_VERIFY(qAbs(content->property("contentY").toReal() - end) < 1);
        press(Qt::Key_PageUp);
        QVERIFY(content->property("contentY").toReal() < end);
        press(Qt::Key_Home);
        QTRY_VERIFY(qAbs(content->property("contentY").toReal() - top) < 1);
        press(Qt::Key_Escape);
        QTRY_VERIFY(!shown("help"));
    }

    // R29: Programmer says the display after "=" only, never with a value
    // the display no longer shows.
    void r29ProgrammerAnnouncesOnlyAfterEquals() {
        setMode("programmer");
        m_programmer->press("C");
        settle();
        s_events.clear();
        type("5~");
        press(Qt::Key_Delete);
        settle();
        QVERIFY2(announcements().isEmpty(), qPrintable(joined()));
        type("(2+3)");
        type("4");
        settle();
        QVERIFY2(announcements().isEmpty(), qPrintable(joined()));
        m_programmer->press("C");
        type("5+3");
        press(Qt::Key_Return);
        QTRY_VERIFY2(joined().contains("8"), qPrintable(joined()));
        QCOMPARE(announcements().size(), 1);
    }

    // R30: the converter says what the value typed comes to.
    void r30ConverterAnnouncesResult() {
        const int length = m_converter->categories().indexOf("Length");
        QVERIFY(length >= 0);
        setMode("converter", length);
        settle();
        s_events.clear();
        type("5");
        QTRY_VERIFY2(!announcements().isEmpty(), "nothing said after typing in the converter");
        const QString to = m_converter->toValue();
        QVERIFY2(joined().contains(to), qPrintable(joined() + " / " + to));
        press(Qt::Key_Escape);
    }

    // R31: Alt+0 opens the navigation pane at the current mode, from every
    // mode (with the keyboard where entering the mode puts it: the notepad,
    // a finance field, the key handler), and closes it again.
    void r31AltZeroOpensNavigation() {
        const int length = m_converter->categories().indexOf("Length");
        QVERIFY(length >= 0);
        const struct {
            const char *mode;
            int category;
            const char *entry;
        } modes[] = {
            {"simple", -1, "Simple"},
            {"standard", -1, "Standard"},
            {"scientific", -1, "Scientific"},
            {"programmer", -1, "Programmer"},
            {"date", -1, "Date calculation"},
            {"finance", -1, "Finance"},
            {"converter", length, "Length"},
        };
        for (const auto &m : modes) {
            setMode(m.mode, m.category);
            QCOMPARE(mode(), QString(m.mode));
            press(Qt::Key_0, Qt::AltModifier);
            QTRY_VERIFY2(shown("navigation"), m.mode);
            QTRY_VERIFY2(focusAccessibleName().contains(m.entry) && focusAccessibleName().contains("current"),
                         qPrintable(QString(m.mode) + ": " + focusAccessibleName()));
            press(Qt::Key_0, Qt::AltModifier);
            QTRY_VERIFY2_WITH_TIMEOUT(!shown("navigation"), m.mode, OverlayExitMs);
            QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
            QCOMPARE(mode(), QString(m.mode));
        }
        setMode("simple");
    }

    // R32: a failed save is said, and the note says what it means.
    void r32SaveFailedIsAnnounced() {
        breakSaving();
        QTRY_VERIFY2(joined().contains("cannot save", Qt::CaseInsensitive), qPrintable(joined()));
        QQuickItem *note = find("saveFailedNote");
        QVERIFY(note);
        QVERIFY2(descriptionOf(note).contains("closing loses"), qPrintable(descriptionOf(note)));
        QVERIFY2(nameOf(note) != QStringLiteral("not saved"), qPrintable(nameOf(note)));
        repairSaving();
    }

    // R33: the navigation pane names the state of Keep on top and the
    // current mode, and says the new state once switched.
    void r33NavigationSaysKeepOnTopState() {
        QVERIFY(!m_keepOnTop->on());
        press(Qt::Key_0, Qt::AltModifier);
        QTRY_VERIFY(shown("navigation"));
        QTRY_VERIFY2(focusAccessibleName().contains("current"), qPrintable(focusAccessibleName()));
        press(Qt::Key_End);
        QTRY_VERIFY2(focusAccessibleName().contains("Keep on top"), qPrintable(focusAccessibleName()));
        QVERIFY2(focusAccessibleName().contains("off"), qPrintable(focusAccessibleName()));
        s_events.clear();
        press(Qt::Key_Return);
        QTRY_VERIFY(m_keepOnTop->on());
        QTRY_VERIFY2(joined().contains("Keep on top on"), qPrintable(joined()));
        // "Keep on top" itself contains "on": the state word "off" is gone.
        QTRY_VERIFY2(!focusAccessibleName().contains("off"), qPrintable(focusAccessibleName()));
        press(Qt::Key_Return);
        QTRY_VERIFY(!m_keepOnTop->on());
        press(Qt::Key_Escape);
        QTRY_VERIFY(!overlayBusy());
        m_commands.clear();
    }

    // R45: the number's menu and a history entry's menu are named.
    void r45MenusAreNamed() {
        QObject *displayMenu = popup("displayMenu");
        QVERIFY(displayMenu);
        QVERIFY(!displayMenu->property("title").toString().isEmpty());
        QQuickItem *content = displayMenu->property("contentItem").value<QQuickItem *>();
        QCOMPARE(nameOf(content), displayMenu->property("title").toString());

        resize(900, 700);
        type("2+3=");
        QTRY_VERIFY(find("history_0"));
        QObject *entryMenu = popup("historyEntryMenu");
        QVERIFY(entryMenu);
        QVERIFY(!entryMenu->property("title").toString().isEmpty());
        content = entryMenu->property("contentItem").value<QQuickItem *>();
        QCOMPARE(nameOf(content), entryMenu->property("title").toString());
    }

    // R46: the side pane's open tab is selected for a screen reader.
    void r46SidePaneTabIsSelected() {
        resize(900, 700);
        QTRY_VERIFY(find("sidePane"));
        clickKey("tabmemory");
        QQuickItem *memory = find("key_tabmemory");
        QQuickItem *history = find("key_tabhistory");
        QVERIFY(memory && history);
        auto selected = [](QQuickItem *item) {
            QAccessibleInterface *i = QAccessible::queryAccessibleInterface(item);
            return i && i->state().selected;
        };
        QTRY_VERIFY(selected(memory));
        QVERIFY(!selected(history));
        clickKey("tabhistory");
        QTRY_VERIFY(selected(history));
        QVERIFY(!selected(memory));
    }
};

CALC_TEST(AuditDUiTests)
#include "test_audit_d.moc"
