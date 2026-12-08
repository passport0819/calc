#include <QtTest>

#include <QAccessible>
#include <QFontMetricsF>
#include <QScopeGuard>

#include "testregistry.h"
#include "uiwindow.h"

// Audit of 07.12.2026, package C (the notepad's UI, the sheet list under the
// keypads and the AI settings). Each test is named after the finding it
// proves fixed (R01 …). Like ScreenReaderUiTests, it switches accessibility
// on the way a screen reader does and records what Qt hands to one.
class AuditCUiTests : public UiWindow {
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
    // What a screen reader reads out when the keyboard lands: the name of
    // what has it and of what it lies in, up to the popup.
    QString focusReadOut() const {
        QQuickItem *focus = m_window->activeFocusItem();
        QQuickItem *layer = layerOf(focus);
        QStringList names;
        for (QQuickItem *item = focus; item; item = item->parentItem()) {
            if (QAccessibleInterface *i = QAccessible::queryAccessibleInterface(item))
                names << i->text(QAccessible::Name);
            if (item == layer)
                break;
        }
        return names.join(" / ");
    }
    // The name of what labels the item with the keyboard (labelled-by).
    QString labelOfFocus() const {
        QAccessibleInterface *i = QAccessible::queryAccessibleInterface(m_window->activeFocusItem());
        if (!i)
            return QStringLiteral("<no interface>");
        // Which side of the pair Qt reports differs between versions; either counts.
        const auto labels = i->relations(QAccessible::Label | QAccessible::Labelled);
        return labels.isEmpty() ? QStringLiteral("<no label>") : labels.constFirst().first->text(QAccessible::Name);
    }
    QString focusName() const {
        QQuickItem *focus = m_window->activeFocusItem();
        return nameOf(focus);
    }

    // A label shows its text as typed (no markup taken from it): it is at
    // least as wide as the text drawn plainly.
    void checkPlain(QQuickItem *label, const QString &text) {
        QVERIFY(label);
        QCOMPARE(label->property("text").toString(), text);
        const QFontMetricsF metrics(label->property("font").value<QFont>());
        QVERIFY2(label->implicitWidth() >= metrics.horizontalAdvance(text) - 1,
                 qPrintable(QStringLiteral("\"%1\" drawn %2 wide, plain it is %3").arg(text)
                                .arg(label->implicitWidth()).arg(metrics.horizontalAdvance(text))));
    }

    QQuickItem *standardPage() const { return find("standardPage"); }
    QQuickItem *editor() const { return find("notepad"); }
    void clearNotepad() {
        while (m_notepad->sheets().size() > 1)
            QVERIFY(m_notepad->closeSheet(int(m_notepad->sheets().size()) - 1));
        if (QQuickItem *e = editor())
            e->setProperty("text", "");
        settle();
    }
    QObject *popupOf(QQuickItem *owner, const char *name) const {
        return owner ? owner->findChild<QObject *>(name) : nullptr;
    }
    // The visible item with this objectName inside `inside`.
    QQuickItem *findIn(QQuickItem *inside, const QString &name) const {
        QList<QQuickItem *> items;
        collect(inside, items);
        for (QQuickItem *item : std::as_const(items))
            if (item->objectName() == name && item->isVisible())
                return item;
        return nullptr;
    }
    // The content of a popup (it lies under the overlay, not under its owner).
    QQuickItem *contentOf(QObject *popup) const {
        return popup ? popup->property("contentItem").value<QQuickItem *>() : nullptr;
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
        resize(900, 700);
        setMode("simple");
        m_sheets->restoreState({});
        m_calc->press("C");
        settle();
        s_events.clear();
    }

    void cleanup() { endTest(); }

