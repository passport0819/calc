#include <QtTest>

#include <QClipboard>
#include <QGuiApplication>
#include <QJSValue>
#include <QJsonDocument>
#include <QQmlExpression>
#include <QWheelEvent>

#include "testregistry.h"
#include "uiwindow.h"

// The UI probe: plays a script against calc's real QML window, offscreen,
// and writes down what the window shows, as text and as PNGs. It is for
// looking at calc without a screen: "what does the window say after these
// keys", "what does the page look like at this size". It drives the window
// the way the tests do (tests/uiwindow.h): clicks at the centre of named
// items, key presses, the mouse wheel.
//
// Nothing of the real calc is read or written: session, settings and
// exchange rates live in a temporary folder, the rates are made up, and no
// request goes out (there is no AI client and no rate server). It is part
// of the tests, not of the package.
//
//   bin/ui-probe script.txt [output directory]
//
// One instruction per line; a line starting with "#" is a comment.
//
//   mode <name> [category]    switch the mode the way the menu does
//                             (standard simple scientific programmer date
//                             finance converter; category: a number)
//   size <width> <height>     resize the window
//   type <text>               type the rest of the line, key by key
//   key <key>[+ctrl][+shift][+alt]
//                             one key: a character, or Enter Return Esc Tab
//                             Backtab Backspace Delete Space Up Down Left
//                             Right Home End PageUp PageDown Menu F1 … F12
//   click <item>              left click at the centre of a visible item
//   rclick <item>             right click
//   hover <item>              move the mouse over it (tooltips: then "wait")
//   clicktext <text>          click the visible, enabled item with this text
//   wheel <item> <notches>    mouse wheel over it; negative: towards the end
//   wait <milliseconds>
//   closepopups               what Escape does, for every open popup
//   restart                   quit (the session is written) and start again
//                             from the same folder
//   show                      mode, title, window size, keyboard focus,
//                             number and expression, open popups
//   texts [prefix]            every visible named item that shows a text
//   alltexts                  every visible text, named or not
//   items [prefix]            every visible named item with its place
//   get <target> <property>   print a property
//   set <target> <property> <value>
//                             write one (when no click can do it)
//   expect <target> <property> <value>
//                             fail unless the property reads like this
//   eval <target> <javascript>
//                             evaluate an expression in the target's scope
//                             and print its value: for what no click can
//                             reach, as a file name that the system's file
//                             dialog would hand over
//   check <target> <javascript>
//                             fail unless the expression is true
//   absent <item>             fail when a visible item of this name is there
//   clipboard                 print the clipboard's text
//   expectclipboard <text>    fail unless the clipboard holds this ("\n"
//                             for a line break, "\t" for a tab)
//   shot <name>               write <name>.png to the output directory
//   theme <folder>            take the colours of another theme: a folder
//                             with colors.toml (and shell.toml), or one
//                             with them in "theme/" (Omarchy's state
//                             folder, ~/.local/state/omarchy/current).
//                             Only those two files are read; the next
//                             script starts in the test theme again
//
// "$OUT" in a line stands for the output directory.
//
// An <item> is the objectName of a visible item ("display", "key_7",
// "field_loan_amount"); "items" lists them. A <target> is an item, an object
// of the window found by name ("help"), "@root" (the window) or one of the
// objects main() hands to QML: @calc @programmer @converter @datecalc
// @finance @session @notepad @theme @sheets (0.12.0: the other modes'
// sheets, as "sheets" in QML).
//
// The script fails (and the run says where) on an unknown instruction, a
// missing item, an "expect" that does not hold and on every QML warning.
class UiProbeTests : public UiWindow {
    Q_OBJECT

    QStringList m_log;
    int m_problems = 0;

    void say(const QString &text) {
        m_log << text;
        QTextStream(stdout) << text << Qt::endl;
    }

    void problem(const QString &text) {
        ++m_problems;
        say("  !! " + text);
    }

