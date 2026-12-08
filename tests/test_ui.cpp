#include <QElapsedTimer>
#include <QtTest>

#include <QClipboard>
#include <QGuiApplication>
#include <QImage>
#include <QPointer>
#include <QScopeGuard>

#include <csignal>
#include <ctime>

#include <sys/resource.h>

#include "aihelper.h"
#include "fakeserver.h"
#include "testregistry.h"
#include "uiwindow.h"

// Drives the real QML window (tests/uiwindow.h) offscreen with mouse clicks
// and key presses, the way the user does. Its session says calc was closed in
// Scientific. Every QML warning fails the test that caused it.
class UiTests : public UiWindow {
    Q_OBJECT

    QByteArray m_previousTz;
    bool m_hadTz = false;

    QString notepadText() const {
        QQuickItem *item = find("notepad");
        return item ? item->property("text").toString() : QStringLiteral("<no notepad>");
    }

    QString resultOf(int line) const {
        QQuickItem *item = find(QString("result_%1").arg(line));
        return item ? item->property("text").toString() : QStringLiteral("<no result>");
    }

    // An empty notepad in Standard mode, the cursor in it.
    void freshNotepad() {
        setMode("standard");
        QVERIFY(find("notepad"));
        if (!notepadText().isEmpty())
            clickKey("C");
        QCOMPARE(notepadText(), QString());
        QCOMPARE(focusName(), QString("notepad"));
    }

    // The converter's two units, by abbreviation.
    void setUnits(const QString &from, const QString &to) {
        const QVariantList units = m_converter->currentUnits();
        for (int i = 0; i < units.size(); ++i) {
            const QString abbreviation = units[i].toMap().value("abbreviation").toString();
            if (abbreviation == from)
                m_converter->setFromUnit(i);
            if (abbreviation == to)
                m_converter->setToUnit(i);
        }
        settle();
    }

    // Whether the sources of the test's rates answer. A refresh from
    // sources that do not exist (any click on "Update rates") leaves the
    // table offline, and the notepad says so beside every currency result.
    void ratesSources(bool reachable) {
        const QString ecb = m_dir.filePath("rates/none.json");
        const QString market = m_dir.filePath("rates/none-market.json");
        QFile::remove(ecb);
        QFile::remove(market);
        if (reachable) {
            QVERIFY(QFile::copy(m_dir.filePath("rates/rates.json"), ecb));
            QVERIFY(QFile::copy(m_dir.filePath("rates/rates-market.json"), market));
        }
        m_converter->rateTable()->refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!m_converter->rateTable()->loading(), 5000);
        QFile::remove(ecb);
        QFile::remove(market);
        QCOMPARE(m_converter->rateTable()->offline(), !reachable);
        settle();
    }

    // The calendar days drawn as selected, by objectName.
    QStringList selectedDays() const {
        QStringList days;
        for (QQuickItem *item : allItems())
            if (item->isVisible() && item->objectName().startsWith("day_") && item->property("active").toBool())
                days << item->objectName();
        return days;
    }

    // The height of one line of a Text item after Text.Fit has shrunk it,
    // which stands for the font size the user actually sees.
    static qreal lineHeight(QQuickItem *text) {
        const int lines = qMax(1, text->property("lineCount").toInt());
        return text->property("contentHeight").toReal() / lines;
    }

    // The radix row value (HEX, DEC, OCT or BIN) under the main display.
    QQuickItem *radixValue(const QString &radix) const {
        QQuickItem *row = find("key_radix" + radix);
        if (!row)
            return nullptr;
        QList<QQuickItem *> items;
        collect(row, items);
        for (QQuickItem *item : items)
            if (item->objectName() == "radixValue")
                return item;
        return nullptr;
    }

    // Every visible key lies inside the window, has room for its label, and no
    // two keys overlap; the results and the number displays fit their width.
    void checkGeometry(const QString &label) {
        checkKeys(label, 4);
        if (QTest::currentTestFailed())
            return;
        for (QQuickItem *item : allItems()) {
            const QString name = item->objectName();
            if (!item->isVisible())
                continue;
            if (name.startsWith("result_") && !item->property("text").toString().isEmpty()) {
                const QRectF r = item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
                QVERIFY2(r.left() >= -0.5 && r.right() <= m_window->width() + 0.5,
                         qPrintable(QString("%1: %2 outside the window").arg(label, name)));
                const qreal painted = item->property("paintedWidth").toReal();
                QVERIFY2(painted <= item->width() + 0.5,
                         qPrintable(QString("%1: %2 '%3' cut off (%4 > %5)").arg(label, name,
                                        item->property("text").toString()).arg(painted).arg(item->width())));
            }
            if (name == "display" || name == "fieldValue" || name == "radixValue") {
                const qreal painted = item->property("paintedWidth").toReal();
                QVERIFY2(painted <= item->width() + 0.5,
                         qPrintable(QString("%1: %2 '%3' wider than its box (%4 > %5)").arg(label, name,
                                        item->property("text").toString()).arg(painted).arg(item->width())));
            }
        }
    }

    // G154: back to one empty sheet, so the next test finds the notepad as
    // every test before the sheets did.
    void oneSheetAgain() {
        closePopups();
        setMode("standard");
        while (m_notepad->sheets().size() > 1)
            QVERIFY(m_notepad->closeSheet(int(m_notepad->sheets().size()) - 1));
        m_notepad->renameSheet(0, "Sheet 1");
        settle();
        freshNotepad();
    }

    QQuickItem *sheetTab(int index) const { return find(QString("sheetTab_%1").arg(index)); }