    // R01: what the info bar reads out of a line (messages that may hold
    // the AI's or a server's words) is plain text, never markup.
    void r01_readingIsPlainText() {
        setMode("standard");
        clearNotepad();
        type("<b>zork</b> 5");
        QTRY_COMPARE(m_notepad->current().value("state").toString(), QString("error"));
        QQuickItem *readAs = find("readAs");
        QVERIFY(readAs);
        QCOMPARE(readAs->property("textFormat").toInt(), int(Qt::PlainText));
        const QString message = readAs->property("text").toString();
        QVERIFY2(message.contains('<'), qPrintable(message));
        checkPlain(readAs, message);
        clearNotepad();
    }

    // R02: file names in "Opened …" / "Saved as …" are shown as named.
    void r02_fileNamesArePlainText() {
        setMode("standard");
        clearNotepad();
        const QString name = "<font color=red size=7>Plan.txt";
        const QString path = m_dir.filePath(name);
        writeFile(path, "1 + 1\n");
        QVERIFY(QMetaObject::invokeMethod(standardPage(), "openChosenFile",
                                          Q_ARG(QVariant, QUrl::fromLocalFile(path))));
        settle();
        checkPlain(find("exportNote"), "Opened " + name);
        clearNotepad();

        // The list under a keypad: its status line.
        setMode("simple");
        clickKeys({"2", "+", "3", "="});
        QQuickItem *bar = find("sheetBar");
        QVERIFY(bar);
        bar->setProperty("exportNote", "Saved as " + name);
        settle();
        QTRY_VERIFY(find("sheetTapeStatus"));
        checkPlain(find("sheetTapeStatus"), "Saved as " + name);
        bar->setProperty("exportNote", "");
    }

    // R13: the tooltip of a shortened tab shows the title as typed.
    void r13_tabTooltipIsPlainText() {
        const QString title = "<b>Work</b> plan for the whole year 2027";
        for (const QString &mode : {QString("standard"), QString("simple")}) {
            setMode(mode);
            if (mode == "standard") {
                clearNotepad();
                m_notepad->renameSheet(0, title);
            } else {
                m_sheets->forMode(mode)->renameSheet(0, title);
            }
            settle();
            QQuickItem *tab = find("sheetTab_0");
            QVERIFY2(tab, qPrintable(mode));
            QTest::mouseMove(m_window, tab->mapToScene(QPointF(tab->width() / 2, tab->height() / 2)).toPoint());
            QQuickItem *tip = nullptr;
            QTRY_VERIFY_WITH_TIMEOUT((tip = find("sheetTabTip")) != nullptr, 10000);
            checkPlain(tip, title);
            QTest::mouseMove(m_window, QPoint(m_window->width() / 2, m_window->height() - 5));
            QTRY_VERIFY_WITH_TIMEOUT(!find("sheetTabTip"), 10000);
            if (mode == "standard")
                m_notepad->renameSheet(0, "Sheet 1");
        }
        closePopups();
    }