    static QString shown(const QVariant &value) {
        if (!value.isValid())
            return QStringLiteral("<none>");
        if (value.userType() == qMetaTypeId<QJSValue>())
            return shown(value.value<QJSValue>().toVariant());
        switch (value.typeId()) {
        case QMetaType::QVariantList:
        case QMetaType::QVariantMap:
        case QMetaType::QStringList:
            return QString::fromUtf8(QJsonDocument::fromVariant(value).toJson(QJsonDocument::Compact));
        case QMetaType::Bool:
            return value.toBool() ? QStringLiteral("true") : QStringLiteral("false");
        case QMetaType::Double:
        case QMetaType::Float:
            return QString::number(value.toDouble(), 'g', 10);
        default:
            break;
        }
        if (value.canConvert<QString>())
            return value.toString().replace('\n', "\\n");
        return QStringLiteral("<%1>").arg(QString::fromLatin1(value.typeName()));
    }

    QObject *target(const QString &name) const {
        if (name == "@root") return root();
        if (name == "@calc") return m_calc;
        if (name == "@programmer") return m_programmer;
        if (name == "@converter") return m_converter;
        if (name == "@datecalc") return m_datecalc;
        if (name == "@finance") return m_finance;
        if (name == "@session") return m_session;
        if (name == "@notepad") return m_notepad;
        if (name == "@sheets") return m_sheets;
        if (name == "@theme") return m_theme;
        if (QQuickItem *item = find(name))
            return item;
        if (QObject *object = root()->findChild<QObject *>(name))
            return object;
        // What a page holds that is no item (a dialog): a page is the
        // loader's visual child only, so the search from the window ends
        // above it.
        for (QQuickItem *each : allItems())
            if (QObject *object = each->findChild<QObject *>(name, Qt::FindDirectChildrenOnly))
                return object;
        return nullptr;
    }

    // The visible item of this name, or a problem.
    QQuickItem *item(const QString &name) {
        QQuickItem *found = find(name);
        if (!found)
            problem(QStringLiteral("no visible item \"%1\"").arg(name));
        return found;
    }

    struct Key {
        Qt::Key key = Qt::Key_unknown;
        QString text;
        Qt::KeyboardModifiers modifiers;
        bool valid = false;
    };

    static Key parseKey(const QString &spec) {
        Key k;
        // "+" itself: "key +" or "key ++ctrl".
        QStringList parts = spec.startsWith('+') ? spec.mid(1).split('+') : spec.split('+');
        if (spec.startsWith('+'))
            parts[0] = QStringLiteral("+");
        const QString name = parts.takeFirst();
        for (const QString &modifier : std::as_const(parts)) {
            if (modifier == "ctrl") k.modifiers |= Qt::ControlModifier;
            else if (modifier == "shift") k.modifiers |= Qt::ShiftModifier;
            else if (modifier == "alt") k.modifiers |= Qt::AltModifier;
            else return k;
        }
        static const QHash<QString, Qt::Key> named = {
            {"Enter", Qt::Key_Enter}, {"Return", Qt::Key_Return}, {"Esc", Qt::Key_Escape}, {"Tab", Qt::Key_Tab},
            {"Backtab", Qt::Key_Backtab}, {"Backspace", Qt::Key_Backspace}, {"Delete", Qt::Key_Delete},
            {"Space", Qt::Key_Space}, {"Up", Qt::Key_Up}, {"Down", Qt::Key_Down}, {"Left", Qt::Key_Left},
            {"Right", Qt::Key_Right}, {"Home", Qt::Key_Home}, {"End", Qt::Key_End}, {"PageUp", Qt::Key_PageUp},
            {"PageDown", Qt::Key_PageDown}, {"Menu", Qt::Key_Menu},
        };
        bool isNumber = false;
        const int function = name.mid(1).toInt(&isNumber);
        if (named.contains(name)) {
            k.key = named.value(name);
        } else if (name.size() >= 2 && name.startsWith('F') && isNumber && function >= 1 && function <= 12) {
            k.key = Qt::Key(Qt::Key_F1 + function - 1);
        } else if (name.size() == 1) {
            k.text = name;
        } else {
            return k;
        }
        k.valid = true;
        return k;
    }