private slots:
    void initTestCase() {
        // The window runs west of UTC: a QDate reaches QML as a JS Date at
        // UTC midnight, which reads as the day before there, so this zone
        // shows date mistakes that a zone east of UTC would hide.
        m_hadTz = qEnvironmentVariableIsSet("TZ");
        m_previousTz = qgetenv("TZ");
        qputenv("TZ", "America/Los_Angeles");
        tzset();
        // Calc was last closed in Scientific mode.
        openWindow("scientific", {{"USD", 1.08}, {"CHF", 0.94}, {"JPY", 162.37}, {"GBP", 0.86}},
                   {{"afn", 80.5}, {"btc", 0.0000162}, {"kwd", 0.34}});
    }

    void cleanupTestCase() {
        closeWindow();
        if (m_hadTz)
            qputenv("TZ", m_previousTz);
        else
            qunsetenv("TZ");
        tzset();
    }

    // Every test starts in a narrow Scientific window with a cleared
    // display: the Windows keypad engine is tested there since Standard
    // became the notepad. Notepad tests switch to Standard themselves.
    void init() {
        startTest();
        setMode("scientific");
        m_calc->press("C");
        settle();
    }

    void cleanup() { endTest(); }

    // Review F-009 of 03.12.2026: only the lines in view (and some around
    // them) have a result label; scrolled anywhere, each label is beside
    // its own line and says its own result.
    void longSheetShowsTheResultsInView() {
        freshNotepad();
        QQuickItem *editor = find("notepad");
        QStringList lines;
        for (int i = 0; i < 300; ++i)
            lines << QStringLiteral("%1 + 1").arg(i);
        editor->setProperty("text", lines.join('\n'));
        settle();
        const auto besideItsLine = [&](int line) {
            QQuickItem *label = find(QString("result_%1").arg(line));
            QVERIFY2(label, qPrintable(QString("no label for line %1").arg(line)));
            QCOMPARE(label->property("text").toString(), QString::number(line + 1));
            QRectF rect;
            QMetaObject::invokeMethod(editor, "positionToRectangle", Q_RETURN_ARG(QRectF, rect),
                                      Q_ARG(int, m_notepad->lineStart(line)));
            QCOMPARE(qRound(label->mapToScene(QPointF(0, 0)).y()), qRound(editor->mapToScene(rect.topLeft()).y()));
        };
        for (const int line : {299, 150, 0, 42}) {
            // Review calc-2026-12-05-wip F-001: also a jump from the end to
            // the top never hands over the whole sheet on the way.
            m_notepad->linesFromMost(true);
            editor->setProperty("cursorPosition", m_notepad->lineStart(line));
            settle();
            QVERIFY2(m_notepad->linesFromMost() < 120,
                     qPrintable(QString("to line %1: %2 lines at once").arg(line).arg(m_notepad->linesFromMost())));
            besideItsLine(line);
            if (QTest::currentTestFailed())
                return;
        }
        // Far from the cursor (at line 42): no label.
        QVERIFY(!find("result_299"));
        int labels = 0;
        for (QQuickItem *item : allItems())
            if (item->objectName().startsWith("result_"))
                ++labels;
        QVERIFY2(labels < 120, qPrintable(QString::number(labels)));
        clickKey("C");
    }

    // The theme files Omarchy writes quote every color, and '#' starts a
    // TOML comment only outside quotes.
    void themeReadsQuotedColors() {
        QCOMPARE(Theme::readValue("accent = \"#7aa2f7\" # the accent\n", {}, "accent"), QString("#7aa2f7"));
        QCOMPARE(Theme::readValue("accent = '#7aa2f7'\n", {}, "accent"), QString("#7aa2f7"));
        QCOMPARE(Theme::readValue("[controls]\nnormal-fill-alpha   = 0.04 # idle\n", "controls", "normal-fill-alpha"),
                 QString("0.04"));
        QCOMPARE(Theme::readValue("[font]\nbase-size = 12\n", "controls", "base-size"), QString());
        QCOMPARE(m_theme->accent(), QColor("#7aa2f7"));
        QCOMPARE(m_theme->background(), QColor("#101014"));
        QCOMPARE(m_theme->normalBorderAlpha(), 0.4);
    }

    // G35: the window opens in the mode calc was closed in, and every mode
    // change goes back to the session. G185: it built that mode's page and
    // no other on the way.
    void opensInSavedMode() {
        QCOMPARE(m_startMode, QString("scientific"));
        QVERIFY(m_startScientific);
        QCOMPARE(m_startPage, QString("ScientificPage"));
        QCOMPARE(m_startPages, qsizetype(1));
        setMode("programmer");
        QCOMPARE(m_session->mode(), QString("programmer"));
        setMode("converter", 4);
        QCOMPARE(m_session->mode(), QString("converter"));
        QVERIFY(m_session->flush());
        QFile file(m_dir.filePath("state/session.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QJsonObject saved = QJsonDocument::fromJson(file.readAll()).object();
        QCOMPARE(saved.value("mode").toString(), QString("converter"));
        QCOMPARE(saved.value("converterCategory").toInt(), 4);
    }

    void keyHandlerHasFocusAtStart() {
        QCOMPARE(focusName(), QString("keyHandler"));
        QCOMPARE(m_window->title(), QString("Calc"));
    }

    void clickingSevenPlusEightGivesFifteen() {
        clickKey("7");
        clickKey("+");
        clickKey("8");
        clickKey("=");
        QCOMPARE(display(), QString("15"));
        QCOMPARE(m_calc->display(), QString("15"));
    }

    // G10, the main bug of the old app: keys must keep working after clicks.
    void keyboardStillWorksAfterClicks() {
        clickKey("7");
        QCOMPARE(display(), QString("7"));
        press(Qt::Key_8);
        QCOMPARE(display(), QString("78"));
        QCOMPARE(focusName(), QString("keyHandler"));
        clickKey("+");
        press(Qt::Key_2);
        QCOMPARE(display(), QString("2"));
        clickKey("=");
        QCOMPARE(display(), QString("80"));
        press(Qt::Key_Plus);
        clickKey("1");
        press(Qt::Key_Return);
        QCOMPARE(display(), QString("81"));
        // Clicks on the memory row and on empty space keep the keyboard too.
        clickKey("MS");
        click(find("expression"));
        press(Qt::Key_Escape);
        QCOMPARE(display(), QString("0"));
        press(Qt::Key_5);
        QCOMPARE(display(), QString("5"));
        QCOMPARE(focusName(), QString("keyHandler"));
    }

    void keyboardWorksAfterPopupsAndDrawer() {
        // Navigation drawer: open by click, close with Escape, then type.
        clickKey("nav");
        QQuickItem *navStandard = find("nav_standard");
        QVERIFY(navStandard);
        press(Qt::Key_Escape);
        QTRY_VERIFY(!find("nav_standard"));
        press(Qt::Key_4);
        QCOMPARE(display(), QString("4"));

        // Switching mode through the drawer by mouse, then typing: into the
        // notepad in Standard, into the display in Scientific.
        clickKey("nav");
        click(find("nav_standard"));
        QCOMPARE(mode(), QString("standard"));
        QTRY_VERIFY(!find("nav_standard"));
        clickKey("C");
        press(Qt::Key_6);
        QCOMPARE(notepadText(), QString("6"));
        QCOMPARE(focusName(), QString("notepad"));
        clickKey("nav");
        click(find("nav_scientific"));
        QCOMPARE(mode(), QString("scientific"));
        QTRY_VERIFY(!find("nav_scientific"));
        press(Qt::Key_2);
        QCOMPARE(display(), QString("2"));

        // A flyout: Escape closes it without clearing the display.
        clickKey("trig");
        QVERIFY(find("key_sin"));
        press(Qt::Key_Escape);
        QTRY_VERIFY(!find("key_sin"));
        QCOMPARE(display(), QString("2"));
        press(Qt::Key_3);
        QCOMPARE(display(), QString("23"));

        // A unit drop-down in the converter.
        setMode("converter", Converter::Length);
        clickKey("unit0");
        press(Qt::Key_Escape);
        press(Qt::Key_CapsLock); // a stray key the converter ignores
        press(Qt::Key_Escape);
        press(Qt::Key_9);
        QCOMPARE(m_converter->fromValue(), QString("9"));
        QCOMPARE(focusName(), QString("keyHandler"));
    }

    void numpadAndReturn() {
        press(Qt::Key_1, Qt::KeypadModifier);
        press(Qt::Key_2, Qt::KeypadModifier);
        press(Qt::Key_Asterisk, Qt::KeypadModifier);
        press(Qt::Key_3, Qt::KeypadModifier);
        press(Qt::Key_Enter, Qt::KeypadModifier);
        QCOMPARE(display(), QString("36"));
        // The German numpad's comma is the decimal point.
        QTest::keyClick(m_window, Qt::Key_Comma, Qt::KeypadModifier);
        press(Qt::Key_5, Qt::KeypadModifier);
        QCOMPARE(display(), QString("0.5"));
        press(Qt::Key_Plus, Qt::KeypadModifier);
        press(Qt::Key_1);
        press(Qt::Key_Return);
        QCOMPARE(display(), QString("1.5"));
    }

    void escapeClears() {
        press(Qt::Key_1);
        press(Qt::Key_2);
        press(Qt::Key_Plus);
        press(Qt::Key_3);
        QVERIFY(!need("expression")->property("text").toString().isEmpty());
        press(Qt::Key_Escape);
        QCOMPARE(display(), QString("0"));
        QCOMPARE(need("expression")->property("text").toString(), QString());
    }

    void altTwoSwitchesToScientific() {
        press(Qt::Key_2, Qt::AltModifier);
        QCOMPARE(mode(), QString("scientific"));
        QVERIFY(m_calc->scientific());
        QCOMPARE(need("modeTitle")->property("text").toString(), QString("Scientific"));
        // Precedence by click.
        clickKey("2");
        clickKey("+");
        clickKey("3");
        clickKey("*");
        clickKey("4");
        clickKey("=");
        QCOMPARE(display(), QString("14"));
        // And by key, with parentheses.
        type("(2+3)*4");
        settle();
        QCOMPARE(m_calc->openParens(), 0);
        press(Qt::Key_Return);
        QCOMPARE(display(), QString("20"));
        // The "(" key shows how many brackets are open.
        clickKey("(");
        QCOMPARE(need("key_(")->property("text").toString(), QString("(₁"));
        // With 20 on the display the clear key is CE; once that is cleared
        // it is C.
        clickKey("CE");
        clickKey("C");
        // 2nd swaps x² for x³.
        clickKey("3");
        clickKey("second");
        QVERIFY(find("key_cube"));
        clickKey("cube");
        QCOMPARE(display(), QString("27"));
        clickKey("second");
        QVERIFY(find("key_square"));
        // A flyout function by click, then the keyboard.
        clickKey("CE");
        clickKey("C");
        press(Qt::Key_3);
        press(Qt::Key_0);
        clickKey("trig");
        clickKey("sin");
        QCOMPARE(display(), QString("0.5"));
        press(Qt::Key_Q); // Q is x² on Windows, not quit.
        QCOMPARE(display(), QString("0.25"));
        press(Qt::Key_1, Qt::AltModifier);
        QCOMPARE(mode(), QString("standard"));
        QVERIFY(!m_calc->scientific());
    }

    // Scientific's clear key is CE while there is an entry to clear and C
    // otherwise, as on Windows and on calc's Programmer page, so a mistyped
    // second operand can be cleared by mouse without losing "5 +".
    void scientificClearKeyTurnsIntoClearEntry() {
        press(Qt::Key_2, Qt::AltModifier);
        QCOMPARE(mode(), QString("scientific"));
        m_calc->press("C");
        settle();
        QVERIFY(find("key_C"));
        QVERIFY(!find("key_CE"));
        QCOMPARE(need("key_C")->property("text").toString(), QString("C"));
        clickKey("5");
        QVERIFY(!find("key_C"));
        QCOMPARE(need("key_CE")->property("text").toString(), QString("CE"));
        clickKey("+");
        clickKey("3");
        clickKey("7");
        clickKey("CE");
        QCOMPARE(display(), QString("0"));
        QVERIFY(find("key_C"));
        clickKey("4");
        clickKey("=");
        QCOMPARE(display(), QString("9"));
        // A result is an entry too; CE clears it, then the key is C again.
        clickKey("CE");
        QCOMPARE(display(), QString("0"));
        clickKey("C");
        QVERIFY(find("key_C"));
        QCOMPARE(m_calc->expression(), QString());
        press(Qt::Key_1, Qt::AltModifier);
        QCOMPARE(mode(), QString("standard"));
    }

    // 2nd and hyp relabel the flyout's keys in place instead of rebuilding
    // them (a rebuilt key would be a new item, and could flicker).
    void trigTogglesKeepTheSameKeys() {
        press(Qt::Key_2, Qt::AltModifier);
        QCOMPARE(mode(), QString("scientific"));
        clickKey("C");
        clickKey("trig");
        QPointer<QQuickItem> sine = find("key_sin");
        QVERIFY(sine);
        clickKey("trig2nd");
        QVERIFY(sine);
        QCOMPARE(sine->property("command").toString(), QString("asin"));
        QCOMPARE(sine->property("text").toString(), QString("sin⁻¹"));
        clickKey("hyp");
        QVERIFY(sine);
        QCOMPARE(sine->property("command").toString(), QString("asinh"));
        QCOMPARE(sine->property("text").toString(), QString("sinh⁻¹"));
        QCOMPARE(find("key_asinh"), sine.data());
        clickKey("trig2nd");
        clickKey("hyp");
        QVERIFY(sine);
        QCOMPARE(sine->property("command").toString(), QString("sin"));
        // Choosing a function still works and closes the flyout.
        press(Qt::Key_0);
        click(sine);
        QCOMPARE(display(), QString("0"));
        QTRY_VERIFY(!find("key_sin"));
        press(Qt::Key_1, Qt::AltModifier);
    }

    // The language file is where omarchy-language writes it.
    void languageFileFollowsOmarchy() {
        const QByteArray file = qgetenv("OMARCHY_LANGUAGE_FILE"), config = qgetenv("XDG_CONFIG_HOME");
        const bool hadFile = qEnvironmentVariableIsSet("OMARCHY_LANGUAGE_FILE");
        const bool hadConfig = qEnvironmentVariableIsSet("XDG_CONFIG_HOME");
        qputenv("OMARCHY_LANGUAGE_FILE", "/tmp/somewhere/language");
        qputenv("XDG_CONFIG_HOME", "/tmp/config");
        QCOMPARE(Translator::defaultLanguageFile(), QString("/tmp/somewhere/language"));
        qputenv("OMARCHY_LANGUAGE_FILE", "");
        QCOMPARE(Translator::defaultLanguageFile(), QString("/tmp/config/omarchy/language"));
        qunsetenv("OMARCHY_LANGUAGE_FILE");
        qputenv("XDG_CONFIG_HOME", "");
        QCOMPARE(Translator::defaultLanguageFile(), QDir::homePath() + "/.config/omarchy/language");
        qunsetenv("XDG_CONFIG_HOME");
        QCOMPARE(Translator::defaultLanguageFile(), QDir::homePath() + "/.config/omarchy/language");

        // The translator itself reads that file when given none.
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QFile language(dir.filePath("language"));
        QVERIFY(language.open(QIODevice::WriteOnly));
        language.write("de\n");
        language.close();
        const QLocale locale;
        qputenv("OMARCHY_LANGUAGE_FILE", dir.filePath("language").toLocal8Bit());
        {
            Translator translator;
            QCOMPARE(translator.language(), QString("de"));
        }
        QLocale::setDefault(locale);
        qunsetenv("OMARCHY_LANGUAGE_FILE");

        if (hadFile) qputenv("OMARCHY_LANGUAGE_FILE", file);
        if (hadConfig) qputenv("XDG_CONFIG_HOME", config);
    }

    void programmerRadixClickAndHexTyping() {
        press(Qt::Key_3, Qt::AltModifier);
        QCOMPARE(mode(), QString("programmer"));
        clickKey("radixHEX");
        QCOMPARE(m_programmer->radix(), 16);
        QVERIFY(need("key_hexA")->isEnabled());
        press(Qt::Key_F);
        press(Qt::Key_F);
        QCOMPARE(display(), QString("FF"));
        QCOMPARE(m_programmer->dec(), QString("255"));
        clickKey("hexA");
        QCOMPARE(display(), QString("FFA"));
        clickKey("radixDEC");
        QCOMPARE(m_programmer->radix(), 10);
        QVERIFY(!need("key_hexA")->isEnabled());
        QVERIFY(!need("key_.")->isEnabled());
        QCOMPARE(display(), QString("4,090"));
        // Word size and the bit pad.
        clickKey("wordsize");
        QCOMPARE(m_programmer->wordSizeName(), QString("DWORD"));
        clickKey("bitpad");
        QVERIFY(find("key_bit0"));
        QVERIFY(!find("key_7"));
        clickKey("bit0");
        QCOMPARE(m_programmer->dec(), QString("4,091"));
        QVERIFY(!need("key_bit40")->isEnabled());
        press(Qt::Key_Escape);
        QCOMPARE(display(), QString("0"));
        clickKey("fullpad");
        // Bitwise flyout by click: 12 AND 10 = 8.
        clickKey("1");
        clickKey("2");
        clickKey("bitwise");
        clickKey("and");
        press(Qt::Key_1);
        press(Qt::Key_0);
        press(Qt::Key_Return);
        QCOMPARE(display(), QString("8"));
        // Shift mode radio switches the shift keys to rotations.
        clickKey("bitshift");
        clickKey("shift_rotate");
        QCOMPARE(m_programmer->shiftMode(), QString("rotate"));
        QCOMPARE(need("key_lsh")->property("text").toString(), QString("RoL"));
        clickKey("bitshift");
        clickKey("shift_arithmetic");
        clickKey("wordsize");
        clickKey("wordsize");
        clickKey("wordsize");
        QCOMPARE(m_programmer->wordSizeName(), QString("QWORD"));
        press(Qt::Key_Escape);
    }

    void converterTypingUpdatesOtherField() {
        setMode("converter", Converter::Length);
        QCOMPARE(need("modeTitle")->property("text").toString(), QString("Length"));
        m_converter->setActiveField(0);
        m_converter->press("CE");
        settle();
        const QVariantList units = m_converter->currentUnits();
        int inch = -1, cm = -1;
        for (int i = 0; i < units.size(); ++i) {
            const QString abbreviation = units[i].toMap().value("abbreviation").toString();
            if (abbreviation == "in") inch = i;
            if (abbreviation == "cm") cm = i;
        }
        QVERIFY(inch >= 0 && cm >= 0);
        m_converter->setFromUnit(inch);
        m_converter->setToUnit(cm);
        settle();
        clickKey("1");
        clickKey("2");
        QCOMPARE(m_converter->fromValue(), QString("12"));
        QCOMPARE(m_converter->toValue(), QString("30.48"));
        press(Qt::Key_5);
        QCOMPARE(m_converter->fromValue(), QString("125"));
        QCOMPARE(m_converter->toValue(), QString("317.5"));
        // The unit picker shows the converter's unit.
        QCOMPARE(need("key_unit0")->property("currentIndex").toInt(), inch);
        // Clicking the lower field makes it the one the keypad types into.
        clickKey("field1");
        QCOMPARE(m_converter->activeField(), 1);
        press(Qt::Key_Backspace);
        press(Qt::Key_Delete);
        clickKey("2");
        clickKey("5");
        clickKey(".");
        clickKey("4");
        QCOMPARE(m_converter->toValue(), QString("25.4"));
        QCOMPARE(m_converter->fromValue(), QString("10"));
        // ± only where negative values make sense.
        QVERIFY(!need("key_negate")->isEnabled());
        setMode("converter", Converter::Temperature);
        QVERIFY(need("key_negate")->isEnabled());
        // Currency shows the rate line and the date of the rates.
        setMode("converter", Converter::Currency);
        QVERIFY(find("key_updaterates"));
        QVERIFY(!m_converter->currencyRatio().isEmpty());
        m_converter->setActiveField(0);
    }

    void historyEntryClickRecalls() {
        resize(1100, 800);
        QVERIFY(find("sidePane"));
        QVERIFY(!find("key_history")); // the pane replaces the history button
        QVERIFY(!find("key_memlist"));
        m_calc->clearHistory();
        type("5+3=");
        type("2*4=");
        settle();
        QCOMPARE(display(), QString("8"));
        type("9");
        settle();
        clickKey("tabhistory");
        QQuickItem *older = find("history_1");
        QVERIFY(older);
        click(older);
        QCOMPARE(display(), QString("8"));
        QCOMPARE(need("expression")->property("text").toString(), QString("5 + 3 ="));
        press(Qt::Key_Return); // repeats + 3
        QCOMPARE(display(), QString("11"));

        // Narrow: the history button opens a sheet; a click recalls and closes it.
        resize(400, 640);
        QVERIFY(!find("sidePane"));
        clickKey("history");
        QQuickItem *newest = find("history_0");
        QVERIFY(newest);
        click(newest);
        QTRY_VERIFY(!find("history_0"));
        QCOMPARE(display(), QString("11"));
        // Ctrl+H opens it too, and typing still works afterwards.
        press(Qt::Key_H, Qt::ControlModifier);
        QVERIFY(find("history_0"));
        press(Qt::Key_Escape);
        QTRY_VERIFY(!find("history_0"));
        press(Qt::Key_7);
        QCOMPARE(display(), QString("7"));
    }

    void memoryListAndItemButtons() {
        m_calc->memoryAction("MC", -1);
        settle();
        QVERIFY(!need("key_MR")->isEnabled());
        press(Qt::Key_6);
        clickKey("MS");
        press(Qt::Key_Escape);
        clickKey("MR");
        QCOMPARE(display(), QString("6"));
        clickKey("memlist");
        QQuickItem *item = find("memory_0");
        QVERIFY(item);
        // The per-item buttons show without hovering (the mouse is moved to
        // a corner away from the list first).
        QTest::mouseMove(m_window, QPoint(1, 1));
        settle();
        QQuickItem *plus = find("mem_M+_0");
        QVERIFY(plus);
        QVERIFY(find("mem_MC_0"));
        QVERIFY(find("mem_M-_0"));
        QCOMPARE(plus->opacity(), 1.0);
        QCOMPARE(plus->parentItem()->opacity(), 1.0);
        press(Qt::Key_4);
        click(plus);
        QCOMPARE(m_calc->memory().value(0).toString(), QString("10"));
        press(Qt::Key_Escape); // closes the sheet first
        QTRY_VERIFY(!find("memory_0"));
        QCOMPARE(display(), QString("4"));
        m_calc->memoryAction("MC", -1);
    }

    // With more values than fit, the list's scroll bar lies over the items'
    // right edge; the M− button must stay clear of it and take the click.
    // The buttons also name the value they act on.
    void memoryButtonsClearOfScrollBar() {
        m_calc->memoryAction("MC", -1);
        settle();
        for (int i = 1; i <= 12; ++i) {
            press(Qt::Key_Escape);
            press(Qt::Key(Qt::Key_0 + i % 10));
            m_calc->memoryAction("MS", -1);
        }
        settle();
        press(Qt::Key_Escape);
        press(Qt::Key_5);
        clickKey("memlist");
        QTRY_VERIFY(find("memory_0"));
        QQuickItem *minus = find("mem_M-_0");
        QVERIFY(minus);
        QQuickItem *bar = nullptr;
        for (QQuickItem *item : allItems())
            if (item->objectName() == "memoryScrollBar")
                bar = item;
        QVERIFY(bar);
        QTRY_VERIFY(bar->isVisible()); // the list does overflow
        const QRectF button = minus->mapRectToScene(QRectF(0, 0, minus->width(), minus->height()));
        const QRectF track = bar->mapRectToScene(QRectF(0, 0, bar->width(), bar->height()));
        QVERIFY2(button.right() <= track.left(),
                 qPrintable(QString("M− ends at %1, scroll bar starts at %2").arg(button.right()).arg(track.left())));
        // A click 2 px inside the button's right edge reaches the button.
        const QString before = m_calc->memory().value(0).toString();
        QTest::mouseClick(m_window, Qt::LeftButton, Qt::NoModifier,
                          QPoint(int(button.right()) - 2, int(button.center().y())));
        settle();
        QCOMPARE(before, QString("2"));
        QCOMPARE(m_calc->memory().value(0).toString(), QString("-3"));
        // The list was rebuilt with the new value; look the button up again.
        minus = find("mem_M-_0");
        QVERIFY(minus);
        QCOMPARE(QQmlProperty(minus, "Accessible.name", qmlContext(minus)).read().toString(),
                 QString("Subtract from memory item -3"));
        press(Qt::Key_Escape);
        QTRY_VERIFY(!find("memory_0"));
        m_calc->memoryAction("MC", -1);
    }

    void dateCalculationPickers() {
        press(Qt::Key_4, Qt::AltModifier);
        QCOMPARE(mode(), QString("date"));
        m_datecalc->setDifferenceMode(true);
        m_datecalc->setFromDate(QDate(2026, 3, 10));
        m_datecalc->setToDate(QDate(2026, 3, 10));
        settle();
        QCOMPARE(need("differenceText")->property("text").toString(), QString("Same dates"));
        clickKey("from");
        QQuickItem *day = find("day_2026_3_20");
        QVERIFY(day);
        click(day);
        QCOMPARE(m_datecalc->fromDate(), QDate(2026, 3, 20));
        QTRY_VERIFY(!find("day_2026_3_20"));
        QCOMPARE(need("differenceText")->property("text").toString(), QString("1 week, 3 days"));
        // Month navigation.
        clickKey("to");
        click(find("calendar_next"));
        QQuickItem *april = find("day_2026_4_5");
        QVERIFY(april);
        click(april);
        QCOMPARE(m_datecalc->toDate(), QDate(2026, 4, 5));
        // Add or subtract days.
        m_datecalc->setDifferenceMode(false);
        m_datecalc->setStartDate(QDate(2026, 1, 31));
        m_datecalc->setSubtract(false);
        m_datecalc->setYears(0);
        m_datecalc->setMonths(1);
        m_datecalc->setDays(0);
        settle();
        clickKey("subtract");
        QVERIFY(m_datecalc->subtract());
        clickKey("add");
        QCOMPARE(need("resultText")->property("text").toString(), m_datecalc->resultText());
        QVERIFY(!m_datecalc->resultText().isEmpty());
        // Keys still reach the window: Alt+1 goes back.
        press(Qt::Key_1, Qt::AltModifier);
        QCOMPARE(mode(), QString("standard"));
        m_datecalc->setDifferenceMode(true);
    }

    void dateCalculationYearSteps() {
        // The picker reaches another year without stepping month by month:
        // « and » step a year, the title opens a page of 20 years, and every
        // step stops at the allowed range 1601..9999.
        press(Qt::Key_4, Qt::AltModifier);
        QCOMPARE(mode(), QString("date"));
        m_datecalc->setDifferenceMode(true);
        m_datecalc->setFromDate(QDate(2026, 11, 18));
        m_datecalc->setToDate(QDate(2026, 11, 18));
        settle();
        auto title = [this] {
            QQuickItem *item = find("calendar_title");
            return item ? item->property("text").toString() : QStringLiteral("<no title>");
        };

        // A year back and two forward, the month stays.
        clickKey("from");
        QCOMPARE(title(), QString("November 2026"));
        click(find("calendar_previous_year"));
        QCOMPARE(title(), QString("November 2025"));
        click(find("calendar_next_year"));
        click(find("calendar_next_year"));
        QCOMPARE(title(), QString("November 2027"));
        // Month steps still work beside them.
        click(find("calendar_previous"));
        QCOMPARE(title(), QString("October 2027"));

        // The title opens the year page; the year of the month shown is marked.
        click(find("calendar_title"));
        QCOMPARE(title(), QString("2020 – 2039"));
        QVERIFY(!find("day_2027_10_1"));
        QVERIFY(need("year_2027")->property("active").toBool());
        click(find("calendar_previous"));
        QCOMPARE(title(), QString("2000 – 2019"));
        // A hundred years at a time, stopping at the first page.
        for (int i = 0; i < 5; ++i)
            click(find("calendar_previous_year"));
        QCOMPARE(title(), QString("1600 – 1619"));
        QVERIFY(!need("calendar_previous_year")->isEnabled());
        QVERIFY(!need("calendar_previous")->isEnabled());
        QVERIFY(!need("year_1600")->isEnabled());
        QVERIFY(need("year_1601")->isEnabled());
        click(find("year_1601"));
        QCOMPARE(title(), QString("October 1601"));
        click(find("day_1601_10_3"));
        QCOMPARE(m_datecalc->fromDate(), QDate(1601, 10, 3));
        QTRY_VERIFY(!find("day_1601_10_3"));

        // A year back from the first year stops at its first month.
        m_datecalc->setFromDate(QDate(1601, 6, 1));
        settle();
        clickKey("from");
        QCOMPARE(title(), QString("June 1601"));
        click(find("calendar_previous_year"));
        QCOMPARE(title(), QString("January 1601"));
        QVERIFY(!need("calendar_previous_year")->isEnabled());
        QVERIFY(!need("calendar_previous")->isEnabled());
        press(Qt::Key_Escape);
        QTRY_VERIFY(!find("calendar_title"));

        // The same at the other end, and the page of years ends at 9999.
        m_datecalc->setToDate(QDate(9999, 6, 15));
        settle();
        clickKey("to");
        QCOMPARE(title(), QString("June 9999"));
        click(find("calendar_next_year"));
        QCOMPARE(title(), QString("December 9999"));
        QVERIFY(!need("calendar_next_year")->isEnabled());
        QVERIFY(!need("calendar_next")->isEnabled());
        click(find("calendar_title"));
        QCOMPARE(title(), QString("9980 – 9999"));
        QVERIFY(!need("calendar_next")->isEnabled());
        QVERIFY(need("year_9999")->isEnabled());
        click(find("year_9990"));
        QCOMPARE(title(), QString("December 9990"));
        click(find("day_9990_12_24"));
        QCOMPARE(m_datecalc->toDate(), QDate(9990, 12, 24));

        // Opened again, the picker starts in the day view.
        clickKey("to");
        click(find("calendar_title"));
        QCOMPARE(title(), QString("9980 – 9999"));
        press(Qt::Key_Escape);
        QTRY_VERIFY(!find("calendar_title"));
        clickKey("to");
        QCOMPARE(title(), QString("December 9990"));
        press(Qt::Key_Escape);
        QTRY_VERIFY(!find("calendar_title"));
        press(Qt::Key_1, Qt::AltModifier);
        QCOMPARE(mode(), QString("standard"));
    }

    void helpAndClipboard() {
        press(Qt::Key_F1);
        QTRY_VERIFY(find("helpContent"));
        press(Qt::Key_Escape);
        QTRY_VERIFY(!find("helpContent"));
        QTest::keyClick(m_window, Qt::Key_Question, Qt::ShiftModifier, 0);
        QTRY_VERIFY(find("helpContent"));
        press(Qt::Key_Escape);
        QTRY_VERIFY(!find("helpContent"));
        press(Qt::Key_1);
        press(Qt::Key_2);
        press(Qt::Key_3);
        press(Qt::Key_4);
        QCOMPARE(display(), QString("1,234"));
        press(Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("1234"));
        QGuiApplication::clipboard()->setText("42");
        press(Qt::Key_V, Qt::ControlModifier);
        QCOMPARE(display(), QString("42"));
    }

    void keysDoNothingBehindHelpOrNavigation() {
        press(Qt::Key_7);
        QCOMPARE(display(), QString("7"));
        press(Qt::Key_F1);
        QTRY_VERIFY(find("helpContent"));
        press(Qt::Key_5);
        press(Qt::Key_Return);
        press(Qt::Key_Escape);
        QTRY_VERIFY(!find("helpContent"));
        QCOMPARE(display(), QString("7"));

        clickKey("nav");
        QTRY_VERIFY(find("nav_standard"));
        press(Qt::Key_9);
        press(Qt::Key_Escape);
        QTRY_VERIFY(!find("nav_standard"));
        QCOMPARE(display(), QString("7"));
        press(Qt::Key_1);
        QCOMPARE(display(), QString("71"));
    }

    void themeChangesApplyLive() {
        QQuickItem *equals = find("key_=");
        QVERIFY(equals);
        auto background = [&] {
            return equals->property("background").value<QQuickItem *>()->property("color").value<QColor>();
        };
        QCOMPARE(background(), QColor("#7aa2f7"));
        writeTheme(true, "#d35400");
        QTRY_COMPARE(background(), QColor("#d35400"));
        QTRY_COMPARE(m_window->color(), QColor("#f4f4f4"));
        settle();
        checkGeometry("light theme");
        writeTheme(false, "#7aa2f7");
        QTRY_COMPARE(background(), QColor("#7aa2f7"));
        QTRY_COMPARE(m_window->color(), QColor("#101014"));
    }

    // The calendar marks the model's day and keeps to its limits in a time
    // zone west of UTC (the test window runs in one).
    void calendarMarksTheModelDay() {
        setMode("date");
        m_datecalc->setDifferenceMode(true);
        const QDate dates[] = {QDate(2026, 3, 1), QDate(1601, 1, 1), QDate(9999, 12, 31)};
        for (const QDate date : dates) {
            m_datecalc->setFromDate(date);
            settle();
            QCOMPARE(m_datecalc->fromDate(), date);
            clickKey("from");
            const QString cell = QString("day_%1_%2_%3").arg(date.year()).arg(date.month()).arg(date.day());
            QCOMPARE(selectedDays(), QStringList{cell});
            QVERIFY2(need(cell)->isEnabled(), qPrintable(cell + " is disabled"));
            // The calendar opens on the model's month: the first of it is shown.
            QVERIFY(find(QString("day_%1_%2_1").arg(date.year()).arg(date.month())));
            closePopups();
        }
        // Nothing before 1601-01-01 or after 9999-12-31 can be picked.
        m_datecalc->setFromDate(QDate(1601, 1, 1));
        settle();
        clickKey("from");
        QQuickItem *before = find("day_1600_12_31");
        QVERIFY(before);
        QVERIFY(!before->isEnabled());
        QVERIFY(!need("calendar_previous")->isEnabled());
        closePopups();
        m_datecalc->setFromDate(QDate(9999, 12, 31));
        settle();
        clickKey("from");
        QVERIFY(!need("calendar_next")->isEnabled());
        click(find("day_9999_12_30"));
        QCOMPARE(m_datecalc->fromDate(), QDate(9999, 12, 30));
        closePopups();
        m_datecalc->setFromDate(QDate(2026, 3, 10));
        settle();
    }

    // Windows closes a light-dismiss flyout when the window changes size; a
    // flyout left open could end up outside the window or away from its button.
    void flyoutClosesWhenTheWindowResizes() {
        resize(1000, 700);
        setMode("scientific");
        clickKey("func");
        QVERIFY(find("key_floor"));
        resize(320, 500);
        QTRY_VERIFY(!find("key_floor"));
        resize(400, 640);
        clickKey("func");
        QVERIFY(find("key_floor"));
        resize(900, 700);
        QTRY_VERIFY(!find("key_floor"));
        QVERIFY(!overlayBusy());
    }

    // FEAT-007 (E13, G229, G230): "a/b" and the prime factors are entries of
    // the Function flyout, not keys of the keypad, and F / Shift+F reach
    // them from the keyboard. The note shows in the expression line.
    void fractionAndPrimeFactorsInTheFunctionFlyout() {
        resize(400, 640);
        setMode("scientific");
        press(Qt::Key_Escape);
        // Not on the keypad itself.
        QVERIFY(!find("key_frac"));
        QVERIFY(!find("key_primes"));
        type("7/12=");
        const QString decimal = display();
        clickKey("func");
        QVERIFY(find("key_primes"));
        clickKey("frac");
        QCOMPARE(display(), QString("7/12"));
        QTRY_VERIFY(!find("key_frac"));
        clickKey("func");
        clickKey("frac");
        QCOMPARE(display(), decimal);
        // Prime factors into the expression line, the number stays.
        press(Qt::Key_Escape);
        type("360");
        clickKey("func");
        clickKey("primes");
        QCOMPARE(textOf("expression"), QString("360 = 2³ × 3² × 5"));
        QCOMPARE(display(), QString("360"));
        // Keyboard: F and Shift+F.
        press(Qt::Key_Escape);
        type("97");
        press(Qt::Key_F, Qt::ShiftModifier);
        QCOMPARE(textOf("expression"), QString("97 is prime"));
        press(Qt::Key_Escape);
        type("0.75");
        press(Qt::Key_F);
        QCOMPARE(display(), QString("3/4"));
        // The notes, in the expression line until the next key.
        press(Qt::Key_Escape);
        type("2.5");
        press(Qt::Key_F, Qt::ShiftModifier);
        QCOMPARE(textOf("expression"), QString("Prime factors need a whole number from 2 to 10¹⁸"));
        QCOMPARE(display(), QString("2.5"));
        press(Qt::Key_Escape);
        press(Qt::Key_P);
        const QString pi = display();
        press(Qt::Key_F);
        QCOMPARE(textOf("expression"), QString("No simple fraction"));
        QCOMPARE(display(), pi);
        type("+");
        QVERIFY(textOf("expression") != QString("No simple fraction"));
        press(Qt::Key_Escape);
    }

    // A flyout that is closing takes no more clicks: a double click on an
    // entry applies it once, and a click right after choosing an entry
    // reaches the key under the flyout.
    void closingFlyoutTakesNoClicks() {
        resize(400, 640);
        setMode("scientific");
        type("30");
        clickKey("trig");
        QQuickItem *sine = find("key_sin");
        QVERIFY(sine);
        QTest::mouseDClick(m_window, Qt::LeftButton, Qt::NoModifier,
                           sine->mapToScene(QPointF(sine->width() / 2, sine->height() / 2)).toPoint());
        settle();
        QVERIFY2(!need("expression")->property("text").toString().contains("(sin"),
                 qPrintable(need("expression")->property("text").toString()));
        closePopups();
        m_calc->press("C");

        setMode("programmer");
        type("12");
        clickKey("bitwise");
        QQuickItem *notKey = find("key_not");
        QVERIFY(notKey);
        QTest::mouseDClick(m_window, Qt::LeftButton, Qt::NoModifier,
                           notKey->mapToScene(QPointF(notKey->width() / 2, notKey->height() / 2)).toPoint());
        settle();
        QVERIFY2(!need("expression")->property("text").toString().contains("NOT(NOT"),
                 qPrintable(need("expression")->property("text").toString()));
        closePopups();
        m_programmer->press("C");

        // Choose an entry, then click at once on a page key under it.
        clickKey("bitshift");
        QQuickItem *logical = find("key_shift_logical");
        QVERIFY(logical);
        const QPointF point = logical->mapToScene(QPointF(logical->width() / 2, logical->height() / 2));
        QQuickItem *under = nullptr;
        for (QQuickItem *item : allItems()) {
            if (item->isVisible() && item->isEnabled() && item->objectName().startsWith("key_") && !layerOf(item)
                && item->mapRectToScene(QRectF(0, 0, item->width(), item->height())).contains(point))
                under = item;
        }
        QVERIFY2(under, "no page key under the Logical shift entry");
        QSignalSpy clicked(under, SIGNAL(clicked()));
        QTest::mouseClick(m_window, Qt::LeftButton, Qt::NoModifier, point.toPoint());
        QCOMPARE(m_programmer->shiftMode(), QString("logical"));
        QTest::mouseClick(m_window, Qt::LeftButton, Qt::NoModifier, point.toPoint());
        settle();
        QCOMPARE(clicked.count(), 1);
        closePopups();
        m_programmer->setShiftMode("arithmetic");
        m_programmer->press("C");
        settle();
    }

    // The opener opens its flyout again right after it was closed by Escape
    // or by choosing an entry, and still closes it when clicked while open.
    void flyoutOpenerReactsAtOnce() {
        setMode("scientific");
        clickKey("trig");
        QVERIFY(find("key_sin"));
        press(Qt::Key_Escape);
        QVERIFY(!find("key_sin"));
        clickKey("trig");
        QVERIFY2(find("key_sin"), "the flyout did not open again after Escape");
        clickKey("trig");
        QTRY_VERIFY(!find("key_sin"));
        clickKey("trig");
        QVERIFY2(find("key_sin"), "the flyout did not open again after the opener closed it");
        clickKey("sin");
        QVERIFY(!find("key_sin"));
        clickKey("trig");
        QVERIFY2(find("key_sin"), "the flyout did not open again after choosing an entry");
        closePopups();
        m_calc->press("C");
    }

    // A 64-bit binary value wraps rather than shrinking below the radix rows.
    void binaryDisplayStaysReadable() {
        setMode("programmer");
        const QSize sizes[] = {QSize(320, 500), QSize(400, 640), QSize(640, 640)};
        for (const QSize size : sizes) {
            resize(size.width(), size.height());
            m_programmer->press("HEX");
            type("FFFFFFFFFFFFFFFF");
            m_programmer->press("BIN");
            settle();
            QQuickItem *value = find("display");
            QQuickItem *bin = radixValue("BIN");
            QVERIFY(value && bin);
            const QString label = QString("%1x%2: display %3 px, BIN row %4 px")
                                      .arg(size.width()).arg(size.height())
                                      .arg(lineHeight(value)).arg(lineHeight(bin));
            QVERIFY2(lineHeight(value) >= lineHeight(bin), qPrintable(label));
            QVERIFY2(lineHeight(value) >= m_theme->fontSize(), qPrintable(label));
            checkGeometry(label);
            m_programmer->press("C");
            m_programmer->press("DEC");
        }
    }

    // The rates footer shows its whole text, the date included, at the
    // smallest window size.
    void currencyStatusFitsTheNarrowWindow() {
        resize(320, 500);
        setMode("converter", Converter::Currency);
        clickKey("updaterates");
        QQuickItem *status = find("ratesStatus");
        QVERIFY(status);
        QTRY_VERIFY(status->property("text").toString().startsWith("Offline"));
        settle();
        QVERIFY2(!status->property("truncated").toBool(),
                 qPrintable(QString("'%1' cut off at %2 px").arg(status->property("text").toString())
                                .arg(status->width())));
        checkGeometry("currency offline at 320x500");
    }

    // G12/G13: every mode at the smallest and a large window size.
    void geometryAndWarningsInEveryMode_data() {
        QTest::addColumn<int>("width");
        QTest::addColumn<int>("height");
        QTest::newRow("320x500") << 320 << 500;
        QTest::newRow("1100x800") << 1100 << 800;
    }

    void geometryAndWarningsInEveryMode() {
        QFETCH(int, width);
        QFETCH(int, height);
        resize(width, height);
        const QString size = QString("%1x%2 ").arg(width).arg(height);

        // The notepad full of lines of every kind, the last one asking.
        setMode("standard");
        if (!notepadText().isEmpty())
            clickKey("C");
        m_notepad->setText(QString());
        for (const char *line : {"Miete = 850", "Miete * 12", "1234567890123456 * 1000000", "5 kg in lb",
                                 "Einkauf", "hallo 5", "1/0", "(3 + 4", "1,000 + 1"}) {
            if (!notepadText().isEmpty())
                press(Qt::Key_Return);
            type(line);
        }
        settle();
        QCOMPARE(resultOf(1), QString("10,200"));
        QVERIFY(find("key_answer_decimal"));
        checkGeometry(size + "standard notepad, question");
        press(Qt::Key_Up);
        press(Qt::Key_Up);
        QVERIFY(need("readAs")->property("text").toString().contains("divide by zero"));
        checkGeometry(size + "standard notepad, error");
        clickKey("C");

        setMode("scientific");
        type("12345678901234567890123456789012");
        settle();
        checkGeometry(size + "scientific, 32 digits");
        clickKey("second");
        checkGeometry(size + "scientific, 2nd");
        clickKey("second");
        clickKey("trig");
        checkGeometry(size + "scientific, trigonometry flyout");
        closePopups();
        m_calc->press("C");

        setMode("programmer");
        m_programmer->press("HEX");
        type("FFFFFFFFFFFFFFFF");
        m_programmer->press("BIN");
        settle();
        checkGeometry(size + "programmer, 64 bits in BIN");
        clickKey("bitpad");
        checkGeometry(size + "programmer, bit pad");
        clickKey("fullpad");
        clickKey("bitshift");
        checkGeometry(size + "programmer, bit shift flyout");
        closePopups();
        m_programmer->press("C");
        m_programmer->press("DEC");

        setMode("date");
        m_datecalc->setDifferenceMode(true);
        settle();
        checkGeometry(size + "date difference");
        clickKey("from");
        checkGeometry(size + "date calendar");
        closePopups();
        m_datecalc->setDifferenceMode(false);
        m_datecalc->setYears(12);
        m_datecalc->setMonths(7);
        m_datecalc->setDays(365);
        settle();
        checkGeometry(size + "date add");
        m_datecalc->setYears(0);
        m_datecalc->setMonths(0);
        m_datecalc->setDays(0);
        m_datecalc->setDifferenceMode(true);

        for (int category = 0; category < Converter::CategoryCount; ++category) {
            setMode("converter", category);
            m_converter->setActiveField(0);
            m_converter->press("CE");
            type("123456789012345");
            settle();
            checkGeometry(size + "converter " + m_converter->categories().at(category));
            m_converter->press("CE");
        }

        // The side pane at the large size, both tabs.
        if (width >= 640) {
            setMode("standard");
            QVERIFY(find("sidePane"));
            clickKey("tabmemory");
            checkGeometry(size + "memory tab");
            clickKey("tabhistory");
        } else {
            setMode("standard");
            clickKey("history");
            checkGeometry(size + "history sheet");
            closePopups();
        }

        clickKey("nav");
        settle();
        QVERIFY(find("nav_standard"));
        QVERIFY(find("nav_converter_0"));
        closePopups();
    }

    // G44, G47, G48, G45: typing shows results line by line, names work,
    // half-typed lines are pale, the line with the cursor shows its reading.
    void notepadTypingShowsResults() {
        freshNotepad();
        type("Miete = 850");
        QCOMPARE(resultOf(0), QString("850"));
        press(Qt::Key_Return);
        type("Miete * 12");
        QCOMPARE(resultOf(1), QString("10,200"));
        QCOMPARE(need("readAs")->property("text").toString(), QString("read as: Miete × 12"));
        press(Qt::Key_Return);
        type("5 kg in");
        QCOMPARE(resultOf(2), QString("5 kg"));
        // Still being typed: drawn in the muted colour at full opacity (audit R49).
        QCOMPARE(need("result_2")->property("color").value<QColor>(), m_theme->muted());
        type(" lb");
        QCOMPARE(resultOf(2), QString("11.02311310924388 lb"));
        QCOMPARE(need("result_2")->opacity(), 1.0);
        QCOMPARE(need("readAs")->property("text").toString(), QString("read as: 5 kilogram → pound"));
        // A change in the first line changes the second at once.
        press(Qt::Key_Up);
        press(Qt::Key_Up);
        press(Qt::Key_End);
        press(Qt::Key_Backspace);
        press(Qt::Key_Backspace);
        press(Qt::Key_Backspace);
        type("900");
        QCOMPARE(resultOf(1), QString("10,800"));
        QCOMPARE(m_notepad->cursorLine(), 0);
        // Not understood: the reason under the notepad, no number.
        press(Qt::Key_Down);
        press(Qt::Key_Down);
        press(Qt::Key_End);
        press(Qt::Key_Return);
        type("3 Brot");
        QCOMPARE(resultOf(3), QString());
        QCOMPARE(need("readAs")->property("text").toString(), QString("not understood: “Brot”"));
        QCOMPARE(focusName(), QString("notepad"));
    }

    // G64: every currency result shows the date of its rates, pale beside
    // it and in full under the notepad.
    void notepadShowsRatesDate() {
        ratesSources(true);
        freshNotepad();
        type("100 € in $");
        QVERIFY2(resultOf(0).startsWith("108 $"), qPrintable(resultOf(0)));
        QVERIFY2(resultOf(0).contains("· Nov 11"), qPrintable(resultOf(0)));
        QCOMPARE(need("readAs")->property("text").toString(),
                 QString("read as: 100 euro → dollar · ECB rates of Nov 11, 2026"));
        QCOMPARE(m_notepad->lines().at(0).toMap().value("rates").toString(),
                 QString("ECB rates of Nov 11, 2026"));
        press(Qt::Key_Return);
        type("10 AFN in KWD");
        QVERIFY2(resultOf(1).contains("· Nov 12"), qPrintable(resultOf(1)));
        QVERIFY(need("readAs")->property("text").toString().endsWith("market rates of Nov 12, 2026"));
        press(Qt::Key_Return);
        type("100 DEM in €");
        QVERIFY2(resultOf(2).contains("· fixed"), qPrintable(resultOf(2)));
        press(Qt::Key_Return);
        type("5 + 3");
        QCOMPARE(resultOf(3), QString("8")); // no date without a currency
        press(Qt::Key_Return);
        type("5 Franken in Euro");
        QVERIFY2(resultOf(4).startsWith("5.32 €"), qPrintable(resultOf(4))); // 5 / 0.94
        QCOMPARE(focusName(), QString("notepad"));
    }

    // G161: rates whose source could not be reached say "offline" in place
    // of their date; the date is in the reading under the notepad.
    void notepadSaysOffline() {
        ratesSources(false);
        const auto online = qScopeGuard([this] { ratesSources(true); });
        freshNotepad();
        type("100 € in $");
        QVERIFY2(resultOf(0).startsWith("108 $"), qPrintable(resultOf(0)));
        QVERIFY2(resultOf(0).contains("· offline"), qPrintable(resultOf(0)));
        QVERIFY2(!resultOf(0).contains("Nov 11"), qPrintable(resultOf(0)));
        QCOMPARE(need("readAs")->property("text").toString(),
                 QString("read as: 100 euro → dollar · ECB rates of Nov 11, 2026 · offline"));
        press(Qt::Key_Return);
        type("100 DEM in €");
        QVERIFY2(resultOf(1).contains("· fixed"), qPrintable(resultOf(1))); // a fixed rate has no source
        QVERIFY2(!resultOf(1).contains("offline"), qPrintable(resultOf(1)));
        resize(320, 500);
        checkGeometry("offline rates at 320 px");
        resize(400, 640);
        // Back online the date is back, without typing anything.
        ratesSources(true);
        QTRY_VERIFY2(resultOf(0).contains("· Nov 11"), qPrintable(resultOf(0)));
        QVERIFY2(!resultOf(0).contains("offline"), qPrintable(resultOf(0)));
    }

    // G161: rates nobody renewed for working days say "outdated", in the
    // notepad and in the converter.
    void notepadAndConverterSayOutdated() {
        ratesSources(true);
        freshNotepad();
        type("100 € in $");
        QVERIFY2(resultOf(0).contains("· Nov 11"), qPrintable(resultOf(0)));
        const auto reset = qScopeGuard([this] {
            RateTable::setToday(QDate(2026, 11, 13));
            m_notepad->ratesChanged();
        });
        // The same rates, seen two and a half weeks later.
        RateTable::setToday(QDate(2026, 11, 30));
        m_notepad->ratesChanged();
        settle();
        QVERIFY2(resultOf(0).startsWith("108 $"), qPrintable(resultOf(0)));
        QVERIFY2(resultOf(0).contains("· outdated"), qPrintable(resultOf(0)));
        QCOMPARE(need("readAs")->property("text").toString(),
                 QString("read as: 100 euro → dollar · ECB rates of Nov 11, 2026 · outdated"));
        setMode("converter", Converter::Currency);
        setUnits("EUR", "USD");
        QQuickItem *status = find("ratesStatus");
        QVERIFY(status);
        QCOMPARE(m_converter->ratesStatus(), QString("Outdated — no newer rates since Nov 11, 2026"));
        resize(320, 500);
        setMode("standard");
        setMode("converter", Converter::Currency);
        status = find("ratesStatus");
        QVERIFY(status);
        QCOMPARE(status->property("text").toString(), QString("Outdated — no newer rates since Nov 11, 2026"));
        QVERIFY2(!status->property("truncated").toBool(), "the outdated note is cut off at 320 px");
    }

    // G160: the notepad's menu copies the lines with their results.
    void notepadMenuCopiesWithResults() {
        freshNotepad();
        type("Rent = 850");
        press(Qt::Key_Return);
        type("Rent * 12");
        QVERIFY(find("sheetBar"));
        QGuiApplication::clipboard()->setText("before");
        clickKey("sheetmenu");
        QTRY_VERIFY(find("sheetMenuCopy"));
        QVERIFY(find("sheetMenuSave"));
        click(find("sheetMenuCopy"));
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("Rent = 850  850\nRent * 12   10,200\n"));
        QQuickItem *note = find("exportNote");
        QVERIFY(note);
        QCOMPARE(note->property("text").toString(), QString("Copied with results"));
        // The keyboard is back in the notepad, and the note goes with the
        // next thing typed.
        QTRY_COMPARE(focusName(), QString("notepad"));
        type("0");
        QCOMPARE(notepadText(), QString("Rent = 850\nRent * 120"));
        QVERIFY(!find("exportNote"));
        // Escape closes the menu and nothing else.
        clickKey("sheetmenu");
        QTRY_VERIFY(find("sheetMenuCopy"));
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(notepadText(), QString("Rent = 850\nRent * 120"));
        QTRY_COMPARE(focusName(), QString("notepad"));
        resize(320, 500);
        checkGeometry("notepad with its menu key at 320 px");
    }

    // The entry of the open result menu with this label, or nullptr.
    QQuickItem *resultMenuEntry(const QString &label) const {
        for (QQuickItem *item : allItems())
            if (item->isVisible() && item->objectName().startsWith("resultMenuEntry_")
                && item->property("modelData").toMap().value("label").toString() == label)
                return item;
        return nullptr;
    }

    // G156: a right-click on a result offers the result for the clipboard
    // and the other ways to show it; one click writes the conversion into
    // the line, and calc reads the line like any typed one.
    void resultMenuShowsAs() {
        freshNotepad();
        type("5 km");
        press(Qt::Key_Return);
        type("0,75");
        press(Qt::Key_Return);
        type("hallo");
        QVERIFY(find("result_0"));
        rightClick(find("result_0"));
        QTRY_VERIFY(find("resultMenuCopy"));
        QVERIFY(resultMenuEntry("m"));
        QVERIFY(!resultMenuEntry("km"));
        QVERIFY(!resultMenuEntry("kg"));
        QVERIFY(!resultMenuEntry("Fraction"));
        QQuickItem *miles = resultMenuEntry("mi");
        QVERIFY(miles);
        QCOMPARE(miles->property("modelData").toMap().value("result").toString(), QString("3.10685596118667 mi"));
        click(miles);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(notepadText(), QString("5 km in mi\n0,75\nhallo"));
        QVERIFY2(resultOf(0).startsWith("3.10685596118667 mi"), qPrintable(resultOf(0)));
        // The keyboard is back in the notepad, the cursor behind what was
        // written, and one Ctrl+Z takes it away again.
        QTRY_COMPARE(focusName(), QString("notepad"));
        QCOMPARE(need("notepad")->property("cursorPosition").toInt(), 10);
        press(Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(notepadText(), QString("5 km\n0,75\nhallo"));

        // A number: as a fraction, and "Copy result" copies what is shown.
        rightClick(find("result_1"));
        QTRY_VERIFY(find("resultMenuCopy"));
        QVERIFY(!resultMenuEntry("m"));
        QQuickItem *fraction = resultMenuEntry("Fraction");
        QVERIFY(fraction);
        click(fraction);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(notepadText(), QString("5 km\n0,75 as fraction\nhallo"));
        QCOMPARE(resultOf(1), QString("3/4"));
        QGuiApplication::clipboard()->setText("before");
        rightClick(find("result_1"));
        QTRY_VERIFY(find("resultMenuCopy"));
        // Back to the plain number is offered where a way to show it is typed.
        QVERIFY(resultMenuEntry("Decimal"));
        click(find("resultMenuCopy"));
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("3/4"));
        QCOMPARE(notepadText(), QString("5 km\n0,75 as fraction\nhallo"));

        // Escape closes the menu and nothing else; a line without a result
        // has no menu.
        rightClick(find("result_0"));
        QTRY_VERIFY(find("resultMenuCopy"));
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(notepadText(), QString("5 km\n0,75 as fraction\nhallo"));
        QTRY_COMPARE(focusName(), QString("notepad"));
        rightClick(find("result_2"));
        settle();
        QVERIFY(!find("resultMenuCopy"));
        QVERIFY(!overlayBusy());

        // At 320 px the menu stays inside the window.
        resize(320, 500);
        rightClick(find("result_0"));
        QTRY_VERIFY(find("resultMenuCopy"));
        QQuickItem *menu = layerOf(find("resultMenuCopy"));
        QVERIFY(menu);
        // Measured once it is fully open: it grows into place while it opens.
        QObject *popup = root()->findChild<QObject *>("resultMenu");
        QVERIFY(popup);
        QTRY_VERIFY(popup->property("opened").toBool());
        settle();
        const QRectF frame = menu->mapRectToScene(QRectF(0, 0, menu->width(), menu->height()));
        QVERIFY2(frame.left() >= 0 && frame.right() <= 320 && frame.top() >= 0 && frame.bottom() <= 500,
                 qPrintable(QString("%1,%2 %3x%4").arg(frame.x()).arg(frame.y()).arg(frame.width()).arg(frame.height())));
        closePopups();
        // Asked for at the bottom of a full notepad, it moves up into the window.
        freshNotepad();
        for (int i = 0; i < 14; ++i) {
            type("5 km");
            press(Qt::Key_Return);
        }
        type("5 km");
        QQuickItem *last = find("result_14");
        QVERIFY(last);
        rightClick(last);
        QTRY_VERIFY(find("resultMenuCopy"));
        QTRY_VERIFY(popup->property("opened").toBool());
        settle();
        menu = layerOf(find("resultMenuCopy"));
        QVERIFY(menu);
        const QRectF low = menu->mapRectToScene(QRectF(0, 0, menu->width(), menu->height()));
        QVERIFY2(low.left() >= 0 && low.right() <= 320 && low.top() >= 0 && low.bottom() <= 500,
                 qPrintable(QString("%1,%2 %3x%4").arg(low.x()).arg(low.y()).arg(low.width()).arg(low.height())));
        closePopups();
        clickKey("C");
    }

    // G160: saving writes the kind of file that was chosen and says so; a
    // file that cannot be written says why.
    void notepadSavesWithResults() {
        freshNotepad();
        type("2 + 3");
        QQuickItem *page = find("standardPage");
        QVERIFY(page);
        QVERIFY(QDir(m_dir.path()).mkpath("out"));
        // A name without an ending gets the one of the kind chosen (CSV).
        QVERIFY(QMetaObject::invokeMethod(page, "saveWithResults",
                                          Q_ARG(QVariant, QUrl::fromLocalFile(m_dir.filePath("out/my notes"))),
                                          Q_ARG(QVariant, 2)));
        settle();
        QFile csv(m_dir.filePath("out/my notes.csv"));
        QVERIFY(csv.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(csv.readAll()), QString("Line,Result\r\n2 + 3,5\r\n"));
        QQuickItem *note = find("exportNote");
        QVERIFY(note);
        QCOMPARE(note->property("text").toString(), QString("Saved as my notes.csv"));
        QVERIFY(note->property("color").value<QColor>() != m_theme->error());
        // A typed ending decides, whatever kind was chosen.
        QVERIFY(QMetaObject::invokeMethod(page, "saveWithResults",
                                          Q_ARG(QVariant, QUrl::fromLocalFile(m_dir.filePath("out/table.md"))),
                                          Q_ARG(QVariant, 0)));
        settle();
        QFile md(m_dir.filePath("out/table.md"));
        QVERIFY(md.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(md.readAll()), QString("| Line | Result |\n| --- | ---: |\n| `2 + 3` | 5 |\n"));
        // F-004: a dot in the name is no ending ("Budget 1.5", a date);
        // only .txt, .md, .markdown and .csv are, in any case.
        QVERIFY(QMetaObject::invokeMethod(page, "saveWithResults",
                                          Q_ARG(QVariant, QUrl::fromLocalFile(m_dir.filePath("out/Budget 1.5"))),
                                          Q_ARG(QVariant, 2)));
        settle();
        QFile dotted(m_dir.filePath("out/Budget 1.5.csv"));
        QVERIFY(dotted.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(dotted.readAll()), QString("Line,Result\r\n2 + 3,5\r\n"));
        QVERIFY(!QFile::exists(m_dir.filePath("out/Budget 1.5")));
        dotted.close();
        // CodeRabbit on F-004: the dialog only saw "Budget 1.5"; a file the
        // added ending lands on is not replaced without asking.
        {
            QFile changed(m_dir.filePath("out/Budget 1.5.csv"));
            QVERIFY(changed.open(QIODevice::WriteOnly));
            changed.write("keep me");
        }
        QVERIFY(QMetaObject::invokeMethod(page, "saveWithResults",
                                          Q_ARG(QVariant, QUrl::fromLocalFile(m_dir.filePath("out/Budget 1.5"))),
                                          Q_ARG(QVariant, 2)));
        settle();
        QTRY_VERIFY(find("replaceBox"));
        QVERIFY(need("replaceQuestion")->property("text").toString().contains("Budget 1.5.csv"));
        clickKey("replaceKeep");
        QTRY_VERIFY(!find("replaceBox"));
        QVERIFY(dotted.open(QIODevice::ReadOnly));
        QCOMPARE(dotted.readAll(), QByteArray("keep me"));
        dotted.close();
        QVERIFY(QMetaObject::invokeMethod(page, "saveWithResults",
                                          Q_ARG(QVariant, QUrl::fromLocalFile(m_dir.filePath("out/Budget 1.5"))),
                                          Q_ARG(QVariant, 2)));
        settle();
        QTRY_VERIFY(find("replaceBox"));
        clickKey("replaceYes");
        QTRY_VERIFY(!find("replaceBox"));
        QVERIFY(dotted.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(dotted.readAll()), QString("Line,Result\r\n2 + 3,5\r\n"));
        dotted.close();
        QTRY_COMPARE(focusName(), QString("notepad"));
        // CodeRabbit: also a name the dialog gave its ending is asked about,
        // and a name is shown as typed, never as formatting.
        {
            QFile marked(m_dir.filePath("out/<b>x.csv"));
            QVERIFY(marked.open(QIODevice::WriteOnly));
            marked.write("keep me");
        }
        QVERIFY(QMetaObject::invokeMethod(page, "saveWithResults",
                                          Q_ARG(QVariant, QUrl::fromLocalFile(m_dir.filePath("out/<b>x.csv"))),
                                          Q_ARG(QVariant, 2)));
        settle();
        QTRY_VERIFY(find("replaceBox"));
        QCOMPARE(need("replaceQuestion")->property("text").toString(), QString("“<b>x.csv” is there already. Replace it?"));
        QCOMPARE(need("replaceQuestion")->property("textFormat").toInt(), int(Qt::PlainText));
        press(Qt::Key_Escape);
        QTRY_VERIFY(!find("replaceBox"));
        {
            QFile marked(m_dir.filePath("out/<b>x.csv"));
            QVERIFY(marked.open(QIODevice::ReadOnly));
            QCOMPARE(marked.readAll(), QByteArray("keep me"));
        }
        QTRY_COMPARE(focusName(), QString("notepad"));
        QVERIFY(QMetaObject::invokeMethod(page, "saveWithResults",
                                          Q_ARG(QVariant, QUrl::fromLocalFile(m_dir.filePath("out/Bill 27.11.2026"))),
                                          Q_ARG(QVariant, 1)));
        settle();
        QVERIFY(QFile::exists(m_dir.filePath("out/Bill 27.11.2026.md")));
        QVERIFY(QMetaObject::invokeMethod(page, "saveWithResults",
                                          Q_ARG(QVariant, QUrl::fromLocalFile(m_dir.filePath("out/Table.CSV"))),
                                          Q_ARG(QVariant, 0)));
        settle();
        QVERIFY(QFile::exists(m_dir.filePath("out/Table.CSV")));
        QVERIFY(!QFile::exists(m_dir.filePath("out/Table.CSV.txt")));
        // A folder that is not there.
        QVERIFY(QMetaObject::invokeMethod(page, "saveWithResults",
                                          Q_ARG(QVariant, QUrl::fromLocalFile(m_dir.filePath("gone/notes.txt"))),
                                          Q_ARG(QVariant, 0)));
        settle();
        note = find("exportNote");
        QVERIFY(note);
        QVERIFY2(note->property("text").toString().startsWith("Could not save “notes.txt”"),
                 qPrintable(note->property("text").toString()));
        QCOMPARE(note->property("color").value<QColor>(), m_theme->error());
        QVERIFY(!QFile::exists(m_dir.filePath("gone/notes.txt")));
        resize(320, 500);
        checkGeometry("notepad with a save error at 320 px");
    }

    // G62: the converter lists every currency; the long list opens and scrolls.
    void converterListsManyCurrencies() {
        setMode("converter", Converter::Currency);
        const QVariantList units = m_converter->units(Converter::Currency);
        QCOMPARE(units.size(), 8); // EUR + 4 ECB + 3 market in the test's rates
        QQuickItem *picker = find("key_unit1");
        QVERIFY(picker);
        QCOMPARE(picker->property("count").toInt(), 8);
        QObject *popup = picker->property("popup").value<QObject *>();
        QVERIFY(popup);
        QMetaObject::invokeMethod(popup, "open");
        QTRY_VERIFY(popup->property("opened").toBool());
        QMetaObject::invokeMethod(popup, "close");
        QTRY_VERIFY(!popup->property("visible").toBool());
        // The rates line belongs to the pair shown.
        int afn = -1, eur = -1;
        for (int i = 0; i < units.size(); ++i) {
            const QString code = units.at(i).toMap().value("abbreviation").toString();
            afn = code == "AFN" ? i : afn;
            eur = code == "EUR" ? i : eur;
        }
        m_converter->setFromUnit(eur);
        m_converter->setToUnit(afn);
        settle();
        // (The line itself may say "Offline" here: an earlier test refreshed
        // from sources that do not exist.)
        QCOMPARE(m_converter->ratesDate(), QString("Updated Nov 12, 2026"));
        m_converter->setFromUnit(afn);
        int usd = -1;
        for (int i = 0; i < units.size(); ++i)
            usd = units.at(i).toMap().value("abbreviation") == "USD" ? i : usd;
        m_converter->setToUnit(usd);
        QCOMPARE(m_converter->ratesDate(), QString("Updated Nov 11, 2026")); // the older of the two
    }

    // 0.5.1: a touchpad moves a long list of choices at a usable speed
    // (the owner, 15.11.2026: "scrollen mit dem touchpad in der liste extrem
    // langsam"), and a mouse wheel notch moves three rows.
    void longPickerListScrollsQuickly() {
        QQmlComponent component(m_engine, QUrl("qrc:/UnitPicker.qml"));
        QScopedPointer<QObject> object(component.create(m_engine->rootContext()));
        QVERIFY2(object, qPrintable(component.errorString()));
        auto *picker = qobject_cast<QQuickItem *>(object.data());
        picker->setParentItem(m_window->contentItem());
        picker->setWidth(250);
        QStringList many;
        for (int i = 0; i < 150; ++i)
            many << QStringLiteral("Currency %1").arg(i, 3, 10, QLatin1Char('0'));
        picker->setProperty("model", many);
        QObject *popup = picker->property("popup").value<QObject *>();
        QMetaObject::invokeMethod(popup, "open");
        QTRY_VERIFY(popup->property("opened").toBool());
        settle();
        auto *list = popup->property("contentItem").value<QQuickItem *>();
        QVERIFY(list);
        QCOMPARE(list->objectName(), QString("choices"));
        QVERIFY(list->property("contentHeight").toReal() > list->height() * 3);
        const QPointF inside = list->mapToScene(QPointF(list->width() / 2, list->height() / 2));
        auto wheel = [&](QPoint pixel, QPoint angle, const QPointingDevice *device) {
            QWheelEvent event(inside, m_window->mapToGlobal(inside), pixel, angle, Qt::NoButton, Qt::NoModifier,
                              Qt::NoScrollPhase, false, Qt::MouseEventNotSynthesized, device);
            QCoreApplication::sendEvent(m_window, &event);
            QCoreApplication::processEvents();
        };
        static const QPointingDevice touchpad("touchpad", 4711, QInputDevice::DeviceType::TouchPad,
                                              QPointingDevice::PointerType::Finger, QInputDevice::Capability::Position
                                                  | QInputDevice::Capability::PixelScroll | QInputDevice::Capability::Scroll,
                                              1, 3);
        // A small touchpad step (10 px) moves the list four times as far.
        const qreal start = list->property("contentY").toReal();
        wheel(QPoint(0, -10), QPoint(0, -10 * 8), &touchpad);
        const qreal moved = list->property("contentY").toReal() - start;
        QVERIFY2(qAbs(moved - 40) < 0.5, qPrintable(QString::number(moved)));
        // One mouse wheel notch: three rows.
        const qreal row = list->property("contentHeight").toReal() / 150;
        const qreal before = list->property("contentY").toReal();
        wheel(QPoint(), QPoint(0, -120), QPointingDevice::primaryPointingDevice());
        QVERIFY2(qAbs(list->property("contentY").toReal() - before - 3 * row) < 0.5,
                 qPrintable(QString::number(list->property("contentY").toReal() - before)));
        // Never beyond the end.
        for (int i = 0; i < 200; ++i)
            wheel(QPoint(0, -500), QPoint(0, -4000), &touchpad);
        QVERIFY(list->property("contentY").toReal()
                <= list->property("originY").toReal() + list->property("contentHeight").toReal() - list->height() + 0.5);
        QVERIFY(list->property("atYEnd").toBool());
        QMetaObject::invokeMethod(popup, "close");
        QTRY_VERIFY(!popup->property("visible").toBool());
    }

    // 0.6.2: history, memory and notepad take the wheel like the currency
    // list (FastWheel): a 10 px touchpad step moves 40 px, a mouse wheel
    // notch three rows, at once, never beyond either end. Measured before,
    // 17.11.2026, with Qt's own handling: a notch moved the history 29 to
    // 62 px (an entry is 62 px), the memory 28 to 55 px (70 px), varying.
    void listsScrollQuicklyWithTheTouchpad() {
        static const QPointingDevice touchpad("touchpad", 4712, QInputDevice::DeviceType::TouchPad,
                                              QPointingDevice::PointerType::Finger, QInputDevice::Capability::Position
                                                  | QInputDevice::Capability::PixelScroll | QInputDevice::Capability::Scroll,
                                              1, 3);
        auto wheelOn = [&](QQuickItem *view, QPoint pixel, QPoint angle, const QPointingDevice *device) {
            const QPointF inside = view->mapToScene(QPointF(view->width() / 2, view->height() / 2));
            QWheelEvent event(inside, m_window->mapToGlobal(inside), pixel, angle, Qt::NoButton, Qt::NoModifier,
                              Qt::NoScrollPhase, false, Qt::MouseEventNotSynthesized, device);
            // Qt's views take the time between wheel events into account.
            static QElapsedTimer clock;
            if (!clock.isValid())
                clock.start();
            event.setTimestamp(ulong(clock.elapsed()) + 1000);
            QCoreApplication::sendEvent(m_window, &event);
            QCoreApplication::processEvents();
        };
        auto measure = [&](QQuickItem *view, qreal row, const char *what) {
            QVERIFY2(view->property("contentHeight").toReal() > view->height() * 1.5,
                     qPrintable(QString("%1: too little to scroll").arg(what)));
            view->setProperty("contentY", view->property("originY"));
            settle();
            const qreal start = view->property("contentY").toReal();
            wheelOn(view, QPoint(0, -10), QPoint(0, -10 * 8), &touchpad);
            QTest::qWait(300); // no animation may add to it
            const qreal moved = view->property("contentY").toReal() - start;
            if (qEnvironmentVariableIsSet("CALC_SHOW_SCROLL"))
                qInfo("%s: touchpad 10 px moves %f", what, moved);
            QVERIFY2(qAbs(moved - 40) < 0.5, qPrintable(QString("%1: touchpad 10 px moved %2").arg(what).arg(moved)));
            const qreal before = view->property("contentY").toReal();
            wheelOn(view, QPoint(), QPoint(0, -120), QPointingDevice::primaryPointingDevice());
            QTest::qWait(300);
            const qreal notch = view->property("contentY").toReal() - before;
            if (qEnvironmentVariableIsSet("CALC_SHOW_SCROLL"))
                qInfo("%s: wheel notch moves %f, row %f", what, notch, row);
            QVERIFY2(qAbs(notch - 3 * row) < 1, qPrintable(QString("%1: notch moved %2, row %3").arg(what).arg(notch).arg(row)));
            for (int i = 0; i < 100; ++i)
                wheelOn(view, QPoint(0, -500), QPoint(0, -4000), &touchpad);
            QVERIFY2(view->property("contentY").toReal()
                         <= view->property("originY").toReal() + view->property("contentHeight").toReal() - view->height() + 0.5,
                     what);
            for (int i = 0; i < 100; ++i)
                wheelOn(view, QPoint(0, 500), QPoint(0, 4000), &touchpad);
            QVERIFY2(view->property("contentY").toReal() >= view->property("originY").toReal() - 0.5, what);
        };

        resize(400, 640);
        // History: 20 entries.
        m_calc->clearHistory();
        for (int i = 1; i <= 20; ++i) {
            press(Qt::Key_Escape);
            type(QByteArray::number(i).append("+1=").constData());
        }
        clickKey("history");
        QTRY_VERIFY(find("history_0"));
        settle();
        QQuickItem *history = find("historyList");
        QVERIFY(history);
        measure(history, need("history_0")->height(), "history");
        if (QTest::currentTestFailed())
            return;
        press(Qt::Key_Escape);
        QTRY_VERIFY(!find("history_0"));

        // Memory: 20 values.
        m_calc->memoryAction("MC", -1);
        for (int i = 1; i <= 20; ++i) {
            press(Qt::Key_Escape);
            press(Qt::Key(Qt::Key_0 + i % 10));
            m_calc->memoryAction("MS", -1);
        }
        clickKey("memlist");
        QTRY_VERIFY(find("memory_0"));
        settle();
        QQuickItem *memory = find("memoryList");
        QVERIFY(memory);
        measure(memory, need("memory_0")->height(), "memory");
        if (QTest::currentTestFailed())
            return;
        press(Qt::Key_Escape);
        QTRY_VERIFY(!find("memory_0"));
        m_calc->memoryAction("MC", -1);

        // Notepad: 40 lines.
        freshNotepad();
        for (int i = 1; i <= 40; ++i) {
            if (i > 1)
                press(Qt::Key_Return);
            type(QByteArray::number(i).append(" * 2").constData());
        }
        settle();
        QQuickItem *flick = find("notepadFlick");
        QVERIFY(flick);
        QRectF first, second;
        QMetaObject::invokeMethod(find("notepad"), "positionToRectangle", Q_RETURN_ARG(QRectF, first), Q_ARG(int, 0));
        QMetaObject::invokeMethod(find("notepad"), "positionToRectangle", Q_RETURN_ARG(QRectF, second),
                                  Q_ARG(int, notepadText().indexOf('\n') + 1));
        measure(flick, second.y() - first.y(), "notepad");
        m_calc->clearHistory();
    }

    // G51: the keys write into the line with the cursor.
    void keysWriteIntoTheNotepad() {
        freshNotepad();
        for (const char *key : {"7", "+", "8"})
            clickKey(key);
        QCOMPARE(notepadText(), QString("7 + 8"));
        QCOMPARE(resultOf(0), QString("15"));
        clickKey("=");
        for (const char *key : {"9", "*", "4", "back", "back", "back", "3", "/", "4", "%"})
            clickKey(key);
        // ⌫ takes " × " away as a whole.
        QCOMPARE(notepadText(), QString("7 + 8\n3 ÷ 4%"));
        QCOMPARE(resultOf(1), QString("75"));
        clickKey("negate");
        QCOMPARE(notepadText(), QString("7 + 8\n−(3 ÷ 4%)"));
        QCOMPARE(resultOf(1), QString("−75"));
        clickKey("CE");
        clickKey("1");
        clickKey("6");
        clickKey("sqrt");
        QCOMPARE(resultOf(1), QString("4"));
        clickKey("square");
        clickKey("inverse");
        QCOMPARE(notepadText(), QString("7 + 8\n1 ÷ ((√16)²)"));
        QCOMPARE(resultOf(1), QString("0.0625"));
        clickKey(".");
        QCOMPARE(notepadText(), QString("7 + 8\n1 ÷ ((√16)²)."));
        clickKey("back");
        // The keyboard keeps working in between, and the cursor stays where
        // the keys left it.
        type(" + 1");
        QCOMPARE(resultOf(1), QString("1.0625"));
        // C clears everything; Ctrl+Z brings it back.
        clickKey("C");
        QCOMPARE(notepadText(), QString());
        press(Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(notepadText(), QString("7 + 8\n1 ÷ ((√16)²) + 1"));
        QCOMPARE(focusName(), QString("notepad"));
    }

    // What the result menu, the suggestion list or a key writes into a line
    // is one Ctrl+Z step of its own: it does not take the typing before it
    // along, and it needs no second step where it replaced something.
    void writtenByCalcIsOneUndoStep() {
        freshNotepad();
        // Right behind what was typed: only the menu's choice goes.
        type("5 km");
        rightClick(find("result_0"));
        QTRY_VERIFY(find("resultMenuCopy"));
        QVERIFY(resultMenuEntry("mi"));
        click(resultMenuEntry("mi"));
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(notepadText(), QString("5 km in mi"));
        press(Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(notepadText(), QString("5 km"));
        QCOMPARE(resultOf(0), QString("5 km"));
        // The cursor is back where it was before the choice.
        QCOMPARE(need("notepad")->property("cursorPosition").toInt(), 4);

        // A choice that replaces another: back in one step.
        rightClick(find("result_0"));
        QTRY_VERIFY(find("resultMenuCopy"));
        click(resultMenuEntry("mi"));
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        rightClick(find("result_0"));
        QTRY_VERIFY(find("resultMenuCopy"));
        QVERIFY(resultMenuEntry("m"));
        click(resultMenuEntry("m"));
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(notepadText(), QString("5 km in m"));
        press(Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(notepadText(), QString("5 km in mi"));
        press(Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(notepadText(), QString("5 km"));

        // A suggestion taken: back to the letters that were typed.
        press(Qt::Key_Return);
        type("5 Kilom");
        QTRY_VERIFY(find("suggestion_0"));
        press(Qt::Key_Tab);
        QCOMPARE(notepadText(), QString("5 km\n5 Kilometer"));
        press(Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(notepadText(), QString("5 km\n5 Kilom"));
        QCOMPARE(need("notepad")->property("cursorPosition").toInt(), 12);
        press(Qt::Key_Escape);

        // A key that rewrites part of the line.
        press(Qt::Key_Return);
        type("16");
        const QString before = notepadText();
        clickKey("sqrt");
        QVERIFY(notepadText() != before);
        QCOMPARE(resultOf(2), QString("4"));
        press(Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(notepadText(), before);
    }

    // G52: the keyboard stays in the notepad after clicks, drawer, help.
    void notepadKeyboardAfterPopups() {
        freshNotepad();
        type("2");
        clickKey("+");
        type("3");
        QCOMPARE(notepadText(), QString("2 + 3"));
        // Drawer: Escape closes it, typing goes on; nothing typed behind it.
        clickKey("nav");
        QVERIFY(find("nav_standard"));
        type("9");
        QCOMPARE(notepadText(), QString("2 + 3"));
        press(Qt::Key_Escape);
        QTRY_VERIFY(!find("nav_standard"));
        type("4");
        QCOMPARE(notepadText(), QString("2 + 34"));
        // Help: F1, nothing typed behind it, Escape.
        press(Qt::Key_F1);
        QTRY_VERIFY(find("helpContent"));
        type("5");
        QCOMPARE(notepadText(), QString("2 + 34"));
        press(Qt::Key_Escape);
        QTRY_VERIFY(!find("helpContent"));
        // The history sheet: open, close, type.
        clickKey("history");
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        type("1");
        QCOMPARE(notepadText(), QString("2 + 341"));
        QCOMPARE(focusName(), QString("notepad"));
        // Copy and paste work on the text.
        press(Qt::Key_A, Qt::ControlModifier);
        press(Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("2 + 341"));
        press(Qt::Key_End);
        press(Qt::Key_Return);
        QGuiApplication::clipboard()->setText("6 × 7");
        press(Qt::Key_V, Qt::ControlModifier);
        QCOMPARE(notepadText(), QString("2 + 341\n6 × 7"));
        QCOMPARE(resultOf(1), QString("42"));
        // Alt+2 and Alt+1 switch modes; the notepad keeps its text.
        press(Qt::Key_2, Qt::AltModifier);
        QCOMPARE(mode(), QString("scientific"));
        QCOMPARE(focusName(), QString("keyHandler"));
        press(Qt::Key_1, Qt::AltModifier);
        QCOMPARE(mode(), QString("standard"));
        QCOMPARE(notepadText(), QString("2 + 341\n6 × 7"));
        QCOMPARE(focusName(), QString("notepad"));
    }

    // Findings of the review: the cursor stays where it was when help or the
    // drawer opens and closes; nothing is typed behind the history sheet; the
    // result column narrows again when a long result goes away.
    void notepadKeepsCursorBehindPopups() {
        freshNotepad();
        type("1 + 1");
        press(Qt::Key_Return);
        type("2 + 2");
        press(Qt::Key_Return);
        type("3 + 3");
        press(Qt::Key_Up);
        press(Qt::Key_Up);
        press(Qt::Key_End);
        QCOMPARE(m_notepad->cursorLine(), 0);
        press(Qt::Key_F1);
        QTRY_VERIFY(find("helpContent"));
        press(Qt::Key_Escape);
        QTRY_VERIFY(!find("helpContent"));
        clickKey("nav");
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        type("0");
        QCOMPARE(notepadText(), QString("1 + 10\n2 + 2\n3 + 3"));
        clickKey("history");
        type("9");
        QCOMPARE(notepadText(), QString("1 + 10\n2 + 2\n3 + 3"));
        press(Qt::Key_Backspace);
        press(Qt::Key_Return);
        QCOMPARE(notepadText(), QString("1 + 10\n2 + 2\n3 + 3"));
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);

        const qreal before = need("notepad")->property("rightPadding").toReal();
        press(Qt::Key_Return);
        type("2^200");
        settle();
        // Since 0.6.3 the column is a fixed third (columnStaysWhileTyping):
        // a long result is written smaller, the text does not rewrap.
        QCOMPARE(need("notepad")->property("rightPadding").toReal(), before);
        QQuickItem *big = find("result_3");
        QVERIFY(big);
        QVERIFY2(big->property("paintedWidth").toReal() <= big->width() + 0.5,
                 qPrintable(QString("%1 > %2").arg(big->property("paintedWidth").toReal()).arg(big->width())));
        for (int i = 0; i < 5; ++i)
            press(Qt::Key_Backspace);
        settle();
        QCOMPARE(need("notepad")->property("rightPadding").toReal(), before);
    }

    // G157: a list of suggestions under the cursor while a word is typed.
    // Tab and Enter take the first (or the one chosen with the arrows), Esc
    // closes only the list.
    void notepadSuggestsWhileTyping() {
        freshNotepad();
        QQuickItem *editor = find("notepad");
        auto entry = [&](int i, const char *property) {
            QQuickItem *item = find(QString("suggestion_%1").arg(i));
            return item ? item->property(property) : QVariant();
        };
        auto cursor = [&] { return editor->property("cursorPosition").toInt(); };
        type("Miete = 850");
        QVERIFY(!find("suggestions"));
        press(Qt::Key_Return);
        type("5 + Mi");
        QTRY_VERIFY(find("suggestions"));
        QCOMPARE(entry(0, "text").toString(), QString("Miete"));
        QCOMPARE(entry(0, "kind").toString(), QString("name"));
        QVERIFY(entry(0, "marked").toBool());
        QVERIFY(find("suggestion_5"));
        QVERIFY(!find("suggestion_6"));
        // Typing on filters.
        type("e");
        QVERIFY(find("suggestions"));
        QCOMPARE(entry(0, "text").toString(), QString("Miete"));
        QVERIFY(!find("suggestion_1"));
        press(Qt::Key_Tab);
        QCOMPARE(notepadText(), QString("Miete = 850\n5 + Miete"));
        QVERIFY(!find("suggestions"));
        QCOMPARE(cursor(), int(notepadText().size()));
        QCOMPARE(focusName(), QString("notepad"));
        QTRY_COMPARE(resultOf(1), QString("855"));

        // Enter takes the marked one too, without an arrow (the user's
        // choice, 28.11.2026); with the list closed it is a new line again.
        press(Qt::Key_Return);
        type("5 Kilom");
        QTRY_VERIFY(find("suggestions"));
        QVERIFY(entry(0, "marked").toBool());
        const QString first = entry(0, "text").toString();
        QVERIFY2(first.startsWith("Kilom") && first.size() > 5, qPrintable(first));
        press(Qt::Key_Return);
        QCOMPARE(notepadText(), "Miete = 850\n5 + Miete\n5 " + first);
        QVERIFY(!find("suggestions"));
        press(Qt::Key_Return);
        QCOMPARE(notepadText(), "Miete = 850\n5 + Miete\n5 " + first + "\n");

        // The arrows choose, Enter takes the chosen one.
        type("3 km in Mei");
        QTRY_VERIFY(find("suggestions"));
        QCOMPARE(entry(0, "text").toString(), QString("Meilen"));
        QCOMPARE(entry(1, "text").toString(), QString("Meile"));
        // The first is marked before any arrow, so the first arrow down
        // goes on to the second.
        QVERIFY(entry(0, "marked").toBool());
        press(Qt::Key_Down);
        QVERIFY(!entry(0, "marked").toBool());
        QVERIFY(entry(1, "marked").toBool());
        press(Qt::Key_Return);
        QCOMPARE(notepadText(), "Miete = 850\n5 + Miete\n5 " + first + "\n3 km in Meile");
        QVERIFY(!find("suggestions"));
        QTRY_VERIFY2(resultOf(3).endsWith(" mi"), qPrintable(resultOf(3)));

        // Up before any arrow goes to the last; Tab takes the chosen one.
        press(Qt::Key_Return);
        type("2 Stu");
        QTRY_VERIFY(find("suggestions"));
        QCOMPARE(entry(0, "text").toString(), QString("Stunden"));
        QCOMPARE(entry(1, "text").toString(), QString("Stunde"));
        QVERIFY(!find("suggestion_2"));
        press(Qt::Key_Up);
        QVERIFY(entry(1, "marked").toBool());
        // Esc closes only the list: text and cursor stay, nothing else closes.
        const QString before = notepadText();
        const int at = cursor();
        press(Qt::Key_Escape);
        QVERIFY(!find("suggestions"));
        QCOMPARE(notepadText(), before);
        QCOMPARE(cursor(), at);
        QCOMPARE(mode(), QString("standard"));
        QCOMPARE(focusName(), QString("notepad"));
        // A second Esc without the list changes nothing in the notepad.
        press(Qt::Key_Escape);
        QCOMPARE(notepadText(), before);
        // Typing on brings it back; Tab takes the chosen one.
        type("n");
        QTRY_VERIFY(find("suggestions"));
        press(Qt::Key_Down);
        QVERIFY(entry(1, "marked").toBool());
        press(Qt::Key_Down);
        QVERIFY(entry(0, "marked").toBool()); // round again
        press(Qt::Key_Up);
        press(Qt::Key_Tab);
        QCOMPARE(notepadText().section('\n', -1), QString("2 Stunde"));

        // Moving the cursor away closes the list; coming back does not open it.
        type(" + 3 Stu");
        QTRY_VERIFY(find("suggestions"));
        press(Qt::Key_Left);
        QVERIFY(!find("suggestions"));
        press(Qt::Key_Right);
        QVERIFY(!find("suggestions"));
        // The arrows move the cursor again without the list.
        press(Qt::Key_Up);
        QCOMPARE(m_notepad->cursorLine(), 3);
        clickKey("C");
    }

    // No list in a note, a comment, for one letter or for what stands
    // there already; a click on an entry takes it.
    void notepadSuggestionsOnlyInCalculations() {
        freshNotepad();
        type("Einkaufen mit Mi");
        QVERIFY(!find("suggestions"));
        press(Qt::Key_Return);
        type("5 + 3 # Mi");
        QVERIFY(!find("suggestions"));
        press(Qt::Key_Return);
        type("5 K");
        QVERIFY(!find("suggestions"));
        type("ilometer");
        QTRY_VERIFY(find("suggestions")); // "kilometers" is more than what stands there
        // Esc first keeps the word as typed; Enter would take "kilometers".
        press(Qt::Key_Escape);
        press(Qt::Key_Return);
        QCOMPARE(notepadText(), QString("Einkaufen mit Mi\n5 + 3 # Mi\n5 Kilometer\n"));
        type("7 + 5 Kilom");
        QTRY_VERIFY(find("suggestion_1"));
        QCOMPARE(need("suggestion_1")->property("text").toString(), QString("kilometers"));
        click(find("suggestion_1"));
        QCOMPARE(notepadText(), QString("Einkaufen mit Mi\n5 + 3 # Mi\n5 Kilometer\n7 + 5 kilometers"));
        QVERIFY(!find("suggestions"));
        QCOMPARE(focusName(), QString("notepad"));
        QCOMPARE(need("notepad")->property("cursorPosition").toInt(), int(notepadText().size()));
        clickKey("C");
    }

    // The list closes behind help, a menu, another mode and the window's
    // Escape (closeTopPopup); it never opens from text that is put back.
    void notepadSuggestionsClose() {
        freshNotepad();
        type("5 Kilo");
        QTRY_VERIFY(find("suggestions"));
        press(Qt::Key_F1);
        QTRY_VERIFY(find("helpContent"));
        QVERIFY(!find("suggestions"));
        press(Qt::Key_Escape);
        QTRY_VERIFY(!find("helpContent"));
        QVERIFY(!find("suggestions"));
        QCOMPARE(notepadText(), QString("5 Kilo"));

        type("m");
        QTRY_VERIFY(find("suggestions"));
        clickKey("sheetmenu");
        QTRY_VERIFY(find("sheetMenuCopy"));
        QVERIFY(!find("suggestions"));
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QVERIFY(!find("suggestions"));

        type("e");
        QTRY_VERIFY(find("suggestions"));
        QVariant closed;
        QMetaObject::invokeMethod(root(), "closeTopPopup", Q_RETURN_ARG(QVariant, closed));
        QVERIFY(closed.toBool());
        QVERIFY(!find("suggestions"));
        QCOMPARE(notepadText(), QString("5 Kilome"));
        QCOMPARE(focusName(), QString("notepad"));

        type("t");
        QTRY_VERIFY(find("suggestions"));
        setMode("scientific");
        QVERIFY(!find("suggestions"));
        setMode("standard");
        settle();
        QVERIFY(!find("suggestions"));
        QCOMPARE(notepadText(), QString("5 Kilomet"));
        clickKey("C");
    }

    // At 320 × 500 the list lies inside the window and the page, under the
    // cursor without covering it, and its entries do not overlap.
    void notepadSuggestionsFit() {
        resize(320, 500);
        freshNotepad();
        QQuickItem *editor = find("notepad");
        QQuickItem *page = find("standardPage");
        QVERIFY(editor && page);
        auto check = [&](const QString &label) {
            QQuickItem *list = find("suggestions");
            QVERIFY2(list, qPrintable(label));
            const QRectF r = list->mapRectToScene(QRectF(0, 0, list->width(), list->height()));
            const QRectF window(0, 0, m_window->width(), m_window->height());
            const QRectF inPage = page->mapRectToScene(QRectF(0, 0, page->width(), page->height()));
            QVERIFY2(window.adjusted(-0.5, -0.5, 0.5, 0.5).contains(r), qPrintable(label + ": outside the window"));
            QVERIFY2(inPage.adjusted(-0.5, -0.5, 0.5, 0.5).contains(r), qPrintable(label + ": outside the page"));
            QRectF caret;
            QMetaObject::invokeMethod(editor, "positionToRectangle", Q_RETURN_ARG(QRectF, caret),
                                      Q_ARG(int, editor->property("cursorPosition").toInt()));
            const QRectF drawn = editor->mapRectToScene(caret);
            const QRectF overlap = r.intersected(drawn);
            QVERIFY2(overlap.width() < 0.5 || overlap.height() < 0.5, qPrintable(label + ": covers the cursor"));
            QVERIFY2(r.top() >= drawn.bottom() - 0.5, qPrintable(label + ": not under the cursor"));
            QList<QRectF> rows;
            for (int i = 0; QQuickItem *row = find(QString("suggestion_%1").arg(i)); ++i) {
                const QRectF e = row->mapRectToScene(QRectF(0, 0, row->width(), row->height()));
                QVERIFY2(r.adjusted(-0.5, -0.5, 0.5, 0.5).contains(e), qPrintable(label + ": an entry outside the list"));
                for (const QRectF &other : std::as_const(rows)) {
                    const QRectF o = e.intersected(other);
                    QVERIFY2(o.width() < 0.5 || o.height() < 0.5, qPrintable(label + ": entries overlap"));
                }
                rows << e;
            }
            QCOMPARE(rows.size(), 6);
            checkGeometry(label);
        };
        type("5 Mi");
        check("320x500, first line");
        // A long line: the cursor at the right edge of the text.
        press(Qt::Key_Return);
        type("12345 + 67890 + 5 Mi");
        check("320x500, a wrapped line");
        // The last line of a full notepad.
        for (int i = 0; i < 12; ++i) {
            press(Qt::Key_Return);
            type("1");
        }
        type(" Mi");
        check("320x500, last line");
        clickKey("C");
    }

    // G50 by click: a question, "this time", "always", taking it back.
    void notepadAsksByClick() {
        const QString settings = m_notepad->settingsPath();
        QFile::remove(settings);
        for (const QString &key : m_notepad->rememberedKeys())
            m_notepad->forget(key);
        freshNotepad();
        type("1,000 + 1");
        QCOMPARE(resultOf(0), QString("?"));
        QVERIFY(find("key_answer_thousands"));
        clickKey("answer_thousands");
        QCOMPARE(resultOf(0), QString("1,001"));
        QVERIFY(!find("key_answer_thousands"));
        QVERIFY(!QFile::exists(settings));
        press(Qt::Key_Return);
        type("2,500 + 1");
        QVERIFY(find("key_answer_decimal"));
        click(find("answerAlways"));
        clickKey("answer_decimal");
        QCOMPARE(resultOf(1), QString("3.5"));
        QVERIFY(QFile::exists(settings));
        // The remembered answer shows at the line and can be taken back.
        QVERIFY(find("key_forget_comma3"));
        clickKey("forget_comma3");
        QCOMPARE(resultOf(1), QString("?"));
        QCOMPARE(resultOf(0), QString("1,001")); // its own answer stays
        QCOMPARE(focusName(), QString("notepad"));
    }

    // 0.11.4: a "this time" answer has a button at its line that takes it
    // back; the question is there again and the other answer can be given.
    void thisTimeAnswerIsTakenBackByClick() {
        const auto scene = [](QQuickItem *item) { return item->mapRectToScene(QRectF(0, 0, item->width(), item->height())); };
        QFile::remove(m_notepad->settingsPath());
        for (const QString &key : m_notepad->rememberedKeys())
            m_notepad->forget(key);
        resize(320, 500);
        freshNotepad();
        type("5 in cm");
        clickKey("answer_number");
        QCOMPARE(resultOf(0), QString(""));
        QCOMPARE(m_notepad->current().value("state").toString(), QString("error"));
        QQuickItem *back = find("key_unanswer_inch");
        QVERIFY(back);
        QCOMPARE(back->property("text").toString(),
                 QString("this line: a number before “in” and a length has no unit  ✕"));
        // Under the message, inside the bar and the window, its text whole.
        const QRectF bar = scene(find("infoBar")).adjusted(-0.5, -0.5, 0.5, 0.5);
        QVERIFY(bar.contains(scene(back)));
        QVERIFY(!scene(back).intersects(scene(find("readAs"))));
        checkGeometry("320x500 answer to take back");
        clickKey("unanswer_inch");
        QCOMPARE(resultOf(0), QString("?"));
        QVERIFY(!find("key_unanswer_inch"));
        QVERIFY(find("key_answer_inches"));
        QCOMPARE(focusName(), QString("notepad"));
        clickKey("answer_inches");
        QCOMPARE(resultOf(0), QString("12.7 cm"));
        QVERIFY(find("key_unanswer_inch"));
        // Only at the line it was given for.
        press(Qt::Key_Return);
        type("2 + 3");
        QVERIFY(!find("key_unanswer_inch"));
        press(Qt::Key_Up);
        QVERIFY(find("key_unanswer_inch"));
        // Taken back at the end: the answer is kept by the line's text, and
        // a later test that types "5 in cm" is to be asked.
        clickKey("unanswer_inch");
        QCOMPARE(resultOf(0), QString("?"));
        resize(400, 640);
    }

    // 0.11.4: the result menu shows every number whole. It is as wide as
    // its longest entry needs; in a window too narrow for that the number
    // gets smaller, never "…".
    void resultMenuShowsWholeNumbers_data() {
        QTest::addColumn<int>("width");
        QTest::addColumn<QString>("line");
        QTest::newRow("400 px") << 400 << "5 km";
        QTest::newRow("320 px") << 320 << "5 km";
        // The longest a menu shows: 64 binary digits, on two lines here.
        QTest::newRow("320 px, 64 bits") << 320 << "18446744073709551615";
    }
    void resultMenuShowsWholeNumbers() {
        QFETCH(int, width);
        QFETCH(QString, line);
        resize(width, 640);
        freshNotepad();
        type(qPrintable(line));
        rightClick(find("result_0"));
        QTRY_VERIFY(find("resultMenuCopy"));
        QObject *popup = root()->findChild<QObject *>("resultMenu");
        QVERIFY(popup);
        QTRY_VERIFY(popup->property("opened").toBool());
        settle();
        QQuickItem *menu = layerOf(find("resultMenuCopy"));
        QVERIFY(menu);
        const QRectF frame = menu->mapRectToScene(QRectF(0, 0, menu->width(), menu->height()));
        QVERIFY2(frame.left() >= 0 && frame.right() <= width,
                 qPrintable(QString("%1,%2 %3x%4").arg(frame.x()).arg(frame.y()).arg(frame.width()).arg(frame.height())));
        int values = 0;
        bool full = true;
        for (QQuickItem *item : allItems()) {
            if (item->objectName() != "resultMenuValue" || !item->isVisible())
                continue;
            ++values;
            const QString text = item->property("text").toString();
            QVERIFY2(!item->property("truncated").toBool(), qPrintable(text + " cut off"));
            QVERIFY2(item->property("paintedWidth").toReal() <= item->width() + 0.5, qPrintable(text + " wider than its box"));
            const int lines = item->property("lineCount").toInt();
            QVERIFY2(lines == 1 || (lines == 2 && line != "5 km"), qPrintable(text));
            const QRectF r = item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
            QVERIFY2(r.left() >= frame.left() && r.right() <= frame.right() && r.top() >= frame.top()
                         && r.bottom() <= frame.bottom(),
                     qPrintable(text + " outside the menu"));
            // Its entry is as high as what is drawn needs, not higher.
            QQuickItem *entry = item->parentItem()->parentItem();
            QVERIFY(entry && entry->objectName().startsWith("resultMenuEntry_"));
            QVERIFY2(entry->height() >= item->property("contentHeight").toReal(), qPrintable(text));
            if (lines == 1)
                QCOMPARE(entry->height(), need("resultMenuCopy")->height());
            // Never smaller than 0.7 of the menu's size.
            const int asked = item->property("font").value<QFont>().pixelSize();
            const int shown = item->property("fontInfo").value<QJSValue>().property("pixelSize").toInt();
            QVERIFY2(shown >= qRound(asked * 0.7) - 1, qPrintable(QString("%1: %2 of %3").arg(text).arg(shown).arg(asked)));
            full &= shown == asked;
        }
        QVERIFY(values >= (line == "5 km" ? 6 : 2));
        // 16 digits fit at full size even in the narrowest window.
        if (line == "5 km")
            QVERIFY(full);
        closePopups();
        resize(400, 640);
    }

    // F-003: a "this time" answer stays with the line when the result
    // menu writes a conversion into it.
    void resultMenuKeepsTheAnswer() {
        QFile::remove(m_notepad->settingsPath());
        for (const QString &key : m_notepad->rememberedKeys())
            m_notepad->forget(key);
        freshNotepad();
        type("1,000 m");
        QCOMPARE(resultOf(0), QString("?"));
        clickKey("answer_thousands");
        QCOMPARE(resultOf(0), QString("1 km"));
        rightClick(find("result_0"));
        QTRY_VERIFY(find("resultMenuCopy"));
        QVERIFY(resultMenuEntry("mm"));
        click(resultMenuEntry("mm"));
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(notepadText(), QString("1,000 m in mm"));
        QCOMPARE(resultOf(0), QString("1,000,000 mm"));
        QVERIFY(!find("key_answer_thousands"));
    }

    // G155 by click: "5 in cm" and "1/2/2026" ask, and each answer does
    // what its button says; the buttons fit the bar at 320 px.
    void otherReadingsByClick() {
        const auto scene = [](QQuickItem *item) { return item->mapRectToScene(QRectF(0, 0, item->width(), item->height())); };
        QFile::remove(m_notepad->settingsPath());
        for (const QString &key : m_notepad->rememberedKeys())
            m_notepad->forget(key);
        resize(320, 500);
        freshNotepad();
        type("5 in cm");
        QCOMPARE(resultOf(0), QString("?"));
        QQuickItem *inches = find("key_answer_inches");
        QQuickItem *number = find("key_answer_number");
        QVERIFY(inches && number);
        QCOMPARE(inches->property("text").toString(), QString("5 inches"));
        QCOMPARE(number->property("text").toString(), QString("5 without a unit"));
        const QRectF bar = scene(find("infoBar")).adjusted(-0.5, -0.5, 0.5, 0.5);
        QVERIFY(bar.contains(scene(inches)) && bar.contains(scene(number)));
        QVERIFY(!scene(inches).intersects(scene(number)));
        checkGeometry("320x500 inch question");
        clickKey("answer_inches");
        QCOMPARE(resultOf(0), QString("12.7 cm"));
        QVERIFY(!find("key_answer_inches"));
        QCOMPARE(focusName(), QString("notepad"));
        // F-002, F-003: the result menu keeps the inches and the answer.
        rightClick(find("result_0"));
        QTRY_VERIFY(find("resultMenuCopy"));
        QVERIFY(!resultMenuEntry("Decimal"));
        QVERIFY(resultMenuEntry("mm"));
        click(resultMenuEntry("mm"));
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(resultOf(0), QString("127 mm"));
        QVERIFY(!find("key_answer_inches"));
        QCOMPARE(notepadText(), QString("5 in in mm"));
        QTRY_COMPARE(focusName(), QString("notepad"));

        press(Qt::Key_Return);
        type("1/2/2026");
        QCOMPARE(resultOf(1), QString("?"));
        QVERIFY(find("key_answer_calculation"));
        QCOMPARE(need("key_answer_calculation")->property("text").toString(), QString("1 ÷ 2 ÷ 2026"));
        QCOMPARE(need("key_answer_date")->property("text").toString(), QString("a date"));
        checkGeometry("320x500 date question");
        clickKey("answer_date");
        // A date is shown as the Date mode shows one (since 0.13.0).
        QCOMPARE(resultOf(1), QString("Sunday, February 1, 2026"));
        QCOMPARE(need("readAs")->property("text").toString(), QString("read as: 2026-02-01"));
        checkGeometry("320x500 date result");
        press(Qt::Key_Return);
        type("2026-02-01");
        QCOMPARE(resultOf(2), QString("?"));
        QCOMPARE(need("key_answer_calculation")->property("text").toString(), QString("2026 − 02 − 01"));
        clickKey("answer_calculation");
        QCOMPARE(resultOf(2), QString("2,023"));
        QVERIFY(!QFile::exists(m_notepad->settingsPath()));
        clickKey("C");
        resize(400, 640);
    }

    // G53: memory keys with the line's result, MR and history into the text.
    void notepadMemoryAndHistory() {
        m_calc->memoryAction("MC", -1);
        freshNotepad();
        type("1/3");
        clickKey("MS");
        QCOMPARE(m_calc->memory().size(), 1);
        press(Qt::Key_Return);
        clickKey("MR");
        QCOMPARE(notepadText(), QString("1/3\n0.3333333333333333"));
        press(Qt::Key_Up);
        clickKey("M+");
        QCOMPARE(m_calc->memoryText(0), QString("0.6666666666666667"));
        // A result with a unit does not go into the memory.
        press(Qt::Key_Down);
        press(Qt::Key_End);
        press(Qt::Key_Return);
        type("5 kg");
        QVERIFY(!need("key_MS")->isEnabled());
        // History: a click puts the entry's result at the cursor.
        setMode("scientific");
        m_calc->clearHistory();
        type("5+3=");
        setMode("standard");
        press(Qt::Key_Return);
        // The "5 kg" line was left: it is the newest entry now (0.6.2).
        QCOMPARE(m_calc->history().value(0).toMap().value("expression").toString(), QString("5 kg"));
        clickKey("history");
        QQuickItem *entry = find("history_1");
        QVERIFY(entry);
        click(entry);
        QTRY_VERIFY(!find("history_1"));
        QVERIFY(notepadText().endsWith("\n8"));
        m_calc->memoryAction("MC", -1);
    }

    // 0.6.2: a notepad line that was typed goes into the history when the
    // cursor leaves it with a result; moving through lines adds nothing,
    // the same entry is not added twice, a result with a unit goes in too
    // but cannot be recalled onto Scientific's display.
    void notepadLinesGoIntoTheHistory() {
        m_calc->clearHistory();
        freshNotepad();
        type("Miete = 850");
        QCOMPARE(m_calc->history().size(), 0); // still being typed
        press(Qt::Key_Return);
        QCOMPARE(m_calc->history().size(), 1);
        QCOMPARE(m_calc->history().value(0).toMap().value("expression").toString(), QString("Miete = 850"));
        QCOMPARE(m_calc->history().value(0).toMap().value("result").toString(), QString("850"));
        type("Miete * 12");
        clickKey("=");
        QCOMPARE(m_calc->history().size(), 2);
        QCOMPARE(m_calc->history().value(0).toMap().value("result").toString(), QString("10,200"));
        type("7,4 L / 100 km * 250 km");
        press(Qt::Key_Return);
        QCOMPARE(m_calc->history().size(), 3);
        QCOMPARE(m_calc->history().value(0).toMap().value("result").toString(), QString("18.5 L"));
        QCOMPARE(m_calc->history().value(0).toMap().value("recallable").toBool(), false);
        // Switching modes while a line is typed does not finish it (the
        // page coming back puts the cursor at the start for a moment).
        type("2 * 21");
        setMode("scientific");
        setMode("standard");
        QCOMPARE(m_calc->history().size(), 3);
        type("0");
        press(Qt::Key_Return);
        QCOMPARE(m_calc->history().size(), 4);
        QCOMPARE(m_calc->history().value(0).toMap().value("expression").toString(), QString("2 * 210"));
        m_calc->deleteHistory(0);
        // Not understood, half typed or empty: nothing.
        type("3 Brot");
        press(Qt::Key_Return);
        type("5 +");
        press(Qt::Key_Return);
        press(Qt::Key_Return);
        QCOMPARE(m_calc->history().size(), 3);
        // Moving through the lines adds nothing.
        for (int i = 0; i < 6; ++i)
            press(Qt::Key_Up);
        for (int i = 0; i < 6; ++i)
            press(Qt::Key_Down);
        QCOMPARE(m_calc->history().size(), 3);
        // A changed line comes in with its new result when it is left.
        press(Qt::Key_Up, Qt::ControlModifier);
        press(Qt::Key_Home, Qt::ControlModifier);
        press(Qt::Key_End);
        press(Qt::Key_Backspace);
        press(Qt::Key_Backspace);
        press(Qt::Key_Backspace);
        type("900");
        QCOMPARE(m_calc->history().size(), 3);
        press(Qt::Key_Down);
        QCOMPARE(m_calc->history().size(), 4);
        QCOMPARE(m_calc->history().value(0).toMap().value("expression").toString(), QString("Miete = 900"));
        // Typed again the same, left again: not twice.
        press(Qt::Key_Up);
        press(Qt::Key_End);
        press(Qt::Key_Backspace);
        type("0");
        press(Qt::Key_Down);
        QCOMPARE(m_calc->history().size(), 4);
        // The history list: in Standard the "18.5 L" entry puts its result
        // into the notepad; in Scientific it is greyed out.
        press(Qt::Key_End, Qt::ControlModifier);
        clickKey("history");
        QTRY_VERIFY(find("history_1"));
        QVERIFY(need("history_1")->isEnabled());
        click(find("history_1"));
        QTRY_VERIFY(!find("history_1"));
        QVERIFY2(notepadText().endsWith("18.5 L"), qPrintable(notepadText()));
        setMode("scientific");
        clickKey("history");
        QTRY_VERIFY(find("history_1"));
        QVERIFY(!need("history_1")->isEnabled());
        QVERIFY(need("history_0")->isEnabled());
        press(Qt::Key_Escape);
        QTRY_VERIFY(!find("history_1"));
        // Saved and taken back: the entry keeps its kind.
        const QJsonObject saved = m_calc->saveState();
        CalcEngine other;
        other.restoreState(saved);
        QCOMPARE(other.history().size(), m_calc->history().size());
        QCOMPARE(other.history().value(1).toMap().value("recallable").toBool(), false);
        QCOMPARE(other.history().value(0).toMap().value("recallable").toBool(), true);
        other.press("7");
        other.recallHistory(1); // a result with a unit: nothing happens
        QCOMPARE(other.display(), QString("7"));
        other.recallHistory(0);
        QCOMPARE(other.display(), QString("900"));
        m_calc->clearHistory();
        setMode("standard");
        clickKey("C");
    }

    // A line the AI reads goes into the history once the answer is there.
    void aiLineGoesIntoTheHistory() {
        FakeServer server(200, completion(R"({"understood": true, "expression": "N2 * N1%"})"));
        AiClient client(server.url());
        m_notepad->setKeyStore([] { return QString("k"); }, [](const QString &) { return true; });
        // The notepad lives for the whole run and keeps a plain pointer: let
        // go of this test's client also when a check below fails.
        auto detach = qScopeGuard([&] {
            m_notepad->setAi(nullptr);
            QFile::remove(m_notepad->aiCachePath());
        });
        m_notepad->setAi(&client);
        m_calc->clearHistory();
        freshNotepad();
        type("Trinkgeld von 15 Prozent auf 80 bitte");
        press(Qt::Key_Return);
        QTRY_COMPARE(resultOf(0), QString("12"));
        QTRY_COMPARE(m_calc->history().size(), 1);
        QCOMPARE(m_calc->history().value(0).toMap().value("expression").toString(),
                 QString("Trinkgeld von 15 Prozent auf 80 bitte"));
        QCOMPARE(m_calc->history().value(0).toMap().value("result").toString(), QString("12"));
        m_notepad->setAi(nullptr);
        QFile::remove(m_notepad->aiCachePath());
        m_calc->clearHistory();
    }

    // G54: the notepad goes into the session file.
    void notepadIsSaved() {
        freshNotepad();
        type("Miete = 850");
        QVERIFY(m_session->flush());
        QFile file(m_dir.filePath("state/session.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QJsonObject saved = QJsonDocument::fromJson(file.readAll()).object();
        // Since G154 as the text of the sheet shown.
        const QJsonObject notepad = saved.value("notepad").toObject();
        QCOMPARE(notepad.value("sheets").toArray().at(notepad.value("current").toInt()).toObject().value("text").toString(),
                 QString("Miete = 850"));
    }

    // G154: tabs above the notepad; "+" and Ctrl+T add a sheet, a click and
    // Ctrl+PgUp / Ctrl+PgDn switch. Every sheet has its own lines, names and
    // cursor, and switching finishes no line (nothing in the history).
    void sheetsSwitchByClickAndKeys() {
        oneSheetAgain();
        m_calc->clearHistory();
        QVERIFY(sheetTab(0));
        QCOMPARE(sheetTab(0)->property("text").toString(), QString("Sheet 1"));
        QVERIFY(!sheetTab(1));
        type("Rent = 850");
        press(Qt::Key_Return);
        type("Rent * 12");
        QCOMPARE(resultOf(1), QString("10,200"));
        QCOMPARE(m_calc->history().size(), 1);
        clickKey("sheetadd");
        QCOMPARE(m_notepad->sheets(), QStringList({"Sheet 1", "Sheet 2"}));
        QCOMPARE(m_notepad->currentSheet(), 1);
        QVERIFY(sheetTab(1));
        QCOMPARE(notepadText(), QString());
        QTRY_COMPARE(focusName(), QString("notepad"));
        // The name of the first sheet does not exist here.
        type("Rent * 2");
        QVERIFY(m_notepad->lines().value(0).toMap().value("state").toString() != "ok");
        QVERIFY(resultOf(0) != "1,700");
        // Back: the text, the results and the cursor where it was.
        press(Qt::Key_PageUp, Qt::ControlModifier);
        QCOMPARE(m_notepad->currentSheet(), 0);
        QCOMPARE(notepadText(), QString("Rent = 850\nRent * 12"));
        QCOMPARE(resultOf(1), QString("10,200"));
        QCOMPARE(need("notepad")->property("cursorPosition").toInt(), 20);
        type("0");
        QCOMPARE(notepadText(), QString("Rent = 850\nRent * 120"));
        QCOMPARE(resultOf(1), QString("102,000"));
        // Undo does not bring the other sheet's text back.
        press(Qt::Key_PageDown, Qt::ControlModifier);
        QCOMPARE(m_notepad->currentSheet(), 1);
        QCOMPARE(notepadText(), QString("Rent * 2"));
        press(Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(notepadText(), QString("Rent * 2"));
        QCOMPARE(m_notepad->text(), QString("Rent * 2"));
        // Round at the ends, and by click.
        press(Qt::Key_PageDown, Qt::ControlModifier);
        QCOMPARE(m_notepad->currentSheet(), 0);
        press(Qt::Key_PageUp, Qt::ControlModifier);
        QCOMPARE(m_notepad->currentSheet(), 1);
        click(sheetTab(0));
        QCOMPARE(m_notepad->currentSheet(), 0);
        QCOMPARE(notepadText(), QString("Rent = 850\nRent * 120"));
        QTRY_COMPARE(focusName(), QString("notepad"));
        // None of it went into the history: the lines were not left.
        QCOMPARE(m_calc->history().size(), 1);
        // Ctrl+T adds one; Ctrl+W closes an empty sheet without asking.
        press(Qt::Key_T, Qt::ControlModifier);
        QCOMPARE(m_notepad->sheets().size(), 3);
        QCOMPARE(m_notepad->currentSheet(), 2);
        QCOMPARE(notepadText(), QString());
        press(Qt::Key_W, Qt::ControlModifier);
        QVERIFY(!overlayBusy());
        QCOMPARE(m_notepad->sheets().size(), 2);
        QCOMPARE(m_notepad->currentSheet(), 1);
        QCOMPARE(notepadText(), QString("Rent * 2"));
        // A line typed to the end and left, after coming back, goes in.
        press(Qt::Key_Return);
        QCOMPARE(m_calc->history().size(), 1); // "Rent * 2" has no number here
        click(sheetTab(0));
        press(Qt::Key_Return);
        QCOMPARE(m_calc->history().size(), 2);
        QCOMPARE(m_calc->history().value(0).toMap().value("expression").toString(), QString("Rent * 120"));
        // Not in other modes.
        setMode("scientific");
        press(Qt::Key_T, Qt::ControlModifier);
        press(Qt::Key_PageDown, Qt::ControlModifier);
        QCOMPARE(m_notepad->sheets().size(), 2);
        QCOMPARE(m_notepad->currentSheet(), 0);
        // Back in Standard the sheet shown is the one left.
        setMode("standard");
        QCOMPARE(notepadText(), QString("Rent = 850\nRent * 120\n"));
        m_calc->clearHistory();
        oneSheetAgain();
    }

    // G154: rename by double-click or the menu, in a popup that keeps the
    // keyboard; close by the menu or Ctrl+W, asking first when the sheet
    // has text; the last sheet stays. "Save as …" suggests the title.
    void sheetsRenameAndClose() {
        oneSheetAgain();
        type("1 + 1");
        QQuickItem *tab = sheetTab(0);
        QVERIFY(tab);
        const QPointF centre = tab->mapToScene(QPointF(tab->width() / 2, tab->height() / 2));
        QTest::mouseDClick(m_window, Qt::LeftButton, Qt::NoModifier, centre.toPoint());
        settle();
        QTRY_VERIFY(find("sheetRenameBox"));
        QQuickItem *field = find("sheetRenameField");
        QVERIFY(field);
        QCOMPARE(field->property("text").toString(), QString("Sheet 1"));
        QTRY_COMPARE(focusName(), QString("sheetRenameField"));
        // The title is chosen: typing replaces it; nothing goes into the notepad.
        type("Holiday");
        QCOMPARE(notepadText(), QString("1 + 1"));
        // Not while the popup is open.
        press(Qt::Key_T, Qt::ControlModifier);
        QCOMPARE(m_notepad->sheets().size(), 1);
        press(Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(m_notepad->sheets(), QStringList({"Holiday"}));
        QCOMPARE(sheetTab(0)->property("text").toString(), QString("Holiday"));
        QTRY_COMPARE(focusName(), QString("notepad"));
        type("0");
        QCOMPARE(notepadText(), QString("1 + 10"));
        // By the menu; Escape keeps the title.
        clickKey("sheetmenu");
        QTRY_VERIFY(find("sheetMenuRename"));
        QVERIFY(find("sheetMenuClose"));
        QVERIFY(!need("sheetMenuClose")->isEnabled());
        click(find("sheetMenuRename"));
        QTRY_VERIFY(find("sheetRenameField"));
        QTRY_COMPARE(focusName(), QString("sheetRenameField"));
        type("Other");
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(m_notepad->sheets(), QStringList({"Holiday"}));
        QTRY_COMPARE(focusName(), QString("notepad"));
        // The window's Escape closes it too.
        QVERIFY(QMetaObject::invokeMethod(find("standardPage"), "renameSheet", Q_ARG(QVariant, 0)));
        QTRY_VERIFY(find("sheetRenameBox"));
        closePopups();
        QCOMPARE(m_notepad->sheets(), QStringList({"Holiday"}));
        // The suggested file name is the title, without what a file name cannot have.
        QVariant name;
        QVERIFY(QMetaObject::invokeMethod(find("standardPage"), "exportFileName", Q_RETURN_ARG(QVariant, name)));
        QCOMPARE(name.toString(), QString("Holiday"));
        m_notepad->renameSheet(0, "Trip/Rome: 2026");
        settle();
        QVERIFY(QMetaObject::invokeMethod(find("standardPage"), "exportFileName", Q_RETURN_ARG(QVariant, name)));
        QCOMPARE(name.toString(), QString("Trip-Rome- 2026"));
        m_notepad->renameSheet(0, "Holiday");
        settle();

        // The last sheet cannot be closed.
        press(Qt::Key_W, Qt::ControlModifier);
        QVERIFY(!overlayBusy());
        QCOMPARE(m_notepad->sheets().size(), 1);
        // A sheet with text: asked first; Escape and "Keep it" keep it.
        press(Qt::Key_T, Qt::ControlModifier);
        type("2 + 2");
        press(Qt::Key_PageUp, Qt::ControlModifier);
        QCOMPARE(m_notepad->currentSheet(), 0);
        clickKey("sheetmenu");
        QTRY_VERIFY(find("sheetMenuClose"));
        QVERIFY(need("sheetMenuClose")->isEnabled());
        click(find("sheetMenuClose"));
        QTRY_VERIFY(find("sheetCloseBox"));
        QVERIFY(find("sheetCloseQuestion"));
        QVERIFY2(need("sheetCloseQuestion")->property("text").toString().contains("Holiday"),
                 qPrintable(need("sheetCloseQuestion")->property("text").toString()));
        type("9");
        QCOMPARE(notepadText(), QString("1 + 10"));
        // The window's shortcuts are off behind it.
        press(Qt::Key_2, Qt::AltModifier);
        QCOMPARE(mode(), QString("standard"));
        press(Qt::Key_PageDown, Qt::ControlModifier);
        QCOMPARE(m_notepad->currentSheet(), 0);
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(m_notepad->sheets().size(), 2);
        QTRY_COMPARE(focusName(), QString("notepad"));
        // F-004 (review of 0.10.2): Ctrl+W with the sheet menu open closes
        // the menu; only the question stays.
        clickKey("sheetmenu");
        QTRY_VERIFY(find("sheetMenuCopy"));
        press(Qt::Key_W, Qt::ControlModifier);
        QTRY_VERIFY(find("sheetCloseBox"));
        QTRY_VERIFY(!root()->findChild<QObject *>("sheetMenu")->property("visible").toBool());
        clickKey("sheetCloseKeep");
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(m_notepad->sheets().size(), 2);
        press(Qt::Key_W, Qt::ControlModifier);
        QTRY_VERIFY(find("sheetCloseBox"));
        clickKey("sheetCloseKeep");
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(m_notepad->sheets().size(), 2);
        press(Qt::Key_W, Qt::ControlModifier);
        QTRY_VERIFY(find("sheetCloseBox"));
        clickKey("sheetCloseYes");
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(m_notepad->sheets(), QStringList({"Sheet 1"}));
        QCOMPARE(notepadText(), QString("2 + 2"));
        QTRY_COMPARE(focusName(), QString("notepad"));
        type("0");
        QCOMPARE(notepadText(), QString("2 + 20"));
        // 0.10.2: Ctrl+Shift+T brings it back where it was, and typing goes on.
        press(Qt::Key_T, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(m_notepad->sheets(), QStringList({"Holiday", "Sheet 1"}));
        QCOMPARE(m_notepad->currentSheet(), 0);
        QCOMPARE(notepadText(), QString("1 + 10"));
        QTRY_COMPARE(focusName(), QString("notepad"));
        type("0");
        QCOMPARE(notepadText(), QString("1 + 100"));
        // 0.10.3 (FEAT-001): the "⋯" menu brings a closed sheet back too,
        // enabled only while one waits.
        // 0.10.4 (I-002): the key's tooltip says so too.
        QQuickItem *menuKey = find("key_sheetmenu");
        QVERIFY(menuKey);
        QVERIFY(QQmlProperty::read(menuKey, "ToolTip.text", qmlContext(menuKey)).toString().contains("reopen a closed one"));
        clickKey("sheetmenu");
        QTRY_VERIFY(find("sheetMenuReopen"));
        QCOMPARE(need("sheetMenuReopen")->isEnabled(), m_notepad->canReopenSheet());
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        press(Qt::Key_W, Qt::ControlModifier);
        QTRY_VERIFY(find("sheetCloseBox"));
        // 0.11.2: Enter is the question's "Close sheet"; a key held down
        // since before the question came answers nothing.
        {
            QKeyEvent held(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier, QString("\r"), true);
            QCoreApplication::sendEvent(m_window, &held);
            settle();
            QVERIFY(find("sheetCloseBox"));
            QCOMPARE(m_notepad->sheets().size(), 2);
        }
        press(Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(m_notepad->sheets(), QStringList({"Sheet 1"}));
        clickKey("sheetmenu");
        QTRY_VERIFY(find("sheetMenuReopen"));
        QVERIFY(need("sheetMenuReopen")->isEnabled());
        click(find("sheetMenuReopen"));
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(m_notepad->sheets(), QStringList({"Holiday", "Sheet 1"}));
        QCOMPARE(notepadText(), QString("1 + 100"));
        QTRY_COMPARE(focusName(), QString("notepad"));
        // With two sheets the menu saves them all, as Markdown.
        clickKey("sheetmenu");
        QTRY_VERIFY(find("sheetMenuSaveAll"));
        QVERIFY(need("sheetMenuSaveAll")->isEnabled());
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QObject *dialog = need("standardPage")->findChild<QObject *>("saveDialog");
        QVERIFY(dialog);
        dialog->setProperty("allSheets", true);
        QVariant target;
        QVERIFY(QMetaObject::invokeMethod(find("standardPage"), "exportTarget", Q_RETURN_ARG(QVariant, target),
                                          Q_ARG(QVariant, QUrl("file:///tmp/Plan.csv")), Q_ARG(QVariant, 2)));
        QCOMPARE(target.toUrl(), QUrl("file:///tmp/Plan.csv.md"));
        QVERIFY(QMetaObject::invokeMethod(find("standardPage"), "exportTarget", Q_RETURN_ARG(QVariant, target),
                                          Q_ARG(QVariant, QUrl("file:///tmp/Plan.md")), Q_ARG(QVariant, 1)));
        QCOMPARE(target.toUrl(), QUrl("file:///tmp/Plan.md"));
        // F-006 / I-004: all sheets onto a file that exists asks first, and
        // the file dialog closing after it leaves the keyboard on the question.
        QVERIFY(QDir(m_dir.path()).mkpath("out"));
        const QString allPath = m_dir.filePath("out/All sheets.md");
        {
            QFile old(allPath);
            QVERIFY(old.open(QIODevice::WriteOnly));
            old.write("keep me");
        }
        QVERIFY(QMetaObject::invokeMethod(find("standardPage"), "saveWithResults",
                                          Q_ARG(QVariant, QUrl::fromLocalFile(allPath)), Q_ARG(QVariant, 1)));
        settle();
        QTRY_VERIFY(find("replaceBox"));
        const QString asking = focusName();
        QVERIFY2(asking != "notepad", qPrintable(asking));
        QVERIFY(QMetaObject::invokeMethod(dialog, "visibleChanged"));
        settle();
        QCOMPARE(focusName(), asking);
        // 0.11.2: Enter (here the keypad's) is the question's "Replace";
        // the Enter still held down from the file dialog replaces nothing.
        {
            QKeyEvent held(QEvent::KeyPress, Qt::Key_Enter, Qt::KeypadModifier, QString("\r"), true);
            QCoreApplication::sendEvent(m_window, &held);
            settle();
            QVERIFY(find("replaceBox"));
            QFile old(allPath);
            QVERIFY(old.open(QIODevice::ReadOnly));
            QCOMPARE(old.readAll(), QByteArray("keep me"));
        }
        press(Qt::Key_Enter, Qt::KeypadModifier);
        QTRY_VERIFY(!find("replaceBox"));
        {
            QFile written(allPath);
            QVERIFY(written.open(QIODevice::ReadOnly));
            QCOMPARE(QString::fromUtf8(written.readAll()), m_notepad->exportAllText());
        }
        QTRY_COMPARE(focusName(), QString("notepad"));
        dialog->setProperty("allSheets", false);
        oneSheetAgain();
    }

    // G154: at 320 × 500 nothing overlaps or is cut off: many tabs scroll
    // inside their strip, "+" and "⋯" stay where they can be clicked, and
    // the tab shown is brought into view.
    void sheetsFitAt320() {
        oneSheetAgain();
        resize(320, 500);
        for (int i = 0; i < 11; ++i)
            clickKey("sheetadd");
        QCOMPARE(m_notepad->sheets().size(), 12);
        m_notepad->renameSheet(3, "A very long title for a sheet of notes");
        settle();
        checkGeometry("twelve sheets at 320 px");
        const QRectF window(0, 0, m_window->width(), m_window->height());
        auto rectOf = [](QQuickItem *item) { return item ? item->mapRectToScene(QRectF(0, 0, item->width(), item->height())) : QRectF(); };
        QVERIFY(find("key_sheetadd") && find("key_sheetmenu") && sheetTab(11));
        QQuickItem *strip = find("sheetTabs");
        QVERIFY(strip);
        const QRectF stripRect = rectOf(strip);
        const QRectF add = rectOf(find("key_sheetadd"));
        const QRectF menu = rectOf(find("key_sheetmenu"));
        QVERIFY(window.contains(stripRect));
        QVERIFY2(stripRect.right() <= add.left() + 0.5, "the tabs reach over +");
        QVERIFY2(add.right() <= menu.left() + 0.5, "+ reaches over ⋯");
        QVERIFY(window.adjusted(-0.5, -0.5, 0.5, 0.5).contains(menu));
        QVERIFY(strip->property("contentWidth").toReal() > strip->width());
        // The tab shown (the last) is in view, whole.
        auto inView = [&](int index) {
            const QRectF r = rectOf(sheetTab(index));
            return r.left() >= stripRect.left() - 0.5 && r.right() <= stripRect.right() + 0.5;
        };
        QTRY_VERIFY(inView(11));
        press(Qt::Key_PageDown, Qt::ControlModifier);
        QCOMPARE(m_notepad->currentSheet(), 0);
        QTRY_VERIFY(inView(0));
        // A long title is shortened, not drawn over its neighbours.
        QVERIFY(sheetTab(3)->width() <= m_theme->fontSize() * 11 + 0.5);
        QVERIFY(rectOf(sheetTab(3)).right() <= rectOf(sheetTab(4)).left() + 0.5);
        // The wheel moves the strip.
        const qreal before = strip->property("contentX").toReal();
        QWheelEvent wheel(stripRect.center(), m_window->mapToGlobal(stripRect.center()), QPoint(), QPoint(0, -120),
                          Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(m_window, &wheel);
        settle();
        QVERIFY(strip->property("contentX").toReal() > before);
        // The popups fit too.
        QVERIFY(QMetaObject::invokeMethod(find("standardPage"), "renameSheet", Q_ARG(QVariant, 3)));
        QTRY_VERIFY(find("sheetRenameField"));
        QTest::qWait(300); // past the opening animation
        QVERIFY(window.contains(rectOf(find("sheetRenameBox"))));
        checkGeometry("renaming a sheet at 320 px");
        closePopups();
        type("1 + 1");
        press(Qt::Key_W, Qt::ControlModifier);
        QTRY_VERIFY(find("sheetCloseBox"));
        QTest::qWait(300);
        QVERIFY(window.contains(rectOf(find("sheetCloseBox"))));
        QQuickItem *question = find("sheetCloseQuestion");
        QVERIFY(question);
        QVERIFY(question->property("lineCount").toInt() >= 1);
        QVERIFY(!question->property("truncated").toBool());
        checkGeometry("closing a sheet at 320 px");
        closePopups();
        // At most 20: "+" is then disabled.
        while (m_notepad->sheets().size() < Notepad::MaxSheets)
            m_notepad->addSheet();
        settle();
        QVERIFY(!need("key_sheetadd")->isEnabled());
        press(Qt::Key_T, Qt::ControlModifier);
        QCOMPARE(m_notepad->sheets().size(), 20);
        checkGeometry("twenty sheets at 320 px");
        oneSheetAgain();
    }

    // G154: a sentence being typed is not sent when the sheet is left by
    // Ctrl+T or a click, nor when it comes back; leaving the line sends it.
    void sheetSwitchSendsNothing() {
        FakeServer server(200, completion(R"({"understood": true, "expression": "N2 * N1%"})"));
        AiClient client(server.url());
        m_notepad->setKeyStore([] { return QString("k"); }, [](const QString &) { return true; });
        // The notepad lives for the whole run and keeps a plain pointer: let
        // go of this test's client also when a check below fails.
        auto detach = qScopeGuard([&] {
            m_notepad->setAi(nullptr);
            QFile::remove(m_notepad->aiCachePath());
        });
        m_notepad->setAi(&client);
        oneSheetAgain();
        m_calc->clearHistory();
        type("Miete = 850");
        press(Qt::Key_Return);
        type("Rabatt 4 Prozent auf 640 Euro"); // being typed (a wording no other test asks: answers stay known for the run)
        press(Qt::Key_T, Qt::ControlModifier);
        type("1 + 1");
        QTest::qWait(300);
        QCOMPARE(server.requests, 0);
        click(sheetTab(0));
        QTest::qWait(300);
        QCOMPARE(server.requests, 0);
        QCOMPARE(m_notepad->cursorLine(), 1);
        QVERIFY(m_notepad->lines().value(1).toMap().value("aiHint").toBool());
        QCOMPARE(m_calc->history().size(), 1);
        press(Qt::Key_Home, Qt::ControlModifier); // now it is left
        QTRY_COMPARE(server.requests, 1);
        // The answer is in before the AI goes (a request still under way
        // would hold up the next test's).
        QTRY_VERIFY(m_notepad->lines().value(1).toMap().value("state").toString() != "asking");
        QCOMPARE(server.requests, 1);
        m_notepad->setAi(nullptr);
        QFile::remove(m_notepad->aiCachePath());
        m_calc->clearHistory();
        oneSheetAgain();
    }

    // A sentence calc does not understand: once the line is left, the AI's
    // line is calculated, shown as "AI read as", and "AI ✓" puts it in place.
    void aiLineIsShownAndTaken() {
        FakeServer server(200, completion(R"({"understood": true, "expression": "N2 * N1%"})"));
        AiClient client(server.url());
        m_notepad->setKeyStore([] { return QString("k"); }, [](const QString &) { return true; });
        m_notepad->setAi(&client);
        // Also when a check below fails: the dialog closes and the notepad
        // lets go of this test's client, which ends with the test, so that
        // later tests start clean instead of failing after this one.
        QObject *dialog = root()->findChild<QObject *>("aiSettings");
        QVERIFY(dialog);
        auto restore = qScopeGuard([&] {
            QMetaObject::invokeMethod(dialog, "close");
            m_notepad->setAi(nullptr);
            m_notepad->setKeyStore([] { return QString("k"); }, [](const QString &) { return true; });
            QFile::remove(m_notepad->aiCachePath());
        });
        freshNotepad();
        type("19 Prozent Mehrwertsteuer auf 240");
        QCOMPARE(server.requests, 0);
        QVERIFY(need("readAs")->property("text").toString().contains("leave the line to ask the AI"));
        press(Qt::Key_Return);
        QTRY_VERIFY2(resultOf(0) == QString("45.6"), qPrintable(m_notepad->lines().value(0).toMap().value("message").toString()));
        QCOMPARE(server.requests, 1);
        // Seen without going back into the line: "AI 240 * 19% =" left of the result (G91).
        QQuickItem *note = find("aiNote_0");
        QVERIFY(note && note->isVisible());
        QVERIFY2(note->property("text").toString().contains(">AI<") && note->property("text").toString().endsWith("240 * 19% ="),
                 qPrintable(note->property("text").toString()));
        QVERIFY(note->property("paintedWidth").toReal() > 0);
        const QRectF noteBox = note->mapRectToScene(QRectF(0, 0, note->width(), note->height()));
        QQuickItem *result = find("result_0");
        const QRectF resultBox = result->mapRectToScene(QRectF(result->width() - result->property("paintedWidth").toReal(), 0,
                                                               result->property("paintedWidth").toReal(), result->height()));
        QVERIFY2(noteBox.right() <= resultBox.left() + 0.5, "the note must not cover the result");
        QVERIFY(note->property("font").value<QFont>().pixelSize() < result->property("font").value<QFont>().pixelSize());
        press(Qt::Key_Up);
        QTRY_VERIFY(need("readAs")->property("text").toString().startsWith("AI read as:"));
        QQuickItem *use = find("useAiLine");
        QVERIFY(use);
        click(use);
        QTRY_COMPARE(notepadText(), QString("240 * 19%\n"));
        QCOMPARE(resultOf(0), QString("45.6"));
        QVERIFY(!find("useAiLine")); // calc understands the line by itself now

        // The settings: a hidden key field.
        QMetaObject::invokeMethod(dialog, "open");
        QTRY_VERIFY(find("aiKeyField"));
        QCOMPARE(need("aiKeyField")->property("echoMode").toInt(), 2); // TextInput.Password
        QCOMPARE(need("aiKeyState")->property("text").toString(), QString("OpenRouter key: saved in the keyring"));
        // Enter in the empty field must not remove the saved key.
        QStringList stored;
        m_notepad->setKeyStore([] { return QString("k"); }, [&](const QString &k) { stored << k; return true; });
        QVERIFY(m_notepad->aiHasKey());
        // Typing starts only once the field really has the keyboard (on a
        // busy machine the dialog may still be on its way).
        QQuickItem *field = find("aiKeyField");
        QTRY_VERIFY(m_window->isActive());
        QTRY_VERIFY(field->hasActiveFocus());
        QCOMPARE(m_window->activeFocusItem(), field);
        press(Qt::Key_Return);
        QVERIFY2(stored.isEmpty(), qPrintable(stored.join(',')));
        QVERIFY(m_notepad->aiHasKey());
        type(" sk-test ");
        QTRY_COMPARE(field->property("text").toString(), QString(" sk-test "));
        press(Qt::Key_Return);
        QCOMPARE(stored, QStringList{"sk-test"});
        QMetaObject::invokeMethod(dialog, "close");
        QTRY_VERIFY(!find("aiKeyField"));
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
    }

    // A rejected answer: the info bar has a button "ask again" beside the
    // reason. Nothing is sent without a click, and one click sends once.
    void askAgainButton() {
        const QByteArray wrong = completion(R"({"understood": true, "expression": "N1 * 2"})");
        const QByteArray right = completion(R"({"understood": true, "expression": "N2 * N1%"})");
        FakeServer server(200, wrong);
        server.setReplies({{200, wrong, 0, {}}, {200, wrong, 300, {}}, {200, right, 0, {}}});
        AiClient client(server.url());
        auto detach = qScopeGuard([&] {
            m_notepad->setAi(nullptr);
            QFile::remove(m_notepad->aiCachePath());
        });
        m_notepad->setKeyStore([] { return QString("k"); }, [](const QString &) { return true; });
        m_notepad->setAi(&client);
        resize(400, 640);
        // A wording no other test asks about: answers are remembered.
        freshNotepad();
        type("19 Prozent Aufschlag zu 241 gesucht");
        QVERIFY(!find("askAgain")); // not asked yet
        press(Qt::Key_Return);
        QTRY_COMPARE(m_notepad->lines().value(0).toMap().value("aiNote").toString(), QString("AI reading failed"));
        QVERIFY(!find("askAgain")); // the cursor is in another line
        press(Qt::Key_Up);
        QTRY_VERIFY(find("askAgain"));
        QVERIFY(need("readAs")->property("text").toString().contains("the AI's reading did not work"));
        QVERIFY(!find("useAiLine"));
        const auto scene = [](QQuickItem *item) { return item->mapRectToScene(QRectF(0, 0, item->width(), item->height())); };
        QCOMPARE(need("askAgain")->property("text").toString(), QString("ask again"));
        QVERIFY(!scene(find("askAgain")).intersects(scene(find("readAs"))));
        QVERIFY(scene(find("infoBar")).contains(scene(find("askAgain"))));
        checkGeometry("a rejected answer with ask again");
        QTest::qWait(200);
        QCOMPARE(server.requests, 1);
        // While the answer is on its way there is no button.
        click(find("askAgain"));
        QTRY_VERIFY(!find("askAgain"));
        QCOMPARE(resultOf(0), QString("…"));
        QTRY_VERIFY(find("askAgain")); // rejected again
        QCOMPARE(server.requests, 2);
        QCOMPARE(notepadText(), QString("19 Prozent Aufschlag zu 241 gesucht\n"));
        // The button is back, but the row it sits in places it a moment
        // later (a Flow lays out when it is polished): a click right away
        // can land where the button is not yet, on a busy machine.
        settle();
        click(find("askAgain"));
        QTRY_COMPARE(resultOf(0), QString("45.79"));
        QCOMPARE(server.requests, 3);
        QTRY_VERIFY(!find("askAgain"));
        QVERIFY(find("useAiLine"));
        QVERIFY(need("readAs")->property("text").toString().startsWith("AI read as:"));
    }

    // 0.6.2: what the AI made of a line widens the result column to a
    // third at most; the text keeps the rest. A shortened note shows in
    // full on hover. A plain number may still take up to 45 %.
    void aiNoteKeepsTheColumnNarrow() {
        FakeServer server(200, completion(R"({"understood": true, "expression": "N1 * N3 * N2% + N3 * N2% + N3 * N2% + N3 * N2%"})"));
        AiClient client(server.url());
        m_notepad->setKeyStore([] { return QString("k"); }, [](const QString &) { return true; });
        // The notepad lives for the whole run and keeps a plain pointer: let
        // go of this test's client also when a check below fails.
        auto detach = qScopeGuard([&] {
            m_notepad->setAi(nullptr);
            QFile::remove(m_notepad->aiCachePath());
        });
        m_notepad->setAi(&client);
        resize(400, 640);
        freshNotepad();
        type("vier Mal 19 Prozent Steuer auf 240");
        press(Qt::Key_Return);
        QTRY_VERIFY2(!resultOf(0).isEmpty() && m_notepad->lines().value(0).toMap().value("ai").toBool(),
                     qPrintable(m_notepad->lines().value(0).toMap().value("message").toString()));
        settle();
        QQuickItem *flick = find("notepadFlick");
        QQuickItem *note = find("aiNote_0");
        QVERIFY(flick && note && note->isVisible());
        const qreal column = flick->property("resultWidth").toReal();
        QVERIFY2(column <= flick->width() / 3 + 1, qPrintable(QString("%1 of %2").arg(column).arg(flick->width())));
        QVERIFY(note->property("truncated").toBool());
        QVERIFY(note->property("paintedWidth").toReal() > 0);
        // The editor's text stops before the column.
        QVERIFY(need("notepad")->property("rightPadding").toReal() <= flick->width() / 3 + 13);
        // A long number is written smaller instead (0.6.3: the column is fixed).
        press(Qt::Key_Return);
        type("123456789012345678 * 3");
        settle();
        QCOMPARE(flick->property("resultWidth").toReal(), column);
        QQuickItem *number = find("result_1");
        QVERIFY(number);
        QVERIFY2(number->property("paintedWidth").toReal() <= number->width() + 0.5,
                 qPrintable(QString("%1 > %2").arg(number->property("paintedWidth").toReal()).arg(number->width())));
        m_notepad->setAi(nullptr);
        QFile::remove(m_notepad->aiCachePath());
    }


    // 0.6.3: while a line is typed its result comes, goes and widens
    // ("100 km/h *" has none, "100 km/h * 2" has one). When the column
    // followed it, the text rewrapped and the cursor jumped between the text
    // and the results (seen in a 390 px floating window, first with every
    // key, then once per line). The column is a fixed third now.
    void columnStaysWhileTyping() {
        resize(390, 640);
        freshNotepad();
        QQuickItem *editor = find("notepad");
        QQuickItem *flick = find("notepadFlick");
        QVERIFY(editor && flick);
        auto pad = [&] { return editor->property("rightPadding").toReal(); };
        const qreal fixed = pad();
        QCOMPARE(flick->property("resultWidth").toReal(), qreal(qRound(flick->width() / 3)));
        auto key = [&](const QString &step) {
            QTest::qWait(30);
            QVERIFY2(pad() == fixed, qPrintable(QString("%1: column %2, was %3").arg(step).arg(pad()).arg(fixed)));
            // The bar is drawn where the cursor is.
            QQuickItem *caret = find("caret");
            QVERIFY2(caret, qPrintable(step + ": no drawn cursor"));
            const QPointF drawn = caret->mapToItem(editor, QPointF(0, 0));
            QRectF at;
            QMetaObject::invokeMethod(editor, "positionToRectangle", Q_RETURN_ARG(QRectF, at), Q_ARG(int, editor->property("cursorPosition").toInt()));
            QVERIFY2(qAbs(drawn.x() - at.x()) < 0.5 && qAbs(drawn.y() - at.y()) < 0.5,
                     qPrintable(QString("%1: drawn %2,%3, cursor %4,%5").arg(step).arg(drawn.x()).arg(drawn.y())
                                    .arg(at.x()).arg(at.y())));
        };
        for (const char c : QByteArray("Fahrt 100 km/h * 2,5 h + 12 km + 7 km + 31 km")) {
            QTest::keyClick(m_window, c);
            settle();
            key(QString("typed '%1'").arg(c));
        }
        // A typo: no result for a moment, then back.
        QTest::keyClick(m_window, 'x');
        settle();
        key("typed 'x'");
        press(Qt::Key_Backspace);
        key("backspace");
        press(Qt::Key_Return);
        type("2^200");
        key("2^200");
        press(Qt::Key_Home, Qt::ControlModifier);
        key("left the line");
        clickKey("C");
    }

    // 0.6.2: after the window narrows and the lines wrap anew, the cursor
    // is drawn where it is: at the end of the text, in view.
    void cursorStaysAtTheEndWhenNarrowed() {
        resize(760, 640);
        freshNotepad();
        for (const char *line : {"Miete = 850", "Miete * 12", "Termin am 12. um 15 Uhr beim Zahnarzt",
                                 "100 km/h * 2,5 h", "Einkauf fuer Samstag mit Brot und Milch und Kaese"}) {
            if (!notepadText().isEmpty())
                press(Qt::Key_Return);
            type(line);
        }
        QQuickItem *editor = find("notepad");
        QQuickItem *flick = find("notepadFlick");
        const int end = notepadText().length();
        QCOMPARE(editor->property("cursorPosition").toInt(), end);
        auto check = [&](const char *when) {
            settle();
            QTest::qWait(50);
            const QRectF cursor = editor->property("cursorRectangle").toRectF();
            QRectF atEnd;
            QMetaObject::invokeMethod(editor, "positionToRectangle", Q_RETURN_ARG(QRectF, atEnd), Q_ARG(int, end));
            QVERIFY2(qAbs(cursor.x() - atEnd.x()) < 0.5 && qAbs(cursor.y() - atEnd.y()) < 0.5,
                     qPrintable(QString("%1: cursor %2,%3, end %4,%5").arg(when).arg(cursor.x()).arg(cursor.y())
                                    .arg(atEnd.x()).arg(atEnd.y())));
            // The drawn cursor, not only the number behind it.
            QQuickItem *caret = find("caret");
            QVERIFY2(caret, "no drawn cursor found");
            const QPointF drawn = caret->mapToItem(editor, QPointF(0, 0));
            QVERIFY2(qAbs(drawn.x() - atEnd.x()) < 2 && qAbs(drawn.y() - atEnd.y()) < 2,
                         qPrintable(QString("%1: drawn %2,%3, end %4,%5").arg(when).arg(drawn.x()).arg(drawn.y())
                                        .arg(atEnd.x()).arg(atEnd.y())));
            // In view.
            const qreal top = flick->property("contentY").toReal();
            QVERIFY2(atEnd.y() >= top - 0.5 && atEnd.bottom() <= top + flick->height() + 0.5,
                     qPrintable(QString("%1: end at %2..%3, view %4..%5").arg(when).arg(atEnd.y()).arg(atEnd.bottom())
                                    .arg(top).arg(top + flick->height())));
            QCOMPARE(m_notepad->cursorLine(), 4);
        };
        check("wide");
        resize(400, 640);
        check("narrow");
        resize(330, 520);
        check("narrower");
        resize(760, 640);
        check("wide again");
        clickKey("C"); // finished lines calc does not understand would go to the AI of the next test
    }

    // 0.6.2: switching to another mode and back while a sentence is being
    // typed sends nothing, and the cursor never seems to leave it (before
    // 0.6.2 it stood at the first line for a moment when the page came
    // back; the check before sending caught that, the history would not).
    void modeSwitchSendsNothing() {
        FakeServer server(200, completion(R"({"understood": true, "expression": "N2 * N1%"})"));
        AiClient client(server.url());
        m_notepad->setKeyStore([] { return QString("k"); }, [](const QString &) { return true; });
        // The notepad lives for the whole run and keeps a plain pointer: let
        // go of this test's client also when a check below fails.
        auto detach = qScopeGuard([&] {
            m_notepad->setAi(nullptr);
            QFile::remove(m_notepad->aiCachePath());
        });
        m_notepad->setAi(&client);
        freshNotepad();
        type("Miete = 850");
        press(Qt::Key_Return);
        type("Skonto 3 Prozent auf 820 Euro"); // being typed
        QList<int> cursorLines;
        const QMetaObject::Connection watch = connect(m_notepad, &Notepad::cursorLineChanged, this,
                                                      [&] { cursorLines << m_notepad->cursorLine(); });
        setMode("scientific");
        setMode("standard");
        disconnect(watch);
        QVERIFY2(cursorLines.isEmpty(), qPrintable(QString("cursor went to %1").arg(cursorLines.size() ? cursorLines.first() : -1)));
        QTest::qWait(300);
        QCOMPARE(server.requests, 0);
        QCOMPARE(m_notepad->cursorLine(), 1);
        press(Qt::Key_Home, Qt::ControlModifier); // now it is left (Up may stay in a wrapped line)
        QTRY_COMPARE(server.requests, 1);
        // Clearing the notepad ("C") while a sentence is typed sends nothing:
        // the sentence is thrown away, not finished.
        press(Qt::Key_End, Qt::ControlModifier);
        press(Qt::Key_Return);
        type("Miete = 850");
        press(Qt::Key_Return);
        type("Kaution drei Monate auf 850 Euro");
        clickKey("C");
        QTest::qWait(300);
        QCOMPARE(notepadText(), QString());
        QCOMPARE(server.requests, 1);
        m_notepad->setAi(nullptr);
        QFile::remove(m_notepad->aiCachePath());
    }

    // Enter at the start of a sentence moves it onto the cursor line: it
    // is still being typed, so nothing goes out until it is left.
    void enterAtTheLineStartSendsNothing() {
        FakeServer server(200, completion(R"({"understood": true, "expression": "N2 * N1%"})"));
        AiClient client(server.url());
        m_notepad->setKeyStore([] { return QString("k"); }, [](const QString &) { return true; });
        // The notepad lives for the whole run and keeps a plain pointer: let
        // go of this test's client also when a check below fails.
        auto detach = qScopeGuard([&] {
            m_notepad->setAi(nullptr);
            QFile::remove(m_notepad->aiCachePath());
        });
        m_notepad->setAi(&client);
        freshNotepad();
        type("Trinkgeld 10 Prozent auf 47 Euro"); // a wording the pad has not cached
        press(Qt::Key_Home, Qt::ControlModifier); // the line wraps: to its very start
        // The editor hands over text and cursor together, so the moved
        // sentence is never queued, not even for a moment.
        bool queued = false;
        const QMetaObject::Connection watch = connect(m_notepad, &Notepad::linesChanged, this, [&] {
            if (m_notepad->lines().value(1).toMap().value("state").toString() == QLatin1String("asking"))
                queued = true;
        });
        press(Qt::Key_Return);
        QTest::qWait(300);
        disconnect(watch);
        QVERIFY(!queued);
        QCOMPARE(notepadText(), QString("\nTrinkgeld 10 Prozent auf 47 Euro"));
        QCOMPARE(m_notepad->cursorLine(), 1);
        QCOMPARE(server.requests, 0);
        press(Qt::Key_Up);
        QTRY_COMPARE(server.requests, 1);
        QTRY_COMPARE(resultOf(1), QString("4.7"));
        m_notepad->setAi(nullptr);
        QFile::remove(m_notepad->aiCachePath());
    }

    // UIQ-1: the AI settings dialog has the keyboard while it is open,
    // opened the way the user opens it (navigation, then the entry), without
    // clicking into it. Esc closes it; typing and Ctrl+V go into its key
    // field only, never into the number or the notepad behind it (a pasted
    // key must never land in the saved notepad). Closing gives the keyboard
    // back.
    void aiSettingsHasTheKeyboard() {
        m_notepad->setKeyStore([] { return QString(); }, [](const QString &) { return true; });
        // Tall enough that the last entry of the navigation pane is in view.
        resize(400, 1100);
        auto openDialog = [&] {
            clickKey("nav");
            QTRY_VERIFY(find("nav_ai"));
            QQuickItem *entry = find("nav_ai");
            QVERIFY(entry->mapToScene(QPointF(0, entry->height())).y() <= m_window->height());
            click(entry);
            QTRY_VERIFY(find("aiKeyField"));
            QTRY_VERIFY(!find("nav_standard")); // the navigation pane is gone
            settle();
        };
        auto keyField = [&] {
            QQuickItem *field = find("aiKeyField");
            return field ? field->property("text").toString() : QStringLiteral("<no key field>");
        };

        // Scientific: a calculation behind the dialog.
        type("12+3");
        QCOMPARE(display(), QString("3"));
        openDialog();
        if (QTest::currentTestFailed())
            return;
        type("5");
        QCOMPARE(keyField(), QString("5"));
        QGuiApplication::clipboard()->setText("sk-or-test");
        press(Qt::Key_V, Qt::ControlModifier);
        QCOMPARE(keyField(), QString("5sk-or-test"));
        QCOMPARE(display(), QString("3"));
        press(Qt::Key_Escape);
        QTRY_VERIFY(!find("aiKeyField"));
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(display(), QString("3")); // Esc closed the dialog, it did not press C
        QCOMPARE(need("expression")->property("text").toString(), QString("12 +"));
        press(Qt::Key_4);
        QCOMPARE(display(), QString("34"));

        // Standard: the notepad behind the dialog.
        freshNotepad();
        type("1 + 1");
        openDialog();
        if (QTest::currentTestFailed())
            return;
        type("123");
        press(Qt::Key_V, Qt::ControlModifier);
        QCOMPARE(keyField(), QString("123sk-or-test"));
        QCOMPARE(notepadText(), QString("1 + 1"));
        press(Qt::Key_Escape);
        QTRY_VERIFY(!find("aiKeyField"));
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(notepadText(), QString("1 + 1"));
        QVERIFY(!m_notepad->text().contains("sk-or-test"));
        type("0");
        QCOMPARE(notepadText(), QString("1 + 10"));
        QCOMPARE(focusName(), QString("notepad"));
        QGuiApplication::clipboard()->clear();
        resize(400, 640);
    }

    // UIQ-2: the three answers of the Pfund question fit the window at its
    // smallest and its default size: inside the window and the bar under
    // the notepad, clear of the question and of each other, every label at
    // its full size. A click on the third one answers with it.
    void pfundAnswersFit_data() {
        QTest::addColumn<int>("width");
        QTest::addColumn<int>("height");
        QTest::newRow("320x500") << 320 << 500;
        QTest::newRow("400x640") << 400 << 640;
    }

    void pfundAnswersFit() {
        QFETCH(int, width);
        QFETCH(int, height);
        const auto scene = [](QQuickItem *item) { return item->mapRectToScene(QRectF(0, 0, item->width(), item->height())); };
        QFile::remove(m_notepad->settingsPath());
        for (const QString &key : m_notepad->rememberedKeys())
            m_notepad->forget(key);
        resize(width, height);
        freshNotepad();
        type("Miete = 850");
        press(Qt::Key_Return);
        // A wording of its own per size: an answer given "this time" stays
        // with its line.
        type(qPrintable(QString("%1 Pfund in Euro").arg(width)));
        QCOMPARE(resultOf(1), QString("?"));
        const QRectF bar = scene(find("infoBar")).adjusted(-0.5, -0.5, 0.5, 0.5);
        const QRectF always = scene(find("answerAlways"));
        QList<QRectF> answers;
        for (const char *option : {"lb", "pfund_de", "GBP"}) {
            QQuickItem *key = find(QString("key_answer_") + option);
            QVERIFY2(key, option);
            const QRectF r = scene(key);
            QVERIFY2(bar.contains(r), qPrintable(QString("%1 at %2,%3 %4x%5 is outside the bar").arg(option)
                                                     .arg(r.x()).arg(r.y()).arg(r.width()).arg(r.height())));
            QVERIFY2(!r.intersects(always), option);
            const qreal needed = key->property("implicitContentWidth").toReal()
                                 + key->property("leftPadding").toReal() + key->property("rightPadding").toReal();
            QVERIFY2(key->width() + 0.5 >= needed, qPrintable(QString("%1: %2 < %3").arg(option).arg(key->width()).arg(needed)));
            answers << r;
        }
        checkGeometry(QString("%1x%2 Pfund question").arg(width).arg(height));
        const QRectF notepadBox = scene(find("notepadFlick"));
        for (const QRectF &r : answers)
            QVERIFY(!r.intersects(notepadBox));
        clickKey("answer_GBP");
        QVERIFY2(resultOf(1).contains(" €"), qPrintable(resultOf(1)));
        QVERIFY(!find("key_answer_GBP"));
        QVERIFY(!QFile::exists(m_notepad->settingsPath()));
        clickKey("C");
    }

    // UIQ-3: the buttons of remembered answers never lie over the "read as"
    // text and stay inside the bar and the window, labels at full size. A
    // click forgets the answer it names, the other stays.
    void rememberedAnswersFit_data() {
        QTest::addColumn<int>("width");
        QTest::addColumn<int>("height");
        QTest::newRow("320x500") << 320 << 500;
        QTest::newRow("400x640") << 400 << 640;
    }

    void rememberedAnswersFit() {
        QFETCH(int, width);
        QFETCH(int, height);
        const auto scene = [](QQuickItem *item) { return item->mapRectToScene(QRectF(0, 0, item->width(), item->height())); };
        QFile::remove(m_notepad->settingsPath());
        for (const QString &key : m_notepad->rememberedKeys())
            m_notepad->forget(key);
        resize(width, height);
        freshNotepad();
        type("1.500 kg");
        QCOMPARE(resultOf(0), QString("?"));
        m_notepad->answer(0, "dot3", "thousands", true);
        press(Qt::Key_Return);
        type("10 Pfund in kg");
        QCOMPARE(resultOf(1), QString("?"));
        m_notepad->answer(1, "pfund", "lb", true);
        press(Qt::Key_Return);
        type("1.500 kg in Pfund");
        settle();
        QCOMPARE(m_notepad->current().value("remembered").toList().size(), 2);
        QQuickItem *readAs = find("readAs");
        QVERIFY(readAs);
        QCOMPARE(readAs->property("text").toString(), QString("read as: 1500 kilogram → pound"));
        QVERIFY2(!readAs->property("truncated").toBool(), "the reading must show whole");
        const QRectF bar = scene(find("infoBar")).adjusted(-0.5, -0.5, 0.5, 0.5);
        const QRectF text = scene(readAs);
        for (const char *key : {"key_forget_dot3", "key_forget_pfund"}) {
            QQuickItem *button = find(key);
            QVERIFY2(button, key);
            const QRectF r = scene(button);
            QVERIFY2(bar.contains(r), qPrintable(QString("%1 at %2,%3 %4x%5 is outside the bar").arg(key)
                                                     .arg(r.x()).arg(r.y()).arg(r.width()).arg(r.height())));
            QVERIFY2(!r.intersects(text), qPrintable(QString("%1 lies over the reading").arg(key)));
            const qreal needed = button->property("implicitContentWidth").toReal()
                                 + button->property("leftPadding").toReal() + button->property("rightPadding").toReal();
            QVERIFY2(button->width() + 0.5 >= needed, qPrintable(QString("%1: %2 < %3").arg(key).arg(button->width()).arg(needed)));
        }
        checkGeometry(QString("%1x%2 remembered answers").arg(width).arg(height));
        clickKey("forget_pfund");
        QCOMPARE(resultOf(2), QString("?"));
        QCOMPARE(m_notepad->rememberedKeys(), QStringList{"dot3"});
        // Without remembered answers the bar is one line again.
        clickKey("C");
        m_notepad->forget("dot3");
        QFile::remove(m_notepad->settingsPath());
        type("5 kg in lb");
        QVERIFY(!find("key_forget_dot3"));
        QCOMPARE(need("infoBar")->height(), qreal(qRound(m_theme->fontSize() * 2.2)));
        clickKey("C");
    }

    // UIQ-4: on a line the AI read with a remembered answer, "AI ✓" and the
    // forget button sit side by side; a click on either does what it says.
    void aiCheckAndForgetSideBySide() {
        FakeServer server(200, completion(R"({"understood": true, "expression": "N2 * N1%"})"));
        AiClient client(server.url());
        // On every way out, also a failed check: the notepad of the whole
        // run must not keep a client that is gone.
        auto detach = qScopeGuard([&] { m_notepad->setAi(nullptr); });
        m_notepad->setKeyStore([] { return QString("k"); }, [](const QString &) { return true; });
        m_notepad->setAi(&client);
        QFile::remove(m_notepad->aiCachePath());
        QFile::remove(m_notepad->settingsPath());
        for (const QString &key : m_notepad->rememberedKeys())
            m_notepad->forget(key);
        const auto scene = [](QQuickItem *item) { return item->mapRectToScene(QRectF(0, 0, item->width(), item->height())); };
        freshNotepad();
        type("1.500 + 1");
        m_notepad->answer(0, "dot3", "thousands", true);
        QCOMPARE(resultOf(0), QString("1,501"));
        press(Qt::Key_Return);
        type("19 Prozent Mehrwertsteuer auf 1.500 Euro");
        press(Qt::Key_Escape); // a suggestion for "Euro" would take the Enter
        press(Qt::Key_Return);
        QTRY_VERIFY2(resultOf(1) == QString("285"), qPrintable(resultOf(1)));
        QCOMPARE(server.requests, 1);
        press(Qt::Key_Up);
        QTRY_VERIFY(need("readAs")->property("text").toString().startsWith("AI read as:"));
        QQuickItem *use = find("useAiLine");
        QQuickItem *forget = find("key_forget_dot3");
        QVERIFY(use);
        QVERIFY(forget);
        QVERIFY2(!scene(use).intersects(scene(forget)), "AI ✓ and the forget button overlap");
        QVERIFY(!scene(use).intersects(scene(find("readAs"))));
        QVERIFY(!scene(forget).intersects(scene(find("readAs"))));
        checkGeometry("AI line with a remembered answer");
        click(use);
        QTRY_COMPARE(notepadText(), QString("1.500 + 1\n1.500 * 19%\n"));
        QCOMPARE(m_notepad->rememberedKeys(), QStringList{"dot3"}); // still remembered
        QVERIFY(!find("useAiLine"));
        press(Qt::Key_Up);
        clickKey("forget_dot3");
        QVERIFY(m_notepad->rememberedKeys().isEmpty());
        QCOMPARE(resultOf(1), QString("?"));
        clickKey("C");
        m_notepad->setAi(nullptr);
        QFile::remove(m_notepad->aiCachePath());
        QFile::remove(m_notepad->settingsPath());
    }

    // UIQ-7, PD-8: one history entry can be deleted, in the side pane and
    // in the sheet, in Standard and Scientific: a small button shows on the
    // entry under the mouse, and a right-click offers "Delete". Neither
    // recalls the entry. An entry Scientific cannot recall (a notepad
    // result with a unit) can still be deleted.
    void historyEntryCanBeDeleted() {
        const auto centre = [](QQuickItem *item) {
            return item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint();
        };
        resize(1100, 800);
        m_calc->clearHistory();
        type("5+3=");
        type("2*4=");
        type("9");
        clickKey("tabhistory");
        QQuickItem *older = find("history_1");
        QVERIFY(older);
        QTest::mouseMove(m_window, centre(older));
        settle();
        QVERIFY(find("key_historydelete_1"));
        QVERIFY(!find("key_historydelete_0")); // only on the entry under the mouse
        clickKey("historydelete_1");
        QCOMPARE(m_calc->history().size(), 1);
        QCOMPARE(m_calc->history().value(0).toMap().value("expression").toString(), QString("2 × 4 ="));
        QCOMPARE(display(), QString("9")); // nothing recalled
        QCOMPARE(need("expression")->property("text").toString(), QString(""));

        // Right-click, then "Delete".
        QQuickItem *entry = find("history_0");
        QVERIFY(entry);
        QTest::mouseClick(m_window, Qt::RightButton, Qt::NoModifier, centre(entry));
        QTRY_VERIFY(find("historyMenuDelete"));
        settle();
        QCOMPARE(m_calc->history().size(), 1); // the menu alone deletes nothing
        click(find("historyMenuDelete"));
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(m_calc->history().size(), 0);
        QCOMPARE(display(), QString("9"));
        press(Qt::Key_1);
        QCOMPARE(display(), QString("91"));

        // Esc closes the menu and deletes nothing.
        type("+1=");
        entry = find("history_0");
        QVERIFY(entry);
        QTest::mouseClick(m_window, Qt::RightButton, Qt::NoModifier, centre(entry));
        QTRY_VERIFY(find("historyMenuDelete"));
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(m_calc->history().size(), 1);
        QCOMPARE(display(), QString("92"));

        // Narrow, Standard: the sheet stays open and the notepad unchanged.
        resize(400, 640);
        m_calc->clearHistory();
        freshNotepad();
        type("7,4 L / 100 km * 250 km");
        press(Qt::Key_Return);
        type("2 + 2");
        press(Qt::Key_Return);
        QCOMPARE(m_calc->history().size(), 2);
        clickKey("history");
        entry = find("history_0");
        QVERIFY(entry);
        QTest::mouseMove(m_window, centre(entry));
        settle();
        clickKey("historydelete_0");
        QCOMPARE(m_calc->history().size(), 1);
        QCOMPARE(m_calc->history().value(0).toMap().value("result").toString(), QString("18.5 L"));
        QVERIFY(find("history_0")); // the sheet is still open
        QCOMPARE(notepadText(), QString("7,4 L / 100 km * 250 km\n2 + 2\n"));
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);

        // Scientific cannot recall "18.5 L", but can delete it.
        setMode("scientific");
        clickKey("history");
        entry = find("history_0");
        QVERIFY(entry);
        QVERIFY(!entry->isEnabled());
        QTest::mouseMove(m_window, centre(entry));
        settle();
        clickKey("historydelete_0");
        QCOMPARE(m_calc->history().size(), 0);
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        press(Qt::Key_5);
        QCOMPARE(display(), QString("5"));
        setMode("standard");
        clickKey("C");
    }

    // RUI-2: the recall area of an entry starts right of the delete button's
    // column. A double-click on the delete button deletes (one entry per
    // click at most) and never recalls the entry that slides up under the
    // mouse, even while the new row's button is not shown yet.
    void historyTrashColumnNeverRecalls() {
        const auto centre = [](QQuickItem *item) {
            return item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint();
        };
        const auto sceneRect = [](QQuickItem *item) {
            return item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
        };
        resize(1100, 800);
        m_calc->clearHistory();
        type("5+3=");
        type("2*4=");
        type("6-1=");
        type("9");
        clickKey("tabhistory");
        QQuickItem *entry = find("history_0");
        QVERIFY(entry);
        QTest::mouseMove(m_window, centre(entry));
        settle();
        QQuickItem *trash = find("key_historydelete_0");
        QVERIFY(trash);
        // The recall button lies beside the delete button, not under it.
        QVERIFY2(!sceneRect(entry).intersects(sceneRect(trash)),
                 qPrintable(QString("entry from x %1, delete button to x %2")
                                .arg(sceneRect(entry).left()).arg(sceneRect(trash).right())));
        QTest::mouseDClick(m_window, Qt::LeftButton, Qt::NoModifier, centre(trash));
        settle();
        const int left = int(m_calc->history().size());
        QVERIFY2(left == 1 || left == 2, qPrintable(QString::number(left)));
        QCOMPARE(display(), QString("9")); // nothing recalled
        QCOMPARE(need("expression")->property("text").toString(), QString(""));
        // Control: a click on the entry itself still recalls it.
        entry = find("history_0");
        QVERIFY(entry);
        const QString result = m_calc->history().value(0).toMap().value("result").toString();
        click(entry);
        QCOMPARE(display(), result);
        m_calc->clearHistory();
        m_calc->press("C");
        resize(400, 640);
    }

    // RUI-3: deleting an entry keeps the list where it was; the row goes
    // away in place, by the button and by the menu. At the end of the list
    // it stays at the end, with no gap below the last entry.
    void historyDeleteKeepsTheScrollPosition() {
        const auto centre = [](QQuickItem *item) {
            return item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint();
        };
        m_calc->clearHistory();
        for (int i = 1; i <= 20; ++i)
            m_calc->addNotepadEntry(QString("%1 + 0").arg(i), QString::number(i), QString::number(i));
        QCOMPARE(m_calc->history().size(), 20);
        clickKey("history");
        QQuickItem *list = find("historyList");
        QVERIFY(list);
        QTRY_VERIFY(list->property("contentHeight").toReal() > 2 * list->height());
        // The first entry that starts in view and its place in the list's
        // frame (not the window's: the sheet may still be sliding in on a
        // busy machine).
        const auto firstShown = [&]() -> QPair<QString, qreal> {
            QPair<QString, qreal> best{QString(), 1e9};
            for (QQuickItem *item : allItems()) {
                if (!item->isVisible() || !item->objectName().startsWith("history_") || !list->isAncestorOf(item))
                    continue;
                const qreal y = item->mapToItem(list, QPointF(0, 0)).y();
                if (y >= -0.5 && y < best.second)
                    best = {item->parentItem()->property("modelData").toMap().value("expression").toString(), y};
            }
            return best;
        };

        // In the middle of the list.
        list->setProperty("contentY", list->property("originY").toReal() + 6.5 * (list->property("contentHeight").toReal() / 20));
        settle();
        const qreal middle = list->property("contentY").toReal();
        QVERIFY(middle > 0);
        const QPair<QString, qreal> shown = firstShown();
        QQuickItem *victim = find("history_10");
        QVERIFY(victim);
        QTest::mouseMove(m_window, centre(victim));
        settle();
        clickKey("historydelete_10");
        QCOMPARE(m_calc->history().size(), 19);
        QCOMPARE(m_calc->history().value(10).toMap().value("result").toString(), QString("9"));
        settle();
        QVERIFY2(qAbs(list->property("contentY").toReal() - middle) < 0.5,
                 qPrintable(QString("contentY %1, was %2").arg(list->property("contentY").toReal()).arg(middle)));
        const QPair<QString, qreal> after = firstShown();
        QCOMPARE(after.first, shown.first);
        QVERIFY2(qAbs(after.second - shown.second) < 0.5,
                 qPrintable(QString("%1 at %2, was at %3").arg(after.first).arg(after.second).arg(shown.second)));

        // The menu keeps it too.
        victim = find("history_9");
        QVERIFY(victim);
        QTest::mouseClick(m_window, Qt::RightButton, Qt::NoModifier, centre(victim));
        QTRY_VERIFY(find("historyMenuDelete"));
        click(find("historyMenuDelete"));
        QTRY_VERIFY(!find("historyMenuDelete"));
        QCOMPARE(m_calc->history().size(), 18);
        settle();
        QVERIFY2(qAbs(list->property("contentY").toReal() - middle) < 0.5,
                 qPrintable(QString("contentY %1, was %2").arg(list->property("contentY").toReal()).arg(middle)));

        // At the end: the list stays at its (new) end.
        QMetaObject::invokeMethod(list, "positionViewAtEnd");
        settle();
        const qreal end = list->property("contentY").toReal();
        QVERIFY(end > middle);
        victim = find("history_17");
        QVERIFY(victim);
        QTest::mouseMove(m_window, centre(victim));
        settle();
        clickKey("historydelete_17");
        QCOMPARE(m_calc->history().size(), 17);
        settle();
        const qreal y = list->property("contentY").toReal();
        const qreal bottom = list->property("originY").toReal() + list->property("contentHeight").toReal();
        QVERIFY2(y > middle, qPrintable(QString("contentY %1").arg(y)));
        QVERIFY2(qAbs(y + list->height() - bottom) < 0.5,
                 qPrintable(QString("contentY %1, height %2, content ends at %3").arg(y).arg(list->height()).arg(bottom)));
        QVERIFY(find("history_16"));
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        m_calc->clearHistory();
    }

    // RUI-4: "Delete" in the right-click menu removes the entry that was
    // right-clicked or nothing. An entry that comes in while the menu is
    // open (an AI answer in Standard) closes the menu; and the menu checks
    // the entry before it deletes.
    void historyMenuDeletesOnlyItsEntry() {
        const auto centre = [](QQuickItem *item) {
            return item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint();
        };
        const auto expressions = [&] {
            QStringList list;
            for (const QVariant &e : m_calc->history())
                list << e.toMap().value("expression").toString();
            return list;
        };
        resize(1100, 800);
        m_calc->clearHistory();
        m_calc->addNotepadEntry("1 + 1", "2", "2");
        m_calc->addNotepadEntry("2 + 2", "4", "4");
        m_calc->addNotepadEntry("3 + 3", "6", "6");
        clickKey("tabhistory");
        QQuickItem *entry = find("history_1");
        QVERIFY(entry);
        QTest::mouseClick(m_window, Qt::RightButton, Qt::NoModifier, centre(entry));
        QTRY_VERIFY(find("historyMenuDelete"));
        QPointer<QQuickItem> menuDelete = find("historyMenuDelete");
        // An entry comes in while the menu is open.
        m_calc->addNotepadEntry("4 + 4", "8", "8");
        QTRY_VERIFY(!find("historyMenuDelete"));
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(expressions(), (QStringList{"4 + 4", "3 + 3", "2 + 2", "1 + 1"}));
        // Even if "Delete" fired now, it would not take what lies at the
        // remembered place now ("3 + 3").
        QVERIFY(menuDelete);
        QMetaObject::invokeMethod(menuDelete, "triggered");
        settle();
        QCOMPARE(expressions(), (QStringList{"4 + 4", "3 + 3", "2 + 2", "1 + 1"}));
        // Control: with nothing changed, it deletes the right-clicked entry.
        entry = find("history_2");
        QVERIFY(entry);
        QTest::mouseClick(m_window, Qt::RightButton, Qt::NoModifier, centre(entry));
        QTRY_VERIFY(find("historyMenuDelete"));
        click(find("historyMenuDelete"));
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(expressions(), (QStringList{"4 + 4", "3 + 3", "1 + 1"}));
        m_calc->clearHistory();
        resize(400, 640);
    }

    // RUI-1: while the AI settings are open, no Alt combination types into
    // the hidden key field (it would be saved with the key) or switches the
    // mode behind the dialog. AltGr still types: "@" and "€" on a German
    // keyboard arrive through it, without the Alt modifier or with the
    // group switch one.
    void aiSettingsDropAltKeys() {
        QStringList stored;
        m_notepad->setKeyStore([] { return QString(); }, [&](const QString &k) { stored << k; return true; });
        QObject *dialog = root()->findChild<QObject *>("aiSettings");
        QVERIFY(dialog);
        auto closeDialog = qScopeGuard([&] {
            QMetaObject::invokeMethod(dialog, "close");
            m_notepad->setKeyStore([] { return QString(); }, [](const QString &) { return true; });
        });
        QMetaObject::invokeMethod(dialog, "open");
        QTRY_VERIFY(find("aiKeyField"));
        QQuickItem *field = find("aiKeyField");
        QTRY_VERIFY(field->hasActiveFocus());
        const auto text = [&] { return field->property("text").toString(); };
        press(Qt::Key_1, Qt::AltModifier);
        press(Qt::Key_4, Qt::AltModifier);
        press(Qt::Key_A, Qt::AltModifier);
        press(Qt::Key_X, Qt::AltModifier | Qt::ShiftModifier);
        QCOMPARE(text(), QString());
        QCOMPARE(mode(), QString("scientific"));
        QVERIFY(dialog->property("visible").toBool());
        // The same keys sent with their text, as a layout delivers them:
        // without the group switch marker, Alt+digit and Alt+letter still
        // type nothing.
        const auto send = [&](Qt::Key key, const QString &chars, Qt::KeyboardModifiers modifiers) {
            QTest::sendKeyEvent(QTest::Click, m_window, key, chars, modifiers);
            settle();
        };
        send(Qt::Key_1, "1", Qt::AltModifier);
        send(Qt::Key_Q, "q", Qt::AltModifier);
        send(Qt::Key_E, "e", Qt::AltModifier | Qt::ShiftModifier);
        QCOMPARE(text(), QString());
        QCOMPARE(mode(), QString("scientific"));
        // AltGr+Q and AltGr+E: as xkb delivers AltGr (no modifier), with
        // the group switch marker alone, and with that marker together
        // with Alt, and with Alt and Control, as some layouts and toolkits
        // deliver it. Each one types its character.
        const QString euro(QChar(0x20AC));
        send(Qt::Key_At, "@", Qt::NoModifier);
        send(Qt::Key(0x20AC), euro, Qt::GroupSwitchModifier);
        QCOMPARE(text(), "@" + euro);
        send(Qt::Key_At, "@", Qt::AltModifier | Qt::GroupSwitchModifier);
        QCOMPARE(text(), "@" + euro + "@");
        send(Qt::Key(0x20AC), euro, Qt::AltModifier | Qt::ControlModifier | Qt::GroupSwitchModifier);
        QCOMPARE(text(), "@" + euro + "@" + euro);
        // AltGr as Ctrl+Alt, without the group switch marker: what types a
        // character is inserted; what types none or a control character is
        // not, and Ctrl alone stays a shortcut.
        const Qt::KeyboardModifiers ctrlAlt = Qt::ControlModifier | Qt::AltModifier;
        const QString before = text();
        send(Qt::Key_BraceLeft, "{", ctrlAlt);
        send(Qt::Key_At, "@", ctrlAlt | Qt::ShiftModifier);
        send(Qt::Key(0x20AC), euro, ctrlAlt);
        QCOMPARE(text(), before + "{@" + euro);
        send(Qt::Key_A, QString(QChar(1)), ctrlAlt);
        send(Qt::Key_B, QString(), ctrlAlt);
        send(Qt::Key_Return, "\r", ctrlAlt);
        send(Qt::Key_2, "2", ctrlAlt | Qt::MetaModifier);
        QCOMPARE(text(), before + "{@" + euro);
        QVERIFY(stored.isEmpty());
        QGuiApplication::clipboard()->setText("pasted");
        press(Qt::Key_A, Qt::ControlModifier);
        press(Qt::Key_V, Qt::ControlModifier);
        QCOMPARE(text(), QString("pasted"));
        QGuiApplication::clipboard()->clear();
        // Neither the marked keys nor the dropped ones switched the mode.
        QCOMPARE(mode(), QString("scientific"));
        QVERIFY(dialog->property("visible").toBool());
        // Control: plain typing still goes in, and Enter saves just that.
        const QString typed = text();
        type("k1");
        QCOMPARE(text(), typed + "k1");
        press(Qt::Key_Return);
        QCOMPARE(stored, QStringList{typed + "k1"});
        // The store that writes into `stored` goes before the waits below
        // can leave the test.
        m_notepad->setKeyStore([] { return QString(); }, [](const QString &) { return true; });
        closeDialog.dismiss();
        QMetaObject::invokeMethod(dialog, "close");
        QTRY_VERIFY(!find("aiKeyField"));
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        // Closed, Alt+1 switches the mode again.
        press(Qt::Key_1, Qt::AltModifier);
        QCOMPARE(mode(), QString("standard"));
    }

    // CAU-2, RUI-5: the privacy text says what Ai::clean lets through:
    // numbers in digits are replaced, unit spellings with a digit go as
    // typed, a line with other digits is not sent.
    void aiSettingsSaysWhatGoesOut() {
        QObject *dialog = root()->findChild<QObject *>("aiSettings");
        QVERIFY(dialog);
        QMetaObject::invokeMethod(dialog, "open");
        QTRY_VERIFY(find("aiPrivacy"));
        const QString text = need("aiPrivacy")->property("text").toString();
        QMetaObject::invokeMethod(dialog, "close");
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QVERIFY2(text.contains("Every number, written in digits or as a word, is replaced by N1, N2"), qPrintable(text));
        QVERIFY2(text.contains("m2, m3 or CO2") && text.contains("go as typed"), qPrintable(text));
        QVERIFY2(text.contains("other digits calc cannot replace is not sent"), qPrintable(text));
        // F-012: since 0.8.0 number words are masked like digits, and a line
        // with number words calc cannot read as numbers stays here.
        QVERIFY2(!text.contains("numbers written as words too"), qPrintable(text));
        QVERIFY2(text.contains("number words calc cannot read as numbers"), qPrintable(text));
        const Ai::Masked words = Ai::mask("zwei mal dreißig Karten plus 5");
        QVERIFY(Ai::clean(words, {}));
        QVERIFY(!words.text.contains("zwei") && !words.text.contains("dreißig"));
        QVERIFY(!Ai::clean(Ai::mask("zehn zwanzig mal 3"), {}));
        QVERIFY2(text.contains("clock time like “halb drei”"), qPrintable(text));
        const Ai::Masked clock = Ai::mask("halb drei, 2 Stunden");
        QVERIFY(Ai::clean(clock, {}) && clock.text.contains("halb drei"));
        // What the text promises, checked against the AI chain itself.
        const Ai::Masked units = Ai::mask("Wohnung 85 m2 zu 11 Euro pro m2 und CO2");
        QVERIFY(Ai::clean(units, {}));
        QVERIFY(!units.text.contains("85") && units.text.contains("m2") && units.text.contains("CO2"));
        QVERIFY(!Ai::clean(Ai::mask("Zimmer ½ von 300"), {}));
    }

    // UIQ-9, PD-3, PD-4, SCI-10, CD-6, PD-10: the shortcut list says only
    // what is true. "Everywhere" holds what works in every mode, each mode
    // has its own list, and the keys the lists name do what they say. The
    // list fits and scrolls at 320 × 500 and ends with calc's version.
    void helpSaysOnlyWhatIsTrue() {
        QObject *help = root()->findChild<QObject *>("help");
        QVERIFY(help);
        const QVariantList sections = help->property("sections").toList();
        QStringList titles;
        QMap<QString, QStringList> keys;
        QMap<QString, QString> all;
        for (const QVariant &section : sections) {
            const QVariantMap map = section.toMap();
            titles << map.value("title").toString();
            for (const QVariant &row : map.value("rows").toList()) {
                keys[titles.last()] << row.toList().value(0).toString();
                all[titles.last()] += row.toList().value(0).toString() + " — " + row.toList().value(1).toString() + "\n";
            }
        }
        QCOMPARE(titles, QStringList({"Everywhere", "Standard (notepad)", "Simple", "Scientific", "Programmer",
                                      "Converter", "Date calculation", "Finance", "Sheets and the converter's list"}));
        // Everywhere: only what works in every mode.
        QCOMPARE(keys["Everywhere"], QStringList({"Alt+1 … Alt+6", "F1", "F10", "Esc"}));
        QVERIFY(!all["Everywhere"].contains("clear"));
        // History where there is one, the memory keys where they work.
        for (const char *mode : {"Standard (notepad)", "Simple", "Scientific"})
            QVERIFY2(keys[mode].join('|').contains("Ctrl+H"), mode);
        for (const char *mode : {"Programmer", "Converter", "Date calculation"})
            QVERIFY2(!all[mode].contains("Ctrl+H"), mode);
        // G157: the keys of the suggestions in the notepad.
        // G156: the other ways to show a result, typed and by right-click.
        QVERIFY(keys["Standard (notepad)"].contains("0,75 as fraction"));
        QVERIFY(keys["Standard (notepad)"].contains("Right-click"));
        QVERIFY(all["Standard (notepad)"].contains("as duration"));
        QVERIFY(keys["Standard (notepad)"].contains("Tab / ↑ ↓ / Esc"));
        QVERIFY(all["Standard (notepad)"].contains("suggestion"));
        QVERIFY(keys["Standard (notepad)"].indexOf("Tab / ↑ ↓ / Esc") == keys["Standard (notepad)"].indexOf("Enter") + 1);
        QVERIFY(keys["Scientific"].contains("Ctrl+M P Q R L"));
        QVERIFY(keys["Programmer"].contains("Ctrl+M P Q R L"));
        // G154: the sheets' keys in Standard, and (0.12.0) in the section of
        // the other modes' sheets, and only there.
        QVERIFY(keys["Standard (notepad)"].contains("Ctrl+T / Ctrl+W"));
        QVERIFY(keys["Standard (notepad)"].contains("Ctrl+PgUp / Ctrl+PgDn"));
        // F-006: and bringing a closed sheet back (0.10.2).
        QVERIFY(keys["Standard (notepad)"].contains("Ctrl+Shift+T"));
        // 0.10.4 (I-002): the menu's row names it as well.
        QVERIFY(all["Standard (notepad)"].contains("⋯ — ") && all["Standard (notepad)"].contains("reopen a closed sheet"));
        QVERIFY(keys["Sheets and the converter's list"].contains("Ctrl+T / Ctrl+W"));
        QVERIFY(keys["Sheets and the converter's list"].contains("Ctrl+Shift+T"));
        for (const char *mode : {"Converter", "Date calculation", "Finance"})
            QVERIFY2(keys[mode].contains("Enter, Ctrl+Enter"), mode);
        for (const QString &title : std::as_const(titles))
            if (title != "Standard (notepad)" && title != "Sheets and the converter's list")
                QVERIFY2(!all[title].contains("Ctrl+T") && !all[title].contains("Ctrl+W")
                             && !all[title].contains("Ctrl+PgUp"),
                         qPrintable(title));
        // Every Scientific key the engine takes.
        for (const char *k : {"S O T", "U I J", "L / Shift+L", "R / Shift+R", "[ ]", "%", "Ctrl+H / Ctrl+Shift+D",
                              "F / Shift+F"})
            QVERIFY2(keys["Scientific"].contains(k), k);
        // FEAT-007: the Function flyout's fraction view and prime factors.
        QVERIFY(all["Scientific"].contains("a/b") && all["Scientific"].contains("prime factors"));
        // FEAT-005 and FEAT-011 (0.13.0, G236): dates in the notepad and the
        // calculation without a window are named in the help.
        QVERIFY(keys["Standard (notepad)"].contains("today + 6 weeks"));
        QVERIFY(all["Standard (notepad)"].contains("calc --eval"));
        QVERIFY(all["Standard (notepad)"].contains("calc --quick"));
        // PR #5 review: --quick copies only the row the user picks.
        QVERIFY2(all["Standard (notepad)"].contains("copies it when you choose it"), qPrintable(all["Standard (notepad)"]));
        // PR #5 review: Enter keeps a calculation only where the window says
        // so (a picker with the keyboard opens its list instead), and the
        // converter has no sheets to add, close or bring back.
        QVERIFY2(all["Finance"].contains("Enter: in a field"), qPrintable(all["Finance"]));
        QVERIFY2(all["Converter"].contains("Enter: when no unit list has the keyboard"), qPrintable(all["Converter"]));
        QVERIFY2(all["Sheets and the converter's list"].count("not in the converter") >= 2,
                 qPrintable(all["Sheets and the converter's list"]));
        QVERIFY(!all["Scientific"].contains("Percent"));
        QVERIFY(all["Converter"].contains("F9") && all["Converter"].contains("Temperature"));
        QVERIFY(keys["Converter"].contains("Ctrl+Shift+C"));
        QVERIFY(keys["Converter"].contains("Tab / Shift+Tab"));
        QVERIFY(keys["Date calculation"].contains("Tab / Shift+Tab"));
        QVERIFY(!all["Date calculation"].contains("typing does nothing"));
        QVERIFY(all["Date calculation"].contains("mouse"));

        // The keys do what the list says, through the window.
        type("2.5");
        press(Qt::Key_BracketLeft);
        QCOMPARE(display(), QString("2"));
        press(Qt::Key_Escape);
        type("8");
        press(Qt::Key_L, Qt::ShiftModifier);
        type("2=");
        QCOMPARE(display(), QString("3"));
        press(Qt::Key_Escape);
        type("0");
        press(Qt::Key_U);
        QCOMPARE(display(), QString("1")); // sec 0
        press(Qt::Key_Escape);
        QCOMPARE(display(), QString("0"));
        // Ctrl+H does nothing where the list does not name it.
        for (const QString &m : {QString("programmer"), QString("date"), QString("converter")}) {
            setMode(m);
            press(Qt::Key_H, Qt::ControlModifier);
            QVERIFY2(!overlayBusy(), qPrintable(m));
            // Nor the sheets' keys.
            const int sheets = int(m_notepad->sheets().size());
            press(Qt::Key_T, Qt::ControlModifier);
            press(Qt::Key_PageDown, Qt::ControlModifier);
            QCOMPARE(int(m_notepad->sheets().size()), sheets);
            // F1 and Esc work everywhere.
            press(Qt::Key_F1);
            QTRY_VERIFY2(find("helpContent"), qPrintable(m));
            press(Qt::Key_Escape);
            QTRY_VERIFY2_WITH_TIMEOUT(!overlayBusy(), qPrintable(m), OverlayExitMs);
        }
        // Converter: Esc clears the entry, F9 only for temperatures.
        setMode("converter", Converter::Length);
        m_converter->setActiveField(0);
        type("12");
        QCOMPARE(m_converter->copyText(), QString("12"));
        press(Qt::Key_Escape);
        QCOMPARE(m_converter->copyText(), QString("0"));
        press(Qt::Key_F9);
        QCOMPARE(m_converter->copyText(), QString("0"));
        type("5");
        press(Qt::Key_F9);
        QCOMPARE(m_converter->copyText(), QString("5")); // no sign for a length
        press(Qt::Key_Escape);

        // Fits and scrolls at the smallest size, and ends with the version.
        QCoreApplication::setApplicationVersion("9.8.7");
        setMode("scientific");
        resize(320, 500);
        press(Qt::Key_F1);
        QTRY_VERIFY(find("helpContent"));
        QTest::qWait(400); // past the opening animation
        QQuickItem *content = find("helpContent");
        const QRectF box = content->mapRectToScene(QRectF(0, 0, content->width(), content->height()));
        QVERIFY(QRectF(0, 0, 320, 500).contains(box));
        QVERIFY(content->property("contentHeight").toReal() > content->height());
        QQuickItem *version = find("helpVersion");
        QVERIFY(version);
        QCOMPARE(version->property("text").toString(), QString("Calc 9.8.7"));
        content->setProperty("contentY", content->property("contentHeight").toReal() - content->height());
        settle();
        const QRectF line = version->mapRectToScene(QRectF(0, 0, version->width(), version->height()));
        QVERIFY2(box.adjusted(-0.5, -0.5, 0.5, 0.5).contains(line), "the version line must be reachable by scrolling");
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        // Without a version (as in the tests) the line is not shown.
        QCoreApplication::setApplicationVersion(QString());
        press(Qt::Key_F1);
        QTRY_VERIFY(find("helpContent"));
        QVERIFY(!find("helpVersion"));
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
    }

    // Ctrl+C copies the typed number, Ctrl+Shift+C the converted value as
    // displayed, whichever field is typed into.
    void converterCopiesTheConvertedValue() {
        setMode("converter", Converter::Length);
        m_converter->setActiveField(0);
        m_converter->press("CE");
        setUnits("in", "cm");
        type("1234");
        press(Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("1234"));
        press(Qt::Key_C, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("3134.36"));
        clickKey("field1");
        press(Qt::Key_C, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("1234"));
        m_converter->setActiveField(0);
        // Elsewhere it copies nothing.
        QGuiApplication::clipboard()->setText("kept");
        setMode("scientific");
        press(Qt::Key_C, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("kept"));
        QGuiApplication::clipboard()->clear();
    }

    // Tab reaches the category selector (the menu button) and the unit
    // lists, visibly; arrows, Space and Enter operate them, and a typed
    // number still goes to the display.
    void converterWorksWithTab() {
        setMode("converter", Converter::Length);
        m_converter->setActiveField(0);
        m_converter->press("CE");
        setUnits("in", "cm");
        QCOMPARE(focusName(), QString("keyHandler"));
        for (int round = 0; round < 2; ++round) {
            for (const char *name : {"key_nav", "key_unit0", "key_unit1"}) {
                press(Qt::Key_Tab);
                QCOMPARE(focusName(), QString(name));
                QVERIFY2(ringOf(m_window->activeFocusItem()), name);
            }
        }
        press(Qt::Key_Backtab, Qt::ShiftModifier);
        QCOMPARE(focusName(), QString("key_unit0"));
        QVERIFY(!ringOf(find("key_unit1")));

        // Typing goes on, and so do the other keys of the mode.
        type("12.5");
        QCOMPARE(m_converter->fromValue(), QString("12.5"));
        press(Qt::Key_Backspace);
        QCOMPARE(m_converter->fromValue(), QString("12."));
        press(Qt::Key_2);
        QCOMPARE(m_converter->toValue(), QString("30.988"));
        press(Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("12.2"));
        QCOMPARE(focusName(), QString("key_unit0"));
        // A click on a key does not stop the keyboard either.
        clickKey("7");
        press(Qt::Key_8);
        QCOMPARE(m_converter->fromValue(), QString("12.278"));

        // Arrows choose the neighbour. (In the middle of the list: inches
        // have two more units below them.)
        QQuickItem *picker = find("key_unit0");
        QObject *popup = picker->property("popup").value<QObject *>();
        const int inch = m_converter->fromUnit();
        press(Qt::Key_Down);
        QCOMPARE(m_converter->fromUnit(), inch + 1);
        QCOMPARE(picker->property("currentIndex").toInt(), inch + 1);
        press(Qt::Key_Up);
        QCOMPARE(m_converter->fromUnit(), inch);
        // Space and Enter open the list, arrows move in it, Enter chooses.
        // The pointer rests on the window's title strip: a list opened
        // under a resting pointer starts at the entry under it (0.12.0: the
        // list of conversions moved the keypad, and with it the click on
        // "7" above, under the opened list).
        QTest::mouseMove(m_window, QPoint(m_window->width() / 2, 2));
        settle();
        for (const Qt::Key open : {Qt::Key_Space, Qt::Key_Return, Qt::Key_Enter}) {
            m_converter->setFromUnit(inch);
            press(open);
            QTRY_VERIFY(popup->property("opened").toBool());
            press(Qt::Key_Down);
            press(Qt::Key_Down);
            QCOMPARE(m_converter->fromUnit(), inch);
            press(Qt::Key_Return);
            QTRY_VERIFY(!popup->property("visible").toBool());
            QCOMPARE(m_converter->fromUnit(), inch + 2);
            QCOMPARE(focusName(), QString("key_unit0"));
        }
        // Esc closes the list first: nothing is chosen or cleared.
        m_converter->press("CE");
        type("3");
        press(Qt::Key_Space);
        QTRY_VERIFY(popup->property("opened").toBool());
        press(Qt::Key_Down);
        press(Qt::Key_Escape);
        QTRY_VERIFY(!popup->property("visible").toBool());
        QCOMPARE(m_converter->fromUnit(), inch + 2);
        QCOMPARE(m_converter->fromValue(), QString("3"));
        press(Qt::Key_Escape);
        QCOMPARE(m_converter->fromValue(), QString("0"));
        // Behind the help nothing changes.
        press(Qt::Key_F1);
        QTRY_VERIFY(find("helpContent"));
        press(Qt::Key_Down);
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(m_converter->fromUnit(), inch + 2);

        // The category selector: Enter opens the navigation pane at the
        // current category, arrows move in it and Enter takes it.
        press(Qt::Key_Backtab, Qt::ShiftModifier);
        QCOMPARE(focusName(), QString("key_nav"));
        press(Qt::Key_Return);
        QTRY_VERIFY(ringOf(find(QString("nav_converter_%1").arg(int(Converter::Length)))));
        press(Qt::Key_Down);
        press(Qt::Key_Down);
        press(Qt::Key_Up);
        press(Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(m_converter->category(), int(Converter::Length) + 1);
        QCOMPARE(focusName(), QString("key_nav"));
        type("9");
        QCOMPARE(m_converter->fromValue(), QString("9"));
        // Space opens it too, Esc closes it with nothing chosen or typed.
        press(Qt::Key_Space);
        QTRY_VERIFY(find("nav_date"));
        press(Qt::Key_Down);
        press(Qt::Key_5);
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(m_converter->category(), int(Converter::Length) + 1);
        QCOMPARE(m_converter->fromValue(), QString("9"));
        // From the first category up to the calculators, over the heading.
        setMode("converter", Converter::Currency);
        press(Qt::Key_Return);
        QTRY_VERIFY(find("nav_date"));
        press(Qt::Key_Up);
        QVERIFY(ringOf(find("nav_finance")));
        press(Qt::Key_Up);
        QVERIFY(ringOf(find("nav_date")));
        press(Qt::Key_Up);
        press(Qt::Key_Up);
        press(Qt::Key_Space);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(mode(), QString("scientific"));

        // Scientific has no stops: the keyboard stays the calculator's.
        QCOMPARE(focusName(), QString("keyHandler"));
        press(Qt::Key_Tab);
        QCOMPARE(focusName(), QString("keyHandler"));
        type("6*7=");
        QCOMPARE(display(), QString("42"));
        // Opened by mouse, Enter in the navigation pane chooses nothing
        // before an arrow key was pressed.
        clickKey("nav");
        QTRY_VERIFY(find("nav_date"));
        press(Qt::Key_Return);
        QCOMPARE(mode(), QString("scientific"));
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(display(), QString("42"));
        QGuiApplication::clipboard()->clear();
        m_converter->setCategory(Converter::Length);
    }

    // Date calculation by keyboard alone.
    void dateCalculationWorksWithTab() {
        setMode("date");
        m_datecalc->setDifferenceMode(true);
        m_datecalc->setFromDate(QDate(2026, 3, 31));
        m_datecalc->setToDate(QDate(2026, 3, 10));
        settle();
        for (const char *name : {"key_nav", "key_datemode", "key_from", "key_to", "key_nav", "key_datemode", "key_from"}) {
            press(Qt::Key_Tab);
            QCOMPARE(focusName(), QString(name));
            QVERIFY2(ringOf(m_window->activeFocusItem()), name);
        }
        // Closed, the arrows step a day.
        press(Qt::Key_Up);
        QCOMPARE(m_datecalc->fromDate(), QDate(2026, 4, 1));
        press(Qt::Key_Down);
        press(Qt::Key_Down);
        QCOMPARE(m_datecalc->fromDate(), QDate(2026, 3, 30));
        // Open, they move in the calendar, over the ends of the month;
        // nothing is picked before Enter.
        for (const Qt::Key open : {Qt::Key_Return, Qt::Key_Space}) {
            m_datecalc->setFromDate(QDate(2026, 3, 31));
            press(open);
            QTRY_VERIFY(find("calendar_title"));
            QVERIFY(ringOf(find("day_2026_3_31")));
            press(Qt::Key_Right);
            QVERIFY(ringOf(find("day_2026_4_1")));
            QCOMPARE(need("calendar_title")->property("text").toString(), QString("April 2026"));
            press(Qt::Key_Down);
            press(Qt::Key_Left);
            QVERIFY(ringOf(find("day_2026_4_7")));
            QVERIFY(!ringOf(find("day_2026_4_1")));
            press(Qt::Key_Up);
            QVERIFY(ringOf(find("day_2026_3_31")));
            press(Qt::Key_PageUp);
            QVERIFY(ringOf(find("day_2026_2_28"))); // February has no 31st
            press(Qt::Key_PageDown, Qt::ShiftModifier);
            QVERIFY(ringOf(find("day_2027_2_28")));
            press(Qt::Key_Home);
            QVERIFY(ringOf(find("day_2027_2_1")));
            press(Qt::Key_End);
            QVERIFY(ringOf(find("day_2027_2_28")));
            QCOMPARE(m_datecalc->fromDate(), QDate(2026, 3, 31));
            press(open);
            QTRY_VERIFY(!find("calendar_title"));
            QCOMPARE(m_datecalc->fromDate(), QDate(2027, 2, 28));
            QCOMPARE(focusName(), QString("key_from"));
        }
        // Esc and Tab close it with nothing picked.
        press(Qt::Key_Return);
        QTRY_VERIFY(find("calendar_title"));
        press(Qt::Key_Right);
        press(Qt::Key_Escape);
        QTRY_VERIFY(!find("calendar_title"));
        QCOMPARE(focusName(), QString("key_from"));
        press(Qt::Key_Return);
        QTRY_VERIFY(find("calendar_title"));
        press(Qt::Key_Right);
        press(Qt::Key_Tab);
        QTRY_VERIFY(!find("calendar_title"));
        QCOMPARE(focusName(), QString("key_to"));
        QCOMPARE(m_datecalc->fromDate(), QDate(2027, 2, 28));
        // The year page: the arrows move a year or a row of four, Enter
        // shows the month of that year.
        m_datecalc->setToDate(QDate(2026, 11, 18));
        press(Qt::Key_Return);
        QTRY_VERIFY(find("calendar_title"));
        click(find("calendar_title"));
        QVERIFY(find("year_2026"));
        press(Qt::Key_Right);
        press(Qt::Key_Down);
        press(Qt::Key_Return);
        QCOMPARE(need("calendar_title")->property("text").toString(), QString("November 2031"));
        press(Qt::Key_Return);
        QTRY_VERIFY(!find("calendar_title"));
        QCOMPARE(m_datecalc->toDate(), QDate(2031, 11, 18));
        // The allowed range holds.
        m_datecalc->setToDate(QDate(9999, 12, 31));
        press(Qt::Key_Up);
        QCOMPARE(m_datecalc->toDate(), QDate(9999, 12, 31));
        press(Qt::Key_Return);
        QTRY_VERIFY(find("calendar_title"));
        press(Qt::Key_PageDown);
        press(Qt::Key_Down);
        QVERIFY(ringOf(find("day_9999_12_31")));
        press(Qt::Key_Escape);
        QTRY_VERIFY(!find("calendar_title"));
        m_datecalc->setToDate(QDate(1601, 1, 1));
        press(Qt::Key_Down);
        QCOMPARE(m_datecalc->toDate(), QDate(1601, 1, 1));

        // The other calculation, chosen by keyboard, and its stops.
        press(Qt::Key_Backtab, Qt::ShiftModifier);
        press(Qt::Key_Backtab, Qt::ShiftModifier);
        QCOMPARE(focusName(), QString("key_datemode"));
        m_datecalc->setSubtract(false);
        m_datecalc->setYears(0);
        m_datecalc->setMonths(0);
        m_datecalc->setDays(0);
        press(Qt::Key_Down);
        QVERIFY(!m_datecalc->differenceMode());
        for (const char *name : {"key_start", "key_add", "key_subtract", "key_years", "key_months", "key_days"}) {
            press(Qt::Key_Tab);
            QCOMPARE(focusName(), QString(name));
            QVERIFY2(ringOf(m_window->activeFocusItem()), name);
        }
        press(Qt::Key_Down);
        QCOMPARE(m_datecalc->days(), 1);
        press(Qt::Key_Backtab, Qt::ShiftModifier);
        press(Qt::Key_Backtab, Qt::ShiftModifier);
        press(Qt::Key_Space);
        QTRY_VERIFY(overlayBusy());
        press(Qt::Key_Down);
        press(Qt::Key_Down);
        press(Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(m_datecalc->years(), 2);
        press(Qt::Key_Backtab, Qt::ShiftModifier);
        QCOMPARE(focusName(), QString("key_subtract"));
        press(Qt::Key_Space);
        QVERIFY(m_datecalc->subtract());
        press(Qt::Key_Left);
        QVERIFY(!m_datecalc->subtract());
        QCOMPARE(focusName(), QString("key_add"));
        press(Qt::Key_Right);
        QVERIFY(m_datecalc->subtract());
        QCOMPARE(focusName(), QString("key_subtract"));
        press(Qt::Key_Backtab, Qt::ShiftModifier);
        press(Qt::Key_Return);
        QVERIFY(!m_datecalc->subtract());
        // Alt+1 still leaves, and the notepad has the keyboard.
        press(Qt::Key_1, Qt::AltModifier);
        QCOMPARE(mode(), QString("standard"));
        QCOMPARE(focusName(), QString("notepad"));
        m_datecalc->setDifferenceMode(true);
        m_datecalc->setDays(0);
        m_datecalc->setYears(0);
    }

    // Right-click on a display: Copy and Paste, the same as Ctrl+C and
    // Ctrl+V; the keyboard goes back to the calculator.
    void displayMenuCopiesAndPastes() {
        auto choose = [&](QQuickItem *on, const char *entry) {
            QVERIFY(on);
            rightClick(on);
            QTRY_VERIFY(find("displayMenuCopy"));
            QVERIFY(find("displayMenuPaste"));
            QVERIFY(need(entry)->isEnabled());
            click(find(entry));
            QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        };
        QClipboard *clipboard = QGuiApplication::clipboard();
        // Scientific.
        type("1234");
        choose(find("display"), "displayMenuCopy");
        QCOMPARE(clipboard->text(), QString("1234"));
        QCOMPARE(focusName(), QString("keyHandler"));
        clipboard->setText(" 1.234,56 ");
        choose(find("display"), "displayMenuPaste");
        QCOMPARE(display(), QString("1,234.56"));
        press(Qt::Key_Escape);
        QCOMPARE(display(), QString("0"));
        clipboard->setText("no number");
        choose(find("display"), "displayMenuPaste");
        QCOMPARE(display(), QString("0"));
        // Esc closes the menu and does not press C.
        type("7");
        rightClick(find("display"));
        QTRY_VERIFY(find("displayMenuCopy"));
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(display(), QString("7"));
        type("8");
        QCOMPARE(display(), QString("78"));

        // Converter: the field that was clicked.
        setMode("converter", Converter::Length);
        m_converter->setActiveField(0);
        m_converter->press("CE");
        setUnits("in", "cm");
        type("1234");
        choose(find("key_field0"), "displayMenuCopy");
        QCOMPARE(clipboard->text(), QString("1234"));
        choose(find("key_field1"), "displayMenuCopy");
        QCOMPARE(clipboard->text(), QString("3134.36"));
        QCOMPARE(m_converter->activeField(), 0);
        clipboard->setText("2,5");
        choose(find("key_field0"), "displayMenuPaste");
        QCOMPARE(m_converter->fromValue(), QString("2.5"));
        clipboard->setText("25.4");
        choose(find("key_field1"), "displayMenuPaste");
        QCOMPARE(m_converter->activeField(), 1);
        QCOMPARE(m_converter->toValue(), QString("25.4"));
        QCOMPARE(m_converter->fromValue(), QString("10"));
        QCOMPARE(focusName(), QString("keyHandler"));
        m_converter->setActiveField(0);

        // The notepad has a text field's menu: its Copy takes the selection,
        // its Paste inserts what Ctrl+V would.
        freshNotepad();
        type("12 + 34");
        QQuickItem *editor = find("notepad");
        const auto entry = [](const QString &text) -> QQuickItem * {
            for (QWindow *window : QGuiApplication::allWindows()) {
                auto *quick = qobject_cast<QQuickWindow *>(window);
                if (!quick || !quick->isVisible())
                    continue;
                QList<QQuickItem *> items;
                collect(quick->contentItem(), items);
                for (QQuickItem *item : items)
                    if (item->isVisible() && item->inherits("QQuickMenuItem") && item->property("text").toString() == text)
                        return item;
            }
            return nullptr;
        };
        const auto chooseIn = [&](const QString &text) {
            rightClick(editor);
            QTRY_VERIFY(entry(text));
            QVERIFY(entry(text)->isEnabled());
            QQuickItem *item = entry(text);
            const QPointF centre = item->mapToScene(QPointF(item->width() / 2, item->height() / 2));
            QTest::mouseClick(item->window(), Qt::LeftButton, Qt::NoModifier, centre.toPoint());
            QTRY_VERIFY(!entry(text));
            settle();
        };
        QMetaObject::invokeMethod(editor, "select", Q_ARG(int, 5), Q_ARG(int, 7));
        chooseIn("Copy");
        QCOMPARE(clipboard->text(), QString("34"));
        QCOMPARE(notepadText(), QString("12 + 34"));
        m_window->requestActivate(); // offscreen no window manager does it
        QTRY_COMPARE(focusName(), QString("notepad"));
        QMetaObject::invokeMethod(editor, "select", Q_ARG(int, 5), Q_ARG(int, 7));
        clipboard->setText("8 kg");
        chooseIn("Paste");
        QCOMPARE(notepadText(), QString("12 + 8 kg"));
        m_window->requestActivate(); // offscreen no window manager does it
        QTRY_COMPARE(focusName(), QString("notepad"));
        QTRY_VERIFY(m_window->isActive());
        type("x");
        QCOMPARE(notepadText(), QString("12 + 8 kgx"));
        clickKey("C");
        clipboard->clear();
    }

    // "Keep on top" in the navigation pane: off at first, one command per
    // click on Hyprland, disabled with the reason where it cannot work.
    void keepOnTopToggle() {
        resize(400, 1100);
        m_commands.clear();
        QVERIFY(!m_keepOnTop->on());
        clickKey("nav");
        QTRY_VERIFY(find("nav_ontop"));
        QTRY_VERIFY(need("nav_ontop")->mapToScene(QPointF(0, 0)).x() >= 0);
        QCOMPARE(need("nav_ontop")->property("text").toString(), QString("Keep on top"));
        QCOMPARE(need("ontopState")->property("text").toString(), QString("Off"));
        click(find("nav_ontop"));
        QVERIFY(m_keepOnTop->on());
        QCOMPARE(need("ontopState")->property("text").toString(), QString("On"));
        QCOMPARE(m_commands.size(), 1);
        QCOMPARE(m_commands[0].value(0), QString("hyprctl"));
        click(find("nav_ontop"));
        QVERIFY(!m_keepOnTop->on());
        QCOMPARE(m_commands.size(), 2);
        QVERIFY(m_commands[0] != m_commands[1]);
        // Where it cannot work.
        m_keepOnTop->setBackend(KeepOnTop::None);
        settle();
        QQuickItem *entry = find("nav_ontop");
        QVERIFY(entry && !entry->isEnabled());
        QVERIFY(!find("ontopState"));
        click(entry);
        QVERIFY(!m_keepOnTop->on());
        QCOMPARE(m_commands.size(), 2);
        const QPoint centre = entry->mapToScene(QPointF(entry->width() / 2, entry->height() / 2)).toPoint();
        QTest::mouseMove(m_window, centre + QPoint(0, 2));
        QTest::mouseMove(m_window, centre);
        QVERIFY(!m_keepOnTop->unavailableReason().isEmpty());
        const auto tipShown = [&] {
            for (QQuickItem *item : allItems())
                if (item->isVisible() && item->property("text").toString() == m_keepOnTop->unavailableReason())
                    return true;
            return false;
        };
        QTRY_VERIFY(tipShown());
        QTest::mouseMove(m_window, QPoint(399, 1099));
        QTRY_VERIFY(!tipShown());
        m_keepOnTop->setBackend(KeepOnTop::Hyprland);
        closePopups();
        resize(400, 640);
    }

    // Review F-011, FEAT-001: when a choice cannot be saved, the notepad
    // says so itself, and so do the AI settings, in words that fit any
    // choice; the next save that works takes the notice away.
    void unsavedSettingsAreSaidInTheNotepad() {
        setMode("standard");
        QQuickItem *notice = nullptr;
        for (QQuickItem *item : allItems())
            if (item->objectName() == QLatin1String("notepadNotSaved"))
                notice = item;
        QVERIFY(notice);
        QVERIFY(!notice->isVisible());
        const bool before = m_notepad->aiEnabled();
        {
            // No file may grow: writing settings.json fails.
            const auto handler = std::signal(SIGXFSZ, SIG_IGN);
            rlimit limit {};
            QVERIFY(getrlimit(RLIMIT_FSIZE, &limit) == 0);
            const rlimit old = limit;
            limit.rlim_cur = 0;
            QVERIFY(setrlimit(RLIMIT_FSIZE, &limit) == 0);
            m_notepad->setAiEnabled(!before);
            QVERIFY(setrlimit(RLIMIT_FSIZE, &old) == 0);
            std::signal(SIGXFSZ, handler);
        }
        // The warning that comes with it is expected.
        QVERIFY(!s_warnings.isEmpty() && s_warnings.last().contains("cannot save"));
        s_warnings.clear();
        QVERIFY(!m_notepad->settingsSaved());
        QTRY_VERIFY(notice->isVisible());
        QCOMPARE(notice->property("text").toString(),
                 QString("The settings could not be saved: after a restart your choices may be as they were before."));
        // Visible and within the window at the smallest size.
        resize(320, 500);
        settle();
        QVERIFY(notice->isVisible());
        const QPointF corner = notice->mapToScene(QPointF(notice->width(), notice->height()));
        QVERIFY2(corner.x() <= 320 && corner.y() <= 500, qPrintable(QString("%1,%2").arg(corner.x()).arg(corner.y())));
        resize(400, 640);
        m_notepad->setAiEnabled(before);
        QVERIFY(m_notepad->settingsSaved());
        QTRY_VERIFY(!notice->isVisible());
        // The same through "Always" in the notepad, the way a user gets there.
        m_notepad->setText("1,234 + 1");
        {
            const auto handler = std::signal(SIGXFSZ, SIG_IGN);
            rlimit limit {};
            QVERIFY(getrlimit(RLIMIT_FSIZE, &limit) == 0);
            const rlimit old = limit;
            limit.rlim_cur = 0;
            QVERIFY(setrlimit(RLIMIT_FSIZE, &limit) == 0);
            m_notepad->answer(0, "comma3", "thousands", true);
            QVERIFY(setrlimit(RLIMIT_FSIZE, &old) == 0);
            std::signal(SIGXFSZ, handler);
        }
        QVERIFY(!s_warnings.isEmpty() && s_warnings.last().contains("cannot save"));
        s_warnings.clear();
        QTRY_VERIFY(notice->isVisible());
        m_notepad->forget("comma3");
        QVERIFY(m_notepad->settingsSaved());
        QTRY_VERIFY(!notice->isVisible());
        m_notepad->setText("");
    }

    // Review FEAT-002: opening the menu takes over what Hyprland says about
    // calc's window, which a shortcut may have pinned or unpinned; a window
    // that is not found or no answer changes nothing.
    void keepOnTopFollowsHyprland() {
        resize(400, 1100);
        m_commands.clear();
        m_hyprReads.clear();
        QVERIFY(!m_keepOnTop->on());
        const qint64 pid = QCoreApplication::applicationPid();
        auto clients = [](qint64 windowPid, bool pinned) {
            return QStringLiteral(R"([{"pid": 1, "pinned": true}, {"pid": %1, "pinned": %2}])")
                .arg(windowPid)
                .arg(pinned ? "true" : "false")
                .toUtf8();
        };
        m_hyprClients = clients(pid, true);
        clickKey("nav");
        QTRY_VERIFY(find("ontopState"));
        QCOMPARE(m_hyprReads.size(), 1);
        QCOMPARE(m_hyprReads[0], (QStringList{"hyprctl", "clients", "-j"}));
        QVERIFY(m_keepOnTop->on());
        QCOMPARE(need("ontopState")->property("text").toString(), QString("On"));
        // Only asked: nothing was dispatched.
        QVERIFY(m_commands.isEmpty());
        closePopups();
        // Unpinned by a shortcut: the next click pins it again.
        m_hyprClients = clients(pid, false);
        clickKey("nav");
        QTRY_VERIFY(find("ontopState"));
        QVERIFY(!m_keepOnTop->on());
        click(find("nav_ontop"));
        QVERIFY(m_keepOnTop->on());
        QCOMPARE(m_commands.size(), 1);
        closePopups();
        // Another program's window, garbage and no answer change nothing.
        for (const QByteArray &answer : {clients(pid + 1, false), QByteArray("not json"), QByteArray()}) {
            m_hyprClients = answer;
            m_keepOnTop->refresh();
            QVERIFY(m_keepOnTop->on());
        }
        // Not on Hyprland it does not ask.
        const qsizetype asked = m_hyprReads.size();
        m_keepOnTop->setBackend(KeepOnTop::None);
        m_keepOnTop->refresh();
        QCOMPARE(m_hyprReads.size(), asked);
        m_keepOnTop->setBackend(KeepOnTop::Hyprland);
        m_keepOnTop->setOn(false);
        m_hyprClients.clear();
        m_commands.clear();
        resize(400, 640);
    }

    // The same without a window: a fake hyprctl on PATH notes what it is
    // asked for; X11 gets the window flag.
    void keepOnTopBackends() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString log = dir.filePath("log");
        const QByteArray path = qgetenv("PATH");
        const bool hadSignature = qEnvironmentVariableIsSet("HYPRLAND_INSTANCE_SIGNATURE");
        const QByteArray signature = qgetenv("HYPRLAND_INSTANCE_SIGNATURE");
        auto restore = qScopeGuard([&] {
            qputenv("PATH", path);
            if (hadSignature)
                qputenv("HYPRLAND_INSTANCE_SIGNATURE", signature);
            else
                qunsetenv("HYPRLAND_INSTANCE_SIGNATURE");
        });
        qputenv("PATH", dir.path().toUtf8());
        qputenv("HYPRLAND_INSTANCE_SIGNATURE", "test");
        // Without hyprctl it is not offered.
        QCOMPARE(KeepOnTop::detect(), KeepOnTop::None);
        QVERIFY(!KeepOnTop().available());
        writeFile(dir.filePath("hyprctl"),
                  "#!/bin/sh\nprintf '%s\\n' \"$*\" >> '" + log.toUtf8() + "'\n");
        QVERIFY(QFile::setPermissions(dir.filePath("hyprctl"),
                                      QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        QCOMPARE(KeepOnTop::detect(), KeepOnTop::Hyprland);
        // A signature that is set but empty is no Hyprland (as for the theme).
        qputenv("HYPRLAND_INSTANCE_SIGNATURE", "");
        QVERIFY(KeepOnTop::detect() != KeepOnTop::Hyprland);
        qputenv("HYPRLAND_INSTANCE_SIGNATURE", "test");
        const auto lines = [&] {
            QFile file(log);
            return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()).split('\n', Qt::SkipEmptyParts)
                                                  : QStringList();
        };
        const QString pid = QString("pid:%1").arg(QCoreApplication::applicationPid());
        KeepOnTop hyprland;
        QSignalSpy changed(&hyprland, &KeepOnTop::onChanged);
        QVERIFY(hyprland.available());
        QVERIFY(!hyprland.on());
        hyprland.setOn(false);
        hyprland.setOn(true);
        hyprland.setOn(true);
        QTRY_COMPARE(lines().size(), 1);
        // Floating first, since only a floating window can be pinned, in
        // both of Hyprland's languages (hyprland.lua and hyprland.conf).
        QCOMPARE(lines().at(0),
                 QString("--batch dispatch hl.dsp.window.float({ action = \"on\", window = \"%1\" }) ; "
                         "dispatch hl.dsp.window.pin({ action = \"on\", window = \"%1\" }) ; "
                         "dispatch setfloating %1 ; dispatch pin %1").arg(pid));
        hyprland.setOn(false);
        QTRY_COMPARE(lines().size(), 2);
        QCOMPARE(lines().at(1),
                 QString("--batch dispatch hl.dsp.window.pin({ action = \"off\", window = \"%1\" }) ; "
                         "dispatch pin %1").arg(pid));
        QVERIFY(!hyprland.on());
        QCOMPARE(changed.count(), 2);
        // Review 0.8.1 F-005: the real reader asks the fake hyprctl what is
        // pinned; an error exit or garbage changes nothing, and asking
        // dispatches nothing.
        const QString answer = dir.filePath("answer"), code = dir.filePath("code");
        writeFile(dir.filePath("hyprctl"),
                  "#!/bin/sh\nif [ \"$1\" = clients ]; then /usr/bin/cat '" + answer.toUtf8() + "'; exit $(/usr/bin/cat '" + code.toUtf8()
                      + "'); fi\nprintf '%s\\n' \"$*\" >> '" + log.toUtf8() + "'\n");
        writeFile(answer, QString(R"([{"pid": %1, "pinned": true}])").arg(QCoreApplication::applicationPid()).toUtf8());
        writeFile(code, "1");
        hyprland.refresh();
        QVERIFY(!hyprland.on());
        writeFile(code, "0");
        hyprland.refresh();
        QVERIFY(hyprland.on());
        QCOMPARE(changed.count(), 3);
        writeFile(answer, "garbage");
        hyprland.refresh();
        QVERIFY(hyprland.on());
        QCOMPARE(lines().size(), 2);
        writeFile(answer, QString(R"([{"pid": %1, "pinned": false}])").arg(QCoreApplication::applicationPid()).toUtf8());
        hyprland.refresh();
        QVERIFY(!hyprland.on());
        // A command that cannot be started leaves it off.
        hyprland.setRunner([](const QString &, const QStringList &) { return false; });
        hyprland.setOn(true);
        QVERIFY(!hyprland.on());
        QVERIFY(!s_warnings.isEmpty() && s_warnings.last().contains("keep on top"));
        s_warnings.clear();

        // X11.
        qunsetenv("HYPRLAND_INSTANCE_SIGNATURE");
        QCOMPARE(KeepOnTop::detect(), KeepOnTop::None); // offscreen is neither
        QWindow window;
        KeepOnTop x11;
        x11.setBackend(KeepOnTop::X11);
        x11.setWindow(&window);
        x11.setOn(true);
        QVERIFY(window.flags() & Qt::WindowStaysOnTopHint);
        x11.setOn(false);
        QVERIFY(!(window.flags() & Qt::WindowStaysOnTopHint));
        // Nowhere else.
        KeepOnTop none;
        none.setBackend(KeepOnTop::None);
        none.setOn(true);
        QVERIFY(!none.on());
        QCOMPARE(lines().size(), 2);
    }

    // Writes PNGs of the window in every mode for a human to look at, only
    // when asked to: CALC_RENDER_DIR=<dir> bin/test. Made-up numbers, the
    // test theme.
    void renderForReview() {
        const QString directory = qEnvironmentVariable("CALC_RENDER_DIR");
        if (directory.isEmpty())
            QSKIP("set CALC_RENDER_DIR to write renders");
        QVERIFY(QDir().mkpath(directory));
        auto save = [&](const QString &name) {
            settle();
            QTest::qWait(100);
            const QImage image = m_window->grabWindow();
            QVERIFY(!image.isNull());
            QVERIFY(image.save(directory + "/" + name + ".png"));
        };
        m_calc->clearHistory();
        m_calc->memoryAction("MC", -1);

        resize(760, 640);
        type("1250*12=");
        type("15000-1234.5=");
        m_calc->memoryAction("MS", -1);
        setMode("standard");
        if (!notepadText().isEmpty())
            clickKey("C");
        for (const char *line : {"Miete = 850", "Nebenkosten = 120", "(Miete + Nebenkosten) * 12", "",
                                 "5 kg in lb", "19 % von 340", "Wurzel aus 2", "3 Stunden in Minuten",
                                 "Einkauf", "Brot 3", "100 km/h * 2,5 h"}) {
            if (!notepadText().isEmpty() || QByteArray(line).isEmpty())
                press(Qt::Key_Return);
            type(line);
        }
        save("standard");
        resize(400, 640);
        save("standard-narrow");
        press(Qt::Key_Return);
        type("1,000 + 1");
        save("standard-question");
        clickKey("C");
        for (const char *line : {"Miete = 850 €", "Miete × 12 in Dollar", "100 Franken in Euro", "1 Bitcoin in Euro",
                                 "10 AFN in KWD", "100 DEM in €", "5 € + 2,50 $", "5 € × 3 $"}) {
            if (!notepadText().isEmpty())
                press(Qt::Key_Return);
            type(line);
        }
        press(Qt::Key_Up);
        press(Qt::Key_Up);
        press(Qt::Key_Up);
        press(Qt::Key_Up);
        press(Qt::Key_Up);
        press(Qt::Key_Up);
        resize(760, 640);
        save("standard-currencies");
        resize(400, 640);
        save("standard-currencies-narrow");
        clickKey("C");
        setMode("converter", Converter::Currency);
        save("converter-currency");
        {
            QQuickItem *picker = find("key_unit1");
            QObject *popup = picker->property("popup").value<QObject *>();
            QMetaObject::invokeMethod(popup, "open");
            QTest::qWait(1500); // past every opening animation
            save("converter-currency-list");
            QMetaObject::invokeMethod(popup, "close");
        }
        setMode("standard");

        resize(420, 680);
        setMode("scientific");
        type("(2+3)*4^2");
        save("scientific");

        resize(440, 700);
        setMode("programmer");
        m_programmer->press("HEX");
        type("1F4A");
        save("programmer");

        resize(400, 640);
        setMode("converter", Converter::Length);
        m_converter->setActiveField(0);
        m_converter->press("CE");
        type("12");
        save("converter");

        setMode("date");
        m_datecalc->setFromDate(QDate(2026, 3, 1));
        m_datecalc->setToDate(QDate(2027, 5, 18));
        save("date");

        // Simple: the 6 × 4 pad, and with history and memory beside it.
        setMode("simple");
        m_calc->press("C");
        type("86+7*3");
        save("simple");
        resize(760, 640);
        save("simple-wide");
        m_calc->press("C");

        // Finance: a loan with its plan year by year.
        resize(400, 640);
        setMode("finance");
        m_finance->clear();
        m_finance->setCalculation(Finance::Loan);
        m_finance->setInput("loan.amount", "250000");
        m_finance->setInput("loan.rate", "3.5");
        m_finance->setInput("loan.years", "10");
        save("finance");
        resize(760, 900);
        save("finance-wide");
        m_finance->clear();
        resize(400, 640);

        resize(320, 500);
        setMode("programmer");
        m_programmer->press("C");
        m_programmer->press("HEX");
        type("FFFFFFFFFFFFFFFF");
        m_programmer->press("BIN");
        save("programmer-bin-narrow");
        m_programmer->press("C");
        m_programmer->press("DEC");

        setMode("date");
        m_datecalc->setDifferenceMode(false);
        m_datecalc->setYears(12);
        m_datecalc->setMonths(7);
        m_datecalc->setDays(365);
        save("date-add-narrow");
        m_datecalc->setYears(0);
        m_datecalc->setMonths(0);
        m_datecalc->setDays(0);
        m_datecalc->setDifferenceMode(true);

        setMode("standard");
        m_calc->press("C");
        type("98765.4321");
        save("standard-narrow");
        m_calc->press("C");

        // The AI fallback, with a stand-in for OpenRouter (no network).
        {
            FakeServer server(200, completion(R"({"understood": true, "expression": "N2 EUR * N1%"})"));
            AiClient client(server.url());
            m_notepad->setKeyStore([] { return QString("k"); }, [](const QString &) { return true; });
            // The notepad lives for the whole run and keeps a plain pointer: let
            // go of this test's client also when a check below fails.
            auto detach = qScopeGuard([&] {
                m_notepad->setAi(nullptr);
                QFile::remove(m_notepad->aiCachePath());
            });
            m_notepad->setAi(&client);
            resize(760, 640);
            setMode("standard");
            clickKey("C");
            type("Miete = 850");
            press(Qt::Key_Return);
            type("19 Prozent Mehrwertsteuer auf 240 Euro");
            press(Qt::Key_Escape); // a suggestion for "Euro" would take the Enter
            press(Qt::Key_Return);
            QTRY_VERIFY(m_notepad->lines().value(1).toMap().value("ai").toBool());
            type("Kaffee mit Hanna");
            press(Qt::Key_Up);
            save("standard-ai");
            // The cursor on an empty line: every AI line still says what happened (G91, G92).
            server.setReplies({{200, completion(R"({"understood": false, "expression": ""})"), 0, {}}});
            press(Qt::Key_Down);
            press(Qt::Key_End);
            press(Qt::Key_Return);
            type("morgen Zahnarzt um 14 Uhr");
            press(Qt::Key_Return);
            type("Rechnung A4711 über 50 Euro");
            press(Qt::Key_Escape);
            press(Qt::Key_Return);
            QTRY_VERIFY(m_notepad->lines().value(3).toMap().value("aiNote").toString() == QString("AI: no calculation"));
            QVERIFY(need("aiNote_1")->isVisible());
            QVERIFY(need("aiNote_3")->isVisible());
            QVERIFY(need("aiNote_4")->isVisible());
            QCOMPARE(need("aiNote_4")->property("text").toString(), QString("not sent to the AI"));
            save("standard-ai-notes");
            resize(420, 640);
            save("standard-ai-notes-narrow");
            resize(760, 640);
            QObject *dialog = root()->findChild<QObject *>("aiSettings");
            QMetaObject::invokeMethod(dialog, "open");
            QTRY_VERIFY(find("aiKeyField"));
            save("ai-settings");
            QMetaObject::invokeMethod(dialog, "close");
            clickKey("C");
            m_notepad->setAi(nullptr);
            QFile::remove(m_notepad->aiCachePath());
        }

        // The Pfund question and remembered answers, narrow and default.
        closePopups();
        QFile::remove(m_notepad->settingsPath());
        for (const QString &key : m_notepad->rememberedKeys())
            m_notepad->forget(key);
        for (const int width : {320, 400}) {
            resize(width, width == 320 ? 500 : 640);
            setMode("standard");
            clickKey("C");
            type("Miete = 850");
            press(Qt::Key_Return);
            type(qPrintable(QString("%1 Pfund in Euro").arg(width + 1)));
            save(QString("standard-pfund-%1").arg(width));
        }
        for (const int width : {320, 400}) {
            resize(width, width == 320 ? 500 : 640);
            clickKey("C");
            type("1.500 kg");
            m_notepad->answer(0, "dot3", "thousands", true);
            press(Qt::Key_Return);
            type("10 Pfund in kg");
            m_notepad->answer(1, "pfund", "lb", true);
            press(Qt::Key_Return);
            type("1.500 kg in Pfund");
            save(QString("standard-remembered-%1").arg(width));
            for (const QString &key : m_notepad->rememberedKeys())
                m_notepad->forget(key);
        }
        QFile::remove(m_notepad->settingsPath());
        clickKey("C");

        // The shortcut list at the smallest size, top and end.
        QCoreApplication::setApplicationVersion("0.0.0");
        resize(320, 500);
        setMode("scientific");
        press(Qt::Key_F1);
        QTRY_VERIFY(find("helpContent"));
        save("help-narrow");
        QQuickItem *content = find("helpContent");
        content->setProperty("contentY", content->property("contentHeight").toReal() - content->height());
        save("help-narrow-end");
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCoreApplication::setApplicationVersion(QString());

        // History with the delete button under the mouse, and its menu.
        resize(760, 640);
        m_calc->clearHistory();
        type("5+3=");
        type("2*4=");
        clickKey("tabhistory");
        QQuickItem *entry = find("history_1");
        const QPoint centre = entry->mapToScene(QPointF(entry->width() / 2, entry->height() / 2)).toPoint();
        QTest::mouseMove(m_window, centre);
        save("history-hover");
        QTest::mouseClick(m_window, Qt::RightButton, Qt::NoModifier, centre);
        QTRY_VERIFY(find("historyMenuDelete"));
        save("history-menu");
        press(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        m_calc->clearHistory();
        resize(400, 640);
    }
};

CALC_TEST(UiTests)
#include "test_ui.moc"
