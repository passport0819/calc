#include <QtTest>

#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTemporaryDir>

#include "calcengine.h"
#include "converter.h"
#include "datecalc.h"
#include "finance.h"
#include "keepontop.h"
#include "notepad.h"
#include "programmer.h"
#include "session.h"
#include "testregistry.h"
#include "theme.h"
#include "translator.h"

// Gates G179 to G183: Simple mode (immediate execution on the 6 × 4 keypad)
// in the real QML window, offscreen, driven by clicks and key presses. A
// window of its own, with the session saying calc was closed in Simple, so
// UiTests stays as it is; the helpers are copied from tests/test_ui.cpp. It
// must run after UiTests (see initTestCase), hence the file name. Every QML
// warning fails the test that caused it.
class SimpleUiTests : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;
    Theme *m_theme = nullptr;
    Translator *m_translator = nullptr;
    CalcEngine *m_calc = nullptr;
    ProgrammerEngine *m_programmer = nullptr;
    Converter *m_converter = nullptr;
    DateCalc *m_datecalc = nullptr;
    Finance *m_finance = nullptr;
    Session *m_session = nullptr;
    Notepad *m_notepad = nullptr;
    KeepOnTop *m_keepOnTop = nullptr;
    QString m_startMode;
    bool m_startScientific = true;
    QQmlApplicationEngine *m_engine = nullptr;
    QQuickWindow *m_window = nullptr;

    static inline QStringList s_warnings;
    static inline QtMessageHandler s_previous = nullptr;

    static void messageHandler(QtMsgType type, const QMessageLogContext &context, const QString &message) {
        if (type == QtWarningMsg || type == QtCriticalMsg || type == QtFatalMsg)
            s_warnings << message;
        if (s_previous)
            s_previous(type, context, message);
    }

    static void writeFile(const QString &path, const QByteArray &data) {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write(data);
    }

    void settle() {
        for (int i = 0; i < 3; ++i) {
            QCoreApplication::processEvents();
            QTest::qWait(15);
        }
    }

    QObject *root() const { return m_engine->rootObjects().constFirst(); }

    static void collect(QQuickItem *item, QList<QQuickItem *> &out) {
        out << item;
        const auto children = item->childItems();
        for (QQuickItem *child : children)
            collect(child, out);
    }

    QList<QQuickItem *> allItems() const {
        QList<QQuickItem *> items;
        collect(m_window->contentItem(), items);
        return items;
    }

    QQuickItem *find(const QString &name) const {
        for (QQuickItem *item : allItems())
            if (item->objectName() == name && item->isVisible())
                return item;
        return nullptr;
    }

    QString textOf(const QString &name) const {
        QQuickItem *item = find(name);
        return item ? item->property("text").toString() : QStringLiteral("<no %1>").arg(name);
    }

    QString display() const { return textOf("display"); }

    void click(QQuickItem *item) {
        QVERIFY(item);
        const QPointF centre = item->mapToScene(QPointF(item->width() / 2, item->height() / 2));
        QTest::mouseClick(m_window, Qt::LeftButton, Qt::NoModifier, centre.toPoint());
        settle();
    }

    void rightClick(QQuickItem *item) {
        QVERIFY(item);
        const QPointF centre = item->mapToScene(QPointF(item->width() / 2, item->height() / 2));
        QTest::mouseClick(m_window, Qt::RightButton, Qt::NoModifier, centre.toPoint());
        settle();
    }

    void clickKey(const QString &command) {
        QQuickItem *key = find("key_" + command);
        QVERIFY2(key, qPrintable("no visible key " + command));
        QVERIFY2(key->isEnabled(), qPrintable("key " + command + " is disabled"));
        click(key);
    }

    void clickKeys(const QStringList &commands) {
        for (const QString &command : commands)
            clickKey(command);
    }

    void press(Qt::Key key, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        QTest::keyClick(m_window, key, modifiers);
        settle();
    }

    void type(const char *text) {
        for (const QChar c : QString::fromUtf8(text))
            QTest::keyClick(m_window, char(c.unicode()));
        settle();
    }

    void setMode(const QString &mode) {
        QMetaObject::invokeMethod(root(), "setMode", Q_ARG(QVariant, mode), Q_ARG(QVariant, QVariant()));
        settle();
    }

    QString mode() const { return root()->property("mode").toString(); }

    void resize(int width, int height) {
        m_window->resize(width, height);
        QTRY_COMPARE(m_window->width(), width);
        QTRY_COMPARE(m_window->height(), height);
        settle();
    }

    QString focusName() const {
        return m_window->activeFocusItem() ? m_window->activeFocusItem()->objectName() : QStringLiteral("<none>");
    }

    static QQuickItem *layerOf(QQuickItem *item) {
        for (QQuickItem *p = item; p && p->parentItem(); p = p->parentItem())
            if (QByteArray(p->parentItem()->metaObject()->className()).contains("Overlay"))
                return p;
        return nullptr;
    }

    bool overlayBusy() const {
        for (QQuickItem *item : allItems())
            if (item->parentItem() && QByteArray(item->parentItem()->metaObject()->className()).contains("Overlay")
                && item->isVisible())
                return true;
        return false;
    }

    void closePopups() {
        for (int i = 0; i < 5; ++i)
            QMetaObject::invokeMethod(root(), "closeTopPopup");
        QTRY_VERIFY(!overlayBusy());
        settle();
    }

    // Every visible key lies inside the window, has room for its label, and
    // no two keys of one layer overlap; the number fits its box.
    void checkGeometry(const QString &label) {
        settle();
        const QRectF window(0, 0, m_window->width(), m_window->height());
        QList<QQuickItem *> keys;
        QList<QRectF> rects;
        for (QQuickItem *item : allItems()) {
            const QString name = item->objectName();
            if (item->isVisible() && name.startsWith("key_")) {
                const QRectF r = item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
                QVERIFY2(r.width() >= 8 && r.height() >= 8,
                         qPrintable(QString("%1: %2 collapsed (%3x%4)").arg(label, name).arg(r.width()).arg(r.height())));
                QVERIFY2(window.adjusted(-0.5, -0.5, 0.5, 0.5).contains(r),
                         qPrintable(QString("%1: %2 outside the window: %3,%4 %5x%6").arg(label, name)
                                        .arg(r.x()).arg(r.y()).arg(r.width()).arg(r.height())));
                for (QQuickItem *child : item->childItems()) {
                    if (child->objectName() == "keylabel" && child->isVisible()) {
                        const qreal painted = child->property("paintedWidth").toReal();
                        QVERIFY2(painted <= child->width() + 1,
                                 qPrintable(QString("%1: label of %2 clipped (%3 > %4)").arg(label, name)
                                                .arg(painted).arg(child->width())));
                    }
                }
                keys << item;
                rects << r;
            }
            if (item->isVisible() && (name == "display" || name == "expression")) {
                const QRectF r = item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
                QVERIFY2(r.left() >= -0.5 && r.right() <= window.right() + 0.5,
                         qPrintable(QString("%1: %2 outside the window").arg(label, name)));
                if (name == "display")
                    QVERIFY2(item->property("paintedWidth").toReal() <= item->width() + 0.5,
                             qPrintable(QString("%1: the number '%2' is wider than its box").arg(label,
                                            item->property("text").toString())));
            }
        }
        QVERIFY2(keys.size() >= 24, qPrintable(label + ": too few keys found"));
        for (int i = 0; i < keys.size(); ++i) {
            for (int j = i + 1; j < keys.size(); ++j) {
                if (keys[i]->isAncestorOf(keys[j]) || keys[j]->isAncestorOf(keys[i]))
                    continue;
                if (layerOf(keys[i]) != layerOf(keys[j]))
                    continue;
                const QRectF overlap = rects[i].intersected(rects[j]);
                QVERIFY2(overlap.width() < 0.5 || overlap.height() < 0.5,
                         qPrintable(QString("%1: %2 overlaps %3").arg(label, keys[i]->objectName(),
                                                                      keys[j]->objectName())));
            }
        }
    }

    // The 24 keys of the pad, row by row as Windows's Standard mode has them.
    static QStringList padKeys() {
        return {"%", "CE", "C", "back", "inverse", "square", "sqrt", "/", "7", "8", "9", "*",
                "4", "5", "6", "-", "1", "2", "3", "+", "negate", "0", ".", "="};
    }

