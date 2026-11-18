#include "notepad.h"

#include <QLocale>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTimer>

#include <algorithm>

#include "calcengine.h"
#include "freetext.h"
#include "qalc.h"

namespace {

// Every notepad gets its own range of reference slots in libqalculate, so
// two notepads (in the tests) never overwrite each other's names.
int s_nextSlotBase = 0;
constexpr int SlotsPerNotepad = 100000;

QString defaultAiCachePath(const QString &settingsPath) {
    // Beside the settings of a test, else in calc's state directory.
    if (!settingsPath.isEmpty())
        return QFileInfo(settingsPath).absolutePath() + QStringLiteral("/ai-cache.json");
    QString state = qEnvironmentVariable("XDG_STATE_HOME");
    if (state.isEmpty())
        state = QDir::homePath() + QStringLiteral("/.local/state");
    return state + QStringLiteral("/calc/ai-cache.json");
}

// Lines whose "not understood" the AI may try to mend.
bool aiCanHelp(const QVariantMap &map) {
    return map.value("state").toString() == QLatin1String("error")
           && map.value("message").toString().startsWith(QLatin1String("not understood"));
}

// The AI cache keeps at most this many answers, the newest.
constexpr int AiCacheSize = 2000;

QString defaultSettingsPath(const QString &path) {
    if (!path.isEmpty())
        return path;
    QString config = qEnvironmentVariable("XDG_CONFIG_HOME");
    if (config.isEmpty())
        config = QDir::homePath() + QStringLiteral("/.config");
    return config + QStringLiteral("/calc/settings.json");
}

// The parts of a line: what is calculated sits between exprStart and
// exprEnd; before it may stand a label ("Rent: ") or a name ("Rent = "),
// after it a comment ("# monthly").
struct LineParts {
    QString name;
    int exprStart = 0;
    int exprEnd = 0;
    bool comment = false;
    bool label = false;
};

const QRegularExpression &labelPattern() {
    // Text with a letter and no digit, then a colon right after it: "Rent:",
    // "Strom April:". "Miete : 2" with a space before ':' divides.
    static const QRegularExpression re(QStringLiteral("^\\s*[^\\d=:#]*\\p{L}[^\\d=:#]*(?<!\\s):\\s*"),
                                       QRegularExpression::UseUnicodePropertiesOption);
    return re;
}

const QRegularExpression &assignmentPattern() {
    // A name of letters, digits, '_' and single spaces, starting with a
    // letter, then '=' that is not '=='.
    static const QRegularExpression re(QStringLiteral("^\\s*([\\p{L}_][\\p{L}\\p{Nd}_]*(?: [\\p{L}_][\\p{L}\\p{Nd}_]*)*)\\s*=(?!=)\\s*"),
                                       QRegularExpression::UseUnicodePropertiesOption);
    return re;
}

LineParts split(const QString &line) {
    LineParts p;
    int end = line.size();
    const int hash = line.indexOf(QLatin1Char('#'));
    const int slashes = line.indexOf(QStringLiteral("//"));
    if (hash >= 0)
        end = hash;
    if (slashes >= 0 && slashes < end)
        end = slashes;
    p.comment = end < line.size();
    const QString body = line.left(end);
    int start = 0;
    const QRegularExpressionMatch label = labelPattern().match(body);
    if (label.hasMatch()) {
        start = label.capturedEnd();
        p.label = true;
    } else {
        const QRegularExpressionMatch assignment = assignmentPattern().match(body);
        if (assignment.hasMatch()) {
            p.name = assignment.captured(1);
            start = assignment.capturedEnd();
        }
    }
    while (start < end && line.at(start).isSpace())
        ++start;
    while (end > start && line.at(end - 1).isSpace())
        --end;
    p.exprStart = start;
    p.exprEnd = end;
    return p;
}

QVariantList questionList(const QList<FreeTextQuestion> &questions) {
    QVariantList list;
    for (const FreeTextQuestion &q : questions) {
        list << QVariantMap{{"key", q.key}, {"subject", q.subject},
                            {"options", q.options}, {"labels", q.labels}};
    }
    return list;
}

// How a remembered answer is shown at the line: "“1,000” as decimal comma".
QString rememberedLabel(const QString &key, const QString &option) {
    if (key == QLatin1String("comma3"))
        return option == QLatin1String("decimal") ? QStringLiteral("x,xxx is a decimal comma")
                                                   : QStringLiteral("x,xxx groups thousands");
    if (key == QLatin1String("dot3"))
        return option == QLatin1String("decimal") ? QStringLiteral("x.xxx is a decimal point")
                                                   : QStringLiteral("x.xxx groups thousands");
    if (key == QLatin1String("pfund"))
        return option == QLatin1String("lb") ? QStringLiteral("Pfund is the pound (453.59 g)")
                                             : QStringLiteral("Pfund is 500 g");
    if (key.startsWith(QLatin1String("bits:")))
        return QStringLiteral("%1 means %2").arg(key.mid(5), option);
    return key;
}

// A name can be used below its line only when the line is complete and has
// a result; "a = 5 +" is still being typed.
bool usable(const QVariantMap &map) {
    return map.value("state").toString() == QLatin1String("ok") && !map.value("result").toString().isEmpty();
}

// True when "(" at index open is closed by the last character.
bool wrapsWhole(const QString &expr, int open) {
    int depth = 0;
    for (int i = open; i < expr.size(); ++i) {
        if (expr.at(i) == QLatin1Char('('))
            ++depth;
        else if (expr.at(i) == QLatin1Char(')') && --depth == 0)
            return i == expr.size() - 1;
    }
    return false;
}

bool isSimpleOperand(const QString &expr) {
    static const QRegularExpression simple(QStringLiteral("^[−-]?[\\d.,]+$|^[\\p{L}_][\\p{L}\\p{Nd}_]*$"),
                                           QRegularExpression::UseUnicodePropertiesOption);
    return simple.match(expr).hasMatch();
}

} // namespace