    // R11, R24, R37: the AI settings have a name, their key field a label; what
    // became of Save and Remove is said and shown, and an old message does
    // not stay over closing and opening again.
    void r11_r24_aiSettingsSayWhatHappened() {
        setMode("standard");
        bool refuse = true;
        QString stored;
        m_notepad->setKeyStore([&stored] { return stored; },
                               [&refuse, &stored](const QString &key) {
                                   if (refuse)
                                       return false;
                                   stored = key;
                                   return true;
                               });
        // The callbacks hold references to this function's locals: they go
        // with it, also when a check fails and the test returns early.
        const auto forgetKeyStore = qScopeGuard([this] { m_notepad->setKeyStore({}, {}); });
        QObject *dialog = m_root->findChild<QObject *>("aiSettings");
        QVERIFY(dialog);
        QVERIFY(QMetaObject::invokeMethod(dialog, "open"));
        QTRY_COMPARE(m_window->activeFocusItem()->objectName(), QString("aiKeyField"));
        QVERIFY2(focusReadOut().contains("AI for sentences"), qPrintable(focusReadOut()));
        // Qt gives a password field no name; the label above it labels it.
        QCOMPARE(labelOfFocus(), QString("OpenRouter key: none yet"));
        // Refused by the keyring: shown and said.
        type("sk-test");
        press(Qt::Key_Return);
        QTRY_VERIFY2(joined().contains("The keyring did not accept the key."), qPrintable(joined()));
        QQuickItem *message = findIn(contentOf(dialog), "aiKeyMessage");
        QVERIFY(message);
        QCOMPARE(message->property("text").toString(), QString("The keyring did not accept the key."));
        // Closed and opened again: the old message is gone.
        closePopups();
        QVERIFY(QMetaObject::invokeMethod(dialog, "open"));
        QTRY_COMPARE(m_window->activeFocusItem()->objectName(), QString("aiKeyField"));
        QCOMPARE(message->property("text").toString(), QString());
        // Accepted: said.
        refuse = false;
        s_events.clear();
        type("sk-test");
        press(Qt::Key_Return);
        QTRY_VERIFY2(joined().contains("saved"), qPrintable(joined()));
        QCOMPARE(message->property("text").toString(), QString());
        // Remove refused: shown and said, the key stays.
        refuse = true;
        s_events.clear();
        QQuickItem *remove = findIn(contentOf(dialog), "aiKeyRemove");
        QVERIFY(remove);
        click(remove);
        QTRY_VERIFY2(joined().contains("The keyring did not remove the key."), qPrintable(joined()));
        QCOMPARE(message->property("text").toString(), QString("The keyring did not remove the key."));
        QVERIFY(m_notepad->aiHasKey());
        // Remove accepted: said.
        refuse = false;
        s_events.clear();
        click(remove);
        QTRY_VERIFY2(joined().contains("removed"), qPrintable(joined()));
        QVERIFY(!m_notepad->aiHasKey());
        closePopups();
    }

    // R37: copying and saving with results, and opening a file, are said.
    void r37_statusIsAnnounced() {
        setMode("standard");
        clearNotepad();
        type("2+3");
        s_events.clear();
        QVERIFY(QMetaObject::invokeMethod(standardPage(), "copyWithResults"));
        QTRY_VERIFY2(joined().contains("Copied with results"), qPrintable(joined()));
        s_events.clear();
        QVERIFY(QMetaObject::invokeMethod(standardPage(), "openChosenFile",
                                          Q_ARG(QVariant, QUrl::fromLocalFile(m_dir.filePath("missing.txt")))));
        QTRY_VERIFY2(joined().contains("missing.txt"), qPrintable(joined()));
        clearNotepad();

        setMode("simple");
        clickKeys({"2", "+", "3", "="});
        s_events.clear();
        QVERIFY(QMetaObject::invokeMethod(find("sheetBar"), "copyWithResults"));
        QTRY_VERIFY2(joined().contains("Copied with results"), qPrintable(joined()));
    }

    // R38: a sheet switched to is said, with its title, and the notepad
    // tells which sheet it shows.
    void r38_sheetSwitchIsAnnounced() {
        setMode("standard");
        clearNotepad();
        m_notepad->renameSheet(0, "Rent");
        settle();
        s_events.clear();
        press(Qt::Key_T, Qt::ControlModifier);
        QTRY_COMPARE(m_notepad->sheets().size(), 2);
        QTRY_VERIFY2(joined().contains("Sheet 2 of 2"), qPrintable(joined()));
        s_events.clear();
        press(Qt::Key_PageUp, Qt::ControlModifier);
        QTRY_VERIFY2(joined().contains("Sheet 1 of 2") && joined().contains("Rent"), qPrintable(joined()));
        QVERIFY2(descriptionOf(editor()).contains("Rent"), qPrintable(descriptionOf(editor())));
        clearNotepad();
        m_notepad->renameSheet(0, "Sheet 1");

        setMode("simple");
        s_events.clear();
        press(Qt::Key_T, Qt::ControlModifier);
        QTRY_VERIFY2(joined().contains("Sheet 2 of 2"), qPrintable(joined()));
        s_events.clear();
        press(Qt::Key_PageUp, Qt::ControlModifier);
        QTRY_VERIFY2(joined().contains("Sheet 1 of 2"), qPrintable(joined()));
    }