private slots:
    void initTestCase() {
        QVERIFY(m_dir.isValid());
        QVERIFY(QDir(m_dir.path()).mkpath("theme/theme"));
        QVERIFY(QDir(m_dir.path()).mkpath("rates"));
        QVERIFY(QDir(m_dir.path()).mkpath("state"));
        writeFile(m_dir.filePath("theme/theme/colors.toml"),
                  "mode = \"dark\"\naccent = \"#7aa2f7\"\nbackground = \"#101014\"\nlighter_background = \"#1c1c22\"\n"
                  "foreground = \"#e8e8ec\"\nmuted = \"#8a8a94\"\nselection = \"#2a2a33\"\nred = \"#e06c75\"\n");
        writeFile(m_dir.filePath("theme/theme/shell.toml"),
                  "[controls]\nnormal-color = \"#ffffff\"\nnormal-fill-alpha = 0.04\nnormal-border = \"#ffffff\"\n"
                  "normal-border-width = 1\nnormal-border-alpha = 0.4\nhover-cursor-fill-alpha = 0.08\n"
                  "hover-cursor-border-alpha = 0.6\npressed-fill-alpha = 0.22\nselected-fill-alpha = 0.18\n"
                  "[font]\nbase-size = 12\n");
        QJsonObject rates{{"USD", 1.08}, {"CHF", 0.94}};
        QJsonObject cache{{"amount", 1.0}, {"base", "EUR"}, {"date", "2026-11-11"}, {"rates", rates},
                          {"fetched", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)}};
        writeFile(m_dir.filePath("rates/rates.json"), QJsonDocument(cache).toJson());
        QJsonObject market{{"date", "2026-11-12"}, {"eur", QJsonObject{{"btc", 0.0000162}}},
                           {"fetched", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)}};
        writeFile(m_dir.filePath("rates/rates-market.json"), QJsonDocument(market).toJson());
        // Calc was last closed in Simple.
        writeFile(m_dir.filePath("state/session.json"), R"({"version": 1, "mode": "simple"})");

        s_warnings.clear();
        s_previous = qInstallMessageHandler(messageHandler);

        // The style may be set only before the first window of the process
        // loads (UiTests, which runs first, sets it); this file is named so
        // that it links, and so runs, after tests/test_ui.cpp.
        if (QQuickStyle::name() != QLatin1String("Material"))
            QQuickStyle::setStyle("Material");
        m_translator = new Translator(m_dir.filePath("language"), ":/i18n");
        QCoreApplication::installTranslator(m_translator);
        m_theme = new Theme(m_dir.filePath("theme"));
        m_calc = new CalcEngine;
        m_programmer = new ProgrammerEngine;
        m_converter = new Converter(m_dir.filePath("rates"), QUrl::fromLocalFile(m_dir.filePath("rates/none.json")),
                                    QUrl::fromLocalFile(m_dir.filePath("rates/none-market.json")), QString());
        m_datecalc = new DateCalc;
        m_finance = new Finance;
        m_notepad = new Notepad(m_dir.filePath("config/settings.json"));
        m_notepad->setCalculator(m_calc);
        m_session = new Session(m_calc, m_programmer, m_converter, m_dir.filePath("state"));
        m_session->attachNotepad(m_notepad);
        m_keepOnTop = new KeepOnTop;
        m_keepOnTop->setBackend(KeepOnTop::Hyprland);
        m_keepOnTop->setRunner([](const QString &, const QStringList &) { return true; });
        m_keepOnTop->setReader([](const QString &, const QStringList &) { return QByteArray(); });

        m_engine = new QQmlApplicationEngine;
        QQmlContext *context = m_engine->rootContext();
        context->setContextProperty("translator", m_translator);
        context->setContextProperty("theme", m_theme);
        context->setContextProperty("calc", m_calc);
        context->setContextProperty("programmer", m_programmer);
        context->setContextProperty("converter", m_converter);
        context->setContextProperty("datecalc", m_datecalc);
        context->setContextProperty("finance", m_finance);
        context->setContextProperty("session", m_session);
        context->setContextProperty("notepad", m_notepad);
        context->setContextProperty("keepOnTop", m_keepOnTop);
        m_engine->load(QUrl("qrc:/Main.qml"));
        QVERIFY(!m_engine->rootObjects().isEmpty());
        m_startMode = mode();
        m_startScientific = m_calc->scientific();
        m_window = qobject_cast<QQuickWindow *>(m_engine->rootObjects().constFirst());
        QVERIFY(m_window);
        m_window->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_window));
        m_window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(m_window));
        settle();
        QVERIFY2(s_warnings.isEmpty(), qPrintable(s_warnings.join('\n')));
    }

    void cleanupTestCase() {
        delete m_engine;
        m_engine = nullptr;
        QCoreApplication::processEvents();
        delete m_session;
        delete m_keepOnTop;
        delete m_notepad;
        delete m_finance;
        delete m_datecalc;
        delete m_converter;
        delete m_programmer;
        delete m_calc;
        delete m_theme;
        QCoreApplication::removeTranslator(m_translator);
        delete m_translator;
        qInstallMessageHandler(s_previous);
    }

    // Every test starts in a narrow Simple window with a cleared display,
    // an empty memory and an empty history.
    void init() {
        s_warnings.clear();
        closePopups();
        resize(400, 640);
        setMode("simple");
        m_calc->press("C");
        m_calc->memoryAction("MC", -1);
        m_calc->clearHistory();
        settle();
    }

    void cleanup() {
        settle();
        QVERIFY2(s_warnings.isEmpty(), qPrintable("QML warnings:\n" + s_warnings.join('\n')));
    }

    // G179: the session said Simple, so calc opened there, with the engine
    // executing at once; switching writes the mode back.
    void opensInSavedSimpleMode() {
        QCOMPARE(m_startMode, QString("simple"));
        QVERIFY(!m_startScientific);
        QCOMPARE(mode(), QString("simple"));
        QCOMPARE(textOf("modeTitle"), QString("Simple"));
        QVERIFY(find("key_%"));
        QCOMPARE(focusName(), QString("keyHandler"));
        setMode("programmer");
        QCOMPARE(m_session->mode(), QString("programmer"));
        setMode("simple");
        QCOMPARE(m_session->mode(), QString("simple"));
        QVERIFY(m_session->flush());
        QFile file(m_dir.filePath("state/session.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(QJsonDocument::fromJson(file.readAll()).object().value("mode").toString(), QString("simple"));
    }

    // G179: second in the navigation pane, right under Standard, and Alt+6;
    // Alt+1 to Alt+5 are what they were.
    void navigationAndAltSix() {
        setMode("scientific");
        click(find("key_nav"));
        QTRY_VERIFY(find("nav_simple"));
        QQuickItem *standard = find("nav_standard");
        QQuickItem *simple = find("nav_simple");
        QQuickItem *scientific = find("nav_scientific");
        QVERIFY(standard && simple && scientific);
        const qreal standardY = standard->mapToScene(QPointF()).y();
        const qreal simpleY = simple->mapToScene(QPointF()).y();
        QVERIFY(simpleY > standardY);
        QVERIFY(simpleY - standardY < standard->height() * 1.5);
        QVERIFY(scientific->mapToScene(QPointF()).y() > simpleY);
        QCOMPARE(simple->property("text").toString(), QString("Simple"));
        click(simple);
        QTRY_VERIFY(!overlayBusy());
        QCOMPARE(mode(), QString("simple"));
        QVERIFY(!m_calc->scientific());
        QCOMPARE(textOf("modeTitle"), QString("Simple"));
        QCOMPARE(focusName(), QString("keyHandler"));

        const QList<QPair<Qt::Key, QString>> others = {{Qt::Key_1, "standard"}, {Qt::Key_2, "scientific"},
                                                       {Qt::Key_3, "programmer"}, {Qt::Key_4, "date"},
                                                       {Qt::Key_5, "finance"}};
        for (const auto &other : others) {
            press(other.first, Qt::AltModifier);
            QCOMPARE(mode(), other.second);
            QCOMPARE(m_calc->scientific(), other.second == "scientific");
            press(Qt::Key_6, Qt::AltModifier);
            QCOMPARE(mode(), QString("simple"));
            QVERIFY(!m_calc->scientific());
            QCOMPARE(focusName(), QString("keyHandler"));
        }
    }

    // G180: the pad of calc 0.3.0, and every operation executes at once:
    // 2 + 3 × 4 = is 20 by click and by key, where Scientific says 14.
    void executesAtOnce() {
        for (const QString &command : padKeys())
            QVERIFY2(find("key_" + command), qPrintable("no key " + command));
        for (const char *command : {"(", ")", "second", "trig", "pi", "mod", "angle", "F-E"})
            QVERIFY2(!find(QString("key_") + command), command);
        for (const char *command : {"MC", "MR", "M+", "M-", "MS", "memlist"})
            QVERIFY2(find(QString("key_") + command), command);

        clickKeys({"2", "+", "3", "*"});
        QCOMPARE(display(), QString("5")); // the sum, as soon as × is pressed
        clickKeys({"4", "="});
        QCOMPARE(display(), QString("20"));
        QCOMPARE(m_calc->display(), QString("20"));
        press(Qt::Key_Escape);
        QCOMPARE(display(), QString("0"));
        type("2+3*4");
        press(Qt::Key_Return);
        QCOMPARE(display(), QString("20"));
        // Parentheses are Scientific's: typed here they do nothing.
        press(Qt::Key_Escape);
        type("7(");
        QCOMPARE(display(), QString("7"));
        QCOMPARE(m_calc->openParens(), 0);
        press(Qt::Key_Escape);

        // The same keys in Scientific: × before +.
        press(Qt::Key_2, Qt::AltModifier);
        type("2+3*4");
        press(Qt::Key_Return);
        QCOMPARE(display(), QString("14"));
        press(Qt::Key_Escape);
        press(Qt::Key_6, Qt::AltModifier);

        // The other keys of the pad.
        clickKeys({"2", "0", "0", "*", "1", "0", "%", "="});
        QCOMPARE(display(), QString("20")); // 10 % with × pending is 0.1
        clickKeys({"C", "9", "sqrt"});
        QCOMPARE(display(), QString("3"));
        clickKeys({"C", "4", "inverse"});
        QCOMPARE(display(), QString("0.25"));
        clickKeys({"C", "5", "square"});
        QCOMPARE(display(), QString("25"));
        clickKeys({"C", "1", ".", "5", "negate"});
        QCOMPARE(display(), QString("-1.5"));
        clickKeys({"back"});
        QCOMPARE(display(), QString("-1."));
        clickKeys({"C", "8", "+", "9", "CE"});
        QCOMPARE(display(), QString("0"));
        clickKeys({"2", "="});
        QCOMPARE(display(), QString("10")); // CE kept "8 +"
        clickKeys({"C", "7", "/", "0", "="});
        QVERIFY(m_calc->error());
        clickKey("C");
        QVERIFY(!m_calc->error());
        QCOMPARE(display(), QString("0"));
        // The keyboard after all those clicks.
        press(Qt::Key_5);
        QCOMPARE(display(), QString("5"));
        QCOMPARE(focusName(), QString("keyHandler"));
    }

    // G181: one engine for Simple and Scientific. The number stays on a
    // switch, and memory and history are the same in both.
    void sharesWithScientific() {
        type("12+30=");
        QCOMPARE(display(), QString("42"));
        press(Qt::Key_2, Qt::AltModifier);
        QCOMPARE(mode(), QString("scientific"));
        QCOMPARE(display(), QString("42"));
        clickKey("MS");
        press(Qt::Key_6, Qt::AltModifier);
        QCOMPARE(display(), QString("42"));
        press(Qt::Key_Escape);
        QCOMPARE(display(), QString("0"));
        QVERIFY(find("key_MR")->isEnabled());
        clickKey("MR");
        QCOMPARE(display(), QString("42"));
        // Stored here, recalled there.
        press(Qt::Key_Escape);
        type("8");
        clickKey("M+");
        press(Qt::Key_2, Qt::AltModifier);
        press(Qt::Key_Escape);
        clickKey("MR");
        QCOMPARE(display(), QString("50"));
        // Ctrl+M P Q R L, as in Scientific.
        press(Qt::Key_6, Qt::AltModifier);
        press(Qt::Key_Escape);
        type("7");
        press(Qt::Key_M, Qt::ControlModifier);
        press(Qt::Key_Escape);
        press(Qt::Key_R, Qt::ControlModifier);
        QCOMPARE(display(), QString("7"));
        press(Qt::Key_L, Qt::ControlModifier);
        QVERIFY(!find("key_MR")->isEnabled());

        // A calculation waiting for its second number does not survive the
        // switch; the number shown does.
        press(Qt::Key_Escape);
        type("7+2");
        press(Qt::Key_2, Qt::AltModifier);
        QCOMPARE(display(), QString("2"));
        QCOMPARE(textOf("expression"), QString());
        press(Qt::Key_Escape);
        press(Qt::Key_6, Qt::AltModifier);

        // One history: an entry from each mode, both shown in Simple.
        m_calc->clearHistory();
        type("5+3=");
        press(Qt::Key_2, Qt::AltModifier);
        press(Qt::Key_Escape);
        type("2*4=");
        press(Qt::Key_6, Qt::AltModifier);
        QCOMPARE(display(), QString("8"));
        type("9");
        QVERIFY(!find("sidePane"));
        clickKey("history");
        QTRY_VERIFY(find("history_1"));
        QVERIFY(find("history_0"));
        click(find("history_1"));
        QTRY_VERIFY(!find("history_0"));
        QCOMPARE(display(), QString("8"));
        QCOMPARE(textOf("expression"), QString("5 + 3 ="));
        press(Qt::Key_Return); // repeats + 3
        QCOMPARE(display(), QString("11"));
        // Ctrl+H opens it too, Esc closes it without pressing C.
        press(Qt::Key_H, Qt::ControlModifier);
        QTRY_VERIFY(find("history_0"));
        press(Qt::Key_Escape);
        QTRY_VERIFY(!find("history_0"));
        QCOMPARE(display(), QString("11"));
        // Ctrl+Shift+D empties it.
        press(Qt::Key_D, Qt::ControlModifier | Qt::ShiftModifier);
        QVERIFY(m_calc->history().isEmpty());
        QCOMPARE(focusName(), QString("keyHandler"));
    }

    // G181: the wide window shows history and memory beside the pad, and the
    // number copies and pastes by key and by right-click.
    void sidePaneAndClipboard() {
        resize(1100, 800);
        QVERIFY(find("sidePane"));
        QVERIFY(!find("key_history"));
        QVERIFY(!find("key_memlist"));
        type("5+3=");
        clickKey("tabhistory");
        QTRY_VERIFY(find("history_0"));
        type("6");
        clickKey("MS");
        clickKey("tabmemory");
        QTRY_VERIFY(find("memory_0"));
        clickKey("tabhistory");
        press(Qt::Key_Escape);
        resize(400, 640);
        QVERIFY(!find("sidePane"));
        QVERIFY(find("key_history"));
        QVERIFY(find("key_memlist"));
        clickKey("memlist");
        QTRY_VERIFY(find("memory_0"));
        press(Qt::Key_Escape);
        QTRY_VERIFY(!overlayBusy());

        QClipboard *clipboard = QGuiApplication::clipboard();
        clipboard->clear();
        type("1234");
        press(Qt::Key_C, Qt::ControlModifier);
        QTRY_COMPARE(clipboard->text(), QString("1234"));
        clipboard->setText(" 1.234,56 ");
        press(Qt::Key_V, Qt::ControlModifier);
        QCOMPARE(display(), QString("1,234.56"));
        rightClick(find("display"));
        QTRY_VERIFY(find("displayMenuCopy"));
        QVERIFY(find("displayMenuPaste"));
        clipboard->clear();
        click(find("displayMenuCopy"));
        QTRY_VERIFY(!overlayBusy());
        QTRY_COMPARE(clipboard->text(), QString("1234.56"));
        QCOMPARE(focusName(), QString("keyHandler"));
        press(Qt::Key_Escape);
        QCOMPARE(display(), QString("0"));
        // F-003: and Paste from the same menu.
        clipboard->setText("77");
        rightClick(find("display"));
        QTRY_VERIFY(find("displayMenuPaste"));
        click(find("displayMenuPaste"));
        QTRY_VERIFY(!overlayBusy());
        QCOMPARE(display(), QString("77"));
        QCOMPARE(focusName(), QString("keyHandler"));
        press(Qt::Key_Escape);
    }

    // F-001 (review of 0.11.0): an error stays in the mode it happened in.
    // Before, "Cannot divide by zero" from Simple went along into the
    // notepad, where nothing shows it, and greyed out its history and
    // memory keys.
    void errorDoesNotFollowIntoOtherModes() {
        type("5+3=");
        type("7/0=");
        QVERIFY(m_calc->error());
        // While it shows, the keys that need a number are off, as in
        // Scientific; digits and C start anew.
        for (const char *command : {"+", "%", "sqrt", "MS", "M+"})
            QVERIFY2(!find(QString("key_") + command)->isEnabled(), command);
        for (const char *command : {"7", "C", "CE"})
            QVERIFY2(find(QString("key_") + command)->isEnabled(), command);
        press(Qt::Key_1, Qt::AltModifier);
        QCOMPARE(mode(), QString("standard"));
        QVERIFY(!m_calc->error());
        clickKey("history");
        QTRY_VERIFY(find("history_0"));
        QVERIFY(find("history_0")->isEnabled());
        press(Qt::Key_Escape);
        QTRY_VERIFY(!overlayBusy());
        // Back in Simple the error is gone too.
        press(Qt::Key_6, Qt::AltModifier);
        QVERIFY(!m_calc->error());
        QCOMPARE(display(), QString("0"));
        // The same on the way to every other mode, and to the notepad
        // through one of them.
        for (const char *other : {"programmer", "date", "finance", "converter", "scientific"}) {
            type("7/0=");
            QVERIFY2(m_calc->error(), other);
            setMode(other);
            QVERIFY2(!m_calc->error(), other);
            setMode("standard");
            QVERIFY2(!m_calc->error(), other);
            setMode("simple");
        }
        // A number without an error stays on a switch, as before.
        type("42");
        setMode("programmer");
        setMode("simple");
        QCOMPARE(display(), QString("42"));
    }

    // Review of 0.11.0 (cubic, CodeRabbit): a calculation waiting for its
    // second number goes on every switch, not only on the one to
    // Scientific; the number shown stays.
    void waitingCalculationGoesOnEverySwitch() {
        for (const char *other : {"standard", "programmer", "date", "finance", "converter", "scientific"}) {
            type("7+2");
            QVERIFY2(!textOf("expression").isEmpty(), other);
            setMode(other);
            setMode("simple");
            QCOMPARE(display(), QString("2"));
            QCOMPARE(textOf("expression"), QString());
            press(Qt::Key_Return);
            QCOMPARE(display(), QString("2"));
            press(Qt::Key_Escape);
        }
        // By the keys, through the notepad.
        type("7+2");
        press(Qt::Key_1, Qt::AltModifier);
        QCOMPARE(mode(), QString("standard"));
        press(Qt::Key_6, Qt::AltModifier);
        QCOMPARE(display(), QString("2"));
        type("+1=");
        QCOMPARE(display(), QString("3"));
    }

    // F-002 (review of 0.11.0): behind the help or the navigation pane, which
    // cover the number, Ctrl+V pastes nothing and Ctrl+H opens nothing. The
    // history sheet leaves the number in view above it, so typing and
    // pasting go on there (UiTests::memoryListAndItemButtons relies on it).
    void shortcutsWaitBehindHelpAndNavigation() {
        QClipboard *clipboard = QGuiApplication::clipboard();
        QObject *help = root()->findChild<QObject *>("help");
        QVERIFY(help);
        type("7");
        clipboard->setText("55");
        press(Qt::Key_F1);
        QTRY_VERIFY(help->property("visible").toBool());
        press(Qt::Key_V, Qt::ControlModifier);
        press(Qt::Key_H, Qt::ControlModifier);
        QVERIFY(!find("historyList"));
        press(Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());
        QTRY_VERIFY(!overlayBusy());
        QCOMPARE(display(), QString("7"));

        clickKey("nav");
        QTRY_VERIFY(find("nav_simple"));
        press(Qt::Key_V, Qt::ControlModifier);
        press(Qt::Key_H, Qt::ControlModifier);
        QVERIFY(!find("historyList"));
        press(Qt::Key_Escape);
        QTRY_VERIFY(!overlayBusy());
        QCOMPARE(display(), QString("7"));
        QCOMPARE(mode(), QString("simple"));

        // With nothing in front both work, and the open history sheet
        // leaves the number above it in view and typing to it.
        press(Qt::Key_V, Qt::ControlModifier);
        QCOMPARE(display(), QString("55"));
        press(Qt::Key_H, Qt::ControlModifier);
        QTRY_VERIFY(find("historyList"));
        QQuickItem *number = find("display");
        QQuickItem *list = find("historyList");
        QVERIFY(number->mapRectToScene(QRectF(0, 0, number->width(), number->height())).center().y()
                < list->mapToScene(QPointF(0, 0)).y());
        type("9");
        QCOMPARE(display(), QString("559"));
        press(Qt::Key_Escape);
        QTRY_VERIFY(!overlayBusy());
        QCOMPARE(display(), QString("559"));
    }

    // F-003 (review of 0.11.0): a notepad line with a unit is in the shared
    // history but cannot be recalled into a number display, here as in
    // Scientific; in the notepad it can.
    void notepadEntryWithUnitIsNotRecalled() {
        setMode("standard");
        QVERIFY(find("notepad"));
        if (!find("notepad")->property("text").toString().isEmpty())
            clickKey("C");
        m_calc->clearHistory();
        type("5 kg * 3");
        press(Qt::Key_Return);
        type("2 * 21");
        press(Qt::Key_Return);
        QCOMPARE(m_calc->history().size(), 2);
        QCOMPARE(m_calc->history().value(1).toMap().value("recallable").toBool(), false);
        setMode("simple");
        clickKey("history");
        QTRY_VERIFY(find("history_1"));
        QVERIFY(!find("history_1")->isEnabled());
        QVERIFY(find("history_0")->isEnabled());
        click(find("history_0"));
        QTRY_VERIFY(!find("history_0"));
        QCOMPARE(display(), QString("42"));
        setMode("standard");
        clickKey("C");
        setMode("simple");
    }

    // G182: nothing leaves the window, overlaps or is cut off, from the
    // smallest window to a wide one, with the longest number.
    void fitsTheWindow_data() {
        QTest::addColumn<int>("width");
        QTest::addColumn<int>("height");
        QTest::newRow("320x500") << 320 << 500;
        QTest::newRow("400x640") << 400 << 640;
        QTest::newRow("1100x800") << 1100 << 800;
    }

    void fitsTheWindow() {
        QFETCH(int, width);
        QFETCH(int, height);
        resize(width, height);
        const QString size = QString("%1x%2 ").arg(width).arg(height);
        type("1234567890123456");
        QCOMPARE(display(), QString("1,234,567,890,123,456"));
        checkGeometry(size + "simple, 16 digits");
        type("*");
        type("9999999999999999");
        checkGeometry(size + "simple, expression");
        clickKey("MS");
        if (width >= 640) {
            QVERIFY(find("sidePane"));
            clickKey("tabmemory");
            checkGeometry(size + "simple, memory tab");
            clickKey("tabhistory");
        } else {
            clickKey("history");
            QTRY_VERIFY(find("historyList"));
            checkGeometry(size + "simple, history sheet");
            closePopups();
        }
        // The pad fills the page: its last row ends near the window's bottom.
        QQuickItem *equals = find("key_=");
        QVERIFY(equals);
        const QRectF r = equals->mapRectToScene(QRectF(0, 0, equals->width(), equals->height()));
        QVERIFY(m_window->height() - r.bottom() <= 12);
    }

    // G183: the help names Alt+6 and lists Simple's keys, and only keys
    // that work there; the keys do what the list says.
    void helpNamesSimple() {
        QObject *help = root()->findChild<QObject *>("help");
        QVERIFY(help);
        QStringList titles;
        QMap<QString, QStringList> keys;
        QMap<QString, QString> all;
        for (const QVariant &section : help->property("sections").toList()) {
            const QVariantMap map = section.toMap();
            titles << map.value("title").toString();
            for (const QVariant &row : map.value("rows").toList()) {
                keys[titles.last()] << row.toList().value(0).toString();
                all[titles.last()] += row.toList().value(0).toString() + " — " + row.toList().value(1).toString() + "\n";
            }
        }
        QCOMPARE(titles.indexOf("Simple"), titles.indexOf("Standard (notepad)") + 1);
        QCOMPARE(keys["Everywhere"].first(), QString("Alt+1 … Alt+6"));
        QVERIFY(all["Everywhere"].contains("Finance, Simple"));
        QCOMPARE(keys["Simple"], QStringList({"0–9 . ,", "+ − * /", "Enter, =", "Esc / Delete / Backspace", "F9", "%",
                                              "R  @  Q", "Ctrl+M P Q R L", "Ctrl+H / Ctrl+Shift+D", "Ctrl+C / Ctrl+V"}));
        QVERIFY(all["Simple"].contains("Percent"));
        QVERIFY(!all["Simple"].contains("Mod"));

        type("9");
        press(Qt::Key_F9);
        QCOMPARE(display(), QString("-9"));
        press(Qt::Key_F9);
        QTest::keyClick(m_window, '@');
        settle();
        QCOMPARE(display(), QString("3"));
        press(Qt::Key_Q);
        QCOMPARE(display(), QString("9"));
        press(Qt::Key_Escape);
        type("4");
        press(Qt::Key_R);
        QCOMPARE(display(), QString("0.25"));
        press(Qt::Key_Escape);
        type("50*10%=");
        QCOMPARE(display(), QString("5"));
        press(Qt::Key_Delete);
        QCOMPARE(display(), QString("0"));
        type("12");
        press(Qt::Key_Backspace);
        QCOMPARE(display(), QString("1"));
        // Scientific's letters do nothing here.
        for (Qt::Key key : {Qt::Key_S, Qt::Key_O, Qt::Key_T, Qt::Key_L, Qt::Key_N, Qt::Key_P, Qt::Key_X})
            press(key);
        QCOMPARE(display(), QString("1"));
        QVERIFY(!m_calc->error());
        // F1 opens the list and it ends with Finance, as before.
        press(Qt::Key_F1);
        QTRY_VERIFY(help->property("visible").toBool());
        press(Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());
        QCOMPARE(display(), QString("1"));
        QCOMPARE(titles.last(), QString("Finance"));
    }
};

CALC_TEST(SimpleUiTests)
#include "test_ui_simple.moc"