    void pressKey(const Key &k) {
        if (k.text.isEmpty()) {
            press(k.key, k.modifiers);
            return;
        }
        const QChar c = k.text.at(0);
        // With Ctrl or Alt held a key carries no text: the shortcut's key.
        if (c.unicode() < 128 && (k.modifiers & (Qt::ControlModifier | Qt::AltModifier)))
            press(Qt::Key(c.toUpper().unicode()), k.modifiers);
        else if (c.unicode() < 128)
            QTest::keyClick(m_window, char(c.unicode()), k.modifiers);
        else
            QTest::sendKeyEvent(QTest::Click, m_window, Qt::Key_unknown, k.text, k.modifiers);
        settle();
    }

    void wheel(QQuickItem *over, int notches) {
        const QPointF inside = over->mapToScene(QPointF(over->width() / 2, over->height() / 2));
        QWheelEvent event(inside, m_window->mapToGlobal(inside), QPoint(), QPoint(0, 120 * notches), Qt::NoButton,
                          Qt::NoModifier, Qt::NoScrollPhase, false, Qt::MouseEventNotSynthesized,
                          QPointingDevice::primaryPointingDevice());
        QCoreApplication::sendEvent(m_window, &event);
        settle();
    }

    // Popups open and close with a transition, and a click that comes
    // while one still fades lands on the fading popup: after every
    // instruction, wait until nothing above the window moves any more.
    void calm() {
        QString before;
        for (int i = 0, same = 0; i < 50 && same < 3; ++i) {
            QString now;
            for (QQuickItem *each : allItems())
                if (each->parentItem() && QByteArray(each->parentItem()->metaObject()->className()).contains("Overlay"))
                    now += QStringLiteral("%1 %2 %3 %4;").arg(quintptr(each)).arg(each->isVisible())
                               .arg(each->opacity()).arg(each->scale());
            same = now == before ? same + 1 : 0;
            before = now;
            QTest::qWait(40);
        }
    }

    QString place(QQuickItem *of) const {
        const QRectF r = of->mapRectToScene(QRectF(0, 0, of->width(), of->height()));
        return QStringLiteral("%1,%2 %3x%4").arg(qRound(r.x())).arg(qRound(r.y())).arg(qRound(r.width()))
            .arg(qRound(r.height()));
    }

    void show() {
        say(QStringLiteral("  mode: %1 | title: %2 | window: %3x%4 | focus: %5")
                .arg(mode(), textOf("modeTitle")).arg(m_window->width()).arg(m_window->height()).arg(focusName()));
        if (find("display"))
            say(QStringLiteral("  display: %1 | expression: %2").arg(display(), textOf("expression")));
        say(QStringLiteral("  popup open: %1").arg(overlayBusy() ? "yes" : "no"));
    }

    // Every visible item that shows a text; with `named`, only those with
    // an objectName starting with `prefix`.
    void texts(bool named, const QString &prefix) {
        int count = 0;
        for (QQuickItem *each : allItems()) {
            const QString text = each->property("text").toString();
            const QString name = each->objectName();
            if (!each->isVisible() || text.isEmpty() || (named && (name.isEmpty() || !name.startsWith(prefix))))
                continue;
            // An item inside one that is not shown is not shown either.
            bool hidden = false;
            for (QQuickItem *p = each->parentItem(); p && !hidden; p = p->parentItem())
                hidden = !p->isVisible() || p->opacity() == 0;
            if (hidden)
                continue;
            ++count;
            const QString label = name.isEmpty()
                ? QStringLiteral("<%1>").arg(QString::fromLatin1(each->metaObject()->className()).section('_', 0, 0))
                : name;
            say(QStringLiteral("  %1: \"%2\"%3").arg(label, QString(text).replace('\n', "\\n"),
                                                    each->isEnabled() ? "" : "  (disabled)"));
        }
        if (!count)
            say("  (none)");
    }

    void items(const QString &prefix) {
        int count = 0;
        for (QQuickItem *each : allItems()) {
            const QString name = each->objectName();
            if (!each->isVisible() || name.isEmpty() || !name.startsWith(prefix))
                continue;
            ++count;
            say(QStringLiteral("  %1  %2%3").arg(name, place(each), each->isEnabled() ? "" : "  (disabled)"));
        }
        if (!count)
            say("  (none)");
    }