Notepad::Notepad(const QString &settingsPath, QObject *parent)
    : QObject(parent), m_slotBase(s_nextSlotBase), m_settingsPath(defaultSettingsPath(settingsPath)),
      m_aiModel(Ai::defaultModel()), m_aiCachePath(defaultAiCachePath(settingsPath)) {
    s_nextSlotBase += SlotsPerNotepad;
    loadSettings();
    loadAiCache();
    recalculate(0);
}

void Notepad::setText(const QString &text) {
    if (text == m_text)
        return;
    m_text = text;
    const QStringList lines = text.split(QLatin1Char('\n'));
    int from = 0;
    while (from < lines.size() && from < m_lineTexts.size() && lines.at(from) == m_lineTexts.at(from))
        ++from;
    m_lineTexts = lines;
    emit textChanged();
    recalculate(from);
    emit stateChanged();
}

void Notepad::setCursorLine(int line) {
    line = qBound(0, line, qMax(0, int(m_lines.size()) - 1));
    if (line == m_cursorLine)
        return;
    const int left = m_cursorLine;
    m_cursorLine = line;
    emit cursorLineChanged();
    lineLeft(left);
    int from = int(m_lines.size());
    // The line just left is finished: now the AI may be asked about it.
    if (left >= 0 && left < m_lines.size() && m_lines.at(left).toMap().value("aiHint").toBool())
        from = left;
    // A line the cursor comes back to is being typed again: a question not
    // yet sent waits until it is left (aiSendNext drops the job).
    const QVariantMap entered = m_lines.value(line).toMap();
    if (entered.value("state").toString() == QLatin1String("asking") && entered.value("aiKey").toString() != m_aiAsking)
        from = qMin(from, line);
    if (from < m_lines.size())
        recalculate(from);
    emit currentChanged();
}

void Notepad::edit(const QString &text, int cursorPosition) {
    cursorPosition = qBound(0, cursorPosition, int(text.size()));
    const int line = int(text.left(cursorPosition).count(QLatin1Char('\n')));
    if (text == m_text) {
        setCursorLine(line);
        return;
    }
    const int left = m_cursorLine;
    const bool leftHint = left < m_lines.size() && m_lines.at(left).toMap().value("aiHint").toBool();
    m_text = text;
    const QStringList lines = text.split(QLatin1Char('\n'));
    int from = 0;
    while (from < lines.size() && from < m_lineTexts.size() && lines.at(from) == m_lineTexts.at(from))
        ++from;
    // Leaving a line by typing (Enter) finishes it like leaving it with
    // the cursor.
    if (line != left && leftHint)
        from = qMin(from, left);
    m_lineTexts = lines;
    const bool moved = line != m_cursorLine;
    if (moved) {
        m_cursorLine = line;
        emit cursorLineChanged();
    }
    emit textChanged();
    recalculate(from);
    // Enter, "=" or a key that moves on finishes the line typed before.
    // A line pushed down by Enter at its start is still the one typed.
    if (moved && m_lineTexts.value(line) != m_editedText)
        lineLeft(left);
    m_edited = true;
    m_editedText = m_lineTexts.value(line);
    emit stateChanged();
}

QVariantMap Notepad::current() const {
    return m_cursorLine < m_lines.size() ? m_lines.at(m_cursorLine).toMap() : QVariantMap();
}

int Notepad::lineAt(int position) const {
    position = qBound(0, position, int(m_text.size()));
    return int(m_text.left(position).count(QLatin1Char('\n')));
}

int Notepad::lineStart(int line) const {
    int pos = 0;
    for (int i = 0; i < line && i < m_lineTexts.size(); ++i)
        pos += m_lineTexts.at(i).size() + 1;
    return qMin(pos, int(m_text.size()));
}

QMap<QString, QString> Notepad::choicesFor(const QString &line) const {
    QMap<QString, QString> choices = m_always;
    const QMap<QString, QString> once = m_lineChoices.value(line);
    for (auto it = once.cbegin(); it != once.cend(); ++it)
        choices.insert(it.key(), it.value());
    return choices;
}

