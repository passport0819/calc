#pragma once

#include <utility>

#include <QtTest>

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlProperty>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTemporaryDir>

#include "calcengine.h"
#include "converter.h"
#include "datecalc.h"
#include "finance.h"
#include "keepontop.h"
#include "modesheets.h"
#include "notepad.h"
#include "programmer.h"
#include "ratetable.h"
#include "session.h"
#include "theme.h"
#include "translator.h"

// What the UI test classes share (UiTests, FinanceUiTests, SimpleUiTests):
// the real QML window, offscreen, built from the objects main() builds it
// from, and the helpers that drive it with mouse clicks and key presses the
// way the user does. Keys are found by objectName ("key_<command>") and
// clicked at their centre. Each class has a window of its own, with a
// session that says which mode calc was closed in. Every QML warning fails
// the test that caused it.
//
// No Q_OBJECT here: the test runner takes every private slot of a test class
// for a test, and this class has none.
class UiWindow : public QObject {
protected:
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
    ModeSheets *m_sheets = nullptr;
    KeepOnTop *m_keepOnTop = nullptr;
    // What the fake "hyprctl clients -j" answers; empty: no answer.
    QByteArray m_hyprClients;
    QList<QStringList> m_hyprReads;
    // What KeepOnTop would have run; the tests never reach a compositor.
    QList<QStringList> m_commands;
    // The mode, the engine's kind and the page (its QML type, as in
    // "SimplePage") right after the window was built, and how many pages it
    // built on the way there.
    QString m_startMode;
    bool m_startScientific = false;
    QString m_startPage;
    qsizetype m_startPages = -1;
    QQmlApplicationEngine *m_engine = nullptr;
    QObject *m_root = nullptr;
    QQuickWindow *m_window = nullptr;
    // need()'s stand-in for a missing item, and the last one it reported.
    QQuickItem *m_missing = nullptr;
    QString m_lastMissing;

    static inline QStringList s_warnings;
    static inline QtMessageHandler s_previous = nullptr;

    static void messageHandler(QtMsgType type, const QMessageLogContext &context, const QString &message) {
        if (type == QtWarningMsg || type == QtCriticalMsg || type == QtFatalMsg)
            s_warnings << message;
        if (s_previous && s_previous != messageHandler)
            s_previous(type, context, message);
    }

    static void writeFile(const QString &path, const QByteArray &data) {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write(data);
    }

    void writeTheme(bool light, const QByteArray &accent) {
        const QByteArray colors = light
            ? "mode = \"light\"\naccent = \"" + accent + "\"\nbackground = \"#f4f4f4\"\nlighter_background = \"#ffffff\"\n"
              "foreground = \"#1a1a1a\"\nmuted = \"#6a6a6a\"\nselection = \"#dddddd\"\nred = \"#c0392b\"\n"
            : "mode = \"dark\"\naccent = \"" + accent + "\"\nbackground = \"#101014\"\nlighter_background = \"#1c1c22\"\n"
              "foreground = \"#e8e8ec\"\nmuted = \"#8a8a94\"\nselection = \"#2a2a33\"\nred = \"#e06c75\"\n";
        const QByteArray shell = light
            ? "[controls]\nnormal-color = \"#000000\"\nnormal-fill-alpha = 0.04\nnormal-border = \"#000000\"\n"
              "normal-border-width = 1\nnormal-border-alpha = 0.3\nhover-cursor-fill-alpha = 0.08\n"
              "hover-cursor-border-alpha = 0.5\npressed-fill-alpha = 0.2\nselected-fill-alpha = 0.15\n[font]\nbase-size = 12\n"
            : "[controls]\nnormal-color = \"#ffffff\"\nnormal-fill-alpha = 0.04\nnormal-border = \"#ffffff\"\n"
              "normal-border-width = 1\nnormal-border-alpha = 0.4\nhover-cursor-fill-alpha = 0.08\n"
              "hover-cursor-border-alpha = 0.6\npressed-fill-alpha = 0.22\nselected-fill-alpha = 0.18\n[font]\nbase-size = 12\n";
        writeFile(m_dir.filePath("theme/theme/colors.toml"), colors);
        writeFile(m_dir.filePath("theme/theme/shell.toml"), shell);
    }

    // Builds the window: a dark theme, a cache of exchange rates fetched just
    // now (`rates` per euro from the ECB, `market` per euro from the second
    // source), a session that says calc was closed in `savedMode`, and the
    // objects main() hands to QML (buildWindow). A failure in here fails
    // initTestCase, and the class's tests are skipped.
    void openWindow(const QString &savedMode, const QJsonObject &rates = {{"USD", 1.08}, {"CHF", 0.94}},
                    const QJsonObject &market = {{"btc", 0.0000162}}) {
        QVERIFY(m_dir.isValid());
        QVERIFY(QDir(m_dir.path()).mkpath("theme/theme"));
        QVERIFY(QDir(m_dir.path()).mkpath("rates"));
        QVERIFY(QDir(m_dir.path()).mkpath("state"));
        writeTheme(false, "#7aa2f7");
        const QString fetched = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
        const QJsonObject cache{{"amount", 1.0}, {"base", "EUR"}, {"date", "2026-11-11"}, {"rates", rates},
                                {"fetched", fetched}};
        writeFile(m_dir.filePath("rates/rates.json"), QJsonDocument(cache).toJson());
        const QJsonObject marketCache{{"date", "2026-11-12"}, {"eur", market}, {"fetched", fetched}};
        writeFile(m_dir.filePath("rates/rates-market.json"), QJsonDocument(marketCache).toJson());
        writeFile(m_dir.filePath("state/session.json"),
                  QJsonDocument(QJsonObject{{"version", 1}, {"mode", savedMode}}).toJson());
        if (QTest::currentTestFailed())
            return;
        buildWindow();
    }