    void shot(const QString &name, const QString &directory) {
        settle();
        QTest::qWait(100);
        const QImage image = m_window->grabWindow();
        const QString path = directory + "/" + name + ".png";
        if (image.isNull() || !image.save(path)) {
            problem("could not write " + path);
            return;
        }
        say(QStringLiteral("  wrote %1.png (%2x%3)").arg(name).arg(image.width()).arg(image.height()));
    }

    void instruction(const QString &line, const QString &directory) {
        const int space = line.indexOf(' ');
        const QString word = space < 0 ? line : line.left(space);
        const QString rest = space < 0 ? QString() : line.mid(space + 1);
        const QStringList words = rest.split(' ', Qt::SkipEmptyParts);
        const auto needs = [&](int count) {
            if (words.size() >= count)
                return true;
            problem(QStringLiteral("\"%1\" needs %2 word(s) after it").arg(word).arg(count));
            return false;
        };

        if (word == "mode") {
            if (!needs(1)) return;
            if (!Session::modes().contains(words.at(0))) {
                problem(QStringLiteral("no mode \"%1\" (have: %2)").arg(words.at(0), Session::modes().join(' ')));
                return;
            }
            setMode(words.at(0), words.size() > 1 ? words.at(1).toInt() : -1);
        } else if (word == "size") {
            if (!needs(2)) return;
            resize(words.at(0).toInt(), words.at(1).toInt());
        } else if (word == "type") {
            type(rest.toUtf8().constData());
        } else if (word == "key") {
            if (!needs(1)) return;
            const Key k = parseKey(words.at(0));
            if (!k.valid) {
                problem(QStringLiteral("no key \"%1\"").arg(words.at(0)));
                return;
            }
            pressKey(k);
        } else if (word == "click" || word == "rclick" || word == "hover") {
            if (!needs(1)) return;
            QQuickItem *at = item(words.at(0));
            if (!at) return;
            if (word == "click") {
                click(at);
            } else if (word == "rclick") {
                rightClick(at);
            } else {
                QTest::mouseMove(m_window, at->mapToScene(QPointF(at->width() / 2, at->height() / 2)).toPoint());
                settle();
            }
        } else if (word == "clicktext") {
            QQuickItem *at = nullptr;
            for (QQuickItem *each : allItems())
                if (each->isVisible() && each->isEnabled() && each->property("text").toString() == rest)
                    at = each; // the last one lies on top
            if (!at) {
                problem(QStringLiteral("no visible, enabled item with the text \"%1\"").arg(rest));
                return;
            }
            click(at);
        } else if (word == "wheel") {
            if (!needs(2)) return;
            if (QQuickItem *over = item(words.at(0)))
                wheel(over, words.at(1).toInt());
        } else if (word == "wait") {
            if (!needs(1)) return;
            QTest::qWait(qBound(0, words.at(0).toInt(), 10000));
            settle();
        } else if (word == "closepopups") {
            closePopups();
        } else if (word == "restart") {
            reopenWindow();
        } else if (word == "show") {
            show();
        } else if (word == "texts") {
            texts(true, words.value(0));
        } else if (word == "alltexts") {
            texts(false, QString());
        } else if (word == "items") {
            items(words.value(0));
        } else if (word == "get" || word == "set" || word == "expect") {
            if (!needs(word == "get" ? 2 : 3)) return;
            QObject *object = target(words.at(0));
            if (!object) {
                problem(QStringLiteral("nothing called \"%1\"").arg(words.at(0)));
                return;
            }
            const QQmlProperty property(object, words.at(1));
            if (!property.isValid()) {
                problem(QStringLiteral("\"%1\" has no property \"%2\"").arg(words.at(0), words.at(1)));
                return;
            }
            // The value is the rest of the line, spaces and all.
            const QString value = rest.section(' ', 2);
            if (word == "set" && !property.write(value)) {
                problem(QStringLiteral("cannot write %1.%2").arg(words.at(0), words.at(1)));
                return;
            }
            settle();
            const QString now = shown(property.read());
            if (word == "expect" && now != value)
                problem(QStringLiteral("%1.%2 = %3, expected %4").arg(words.at(0), words.at(1), now, value));
            else
                say(QStringLiteral("  %1%2.%3 = %4").arg(word == "expect" ? "ok: " : "", words.at(0), words.at(1), now));
        } else if (word == "eval" || word == "check") {
            if (!needs(2)) return;
            QObject *object = target(words.at(0));
            if (!object) {
                problem(QStringLiteral("nothing called \"%1\"").arg(words.at(0)));
                return;
            }
            QQmlContext *context = qmlContext(object);
            QQmlExpression expression(context ? context : m_engine->rootContext(), object, rest.section(' ', 1));
            const QVariant value = expression.evaluate();
            settle();
            if (expression.hasError())
                problem(expression.error().toString());
            else if (word == "eval")
                say("  = " + shown(value));
            else if (value.typeId() == QMetaType::Bool && value.toBool())
                say("  ok: true");
            else
                problem(QStringLiteral("not true: %1 (it is %2)").arg(rest.section(' ', 1), shown(value)));
        } else if (word == "absent") {
            if (!needs(1)) return;
            if (find(words.at(0)))
                problem(QStringLiteral("\"%1\" is there").arg(words.at(0)));
            else
                say(QStringLiteral("  ok: no \"%1\"").arg(words.at(0)));
        } else if (word == "clipboard" || word == "expectclipboard") {
            const QString held = QGuiApplication::clipboard()->text().replace('\n', "\\n").replace('\t', "\\t");
            if (word == "expectclipboard" && held != rest)
                problem(QStringLiteral("the clipboard holds %1, expected %2").arg(held, rest));
            else
                say(QStringLiteral("  %1clipboard: %2").arg(word == "clipboard" ? "" : "ok: ", held));
        } else if (word == "shot") {
            if (!needs(1)) return;
            shot(words.at(0), directory);
        } else if (word == "theme") {
            if (!needs(1)) return;
            QString from = rest.trimmed();
            if (from.startsWith("~/"))
                from = QDir::homePath() + from.mid(1);
            if (!QFileInfo::exists(from + "/colors.toml") && QFileInfo::exists(from + "/theme/colors.toml"))
                from += "/theme";
            if (!QFileInfo::exists(from + "/colors.toml")) {
                problem(QStringLiteral("no colors.toml in %1").arg(rest.trimmed()));
                return;
            }
            // Only the two files calc reads for its colours and controls.
            for (const char *name : {"colors.toml", "shell.toml"}) {
                const QString target = m_dir.filePath(QStringLiteral("theme/theme/") + name);
                QFile::remove(target);
                if (QFileInfo::exists(from + '/' + name))
                    QFile::copy(from + '/' + name, target);
            }
            m_theme->reload();
            settle();
            say(QStringLiteral("  colours of %1 (%2)").arg(QDir::cleanPath(from), m_theme->dark() ? "dark" : "light"));
        } else {
            problem(QStringLiteral("unknown instruction \"%1\"").arg(word));
        }
    }