QVariantMap Notepad::evaluateLine(int index, const QString &line, const QList<Env> &env) {
    QVariantMap map = evaluatePlain(index, line, env);
    if (!m_ai || !m_aiEnabled || !aiCanHelp(map))
        return map;

    const LineParts parts = split(line);
    const QString prefix = line.left(parts.exprStart);
    const QString expr = line.mid(parts.exprStart, parts.exprEnd - parts.exprStart);
    // Only the names of earlier lines that this line uses go out, never
    // their values.
    QStringList names;
    for (const Env &e : env) {
        const QRegularExpression used(
            QStringLiteral("(?<![\\p{L}\\p{Nd}_])%1(?![\\p{L}\\p{Nd}_])").arg(QRegularExpression::escape(e.name)),
            QRegularExpression::UseUnicodePropertiesOption | QRegularExpression::CaseInsensitiveOption);
        if (e.valid && !names.contains(e.name) && expr.contains(used))
            names << e.name;
    }
    const Ai::Masked masked = Ai::mask(expr.trimmed());
    // A digit calc cannot replace by a placeholder ("A4711", "Q3", a name
    // like "Konto2") would leave the computer: such a line is not sent.
    if (!Ai::clean(masked, names)) {
        map["message"] = map.value("message").toString() + QStringLiteral(" (not sent to the AI: digits calc cannot hide)");
        map["aiNote"] = QStringLiteral("not sent to the AI");
        return map;
    }
    const QString key = names.isEmpty() ? masked.text : masked.text + QStringLiteral("\n") + names.join(QLatin1Char(','));
    const QString plainMessage = map.value("message").toString();

    if (m_aiCache.contains(key)) {
        const AiCached cached = m_aiCache.value(key);
        if (!cached.understood) {
            map["message"] = plainMessage + QStringLiteral(" (AI found no calculation)");
            map["aiNote"] = QStringLiteral("AI: no calculation");
            return map;
        }
        QString aiLine = Ai::unmask(cached.expression, masked.numbers);
        // The answer's names: only those sent, each one sent; a typed minus
        // kept (Ai::namesKept, Ai::signsKept).
        QStringList known;
        for (const Env &e : env)
            known << e.name;
        if (!aiLine.isEmpty()
            && (!Ai::namesKept(cached.expression, names, known) || !Ai::signsKept(masked.text, cached.expression, names)))
            aiLine.clear();
        // Only an expression: calc's own label, name or comment in it would
        // leave part of the answer uncalculated or name the line.
        if (!aiLine.isEmpty()) {
            const LineParts own = split(aiLine);
            if (own.label || own.comment || !own.name.isEmpty() || own.exprStart != 0 || own.exprEnd != aiLine.size())
                aiLine.clear();
        }
        if (!aiLine.isEmpty()) {
            // With the "this time" answers given for the typed line.
            QVariantMap mended = evaluatePlain(index, prefix + aiLine, env, line);
            // Only a complete reading: "partial" would show a number for
            // a cut-off answer ("N2 EUR * N1% +").
            if (mended.value("state").toString() == QLatin1String("ok")) {
                mended["ai"] = true;
                mended["aiLine"] = aiLine;
                return mended;
            }
        }
        map["message"] = plainMessage + QStringLiteral(" (the AI's reading did not work)");
        map["aiNote"] = QStringLiteral("AI reading failed");
        return map;
    }
    if (m_aiFailed.contains(key)) {
        const QString why = m_aiFailed.value(key);
        map["message"] = plainMessage + QStringLiteral(" (%1)").arg(why);
        // The column gets the short form, the info bar the rest: "AI error
        // 404: No endpoints found …" -> "AI error 404", "AI error: answer
        // not in the agreed form: …" -> "AI error: answer not in the agreed form".
        QString note = why.startsWith(QLatin1String("AI")) ? why : QStringLiteral("AI: ") + why;
        static const QRegularExpression httpError(QStringLiteral("^AI error \\d+"));
        const QRegularExpressionMatch http = httpError.match(note);
        if (http.hasMatch()) {
            note = http.captured();
        } else {
            const int colon = int(note.indexOf(QStringLiteral(": "), note.indexOf(QStringLiteral(": ")) + 2));
            if (note.indexOf(QStringLiteral(": ")) >= 0 && colon > 0)
                note = note.left(colon);
        }
        map["aiNote"] = note;
        return map;
    }
    if (index == m_cursorLine) {
        // Still being typed: nothing goes out yet.
        map["aiHint"] = true;
        return map;
    }
    if (!aiHasKey()) {
        map["message"] = plainMessage + QStringLiteral(" (no OpenRouter key for the AI)");
        map["aiNote"] = QStringLiteral("no AI key");
        return map;
    }
    if (m_aiAsking != key && std::none_of(m_aiQueue.cbegin(), m_aiQueue.cend(), [&](const AiJob &j) { return j.key == key; })) {
        m_aiQueue << AiJob{key, masked.text, names};
        QMetaObject::invokeMethod(this, &Notepad::aiSendNext, Qt::QueuedConnection);
    }
    map["state"] = QStringLiteral("asking");
    map["aiKey"] = key;
    map["message"] = QStringLiteral("asking the AI…");
    map["aiNote"] = QStringLiteral("asking the AI");
    return map;
}