    // R39: the template marked with the arrows is said, and so is finding
    // none.
    void r39_templateChoiceIsAnnounced() {
        setMode("standard");
        clearNotepad();
        QVERIFY(QMetaObject::invokeMethod(standardPage(), "openTemplates"));
        QObject *picker = popupOf(standardPage(), "templatePicker");
        QVERIFY(picker);
        QTRY_COMPARE(focusName(), QString("Search the templates"));
        QVERIFY2(focusReadOut().contains("Insert template"), qPrintable(focusReadOut()));
        const QVariantList shown = picker->property("shown").toList();
        QVERIFY(shown.size() > 1);
        s_events.clear();
        press(Qt::Key_Down);
        const QString second = shown.at(1).toMap().value("title").toString();
        QTRY_VERIFY2(joined().contains(second), qPrintable(joined() + " / " + second));
        QQuickItem *filter = find("templateFilter");
        QVERIFY2(descriptionOf(filter).contains(second), qPrintable(descriptionOf(filter)));
        s_events.clear();
        type("zzzz");
        QTRY_VERIFY2(joined().contains("No template matches"), qPrintable(joined()));
        closePopups();
    }

    // R40: the questions before closing a sheet or replacing a file, and
    // the rename field, are read out with what they ask.
    void r40_questionsHaveNames() {
        setMode("standard");
        clearNotepad();
        type("1 + 1");
        press(Qt::Key_T, Qt::ControlModifier);
        press(Qt::Key_PageUp, Qt::ControlModifier);
        press(Qt::Key_W, Qt::ControlModifier);
        QTRY_VERIFY(find("sheetCloseQuestion"));
        QTRY_VERIFY2(focusName().contains("Close"), qPrintable(focusReadOut()));
        closePopups();
        QVERIFY(QMetaObject::invokeMethod(standardPage(), "renameSheet", Q_ARG(QVariant, 0)));
        QTRY_VERIFY(find("sheetRenameField"));
        QTRY_COMPARE(focusName(), QString("Rename sheet"));
        closePopups();
        QObject *replace = popupOf(standardPage(), "replaceConfirm");
        QVERIFY(replace);
        replace->setProperty("target", QUrl::fromLocalFile(m_dir.filePath("Plan.txt")));
        QVERIFY(QMetaObject::invokeMethod(replace, "open"));
        QTRY_VERIFY2(focusName().contains("Plan.txt") && focusName().contains("Replace"), qPrintable(focusReadOut()));
        closePopups();
        clearNotepad();

        // The same three under a keypad.
        setMode("simple");
        QQuickItem *bar = find("sheetBar");
        QVERIFY(bar);
        clickKeys({"2", "+", "3", "="});
        clickKey("sheetadd");
        press(Qt::Key_PageUp, Qt::ControlModifier);
        press(Qt::Key_W, Qt::ControlModifier);
        QTRY_VERIFY(find("sheetCloseQuestion"));
        QTRY_VERIFY2(focusName().contains("Close"), qPrintable(focusReadOut()));
        closePopups();
        QVERIFY(QMetaObject::invokeMethod(bar, "renameSheet", Q_ARG(QVariant, 0)));
        QTRY_VERIFY(find("sheetRenameField"));
        QTRY_COMPARE(focusName(), QString("Rename sheet"));
        closePopups();
        replace = popupOf(bar, "replaceConfirm");
        QVERIFY(replace);
        replace->setProperty("target", QUrl::fromLocalFile(m_dir.filePath("Plan.txt")));
        QVERIFY(QMetaObject::invokeMethod(replace, "open"));
        QTRY_VERIFY2(focusName().contains("Plan.txt") && focusName().contains("Replace"), qPrintable(focusReadOut()));
        closePopups();
    }