    // Plays the script in a window of its own, opened in the notepad with
    // nothing saved, and returns how many problems it met.
    int play(const QStringList &lines, const QString &directory) {
        m_log.clear();
        m_problems = 0;
        openWindow("standard");
        if (QTest::currentTestFailed()) {
            // A window built half way is closed as well: it put back the
            // message handler and frees what it had made.
            closeWindow();
            return 1;
        }
        startTest();
        for (QString line : lines) {
            // A script saved with Windows line endings.
            if (line.endsWith('\r'))
                line.chop(1);
            if (line.trimmed().isEmpty() || line.startsWith('#'))
                continue;
            say("> " + line);
            instruction(QString(line).replace("$OUT", directory), directory);
            calm();
            for (const QString &warning : std::as_const(s_warnings))
                problem("QML warning: " + warning);
            s_warnings.clear();
            if (QTest::currentTestFailed()) {
                problem("stopped here: the window did not do what the instruction needs");
                break;
            }
        }
        say(m_problems ? QStringLiteral("%1 problem(s)").arg(m_problems) : QStringLiteral("no problems"));
        closeWindow();
        // The next script starts with nothing saved.
        for (const char *folder : {"state", "config", "language"})
            QDir(m_dir.filePath(folder)).removeRecursively();
        return m_problems;
    }

private slots:
    // The probe itself: it drives the window, reads it, keeps the session
    // over a restart, writes a PNG, and reports what it cannot do.
    void scriptDrivesTheWindow() {
        const QString directory = m_dir.filePath("probe");
        QVERIFY(QDir().mkpath(directory));
        const int problems = play({"# a comment", "", "mode simple", "type 2+3*4=", "expect display text 20", "show",
                                   "mode scientific", "type 2+3*4=", "expect display text 14", "shot one", "restart",
                                   "get @session mode", "expect @root mode scientific", "click key_7",
                                   "expect display text 7", "items key_7", "texts modeTitle",
                                   "eval @root mode.toUpperCase() + \" in $OUT\"", "check @root mode === \"scientific\"",
                                   "absent suggestions", "key c+ctrl", "expectclipboard 7"},
                                  directory);
        QVERIFY(!QTest::currentTestFailed());
        const QString log = m_log.join('\n');
        QVERIFY2(problems == 0, qPrintable(log));
        QVERIFY2(log.contains("> mode simple\n> type 2+3*4=\n> expect display text 20\n  ok: display.text = 20\n"),
                 qPrintable(log));
        QVERIFY2(log.contains("  mode: simple | title: Simple | window: 400x640 | focus: keyHandler\n"
                              "  display: 20 | expression: 5 × 4 =\n  popup open: no\n"),
                 qPrintable(log));
        QVERIFY2(log.contains("  ok: display.text = 14\n"), qPrintable(log));
        QVERIFY2(log.contains("> shot one\n  wrote one.png (400x640)\n"), qPrintable(log));
        const QImage image(directory + "/one.png");
        QCOMPARE(image.size(), QSize(400, 640));
        // Not one flat colour: the window was drawn.
        QVERIFY(image.pixel(10, 10) != image.pixel(200, 600) || image.pixel(10, 10) != image.pixel(350, 100));
        // The restart opened where calc was closed.
        QVERIFY2(log.contains("> get @session mode\n  @session.mode = scientific\n"
                              "> expect @root mode scientific\n  ok: @root.mode = scientific\n"),
                 qPrintable(log));
        QVERIFY2(log.contains("> items key_7\n  key_7  "), qPrintable(log));
        QVERIFY2(log.contains("> texts modeTitle\n  modeTitle: \"Scientific\"\n"), qPrintable(log));
        QVERIFY2(log.contains("  = SCIENTIFIC in " + directory + "\n"), qPrintable(log));
        QVERIFY2(log.contains("> check @root mode === \"scientific\"\n  ok: true\n"), qPrintable(log));
        QVERIFY2(log.contains("> absent suggestions\n  ok: no \"suggestions\"\n"), qPrintable(log));
        QVERIFY2(log.contains("> expectclipboard 7\n  ok: clipboard: 7\n"), qPrintable(log));
        QVERIFY2(log.endsWith("no problems"), qPrintable(log));
    }