QVariantMap Notepad::evaluatePlain(int index, const QString &line, const QList<Env> &env, const QString &choicesLine) {
    const QString choiceKey = choicesLine.isEmpty() ? line : choicesLine;
    QVariantMap map{{"state", "empty"}, {"result", QString()}, {"number", QString()}, {"readAs", QString()},
                    {"message", QString()}, {"name", QString()}, {"questions", QVariantList()},
                    {"remembered", QVariantList()}, {"hasUnit", false}};
    const LineParts parts = split(line);
    QString expr = line.mid(parts.exprStart, parts.exprEnd - parts.exprStart);
    map["name"] = parts.name;
    if (!parts.name.isEmpty() && FreeText::isReserved(parts.name)) {
        // "in = 3" or "h = 8" would change what later lines mean.
        map["state"] = QStringLiteral("error");
        map["message"] = QStringLiteral("“%1” is a word calc reads itself; choose another name").arg(parts.name);
        map["name"] = QString();
        return map;
    }
    // "5 + 3 =": the '=' asks for the result calc shows anyway.
    static const QRegularExpression trailingEquals(QStringLiteral("\\s*=\\s*$"));
    if (parts.name.isEmpty())
        expr.remove(trailingEquals);
    if (expr.trimmed().isEmpty()) {
        if (parts.comment || parts.label)
            map["state"] = QStringLiteral("note");
        else if (!parts.name.isEmpty())
            map["state"] = QStringLiteral("partial");
        return map;
    }

    // Names of earlier lines, the longest first, become references.
    // The latest definition of a name first, then the longest names first.
    QList<Env> names(env.crbegin(), env.crend());
    std::stable_sort(names.begin(), names.end(),
                     [](const Env &a, const Env &b) { return a.name.size() > b.name.size(); });
    QHash<QString, QString> placeholders; // placeholder -> name as defined
    QString withReferences = expr;
    QSet<QString> seen;
    for (const Env &e : std::as_const(names)) {
        if (seen.contains(e.name.toLower()))
            continue; // a later definition of the same name already won
        seen.insert(e.name.toLower());
        const QRegularExpression pattern(
            QStringLiteral("(?<![\\p{L}\\p{Nd}_])%1(?![\\p{L}\\p{Nd}_])").arg(QRegularExpression::escape(e.name)),
            QRegularExpression::UseUnicodePropertiesOption | QRegularExpression::CaseInsensitiveOption);
        if (!withReferences.contains(pattern))
            continue;
        if (!e.valid) {
            map["state"] = QStringLiteral("error");
            map["message"] = QStringLiteral("“%1” has no result").arg(e.name);
            return map;
        }
        const QString placeholder = Qalc::referenceName(m_slotBase + e.slot);
        withReferences.replace(pattern, QLatin1Char(' ') + placeholder + QLatin1Char(' '));
        placeholders.insert(placeholder, e.name);
    }

    const QMap<QString, QString> choices = choicesFor(choiceKey);
    const FreeText::Translation t = FreeText::translate(withReferences, choices);

    QVariantList remembered;
    const QMap<QString, QString> once = m_lineChoices.value(choiceKey);
    for (const QString &key : t.answered)
        if (m_always.contains(key) && !once.contains(key))
            remembered << QVariantMap{{"key", key}, {"label", rememberedLabel(key, m_always.value(key))}};
    map["remembered"] = remembered;

    if (!t.questions.isEmpty()) {
        map["state"] = QStringLiteral("question");
        map["questions"] = questionList(t.questions);
        return map;
    }
    if (t.currency) {
        map["state"] = QStringLiteral("error");
        map["message"] = QStringLiteral("No exchange rate for “%1”").arg(t.unknownWord);
        return map;
    }
    if (!t.unknownWord.isEmpty() || !t.hasValue) {
        if (!t.hasValue) {
            map["state"] = QStringLiteral("note");
            return map;
        }
        map["state"] = QStringLiteral("error");
        map["message"] = QStringLiteral("not understood: “%1”").arg(t.unknownWord);
        return map;
    }
    if (t.english.trimmed().isEmpty()) {
        map["state"] = QStringLiteral("partial");
        return map;
    }

    const Qalc::Result r = Qalc::instance().evaluate(t.english);
    Q_UNUSED(index)
    if (!r.ok) {
        map["state"] = QStringLiteral("error");
        map["message"] = r.error;
        return map;
    }
    QString readAs = r.readAs;
    QStringList keys = placeholders.keys();
    std::sort(keys.begin(), keys.end(), [](const QString &a, const QString &b) { return a.size() > b.size(); });
    for (const QString &key : std::as_const(keys))
        readAs.replace(QRegularExpression(QStringLiteral("\\b%1\\b").arg(key)), placeholders.value(key));
    map["state"] = t.partial ? QStringLiteral("partial") : QStringLiteral("ok");
    map["result"] = r.text;
    map["number"] = r.number;
    map["readAs"] = readAs;
    map["hasUnit"] = r.hasUnit;
    // Every currency result says how old its rates are.
    if (r.ratesDate.isValid()) {
        const QLocale english(QLocale::English, QLocale::UnitedStates);
        // "ECB rates of Nov 13, 2026", "ECB and market rates of …".
        QString source = r.ratesSource;
        source.replace(QStringLiteral(", "), QStringLiteral(" and "));
        map["rates"] = QStringLiteral("%1 rates of %2")
                           .arg(source, english.toString(r.ratesDate, QStringLiteral("MMM d, yyyy")));
        // With the year when it is not this year's, so old rates stand out.
        map["ratesShort"] = english.toString(r.ratesDate, r.ratesDate.year() == QDate::currentDate().year()
                                                              ? QStringLiteral("MMM d")
                                                              : QStringLiteral("MMM d, yyyy"));
    } else if (r.fixedRate) {
        map["rates"] = QStringLiteral("fixed euro rate");
        map["ratesShort"] = QStringLiteral("fixed");
    }
    return map;
}