    // Closes the window the way quitting calc does (the session writes what
    // is pending) and opens it again from the files the first one left:
    // what a restart of calc is.
    void reopenWindow() {
        closeWindow();
        buildWindow();
    }

    // The objects main() hands to QML and the window, from the files in the
    // test's folder.
    void buildWindow() {
        s_warnings.clear();
        // A window that failed half way and was not closed left this handler
        // installed: it must never become its own "previous" (that would call
        // itself without end on the next message).
        const QtMessageHandler previous = qInstallMessageHandler(messageHandler);
        if (previous != messageHandler)
            s_previous = previous;

        // The style may be set only before the first window of the process
        // loads; the class that runs first sets it.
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
        // One rate table for both, as in main().
        connect(m_converter->rateTable(), &RateTable::ratesChanged, m_notepad, &Notepad::ratesChanged);
        m_session = new Session(m_calc, m_programmer, m_converter, m_dir.filePath("state"));
        m_sheets = new ModeSheets(m_calc, m_programmer, m_datecalc, m_finance, m_converter);
        m_session->attachNotepad(m_notepad);
        m_session->attachSheets(m_sheets);

        m_keepOnTop = new KeepOnTop;
        m_keepOnTop->setBackend(KeepOnTop::Hyprland);
        m_keepOnTop->setRunner([this](const QString &program, const QStringList &arguments) {
            m_commands << QStringList{program} + arguments;
            return true;
        });
        // The tests never ask the real Hyprland what is pinned.
        m_keepOnTop->setReader([this](const QString &program, const QStringList &arguments) {
            m_hyprReads << QStringList{program} + arguments;
            return m_hyprClients;
        });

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
        context->setContextProperty("sheets", m_sheets);
        context->setContextProperty("keepOnTop", m_keepOnTop);

        // Created in two steps, so that every page the window builds while
        // it starts is counted: the page loader exists after the first step
        // and builds its first page in the second.
        QQmlComponent component(m_engine, QUrl("qrc:/Main.qml"));
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        m_root = component.beginCreate(context);
        QVERIFY2(m_root, qPrintable(component.errorString()));
        QObject *pageLoader = m_root->findChild<QObject *>("pageLoader");
        QVERIFY(pageLoader);
        QSignalSpy pages(pageLoader, SIGNAL(loaded()));
        QVERIFY(pages.isValid());
        component.completeCreate();
        QVERIFY2(!component.isError(), qPrintable(component.errorString()));
        m_startMode = mode();
        m_startScientific = m_calc->scientific();
        // The type of a page from "SimplePage.qml" is "SimplePage_QMLTYPE_<n>".
        if (const QObject *page = pageLoader->property("item").value<QObject *>())
            m_startPage = QString::fromLatin1(page->metaObject()->className()).section("_QMLTYPE_", 0, 0);
        m_window = qobject_cast<QQuickWindow *>(m_root);
        QVERIFY(m_window);
        m_window->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_window));
        m_window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(m_window));
        settle();
        m_startPages = pages.count();
        QVERIFY2(s_warnings.isEmpty(), qPrintable(s_warnings.join('\n')));
    }

    void closeWindow() {
        delete m_root;
        m_root = nullptr;
        m_window = nullptr;
        delete m_engine;
        m_engine = nullptr;
        delete m_missing;
        m_missing = nullptr;
        QCoreApplication::processEvents();
        // Each pointer is cleared, so closing a window that was built only
        // half way (or closing twice) never deletes anything twice.
        delete std::exchange(m_session, nullptr);
        delete std::exchange(m_sheets, nullptr);
        delete std::exchange(m_keepOnTop, nullptr);
        delete std::exchange(m_notepad, nullptr);
        delete std::exchange(m_finance, nullptr);
        delete std::exchange(m_datecalc, nullptr);
        delete std::exchange(m_converter, nullptr);
        delete std::exchange(m_programmer, nullptr);
        delete std::exchange(m_calc, nullptr);
        delete std::exchange(m_theme, nullptr);
        if (m_translator)
            QCoreApplication::removeTranslator(m_translator);
        delete std::exchange(m_translator, nullptr);
        qInstallMessageHandler(s_previous);
    }

    // Before every test: no warning left over, no popup open, the narrow
    // window.
    void startTest() {
        s_warnings.clear();
        closePopups();
        resize(400, 640);
    }

    // After every test: it caused no QML warning.
    void endTest() {
        settle();
        QVERIFY2(s_warnings.isEmpty(), qPrintable("QML warnings:\n" + s_warnings.join('\n')));
    }

    // Lets bindings, layouts and the scene graph catch up.
    void settle() {
        for (int i = 0; i < 3; ++i) {
            QCoreApplication::processEvents();
            QTest::qWait(15);
        }
    }

    QObject *root() const { return m_root; }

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

    // The visible item with this objectName (pages are loaded one at a time,
    // but a closed popup can still hold an invisible twin).
    QQuickItem *find(const QString &name) const {
        for (QQuickItem *item : allItems())
            if (item->objectName() == name && item->isVisible())
                return item;
        return nullptr;
    }

    // find() for an item the test uses right away ("need(x)->property(...)").
    // All test classes run in one process: a missing item fails the test
    // with its name instead of crashing the whole run on a null pointer.
    // The stand-in returned then is an empty item that is never shown, so
    // the checks that follow fail as well instead of passing.
    QQuickItem *need(const QString &name) {
        if (QQuickItem *item = find(name))
            return item;
        // Once per test, data row and name, also when asked for in a QTRY
        // loop.
        const QString key = QString::fromLatin1(QTest::currentTestFunction()) + '/'
            + QString::fromLatin1(QTest::currentDataTag()) + '/' + name;
        if (key != m_lastMissing) {
            m_lastMissing = key;
            QTest::qFail(qPrintable(QStringLiteral("no visible item \"%1\"").arg(name)), __FILE__, __LINE__);
        }
        if (!m_missing)
            m_missing = new QQuickItem;
        return m_missing;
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

    // Types text key by key, the way QTest::keyClicks does for widgets:
    // ASCII as key clicks; "€", "×" and the like as text-only key events.
    void type(const char *text) {
        for (const QChar c : QString::fromUtf8(text)) {
            if (c.unicode() < 128)
                QTest::keyClick(m_window, char(c.unicode()));
            else
                QTest::sendKeyEvent(QTest::Click, m_window, Qt::Key_unknown, QString(c), Qt::NoModifier);
        }
        settle();
    }

    void setMode(const QString &mode, int category = -1) {
        QMetaObject::invokeMethod(root(), "setMode", Q_ARG(QVariant, mode),
                                  Q_ARG(QVariant, category < 0 ? QVariant() : QVariant(category)));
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

    // Whether the frame that shows where the keyboard is lies around item.
    bool ringOf(QQuickItem *item) const {
        QQuickItem *background = item ? item->property("background").value<QQuickItem *>() : nullptr;
        return background && QQmlProperty::read(background, "border.width").toInt() >= 2
            && QQmlProperty::read(background, "border.color").value<QColor>() == m_theme->accent();
    }

    // The popup an item belongs to (its ancestor right below the overlay),
    // or nullptr for the window's own content. A popup may cover the keys
    // underneath; keys within one layer must not overlap.
    static QQuickItem *layerOf(QQuickItem *item) {
        for (QQuickItem *p = item; p && p->parentItem(); p = p->parentItem())
            if (QByteArray(p->parentItem()->metaObject()->className()).contains("Overlay"))
                return p;
        return nullptr;
    }

    // True while any popup, drawer or dimmer is shown or still animating.
    bool overlayBusy() const {
        for (QQuickItem *item : allItems())
            if (item->parentItem() && QByteArray(item->parentItem()->metaObject()->className()).contains("Overlay")
                && item->isVisible())
                return true;
        return false;
    }

    // How long a wait for a closed popup may take. The exit transitions run
    // on the clock: with every test class at once on a busy machine they
    // took 11 s once (triple run v0130, 02.12.2026), so every wait for
    // !overlayBusy() uses this instead of QTRY's 5 s.
    static constexpr int OverlayExitMs = 30000;

    // Closes every popup through the window, the way Escape does, and waits
    // until their exit transitions are over.
    void closePopups() {
        for (int i = 0; i < 5; ++i)
            QMetaObject::invokeMethod(root(), "closeTopPopup");
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        settle();
    }

    // Every visible key lies inside the window and has room for its label,
    // no drop-down cuts its text off, and no two keys of one layer overlap.
    // At least `minimum` keys must be there.
    void checkKeys(const QString &label, int minimum) {
        settle();
        const QRectF window(0, 0, m_window->width(), m_window->height());
        QList<QQuickItem *> keys;
        QList<QRectF> rects;
        for (QQuickItem *item : allItems()) {
            const QString name = item->objectName();
            if (!item->isVisible() || !name.startsWith("key_"))
                continue;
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
            // Drop-downs elide their text; the chosen value must still show.
            if (QQuickItem *content = item->property("contentItem").value<QQuickItem *>()) {
                QVERIFY2(!content->property("truncated").toBool(),
                         qPrintable(QString("%1: text '%2' of %3 cut off (%4 wide)").arg(label,
                                        content->property("text").toString(), name).arg(content->width())));
            }
            keys << item;
            rects << r;
        }
        QVERIFY2(keys.size() >= minimum, qPrintable(label + ": too few keys found"));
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
};
