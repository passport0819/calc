#include <QtTest>

#include "testregistry.h"
#include "uiwindow.h"

// 0.13.0, gates G231 and G232 in the real window: "Open …" (Ctrl+O) and
// "Insert template …" in the notepad's "⋯" menu, driven by keys and clicks.
// A window of its own (tests/uiwindow.h), opened in Standard.
class NotepadFilesUiTests : public UiWindow {
    Q_OBJECT

    QString notepadText() const {
        QQuickItem *item = find("notepad");
        return item ? item->property("text").toString() : QStringLiteral("<no notepad>");
    }

    QQuickItem *page() const { return find("standardPage"); }

    QObject *openDialog() const {
        QQuickItem *p = page();
        return p ? p->findChild<QObject *>("openDialog") : nullptr;
    }

    // What the file dialog hands over when a file is chosen in it.
    void chooseFile(const QString &path) {
        QVERIFY(QMetaObject::invokeMethod(page(), "openChosenFile", Q_ARG(QVariant, QUrl::fromLocalFile(path))));
        settle();
    }

    static void writeBytes(const QString &path, const QByteArray &data) {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write(data);
    }

    int templateCount() const {
        QQuickItem *list = find("templateList");
        return list ? list->property("count").toInt() : -1;
    }

    void openTemplates() {
        clickKey("sheetmenu");
        QTRY_VERIFY(find("sheetMenuTemplate"));
        click(find("sheetMenuTemplate"));
        QTRY_VERIFY(find("templateFilter"));
        QTRY_COMPARE(focusName(), QString("templateFilter"));
    }

private slots:
    void initTestCase() { openWindow("standard"); }

    void cleanupTestCase() { closeWindow(); }