void Notepad::recalculate(int from) {
    from = qBound(0, from, int(m_lines.size()));
    while (m_lines.size() > from)
        m_lines.removeLast();
    if (m_lineTexts.isEmpty())
        m_lineTexts << QString();

    QList<Env> env;
    for (int i = 0; i < from; ++i) {
        const QVariantMap map = m_lines.at(i).toMap();
        const QString name = map.value("name").toString();
        if (!name.isEmpty())
            env << Env{name, i, usable(map)};
    }
    for (int i = from; i < m_lineTexts.size(); ++i) {
        const QVariantMap map = evaluateLine(i, m_lineTexts.at(i), env);
        const QString name = map.value("name").toString();
        const bool valid = usable(map);
        if (!name.isEmpty()) {
            if (valid)
                Qalc::instance().storeLastAs(m_slotBase + i);
            else
                Qalc::instance().clearReference(m_slotBase + i);
            env << Env{name, i, valid};
        }
        m_lines << map;
    }
    if (m_cursorLine >= m_lines.size()) {
        m_cursorLine = qMax(0, int(m_lines.size()) - 1);
        emit cursorLineChanged();
    }
    emit linesChanged();
    emit currentChanged();
}

QString Notepad::numberOf(int line) const {
    if (line < 0 || line >= m_lines.size())
        return {};
    const QVariantMap map = m_lines.at(line).toMap();
    if (map.value("state").toString() != QLatin1String("ok") || map.value("hasUnit").toBool())
        return {};
    return map.value("number").toString();
}

bool Notepad::memoryKey(const QString &command, int index) {
    if (!m_calc)
        return false;
    if (command == QLatin1String("MC")) {
        if (m_calc->memory().isEmpty())
            return false;
        m_calc->memoryAction(QStringLiteral("MC"), index);
        return true;
    }
    if (command == QLatin1String("MR")) {
        const QString text = m_calc->memoryText(index < 0 ? 0 : index);
        if (text.isEmpty())
            return false;
        emit insertRequested(text);
        return true;
    }
    const QString number = numberOf(m_cursorLine);
    if (number.isEmpty())
        return false;
    return m_calc->memoryWithNumber(command, index, number);
}

bool Notepad::insertHistory(int index) {
    if (!m_calc)
        return false;
    const QVariantList history = m_calc->history();
    if (index < 0 || index >= history.size())
        return false;
    QString result = history.at(index).toMap().value(QStringLiteral("result")).toString();
    result.remove(QLatin1Char(','));
    if (result.isEmpty())
        return false;
    emit insertRequested(result);
    return true;
}

void Notepad::answer(int line, const QString &key, const QString &option, bool always) {
    if (line < 0 || line >= m_lineTexts.size() || key.isEmpty() || option.isEmpty())
        return;
    if (always) {
        m_always.insert(key, option);
        // The answer for this line becomes the remembered one.
        m_lineChoices[m_lineTexts.at(line)].remove(key);
        saveSettings();
        recalculate(0);
    } else {
        m_lineChoices[m_lineTexts.at(line)].insert(key, option);
        recalculate(line);
    }
    emit stateChanged();
}

void Notepad::forget(const QString &key) {
    if (!m_always.remove(key))
        return;
    saveSettings();
    recalculate(0);
}

void Notepad::loadSettings() {
    QFile file(m_settingsPath);
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    const QJsonObject ai = root.value("ai").toObject();
    if (ai.value("enabled").isBool())
        m_aiEnabled = ai.value("enabled").toBool();
    if (!ai.value("model").toString().trimmed().isEmpty())
        m_aiModel = ai.value("model").toString().trimmed();
    const QJsonObject always = root.value("freetext").toObject().value("always").toObject();
    for (auto it = always.begin(); it != always.end(); ++it)
        if (!it.value().toString().isEmpty())
            m_always.insert(it.key(), it.value().toString());
}

bool Notepad::saveSettings() const {
    QJsonObject root;
    QFile existing(m_settingsPath);
    if (existing.open(QIODevice::ReadOnly))
        root = QJsonDocument::fromJson(existing.readAll()).object();
    existing.close();
    QJsonObject always;
    for (auto it = m_always.cbegin(); it != m_always.cend(); ++it)
        always.insert(it.key(), it.value());
    QJsonObject freetext = root.value("freetext").toObject();
    freetext.insert("always", always);
    root.insert("version", 1);
    root.insert("freetext", freetext);
    QJsonObject ai = root.value("ai").toObject();
    ai.insert("enabled", m_aiEnabled);
    root.insert("ai", ai);

    QDir().mkpath(QFileInfo(m_settingsPath).absolutePath());
    QSaveFile file(m_settingsPath);
    if (!file.open(QIODevice::WriteOnly)) {
        qWarning("calc: cannot save %s", qPrintable(m_settingsPath));
        return false;
    }
    file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!file.commit()) {
        qWarning("calc: cannot save %s", qPrintable(m_settingsPath));
        return false;
    }
    return true;
}