    // R41: a remembered answer, "AI ✓" and "ask again" are reached with F6
    // when there is no question; Enter uses one, Esc goes back.
    void r41_infoBarButtonsByKeyboard() {
        setMode("standard");
        clearNotepad();
        type("2026-12-04 + 1 day");
        QTRY_COMPARE(m_notepad->current().value("state").toString(), QString("question"));
        QQuickItem *always = find("answerAlways");
        QVERIFY(always);
        always->setProperty("checked", true);
        clickKey("answer_date");
        QTRY_VERIFY(m_notepad->current().value("state").toString() != "question");
        QTRY_VERIFY(!m_notepad->current().value("remembered").toList().isEmpty());
        QCOMPARE(m_window->activeFocusItem(), editor());
        press(Qt::Key_F6);
        QVERIFY2(m_window->activeFocusItem()->objectName().startsWith("key_forget_"),
                 qPrintable(m_window->activeFocusItem()->objectName()));
        QVERIFY2(focusName().startsWith("Forget"), qPrintable(focusName()));
        // Esc: back to the text, nothing typed or forgotten.
        const QString text = editor()->property("text").toString();
        press(Qt::Key_Escape);
        QCOMPARE(m_window->activeFocusItem(), editor());
        QCOMPARE(editor()->property("text").toString(), text);
        QVERIFY(!m_notepad->current().value("remembered").toList().isEmpty());
        // Enter forgets: the question is back, the keyboard in the text.
        press(Qt::Key_F6);
        press(Qt::Key_Return);
        QTRY_COMPARE(m_notepad->current().value("state").toString(), QString("question"));
        QTRY_COMPARE(m_window->activeFocusItem(), editor());
        clearNotepad();
    }

    // R47: a half-typed line is said as what it is so far.
    void r47_partialResultSaidAsSoFar() {
        setMode("standard");
        clearNotepad();
        s_events.clear();
        type("1200 +");
        QTRY_COMPARE(m_notepad->current().value("state").toString(), QString("partial"));
        QTRY_VERIFY2(joined().contains("so far"), qPrintable(joined()));
        QVERIFY2(!joined().contains("Line 1 is"), qPrintable(joined()));
        QVERIFY2(nameOf(find("result_0")).contains("so far"), qPrintable(nameOf(find("result_0"))));
        clearNotepad();
    }

    // R48: the same sentence for a new calculation (another sheet, the
    // line typed anew) is said again.
    void r48_sameSentenceSaidAgain() {
        setMode("standard");
        clearNotepad();
        s_events.clear();
        type("2+2");
        QTRY_VERIFY2(joined().contains("Line 1 is 4"), qPrintable(joined()));
        press(Qt::Key_T, Qt::ControlModifier);
        QTRY_COMPARE(m_notepad->sheets().size(), 2);
        s_events.clear();
        type("2+2");
        QTRY_VERIFY2(joined().contains("Line 1 is 4"), qPrintable(joined()));
        // The line typed anew, with the same result.
        s_events.clear();
        editor()->setProperty("text", "");
        settle();
        type("1+3");
        QTRY_VERIFY2(joined().contains("Line 1 is 4"), qPrintable(joined()));
        clearNotepad();
    }

    // R49: the pale result of a half-typed line is the theme's readable
    // grey, not the text colour at 45 %.
    void r49_partialResultIsReadable() {
        setMode("standard");
        clearNotepad();
        type("1200 +");
        QTRY_COMPARE(m_notepad->current().value("state").toString(), QString("partial"));
        QQuickItem *result = find("result_0");
        QVERIFY(result);
        QTRY_COMPARE(result->property("opacity").toReal(), 1.0);
        QCOMPARE(result->property("color").value<QColor>(), m_theme->muted());
        clearNotepad();
    }

