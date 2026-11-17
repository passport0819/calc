// calc-probe: drives calc's engines from the command line, without a window,
// so behaviour can be checked quickly (by hand or by a script). Nothing goes
// online and nothing of the real calc is read or written: settings, state and
// exchange rate files live in a temporary directory, and the exchange rates
// are the ones that ship with libqalculate.
//
//   calc-probe notepad [--always key=option ...] < text
//       stdin is the whole notepad (one calculation per line); prints every
//       line with state, result, "read as", message and questions.
//   calc-probe sci | std | prog | conv   < lines
//       every stdin line is one fresh session: tokens separated by spaces,
//       each a press() command or a meta token starting with "@".
//   calc-probe date < lines
//       "diff 2026-01-31 2026-03-01" or "add 2026-01-31 1 0 0" /
//       "sub 2026-03-31 0 1 0" (years months days).
//   calc-probe commands
//       lists the commands of every engine.
//
// Meta tokens:
//   all:   @key:<k>[+ctrl][+shift][+alt][+keypad]   one key press through handleKey();
//          <k> is a character or Enter, Return, Esc, Delete, Backspace, F1…F12
//          @paste:<text>  @copy  @show (print the state here too)
//   sci/std: @angle=DEG|RAD|GRAD  @mem:<MS|MR|M+|M-|MC>[:index]  @hist:<index>
//            @delhist:<index>  @clearhist
//   prog:  @radix=16|10|8|2  @word=64|32|16|8  @shift=arithmetic|logical|rotate|rotatecarry
//          @bit=<n>  @mem:<…>[:index]
//   conv:  @cat=<name or index>  @from=<unit name or index>  @to=<…>  @field=0|1
//          @swap  @units (list the category's units)
// A token "_" stands for a space inside @paste (e.g. @paste:1_000).

#include <QGuiApplication>
#include <QDate>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTextStream>
#include <QUrl>

#include "calcengine.h"
#include "converter.h"
#include "datecalc.h"
#include "notepad.h"
#include "programmer.h"
#include "qalc.h"
#include "ratetable.h"