    // Every test starts with one empty sheet, the cursor in it.
    void init() {
        startTest();
        setMode("standard");
        m_notepad->restoreState({});
        // A file dialog of a test before may have taken the window's turn.
        m_window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(m_window));
        settle();
        QCOMPARE(notepadText(), QString());
        need("notepad")->forceActiveFocus();
    }

    void cleanup() { endTest(); }

    void menuHasOpenAndTemplates() {
        clickKey("sheetmenu");
        QTRY_VERIFY(find("sheetMenuOpen"));
        QVERIFY(need("sheetMenuOpen")->isEnabled());
        QVERIFY(find("sheetMenuTemplate"));
        QVERIFY(need("sheetMenuTemplate")->isEnabled());
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
    }

    // Ctrl+O asks for the file, in Standard only: Scientific keeps Ctrl+O
    // for cosh.
    void ctrlOOpensTheFileDialog() {
        QObject *dialog = openDialog();
        QVERIFY(dialog);
        press(Qt::Key_O, Qt::ControlModifier);
        QTRY_VERIFY(dialog->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
        QTRY_VERIFY(!dialog->property("visible").toBool());
        settle();
        QCOMPARE(m_notepad->sheets().size(), 1);
        QCOMPARE(notepadText(), QString());
        // Scientific: Ctrl+O is cosh there, no dialog.
        m_window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(m_window));
        setMode("scientific");
        m_calc->press("C");
        press(Qt::Key_O, Qt::ControlModifier);
        // (The Standard page and its dialog are gone; a call to it would warn.)
        QVERIFY2(m_calc->property("expression").toString().contains("cosh"),
                 qPrintable(m_calc->property("expression").toString()));
        m_calc->press("C");
        setMode("standard");
    }

    // G232: a file calc saved comes back as the same lines, in a new tab
    // with the file's name; the note under the notepad says so.
    void openShowsTheFileInANewTab() {
        type("Rent = 850");
        press(Qt::Key_Return);
        type("Rent * 12");
        QVERIFY(QDir(m_dir.path()).mkpath("files"));
        const QString path = m_dir.filePath("files/Budget.txt");
        QCOMPARE(m_notepad->saveExport(QUrl::fromLocalFile(path)), QString());
        chooseFile(path);
        QCOMPARE(m_notepad->sheets(), QStringList({"Sheet 1", "Budget"}));
        QTRY_VERIFY(find("sheetTab_1"));
        QCOMPARE(textOf("sheetTab_1"), QString("Budget"));
        QCOMPARE(notepadText(), QString("Rent = 850\nRent * 12"));
        QCOMPARE(textOf("exportNote"), QString("Opened Budget.txt"));
        QTRY_COMPARE(focusName(), QString("notepad"));
        // Typing goes on at the end.
        press(Qt::Key_Return);
        type("+ 1");
        QCOMPARE(notepadText(), QString("Rent = 850\nRent * 12\n+ 1"));
    }

    void tooLargeSaysWhyAndOpensNothing() {
        QVERIFY(QDir(m_dir.path()).mkpath("files"));
        const QString path = m_dir.filePath("files/big.txt");
        writeBytes(path, QByteArray(1024 * 1024 + 1, 'x'));
        chooseFile(path);
        QCOMPARE(m_notepad->sheets().size(), 1);
        QCOMPARE(textOf("exportNote"), QString("Could not open “big.txt”: larger than 1 MiB"));
        QCOMPARE(need("exportNote")->property("color").value<QColor>(), m_theme->error());
    }

    // G231: the list filters as it is typed in; Enter puts the template
    // into the notepad as a block of its own, after an empty line (0.13.1,
    // review F-011); Ctrl+Z takes it back.
    void templateIsInsertedAndUndone() {
        type("2 + 3");
        openTemplates();
        const int all = templateCount();
        QVERIFY2(all >= 10, qPrintable(QString::number(all)));
        type("vat");
        QTRY_COMPARE(templateCount(), 1);
        press(Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QTRY_COMPARE(focusName(), QString("notepad"));
        QCOMPARE(notepadText(), QString("2 + 3\n\nnet = 100 €\nVAT = 19 %\ngross = net + VAT\ngross - net"));
        press(Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(notepadText(), QString("2 + 3"));
    }

    // Esc closes the list and changes nothing; the arrows choose without a mouse.
    void templateListByKeyboard() {
        type("1");
        openTemplates();
        type("per");
        QTRY_VERIFY(templateCount() >= 2);
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(notepadText(), QString("1"));
        QTRY_COMPARE(focusName(), QString("notepad"));

        // Without a mouse: F10 opens the menu, the arrows reach the entry,
        // Enter opens the list; the filter starts empty again, Down takes
        // the second template.
        press(Qt::Key_Backspace);
        QCOMPARE(notepadText(), QString());
        press(Qt::Key_F10);
        QTRY_VERIFY(find("sheetMenuTemplate"));
        for (int i = 0; i < 10 && !need("sheetMenuTemplate")->property("highlighted").toBool(); ++i)
            press(Qt::Key_Down);
        QVERIFY(need("sheetMenuTemplate")->property("highlighted").toBool());
        press(Qt::Key_Return);
        QTRY_VERIFY(find("templateFilter"));
        QTRY_COMPARE(focusName(), QString("templateFilter"));
        QCOMPARE(need("templateFilter")->property("text").toString(), QString());
        press(Qt::Key_Down);
        press(Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        const QString second = m_notepad->templates().value(1).toMap()["text"].toString();
        QCOMPARE(notepadText(), second);
        // Nothing found: Enter inserts nothing and the list stays.
        openTemplates();
        type("zzzz");
        QTRY_COMPARE(templateCount(), 0);
        // "opened", not the filter's visibility: a closing list stays
        // visible through its exit transition, and "opened" turns false as
        // soon as it starts.
        QObject *picker = root()->findChild<QObject *>("templatePicker");
        QVERIFY(picker);
        QTRY_VERIFY(picker->property("opened").toBool());
        press(Qt::Key_Return);
        QVERIFY(picker->property("opened").toBool());
        QVERIFY(find("templateFilter"));
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(notepadText(), second);
    }

    // The help names both, and Ctrl+O.
    void helpNamesOpenAndTemplates() {
        QObject *help = root()->findChild<QObject *>("help");
        QVERIFY(help);
        QString standard;
        QStringList keys;
        for (const QVariant &section : help->property("sections").toList()) {
            const QVariantMap map = section.toMap();
            if (map.value("title").toString() != "Standard (notepad)")
                continue;
            for (const QVariant &row : map.value("rows").toList()) {
                keys << row.toList().value(0).toString();
                standard += row.toList().value(0).toString() + " — " + row.toList().value(1).toString() + "\n";
            }
        }
        QVERIFY2(keys.contains("Ctrl+O"), qPrintable(keys.join('|')));
        QVERIFY2(standard.contains("formula template"), qPrintable(standard));
        QVERIFY2(standard.contains("Ctrl+O — Opens a text or Markdown file"), qPrintable(standard));
    }

    // While the list is open the window's sheet keys rest.
    void sheetKeysRestBehindTheTemplateList() {
        openTemplates();
        press(Qt::Key_T, Qt::ControlModifier);
        QCOMPARE(m_notepad->sheets().size(), 1);
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
    }
};

CALC_TEST(NotepadFilesUiTests)
#include "test_ui_notepadfiles.moc"