void Notepad::setAi(AiClient *client) {
    if (m_ai)
        m_ai->disconnect(this);
    m_ai = client;
    // The new client needs the key too.
    m_aiKeyChecked = false;
    if (m_ai) {
        m_ai->setOptions(Ai::optionsFor(m_aiModel));
        connect(m_ai, &AiClient::answered, this, &Notepad::aiAnswered);
    }
    recalculate(0);
}

void Notepad::setAiEnabled(bool enabled) {
    if (enabled == m_aiEnabled)
        return;
    m_aiEnabled = enabled;
    if (!enabled) {
        m_aiQueue.clear();
        if (m_ai)
            m_ai->cancel();
        m_aiAsking.clear();
    }
    saveSettings();
    emit aiChanged();
    recalculate(0);
}

bool Notepad::aiHasKey() {
    if (!m_aiKeyChecked) {
        m_aiKeyChecked = true;
        const QString key = m_keyLoad ? m_keyLoad() : QString();
        m_aiHasKey = !key.isEmpty();
        if (m_ai)
            m_ai->setKey(key);
    }
    return m_aiHasKey;
}

bool Notepad::setAiKey(const QString &key) {
    // Enter in an empty key field must not remove the saved key.
    if (key.trimmed().isEmpty())
        return false;
    return storeAiKey(key.trimmed());
}

bool Notepad::removeAiKey() {
    return storeAiKey(QString());
}

bool Notepad::storeAiKey(const QString &key) {
    if (!m_keyStore || !m_keyStore(key))
        return false;
    m_aiHasKey = !key.isEmpty();
    m_aiKeyChecked = true;
    if (m_ai)
        m_ai->setKey(key);
    // A new key may succeed where the old one failed.
    m_aiFailed.clear();
    emit aiChanged();
    recalculate(0);
    return true;
}

QVariantMap Notepad::aiReplacement(int line) {
    if (line < 0 || line >= m_lines.size() || line >= m_lineTexts.size())
        return {};
    const QVariantMap map = m_lines.at(line).toMap();
    const QString aiLine = map.value("aiLine").toString();
    if (!map.value("ai").toBool() || aiLine.isEmpty())
        return {};
    const QString text = m_lineTexts.at(line);
    const LineParts parts = split(text);
    // The AI's line was calculated with the "this time" answers given for
    // the sentence; they are kept by line text, so calc's own line takes
    // them over and does not ask again.
    const QString replaced = text.left(parts.exprStart) + aiLine + text.mid(parts.exprEnd);
    const QMap<QString, QString> once = m_lineChoices.value(text);
    for (auto it = once.cbegin(); it != once.cend(); ++it)
        m_lineChoices[replaced].insert(it.key(), it.value());
    const int start = lineStart(line) + parts.exprStart;
    const int end = lineStart(line) + parts.exprEnd;
    return QVariantMap{{"start", start}, {"end", end}, {"text", aiLine}, {"cursor", start + int(aiLine.size())}};
}

void Notepad::setKeyStore(std::function<QString()> load, std::function<bool(const QString &)> store) {
    m_keyLoad = std::move(load);
    m_keyStore = std::move(store);
    m_aiKeyChecked = false;
    emit aiChanged();
}

bool Notepad::aiJobStillWanted(const QString &key) const {
    // A line with that wording still waits for the AI and is not the one
    // being typed.
    for (int i = 0; i < m_lines.size(); ++i) {
        const QVariantMap map = m_lines.at(i).toMap();
        if (i != m_cursorLine && map.value("state").toString() == QLatin1String("asking")
            && map.value("aiKey").toString() == key)
            return true;
    }
    return false;
}

void Notepad::aiSendNext() {
    if (!m_ai || !m_aiAsking.isEmpty())
        return;
    // Checked again now: since it was queued the line may have changed,
    // gone, or the cursor may have come back to it.
    while (!m_aiQueue.isEmpty() && !aiJobStillWanted(m_aiQueue.first().key))
        m_aiQueue.removeFirst();
    if (m_aiQueue.isEmpty())
        return;
    const AiJob job = m_aiQueue.takeFirst();
    m_aiAsking = job.key;
    m_ai->ask(job.masked, job.names);
}

void Notepad::aiAnswered(const QString &, const AiClient::Answer &answer) {
    const QString key = m_aiAsking;
    m_aiAsking.clear();
    if (key.isEmpty())
        return;
    if (answer.status == AiClient::Ok) {
        m_aiCache.insert(key, AiCached{true, answer.expression, ++m_aiCacheOrder});
        saveAiCache();
    } else if (answer.status == AiClient::NotUnderstood) {
        // A model's "no calculation" holds for this session only: a decline
        // now and then must not stick to the wording for good, and nothing
        // on screen could take it back. It is not written to the file.
        m_aiCache.insert(key, AiCached{false, QString(), ++m_aiCacheOrder});
    } else {
        // With its detail ("AI error 404: No endpoints found …", "no allowed
        // providers"), so a wrong model name or a missing provider list can
        // be understood.
        QString why = answer.detail.isEmpty() ? AiClient::describe(answer.status) : answer.detail;
        if (answer.status == AiClient::Failed && !why.startsWith(QLatin1String("AI")))
            why = QStringLiteral("AI error: ") + why;
        m_aiFailed.insert(key, why);
        if (answer.status == AiClient::NoKey || answer.status == AiClient::BadKey) {
            m_aiHasKey = answer.status != AiClient::NoKey && m_aiHasKey;
            emit aiChanged();
        }
    }
    recalculate(0);
    historyFromAi();
    aiSendNext();
}