namespace {

QTextStream out(stdout);

struct KeyPress {
    int key = 0;
    QString text;
    int modifiers = 0;
    bool valid = false;
};

KeyPress parseKey(QString spec) {
    KeyPress k;
    QStringList parts = spec.split('+');
    // "+" itself as the key: "@key:+" or "@key:++ctrl".
    if (spec.startsWith('+')) {
        parts = spec.mid(1).split('+');
        parts[0] = QStringLiteral("+");
    }
    const QString name = parts.takeFirst();
    for (const QString &m : std::as_const(parts)) {
        if (m == "ctrl") k.modifiers |= Qt::ControlModifier;
        else if (m == "shift") k.modifiers |= Qt::ShiftModifier;
        else if (m == "alt") k.modifiers |= Qt::AltModifier;
        else if (m == "keypad") k.modifiers |= Qt::KeypadModifier;
        else return k;
    }
    static const QHash<QString, int> named = {
        {"Enter", Qt::Key_Enter}, {"Return", Qt::Key_Return}, {"Esc", Qt::Key_Escape},
        {"Delete", Qt::Key_Delete}, {"Backspace", Qt::Key_Backspace}, {"Space", Qt::Key_Space},
        {"Up", Qt::Key_Up}, {"Down", Qt::Key_Down}, {"Tab", Qt::Key_Tab},
    };
    if (named.contains(name)) {
        k.key = named.value(name);
    } else if (name.size() >= 2 && name.startsWith('F') && name.mid(1).toInt() >= 1 && name.mid(1).toInt() <= 12) {
        k.key = Qt::Key_F1 + name.mid(1).toInt() - 1;
    } else if (name.size() == 1) {
        const QChar c = name.at(0);
        k.key = c.toUpper().unicode();
        // With Ctrl or Alt held, Qt delivers no printable text.
        if (!(k.modifiers & (Qt::ControlModifier | Qt::AltModifier)))
            k.text = name;
    } else {
        return k;
    }
    k.valid = true;
    return k;
}

QString list(const QVariantList &values) {
    QStringList items;
    for (const QVariant &v : values) {
        if (v.typeId() == QMetaType::QVariantMap)
            items << QString::fromUtf8(QJsonDocument(QJsonObject::fromVariantMap(v.toMap())).toJson(QJsonDocument::Compact));
        else
            items << v.toString();
    }
    return "[" + items.join(" | ") + "]";
}

void showCalc(const CalcEngine &e) {
    out << "  display: " << e.display() << "\n  expression: " << e.expression() << "\n";
    if (e.error())
        out << "  error: yes, disabled: " << e.disabledCommands().join(' ') << "\n";
    if (e.openParens())
        out << "  openParens: " << e.openParens() << "\n";
    if (e.scientific())
        out << "  angle: " << e.angleUnit() << (e.feNotation() ? ", F-E on" : "") << "\n";
    if (!e.memory().isEmpty())
        out << "  memory: " << list(e.memory()) << "\n";
    if (!e.history().isEmpty())
        out << "  history: " << list(e.history()) << "\n";
}

void showProg(const ProgrammerEngine &e) {
    out << "  display: " << e.display() << "\n  expression: " << e.expression() << "\n";
    out << "  HEX " << e.hex() << "  DEC " << e.dec() << "  OCT " << e.oct() << "  BIN " << e.bin() << "\n";
    out << "  radix " << e.radix() << ", " << e.wordSizeName() << ", shift " << e.shiftMode() << "\n";
    if (e.error())
        out << "  error: yes\n";
    if (e.openParens())
        out << "  openParens: " << e.openParens() << "\n";
    if (!e.memory().isEmpty())
        out << "  memory: " << list(e.memory()) << "\n";
}

void showConv(const Converter &c) {
    const QVariantList units = c.currentUnits();
    auto unit = [&](int i) { return i >= 0 && i < units.size() ? units.at(i).toMap().value("name").toString() : QString("?"); };
    out << "  " << c.categories().value(c.category()) << ": " << c.fromValue() << " " << unit(c.fromUnit()) << "  =  "
        << c.toValue() << " " << unit(c.toUnit()) << "   (active field " << c.activeField() << ")\n";
    if (!c.suggestions().isEmpty())
        out << "  about equal to: " << list(c.suggestions()) << "\n";
    if (c.isCurrency())
        out << "  rates: " << c.ratesDate() << " | " << c.ratesStatus() << " | " << c.currencyRatio() << "\n";
}

int indexOfUnit(const Converter &c, const QString &wanted) {
    bool isNumber = false;
    const int n = wanted.toInt(&isNumber);
    if (isNumber)
        return n;
    const QVariantList units = c.currentUnits();
    const QString name = QString(wanted).replace('_', ' ');
    for (int i = 0; i < units.size(); ++i) {
        const QVariantMap u = units.at(i).toMap();
        if (u.value("name").toString().compare(name, Qt::CaseInsensitive) == 0
            || u.value("abbreviation").toString() == name)
            return i;
    }
    return -1;
}

template <typename Engine>
bool commonMeta(Engine &e, const QString &token) {
    if (token.startsWith("@key:")) {
        const KeyPress k = parseKey(token.mid(5));
        if (!k.valid) {
            out << "  ?? bad key " << token << "\n";
            return true;
        }
        const bool used = e.handleKey(k.key, k.text, k.modifiers);
        if (!used)
            out << "  (key " << token.mid(5) << " not used)\n";
        return true;
    }
    if (token.startsWith("@paste:")) {
        const bool ok = e.paste(token.mid(7).replace('_', ' '));
        out << "  paste " << (ok ? "accepted" : "refused") << "\n";
        return true;
    }
    if (token == "@copy") {
        out << "  copy: " << e.copyText() << "\n";
        return true;
    }
    return false;
}

void runCalc(bool scientific, QTextStream &in) {
    QString line;
    while (in.readLineInto(&line)) {
        if (line.trimmed().isEmpty() || line.startsWith('#'))
            continue;
        CalcEngine e;
        e.setScientific(scientific);
        out << "> " << line << "\n";
        const QStringList tokens = line.split(' ', Qt::SkipEmptyParts);
        for (const QString &t : tokens) {
            if (commonMeta(e, t)) continue;
            if (t == "@show") showCalc(e);
            else if (t.startsWith("@angle=")) e.setAngleUnit(t.mid(7));
            else if (t.startsWith("@mem:")) {
                const QStringList p = t.mid(5).split(':');
                e.memoryAction(p.value(0), p.size() > 1 ? p.value(1).toInt() : -1);
            } else if (t.startsWith("@hist:")) e.recallHistory(t.mid(6).toInt());
            else if (t.startsWith("@delhist:")) e.deleteHistory(t.mid(9).toInt());
            else if (t == "@clearhist") e.clearHistory();
            else if (t.startsWith('@')) out << "  ?? unknown meta " << t << "\n";
            else {
                if (!CalcEngine::allCommands().contains(t))
                    out << "  ?? unknown command " << t << "\n";
                e.press(t);
            }
        }
        showCalc(e);
    }
}

void runProg(QTextStream &in) {
    QString line;
    while (in.readLineInto(&line)) {
        if (line.trimmed().isEmpty() || line.startsWith('#'))
            continue;
        ProgrammerEngine e;
        out << "> " << line << "\n";
        const QStringList tokens = line.split(' ', Qt::SkipEmptyParts);
        for (const QString &t : tokens) {
            if (commonMeta(e, t)) continue;
            if (t == "@show") showProg(e);
            else if (t.startsWith("@radix=")) e.setRadix(t.mid(7).toInt());
            else if (t.startsWith("@word=")) e.setWordSize(t.mid(6).toInt());
            else if (t.startsWith("@shift=")) e.setShiftMode(t.mid(7));
            else if (t.startsWith("@bit=")) e.toggleBit(t.mid(5).toInt());
            else if (t.startsWith("@mem:")) {
                const QStringList p = t.mid(5).split(':');
                e.memoryAction(p.value(0), p.size() > 1 ? p.value(1).toInt() : -1);
            } else if (t.startsWith('@')) out << "  ?? unknown meta " << t << "\n";
            else e.press(t);
        }
        showProg(e);
    }
}

void runConv(RateTable *rates, QTextStream &in) {
    QString line;
    while (in.readLineInto(&line)) {
        if (line.trimmed().isEmpty() || line.startsWith('#'))
            continue;
        Converter c(rates);
        out << "> " << line << "\n";
        const QStringList tokens = line.split(' ', Qt::SkipEmptyParts);
        for (const QString &t : tokens) {
            if (commonMeta(c, t)) continue;
            if (t == "@show") showConv(c);
            else if (t.startsWith("@cat=")) {
                bool isNumber = false;
                int index = t.mid(5).toInt(&isNumber);
                if (!isNumber) {
                    index = -1;
                    const QStringList cats = c.categories();
                    for (int i = 0; i < cats.size(); ++i)
                        if (cats.at(i).startsWith(QString(t.mid(5)).replace('_', ' '), Qt::CaseInsensitive)) { index = i; break; }
                }
                if (index < 0) out << "  ?? unknown category " << t << " (have: " << c.categories().join(", ") << ")\n";
                else c.setCategory(index);
            } else if (t.startsWith("@from=") || t.startsWith("@to=")) {
                const bool from = t.startsWith("@from=");
                const int index = indexOfUnit(c, t.mid(from ? 6 : 4));
                if (index < 0) out << "  ?? unknown unit " << t << "\n";
                else if (from) c.setFromUnit(index);
                else c.setToUnit(index);
            } else if (t.startsWith("@field=")) c.setActiveField(t.mid(7).toInt());
            else if (t == "@swap") c.swap();
            else if (t == "@units") out << "  units: " << list(c.currentUnits()) << "\n";
            else if (t.startsWith('@')) out << "  ?? unknown meta " << t << "\n";
            else c.press(t);
        }
        showConv(c);
    }
}

void runDate(QTextStream &in) {
    DateCalc d;
    QString line;
    while (in.readLineInto(&line)) {
        if (line.trimmed().isEmpty() || line.startsWith('#'))
            continue;
        out << "> " << line << "\n";
        const QStringList p = line.split(' ', Qt::SkipEmptyParts);
        const QDate a = QDate::fromString(p.value(1), Qt::ISODate);
        if (p.value(0) == "diff") {
            const QDate b = QDate::fromString(p.value(2), Qt::ISODate);
            const QVariantMap r = d.difference(a, b);
            out << "  " << r.value("text").toString() << " | " << r.value("days").toString()
                << (r.value("same").toBool() ? " | same" : "") << (r.value("failed").toBool() ? " | failed" : "") << "\n";
        } else if (p.value(0) == "add" || p.value(0) == "sub") {
            out << "  " << d.addText(a, p.value(0) == "sub", p.value(2).toInt(), p.value(3).toInt(), p.value(4).toInt()) << "\n";
        } else {
            out << "  ?? use: diff DATE DATE | add DATE Y M D | sub DATE Y M D\n";
        }
    }
}

void runNotepad(const QString &settingsPath, const QStringList &always, QTextStream &in) {
    Notepad pad(settingsPath);
    QString text = in.readAll();
    if (text.endsWith('\n'))
        text.chop(1);
    // The cursor sits behind the end; without an AI client nothing is asked.
    pad.edit(text, text.size());
    for (const QString &a : always) {
        const int eq = a.indexOf('=');
        if (eq > 0)
            pad.answer(0, a.left(eq), a.mid(eq + 1), true);
    }
    const QStringList typed = text.split('\n');
    const QVariantList lines = pad.lines();
    for (int i = 0; i < lines.size(); ++i) {
        const QVariantMap m = lines.at(i).toMap();
        out << "> " << typed.value(i) << "\n";
        out << "  state: " << m.value("state").toString();
        if (!m.value("result").toString().isEmpty())
            out << "   result: " << m.value("result").toString();
        if (!m.value("ratesDate").toString().isEmpty())
            out << "   (" << m.value("ratesDate").toString() << ")";
        out << "\n";
        if (!m.value("readAs").toString().isEmpty())
            out << "  read as: " << m.value("readAs").toString() << "\n";
        if (!m.value("message").toString().isEmpty())
            out << "  message: " << m.value("message").toString() << "\n";
        if (!m.value("name").toString().isEmpty())
            out << "  name: " << m.value("name").toString() << "\n";
        if (!m.value("number").toString().isEmpty())
            out << "  number: " << m.value("number").toString() << "\n";
        const QVariantList questions = m.value("questions").toList();
        for (const QVariant &q : questions) {
            const QVariantMap qm = q.toMap();
            out << "  question " << qm.value("key").toString() << " (" << qm.value("subject").toString() << "): "
                << qm.value("options").toStringList().join(" / ") << "  [" << qm.value("labels").toStringList().join(" / ") << "]\n";
        }
        const QVariantList remembered = m.value("remembered").toList();
        for (const QVariant &r : remembered)
            out << "  remembered: " << r.toMap().value("key").toString() << " = " << r.toMap().value("label").toString() << "\n";
    }
}

} // namespace