    // What the probe cannot do is a problem, each with its reason, and the
    // script goes on.
    void scriptSaysWhatItCannotDo() {
        const int problems = play({"mode simple", "nonsense here", "click no_such_item", "type 7",
                                   "expect display text 8", "key Nokey", "mode nowhere", "get display nothing",
                                   "get nobody text", "size 400", "check @root mode === \"standard\"",
                                   "check @root mode", "absent display", "key c+ctrl", "expectclipboard 8",
                                   "expect display text 7"},
                                  m_dir.path());
        QVERIFY(!QTest::currentTestFailed());
        const QString log = m_log.join('\n');
        QCOMPARE(problems, 12);
        for (const char *expected : {"  !! unknown instruction \"nonsense\"", "  !! no visible item \"no_such_item\"",
                                     "  !! display.text = 7, expected 8", "  !! no key \"Nokey\"",
                                     "  !! no mode \"nowhere\" (have: ", "  !! \"display\" has no property \"nothing\"",
                                     "  !! nothing called \"nobody\"", "  !! \"size\" needs 2 word(s) after it",
                                     "  !! not true: mode === \"standard\" (it is false)",
                                     "  !! not true: mode (it is simple)", "  !! \"display\" is there",
                                     "  !! the clipboard holds 7, expected 8",
                                     "  ok: display.text = 7\n12 problem(s)"})
            QVERIFY2(log.contains(QString::fromUtf8(expected)), qPrintable(log));
    }