void Notepad::lineLeft(int index) {
    if (!m_edited)
        return;
    m_edited = false;
    const QString text = m_editedText;
    m_editedText.clear();
    if (!m_calc || text.trimmed().isEmpty())
        return;
    // Decided once the event is over: a typed key moves the editor's
    // cursor before its text changes, so for a moment the cursor seems to
    // be in the next line, and the page coming back from another mode puts
    // the cursor at the start before it goes to the end again.
    QTimer::singleShot(0, this, [this, index, text] {
        if (m_lineTexts.value(m_cursorLine) == text) {
            // Back in the line: it is still being typed.
            if (!m_edited) {
                m_edited = true;
                m_editedText = text;
            }
            return;
        }
        // Where the line is now: where it was, or moved by a change elsewhere.
        const int at = m_lineTexts.value(index) == text ? index : int(m_lineTexts.indexOf(text));
        if (at >= 0)
            lineFinished(at, text);
    });
}

void Notepad::lineFinished(int at, const QString &text) {
    const QVariantMap map = m_lines.value(at).toMap();
    const QString state = map.value("state").toString();
    if (state == QLatin1String("ok")) {
        m_calc->addNotepadEntry(text, map.value("result").toString(), map.value("number").toString());
    } else if (state == QLatin1String("asking") && !m_historyWaiting.contains(text)) {
        m_historyWaiting << text;
        while (m_historyWaiting.size() > 20)
            m_historyWaiting.removeFirst();
    }
}

void Notepad::historyFromAi() {
    if (!m_calc)
        return;
    for (int i = 0; i < m_historyWaiting.size();) {
        const QString text = m_historyWaiting.at(i);
        const int at = int(m_lineTexts.indexOf(text));
        const QString state = at < 0 ? QString() : m_lines.value(at).toMap().value("state").toString();
        if (state == QLatin1String("asking")) {
            ++i;
            continue;
        }
        if (state == QLatin1String("ok") && at != m_cursorLine) {
            const QVariantMap map = m_lines.value(at).toMap();
            m_calc->addNotepadEntry(text, map.value("result").toString(), map.value("number").toString());
        }
        m_historyWaiting.removeAt(i);
    }
}

void Notepad::loadAiCache() {
    QFile file(m_aiCachePath);
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    // Answers of another model are not this model's.
    if (root.value("model").toString() != m_aiModel)
        return;
    const QJsonObject entries = root.value("entries").toObject();
    for (auto it = entries.begin(); it != entries.end(); ++it) {
        const QJsonObject e = it.value().toObject();
        // Only readings: a "no calculation" in an older file is dropped
        // (it holds for one session).
        if (e.value("understood").toBool(false) && !e.value("expression").toString().isEmpty()) {
            // "order" counts the answers; files without it are the oldest.
            const quint64 order = quint64(qMax(0.0, e.value("order").toDouble()));
            m_aiCache.insert(it.key(), AiCached{true, e.value("expression").toString(), order});
            m_aiCacheOrder = qMax(m_aiCacheOrder, order);
        }
    }
}

void Notepad::saveAiCache() {
    // A full cache keeps the newest answers, in the file and here.
    QList<QPair<quint64, QString>> byAge; // order, key
    for (auto it = m_aiCache.cbegin(); it != m_aiCache.cend(); ++it)
        if (it.value().understood)
            byAge << qMakePair(it.value().order, it.key());
    std::sort(byAge.begin(), byAge.end(), [](const QPair<quint64, QString> &a, const QPair<quint64, QString> &b) {
        return a.first != b.first ? a.first > b.first : a.second < b.second;
    });
    for (int i = AiCacheSize; i < byAge.size(); ++i)
        m_aiCache.remove(byAge.at(i).second);
    QJsonObject entries;
    for (int i = 0; i < byAge.size() && i < AiCacheSize; ++i) {
        const AiCached &c = m_aiCache[byAge.at(i).second];
        entries.insert(byAge.at(i).second,
                       QJsonObject{{"understood", true}, {"expression", c.expression}, {"order", double(c.order)}});
    }
    QDir().mkpath(QFileInfo(m_aiCachePath).absolutePath());
    QSaveFile file(m_aiCachePath);
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    file.write(QJsonDocument(QJsonObject{{"version", 1}, {"model", m_aiModel}, {"entries", entries}}).toJson(QJsonDocument::Indented));
    file.commit();
}

QJsonObject Notepad::saveState() const {
    QJsonObject choices;
    for (auto it = m_lineChoices.cbegin(); it != m_lineChoices.cend(); ++it) {
        if (it.value().isEmpty() || !m_lineTexts.contains(it.key()))
            continue;
        QJsonObject answers;
        for (auto a = it.value().cbegin(); a != it.value().cend(); ++a)
            answers.insert(a.key(), a.value());
        choices.insert(it.key(), answers);
    }
    return QJsonObject{{"text", m_text}, {"choices", choices}};
}