int main(int argc, char *argv[]) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    qputenv("QT_QPA_PLATFORMTHEME", "");
    QTemporaryDir dir;
    // Nothing of the real calc: its settings, session and caches stay untouched.
    qputenv("XDG_STATE_HOME", dir.filePath("state").toUtf8());
    qputenv("XDG_CONFIG_HOME", dir.filePath("config").toUtf8());
    qputenv("XDG_CACHE_HOME", dir.filePath("cache").toUtf8());
    QGuiApplication app(argc, argv);
    QStringList args = app.arguments().mid(1);
    const QString mode = args.isEmpty() ? QString() : args.takeFirst();
    QTextStream in(stdin);

    if (mode == "commands") {
        out << "sci/std: " << CalcEngine::allCommands().join(' ') << "\n";
        out << "prog: 0-9 hexA-hexF + - * / mod and or xor not nand nor lsh rsh rol ror rolc rorc rshl negate ( ) CE C back =\n";
        out << "conv: 0-9 . back CE C negate\n";
        Converter c(dir.filePath("rates"), QUrl::fromLocalFile(dir.filePath("none.json")),
                    QUrl::fromLocalFile(dir.filePath("none-market.json")));
        out << "conv categories: " << c.categories().join(", ") << "\n";
        return 0;
    }
    if (mode == "sci" || mode == "std") {
        runCalc(mode == "sci", in);
    } else if (mode == "prog") {
        runProg(in);
    } else if (mode == "date") {
        runDate(in);
    } else if (mode == "conv" || mode == "notepad") {
        // The rates that ship with libqalculate; the file:// addresses do
        // not exist, so the table stays "offline" and never fetches.
        Qalc::setRatesDir(dir.filePath("rates/qalculate"));
        RateTable rates(dir.filePath("rates"), QUrl::fromLocalFile(dir.filePath("none.json")),
                        QUrl::fromLocalFile(dir.filePath("none-market.json")));
        if (mode == "conv") {
            runConv(&rates, in);
        } else {
            QStringList always;
            while (args.size() >= 2 && args.first() == "--always") {
                args.removeFirst();
                always << args.takeFirst();
            }
            runNotepad(dir.filePath("settings.json"), always, in);
        }
    } else {
        out << "usage: calc-probe notepad|sci|std|prog|conv|date|commands  (see tools/probe/probe.cpp)\n";
        return 2;
    }
    out.flush();
    return 0;
}