    // R50: on the marked suggestion (the selection's ground) the kind of
    // the entry is in the text colour; theme.muted reaches only 3.66 : 1
    // there. Unmarked rows keep the grey.
    void r50_markedSuggestionKindIsReadable() {
        setMode("standard");
        clearNotepad();
        type("5 Kilom");
        QTRY_VERIFY(find("suggestion_0"));
        auto kindLabel = [this](QQuickItem *row) -> QQuickItem * {
            const QString kind = row ? row->property("kindName").toString() : QString();
            for (QQuickItem *child : row ? row->childItems() : QList<QQuickItem *>())
                if (child->property("text").toString() == kind)
                    return child;
            return nullptr;
        };
        QQuickItem *marked = find("suggestion_0");
        QVERIFY(marked->property("marked").toBool());
        QVERIFY(kindLabel(marked));
        QCOMPARE(kindLabel(marked)->property("color").value<QColor>(), m_theme->foreground());
        if (QQuickItem *other = find("suggestion_1")) {
            QVERIFY(!other->property("marked").toBool());
            QCOMPARE(kindLabel(other)->property("color").value<QColor>(), m_theme->muted());
        }
        press(Qt::Key_Escape);
        clearNotepad();
    }

    // R45: the menu of an entry in the list has a name.
    void r45_entryMenuHasName() {
        clickKeys({"2", "+", "3", "="});
        QTRY_VERIFY(find("sheetEntry_0"));
        rightClick(find("sheetEntry_0"));
        QTRY_VERIFY(find("sheetEntryDelete"));
        QTRY_VERIFY2(focusReadOut().contains("Calculation"), qPrintable(QString(m_window->activeFocusItem()->metaObject()->className()) + " " + m_window->activeFocusItem()->objectName() + " / " + focusReadOut()));
        closePopups();
    }

    // R36: the entries of the list are reached by keyboard: F10, "Go to
    // the list"; ↑ ↓ choose, the Menu key opens Copy and Delete, Delete
    // deletes, Esc goes back to the keypad.
    void r36_entriesByKeyboard() {
        SheetList *list = m_sheets->forMode("simple");
        clickKeys({"2", "+", "3", "="});
        clickKeys({"C", "7", "+", "1", "="});
        clickKeys({"C", "9", "+", "1", "="});
        QCOMPARE(list->entries().size(), 3);
        press(Qt::Key_F10);
        QTRY_VERIFY(find("sheetMenuEntries"));
        click(find("sheetMenuEntries"));
        // On the newest entry, named with it.
        QTRY_VERIFY2(focusName().contains("9 + 1 = 10"), qPrintable(focusReadOut()));
        press(Qt::Key_Up);
        QTRY_VERIFY2(focusName().contains("7 + 1 = 8"), qPrintable(focusReadOut()));
        // The Menu key: the entry's menu, on its first entry.
        press(Qt::Key_Menu);
        QTRY_VERIFY(find("sheetEntryDelete"));
        QTRY_VERIFY2(focusReadOut().contains("Calculation"), qPrintable(focusReadOut()));
        press(Qt::Key_Escape);
        QTRY_VERIFY(!find("sheetEntryDelete"));
        QTRY_VERIFY2(focusName().contains("7 + 1 = 8"), qPrintable(focusReadOut()));
        // Delete: that entry goes, the keyboard stays in the list.
        press(Qt::Key_Delete);
        QTRY_COMPARE(list->entries().size(), 2);
        QCOMPARE(list->entryText(0), QString("2 + 3 = 5"));
        QCOMPARE(list->entryText(1), QString("9 + 1 = 10"));
        QTRY_VERIFY2(focusName().contains(" = "), qPrintable(focusReadOut()));
        // Esc: back to the keypad, and typing works.
        press(Qt::Key_Escape);
        QTRY_VERIFY(!overlayBusy());
        QTRY_COMPARE(m_window->activeFocusItem()->objectName(), QString("keyHandler"));
        type("5");
        QCOMPARE(display(), QString("5"));
    }
};

CALC_TEST(AuditCUiTests)
#include "test_audit_c.moc"