void Notepad::restoreState(const QJsonObject &state) {
    m_lineChoices.clear();
    const QJsonObject choices = state.value("choices").toObject();
    for (auto it = choices.begin(); it != choices.end(); ++it) {
        const QJsonObject answers = it.value().toObject();
        for (auto a = answers.begin(); a != answers.end(); ++a)
            if (!a.value().toString().isEmpty())
                m_lineChoices[it.key()].insert(a.key(), a.value().toString());
    }
    const QString text = state.value("text").toString();
    m_text = text;
    m_lineTexts = text.split(QLatin1Char('\n'));
    emit textChanged();
    recalculate(0);
}

QVariantMap Notepad::applyKey(const QString &command, int cursor, int selectionStart, int selectionEnd) const {
    cursor = qBound(0, cursor, int(m_text.size()));
    const bool selection = selectionStart >= 0 && selectionEnd > selectionStart && selectionEnd <= m_text.size();
    auto replace = [](int start, int end, const QString &text, int newCursor) {
        return QVariantMap{{"start", start}, {"end", end}, {"text", text}, {"cursor", newCursor}};
    };
    auto insert = [&](const QString &text) {
        const int start = selection ? selectionStart : cursor;
        const int end = selection ? selectionEnd : cursor;
        return replace(start, end, text, start + int(text.size()));
    };

    static const QHash<QString, QString> typed = {
        {"+", " + "}, {"-", " − "}, {"*", " × "}, {"/", " ÷ "}, {"%", "%"}, {".", "."},
    };
    if (command.size() == 1 && command.at(0).isDigit())
        return insert(command);
    if (typed.contains(command)) {
        // An operator gets spaces around it, without doubling a space typed
        // just before.
        QString text = typed.value(command);
        const int start = selection ? selectionStart : cursor;
        if (text.startsWith(QLatin1Char(' ')) && start > 0 && m_text.at(start - 1).isSpace())
            text.remove(0, 1);
        if (text.startsWith(QLatin1Char(' ')) && (start == 0 || m_text.at(start - 1) == QLatin1Char('\n')))
            text.remove(0, 1);
        return insert(text);
    }

    const int line = lineAt(cursor);
    const int start = lineStart(line);
    const QString lineText = m_lineTexts.value(line);
    const int end = start + int(lineText.size());

    if (command == QLatin1String("back")) {
        if (selection)
            return replace(selectionStart, selectionEnd, QString(), selectionStart);
        if (cursor == 0)
            return {};
        // Removes a whole operator with its spaces (" × "), else one character.
        static const QRegularExpression spacedOperator(QStringLiteral(" [+−×÷] $"));
        const QString before = m_text.mid(qMax(0, cursor - 3), qMin(3, cursor));
        if (before.size() == 3 && spacedOperator.match(before).hasMatch())
            return replace(cursor - 3, cursor, QString(), cursor - 3);
        return replace(cursor - 1, cursor, QString(), cursor - 1);
    }
    if (command == QLatin1String("CE"))
        return lineText.isEmpty() ? QVariantMap() : replace(start, end, QString(), start);
    if (command == QLatin1String("C"))
        return m_text.isEmpty() ? QVariantMap() : replace(0, int(m_text.size()), QString(), 0);
    if (command == QLatin1String("="))
        return replace(end, end, QStringLiteral("\n"), end + 1);

    const LineParts parts = split(lineText);
    const int exprStart = start + parts.exprStart;
    const int exprEnd = start + parts.exprEnd;
    const QString expr = m_text.mid(exprStart, exprEnd - exprStart);
    auto wrap = [&](const QString &text) { return replace(exprStart, exprEnd, text, exprStart + int(text.size())); };

    if (command == QLatin1String("negate")) {
        if (expr.isEmpty())
            return wrap(QStringLiteral("−"));
        if (expr.startsWith(QStringLiteral("−(")) && wrapsWhole(expr, 1))
            return wrap(expr.mid(2, expr.size() - 3));
        if (isSimpleOperand(expr)) {
            if (expr.startsWith(QStringLiteral("−")) || expr.startsWith(QLatin1Char('-')))
                return wrap(expr.mid(1));
            return wrap(QStringLiteral("−") + expr);
        }
        return wrap(QStringLiteral("−(") + expr + QLatin1Char(')'));
    }
    if (command == QLatin1String("inverse"))
        return wrap(expr.isEmpty() ? QStringLiteral("1 ÷ ")
                                   : isSimpleOperand(expr) ? QStringLiteral("1 ÷ ") + expr
                                                           : QStringLiteral("1 ÷ (") + expr + QLatin1Char(')'));
    if (command == QLatin1String("square")) {
        if (expr.isEmpty())
            return {};
        const bool negative = expr.startsWith(QStringLiteral("−")) || expr.startsWith(QLatin1Char('-'));
        return wrap(isSimpleOperand(expr) && !negative ? expr + QStringLiteral("²")
                                                      : QLatin1Char('(') + expr + QStringLiteral(")²"));
    }
    if (command == QLatin1String("sqrt"))
        return wrap(expr.isEmpty() ? QStringLiteral("√")
                                   : isSimpleOperand(expr) ? QStringLiteral("√") + expr
                                                           : QStringLiteral("√(") + expr + QLatin1Char(')'));
    return {};
}