    // "theme" takes the colours of another theme folder (an Omarchy theme,
    // or its state folder with the theme in "theme/"), so a look can be
    // checked in the colours someone really uses; nothing else is read. The
    // next script starts in the test theme again.
    void themeComesFromAFolder() {
        const QString folder = m_dir.filePath("light-theme/theme");
        QVERIFY(QDir().mkpath(folder));
        writeFile(folder + "/colors.toml", "mode = \"light\"\naccent = \"#3366cc\"\nbackground = \"#fafafa\"\n"
                                           "lighter_background = \"#ffffff\"\nforeground = \"#111111\"\n"
                                           "muted = \"#666666\"\nselection = \"#dddddd\"\nred = \"#cc0000\"\n");
        const int problems = play({"check @theme dark", "theme " + m_dir.filePath("light-theme"),
                                   "check @theme !dark && background == \"#fafafa\" && muted == \"#666666\"",
                                   "theme " + folder, "check @theme accent == \"#3366cc\"",
                                   "theme " + m_dir.filePath("nowhere")},
                                  m_dir.path());
        QVERIFY(!QTest::currentTestFailed());
        const QString log = m_log.join('\n');
        QCOMPARE(problems, 1);
        QVERIFY2(log.contains("  colours of " + m_dir.filePath("light-theme/theme") + " (light)\n"), qPrintable(log));
        QVERIFY2(log.contains("  !! no colors.toml in " + m_dir.filePath("nowhere")), qPrintable(log));
        // The next window has the test theme again.
        QCOMPARE(play({"check @theme dark && background == \"#101014\""}, m_dir.path()), 0);
    }

    // The scripts that come with calc (tools/ui-probe) stay true: each one
    // plays without a problem.
    // PR #5 review: a script saved with Windows line endings plays like
    // any other; the "\r" left by the split is not part of the words.
    void windowsLineEndingsPlay() {
        const int problems = play({"mode scientific\r", "expect @root mode scientific\r", "type 2+3=\r",
                                   "expect display text 5\r"},
                                  m_dir.path());
        QVERIFY2(problems == 0, qPrintable(m_log.join('\n')));
    }

    void shippedScriptsPlay_data() {
        QTest::addColumn<QString>("path");
        const QDir scripts(QStringLiteral(CALC_SOURCE_DIR "/tools/ui-probe"));
        const QStringList names = scripts.entryList({"*.txt"}, QDir::Files, QDir::Name);
        for (const QString &name : names)
            QTest::newRow(qPrintable(name)) << scripts.filePath(name);
        QVERIFY2(!names.isEmpty(), qPrintable("no scripts in " + scripts.path()));
    }

    void shippedScriptsPlay() {
        QFETCH(QString, path);
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QString directory = m_dir.filePath("shipped/" + QFileInfo(path).completeBaseName());
        QVERIFY(QDir().mkpath(directory));
        const int problems = play(QString::fromUtf8(file.readAll()).split('\n'), directory);
        QVERIFY2(problems == 0, qPrintable(m_log.join('\n')));
    }

    // bin/ui-probe: plays the script named in CALC_UI_SCRIPT and writes the
    // log and the PNGs to CALC_UI_OUT.
    void runScript() {
        const QString script = qEnvironmentVariable("CALC_UI_SCRIPT");
        if (script.isEmpty())
            QSKIP("set CALC_UI_SCRIPT to play a script (bin/ui-probe)");
        QFile file(script);
        QVERIFY2(file.open(QIODevice::ReadOnly), qPrintable("cannot read " + script));
        const QString directory = qEnvironmentVariable("CALC_UI_OUT", script + ".out");
        QVERIFY(QDir().mkpath(directory));
        const int problems = play(QString::fromUtf8(file.readAll()).split('\n'), directory);
        writeFile(directory + "/log.txt", (m_log.join('\n') + '\n').toUtf8());
        QVERIFY2(problems == 0, qPrintable(QStringLiteral("%1 problem(s), see %2/log.txt").arg(problems).arg(directory)));
    }
};

CALC_TEST(UiProbeTests)
#include "test_ui_probe.moc"
