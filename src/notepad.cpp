#include "notepad.h"
#include "notepaddates.h"

#include <QLocale>

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLockFile>
#include <QMutexLocker>
#include <QPointer>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QQuickTextDocument>
#include <QSaveFile>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextStream>
#include <QThread>
#include <QTimer>

#include <algorithm>
#include <functional>
#include <limits>
#include <sys/stat.h>
#include <unistd.h>

#include "calcengine.h"
#include "freetext.h"
#include "notepadexport.h"
#include "notepadimport.h"
#include "notepadtemplates.h"
#include "qalc.h"
#include "ratetable.h"

namespace {

// The reference slots in libqalculate that hold the values of lines. A line
// takes one of its own when it is calculated and gives it back when it is
// calculated again or gone, so no two lines, also of two notepads (the
// export's, the tests'), ever overwrite each other's value.
QList<int> &freeSlots() {
    static QList<int> slots_;
    return slots_;
}
int s_nextSlot = 0;

int takeSlot() {
    return freeSlots().isEmpty() ? s_nextSlot++ : freeSlots().takeLast();
}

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

// A '=' at the end of what is calculated, typed out of a calculator's habit.
const QRegularExpression &trailingEquals() {
    static const QRegularExpression re(QStringLiteral("\\s*=\\s*$"));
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

// What a line calculates: the part after its name or label, without a
// comment or a trailing '='.
QString calculatedPart(const QString &line) {
    const LineParts parts = split(line);
    QString expr = line.mid(parts.exprStart, parts.exprEnd - parts.exprStart);
    expr.remove(trailingEquals());
    return expr;
}

// How a line uses the lines above it in its block (since the last empty
// line): a line that begins with an operator carries on from the result
// just above ("+ 20 %", "× 12", "- 5" with a space; "-5" stays a negative
// number); "prev" or "vorher" beside an operator is that result; a line that
// is only "Summe" or "Mittel" adds up or averages the results above, also
// with a conversion behind it ("Summe in h", "Mittel to km").
enum class AboveUse { None, Operator, Word, Sum, Average };

// wordEnd: for a sum or an average, where its word ends in expr; what
// follows is its conversion (expr.size() when there is none).
AboveUse aboveUse(const QString &expr, int *wordEnd = nullptr) {
    static const QStringList sums{"summe", "sum", "total", "gesamt", "insgesamt"};
    static const QStringList averages{"mittel", "mittelwert", "durchschnitt", "average", "avg", "mean"};
    // The word alone, or the word, a conversion word and something to
    // convert to.
    static const QRegularExpression sumLine(QStringLiteral("^\\s*(\\p{L}+)(?:\\s+(?:in|to|als|as|nach|→|->)\\s+\\S.*)?$"),
                                            QRegularExpression::CaseInsensitiveOption
                                                | QRegularExpression::UseUnicodePropertiesOption
                                                | QRegularExpression::DotMatchesEverythingOption);
    const QRegularExpressionMatch sum = sumLine.match(expr);
    if (sum.hasMatch()) {
        const QString word = sum.captured(1).toLower();
        const bool isSum = sums.contains(word);
        if (isSum || averages.contains(word)) {
            if (wordEnd)
                *wordEnd = int(sum.capturedEnd(1));
            return isSum ? AboveUse::Sum : AboveUse::Average;
        }
    }
    int at = 0;
    while (at < expr.size() && expr.at(at).isSpace())
        ++at;
    if (at < expr.size()) {
        const QChar c = expr.at(at);
        if (QStringLiteral("+*×/÷^").contains(c))
            return AboveUse::Operator;
        if (QStringLiteral("-−–").contains(c) && at + 1 < expr.size() && expr.at(at + 1).isSpace())
            return AboveUse::Operator;
    }
    static const QRegularExpression previous(QStringLiteral("(?<![\\p{L}\\p{Nd}_])\\p{Nd}*(?:prev|vorher)(?![\\p{L}\\p{Nd}_])"),
                                             QRegularExpression::CaseInsensitiveOption
                                                 | QRegularExpression::UseUnicodePropertiesOption);
    static const QRegularExpression operatorSign(QStringLiteral("[+\\-−–×*/÷^]"));
    if (previous.match(expr).hasMatch() && operatorSign.match(expr).hasMatch())
        return AboveUse::Word;
    return AboveUse::None;
}

// What a line says by its text alone, kept for the lines read last: a key
// typed in one line reads every line of the sheet again.
struct LineInfo {
    LineParts parts;
    QString expr; // calculatedPart()
    AboveUse use = AboveUse::None;
    bool blank = false;
};

LineInfo infoOf(const QString &line) {
    constexpr int KeptLines = 20000, KeptLength = 500;
    static QHash<QString, LineInfo> kept;
    if (line.size() <= KeptLength)
        if (const auto found = kept.constFind(line); found != kept.cend())
            return *found;
    LineInfo info;
    info.blank = line.trimmed().isEmpty();
    info.parts = split(line);
    info.expr = line.mid(info.parts.exprStart, info.parts.exprEnd - info.parts.exprStart);
    info.expr.remove(trailingEquals());
    info.use = info.blank ? AboveUse::None : aboveUse(info.expr);
    if (line.size() <= KeptLength) {
        if (kept.size() >= KeptLines)
            kept.clear();
        kept.insert(line, info);
    }
    return info;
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
    if (key == QLatin1String("pfund")) {
        // One label for each of the three answers the question offers.
        if (option == QLatin1String("lb"))
            return QStringLiteral("Pfund is the pound (453.59 g)");
        if (option == QLatin1String("GBP"))
            return QStringLiteral("Pfund is pound sterling (GBP)");
        return QStringLiteral("Pfund is 500 g");
    }
    if (key == QLatin1String("inch"))
        return option == QLatin1String("inches") ? QStringLiteral("a number before “in” and a length is in inches")
                                                  : QStringLiteral("a number before “in” and a length has no unit");
    if (key == QLatin1String("date"))
        return option == QLatin1String("date") ? QStringLiteral("day/month/year and year-month-day are dates")
                                                : QStringLiteral("day/month/year and year-month-day are calculations");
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

// A result as calc shows it (history, memory), written so that the notepad
// reads it back as the same number wherever it is put: without the
// thousands commas, "1.e+18" (Windows' form) as "1e+18", the exponent's
// "−" as "-" ("3e−20" would be 3 × e − 20), a "1.234" that would ask
// whether the point groups thousands as "1.2340", "0xFF" and "0b101" as the
// decimal number, "m⁴" as "m^4", a fraction in parentheses ("8 / (3/4)"),
// and a negative amount too, so that after "10 " its sign is no minus of 10.
QString insertable(QString shown) {
    shown = shown.trimmed();
    // A date ("Friday, December 25, 2026") as day.month.year, which the
    // notepad reads as that date without a question (review F-003).
    const QDate date = QLocale(QLocale::English, QLocale::UnitedStates)
                           .toDate(shown, QStringLiteral("dddd, MMMM d, yyyy"));
    if (date.isValid())
        return date.toString(QStringLiteral("d.M.yyyy"));
    shown.remove(QLatin1Char(','));
    static const QRegularExpression pointBeforeExponent(QStringLiteral("(\\d)\\.(?=[eE])"));
    shown.replace(pointBeforeExponent, QStringLiteral("\\1"));
    static const QRegularExpression exponentMinus(QStringLiteral("([eE])\\x{2212}"));
    shown.replace(exponentMinus, QStringLiteral("\\1-"));
    static const QRegularExpression based(QStringLiteral("^([−-]?)0(?:x([0-9A-F]+)|b([01]+))$"));
    if (const QRegularExpressionMatch m = based.match(shown); m.hasMatch()) {
        bool ok = false;
        const quint64 value = m.captured(2).isEmpty() ? m.captured(3).toULongLong(&ok, 2) : m.captured(2).toULongLong(&ok, 16);
        if (ok)
            shown = m.captured(1) + QString::number(value);
    }
    // FreeText reads the raised digits up to ³.
    for (int i = int(shown.size()) - 1; i >= 0; --i)
        if (const char16_t c = shown.at(i).unicode(); c >= u'⁴' && c <= u'⁹')
            shown.replace(i, 1, QStringLiteral("^%1").arg(c - u'⁴' + 4));
    static const QRegularExpression fraction(QStringLiteral("^\\d+/\\d+$"));
    if (fraction.match(shown).hasMatch())
        shown = QLatin1Char('(') + shown + QLatin1Char(')');
    // One to three digits, a point and exactly three: FreeText asks then.
    static const QRegularExpression askingPoint(QStringLiteral("^[−-]?[1-9]\\d{0,2}\\.\\d{3}(?![\\d.])"));
    const QRegularExpressionMatch asking = askingPoint.match(shown);
    if (asking.hasMatch())
        shown.insert(asking.capturedEnd(), QLatin1Char('0'));
    if (shown.startsWith(QLatin1Char('-')) || shown.startsWith(QStringLiteral("−")))
        shown = QStringLiteral("(−") + shown.mid(1) + QLatin1Char(')');
    return shown;
}

// A line's value as the percentage it is, written for FreeText to read
// back as the same number: "0.15" -> "15", "-0.025" -> "−2.5", "0.12345"
// -> "12.3450" (not a question about the point). Empty for anything that
// is not a plain decimal.
QString percentText(const QString &number) {
    static const QRegularExpression plain(QStringLiteral("^([-−]?)(\\d+)(?:\\.(\\d+))?$"));
    const QRegularExpressionMatch m = plain.match(number);
    if (!m.hasMatch())
        return {};
    // The point two places to the right.
    const QString digits = m.captured(2) + m.captured(3).leftJustified(2, QLatin1Char('0'));
    const int point = int(m.captured(2).size()) + 2;
    QString whole = digits.left(point);
    QString fraction = digits.mid(point);
    while (whole.size() > 1 && whole.startsWith(QLatin1Char('0')))
        whole.remove(0, 1);
    while (fraction.endsWith(QLatin1Char('0')))
        fraction.chop(1);
    const QString text = insertable(fraction.isEmpty() ? whole : whole + QLatin1Char('.') + fraction);
    return m.captured(1).isEmpty() ? text : QStringLiteral("−") + text;
}

// What is calculated in one line is refused beyond this many characters:
// reading 10,000 terms ("1 + 1 + …", a pasted column) takes libqalculate
// seconds, and 5,000 nested parentheses as long, while the window waits.
// Such a line is never read as a whole, not even by FreeText (a pasted row
// of "5 € 5 € …" takes it seconds): one with a digit outside a word is
// refused at once, one without any ("H2O", "A4" are words) is a long line
// of words and stays a note, as a short one does.
constexpr int MaxExpressionLength = 2000;
// A line longer than this is a note without being looked at at all.
constexpr int MaxLineLength = 20000;

// A letter, a decimal digit or '_' (the characters of a name), as one
// code point at i; length: its UTF-16 length.
// digit: whether it is a digit.
bool wordCharAt(const QString &text, int i, int &length, bool *digit = nullptr) {
    char32_t c = text.at(i).unicode();
    length = 1;
    if (QChar::isHighSurrogate(c) && i + 1 < text.size() && text.at(i + 1).isLowSurrogate()) {
        c = QChar::surrogateToUcs4(text.at(i), text.at(i + 1));
        length = 2;
    }
    const bool isDigit = QChar::category(c) == QChar::Number_DecimalDigit;
    if (digit)
        *digit = isDigit;
    return isDigit || c == U'_' || QChar::isLetter(c);
}

// Whether the letters at `letters`, right behind the digits from start, are
// part of that number: "1e5", "1E-5", and "0xFF" or "0b101", which calc does
// not read but nobody means as 0 times a name.
bool numberGoesOn(const QString &text, int start, int letters) {
    if (!QStringLiteral("eExXbB").contains(text.at(letters)))
        return false;
    static const QRegularExpression number(
        QStringLiteral("\\G(?:\\d+[eE](?:[+\\-−]?\\d+)|0(?:[xX][0-9a-fA-F]+|[bB][01]+))(?![\\p{L}\\p{Nd}_])"),
        QRegularExpression::UseUnicodePropertiesOption);
    return number.match(text, start).hasMatch();
}

// The words of a text as {start, end}: runs of letters, digits and '_'. A
// word glued to a number ("3Miete") starts at its first letter, as in the
// suggestion list; no name begins with a digit.
QList<QPair<int, int>> wordsOf(const QString &text) {
    QList<QPair<int, int>> words;
    int i = 0;
    while (i < text.size()) {
        int length = 1;
        if (!wordCharAt(text, i, length)) {
            i += length;
            continue;
        }
        int start = i;
        int letters = -1; // where the first one is that is no digit
        bool digit = false;
        while (i < text.size() && wordCharAt(text, i, length, &digit)) {
            if (letters < 0 && !digit)
                letters = i;
            i += length;
        }
        if (letters > start && !numberGoesOn(text, start, letters))
            start = letters;
        words << qMakePair(start, i);
    }
    return words;
}

// Every run of up to maxWords words in a row, one space between each, as
// {start, end}: where a name may stand.
template <typename Visit> void phrasesOf(const QString &text, int maxWords, Visit visit) {
    const QList<QPair<int, int>> words = wordsOf(text);
    for (int first = 0; first < words.size(); ++first) {
        for (int last = first; last < words.size() && last - first < maxWords; ++last) {
            if (last > first && words.at(last).first != words.at(last - 1).second + 1)
                break;
            if (last > first && text.at(words.at(last - 1).second) != QLatin1Char(' '))
                break;
            visit(words.at(first).first, words.at(last).second);
        }
    }
}

bool isSimpleOperand(const QString &expr) {
    static const QRegularExpression simple(QStringLiteral("^[−-]?[\\d.,]+$|^[\\p{L}_][\\p{L}\\p{Nd}_]*$"),
                                           QRegularExpression::UseUnicodePropertiesOption);
    return simple.match(expr).hasMatch();
}

} // namespace

Notepad::Notepad(const QString &settingsPath, QObject *parent)
    : QObject(parent), m_settingsPath(defaultSettingsPath(settingsPath)),
      m_aiModel(Ai::defaultModel()), m_aiCachePath(defaultAiCachePath(settingsPath)) {
    Sheet first;
    first.title = QStringLiteral("Sheet 1");
    m_sheets.append(first);
    loadSettings();
    loadAiCache();
    m_retry = new QTimer(this);
    m_retry->setSingleShot(true);
    connect(m_retry, &QTimer::timeout, this, &Notepad::retryOutOfTime);
    recalculate(0);
}

Notepad::~Notepad() {
    if (m_keyReceiver) {
        const QMutexLocker lock(&m_keyReceiver->mutex);
        m_keyReceiver->pad = nullptr;
    }
    // Only given back: nothing reads their values any more, and the next
    // line that takes one writes it first.
    for (const Calculated &c : std::as_const(m_calculated))
        if (c.slot >= 0)
            freeSlots() << c.slot;
    for (const Sheet &sheet : std::as_const(m_sheets))
        for (const Calculated &c : sheet.calculated)
            if (c.slot >= 0)
                freeSlots() << c.slot;
}

namespace {
int &retryDelayMs() {
    static int delay = -1;
    return delay;
}
} // namespace

void Notepad::setRetryDelay(int ms) { retryDelayMs() = ms; }

bool Notepad::retryPending() const { return m_retry->isActive(); }

bool Notepad::retryWanted(int i) const {
    const QString &key = m_calculated.at(i).key;
    return m_lines.at(i).toMap().value("outOfTime").toBool() && !key.isEmpty() && !m_retried.contains(key);
}

void Notepad::retryOutOfTime() {
    // Kept for this run; a notepad with very many such lines starts over.
    if (m_retried.size() > 1000)
        m_retried.clear();
    // The keys first: two lines with the same key are both calculated
    // again, none takes over the other's old result.
    QSet<QString> keys;
    for (int i = 0; i < m_lines.size() && i < m_calculated.size(); ++i)
        if (retryWanted(i))
            keys.insert(m_calculated.at(i).key);
    int from = -1;
    for (int i = 0; i < m_calculated.size(); ++i)
        if (keys.contains(m_calculated.at(i).key)) {
            m_calculated[i].key.clear(); // not taken over: calculated again
            if (from < 0)
                from = i;
        }
    m_retried.unite(keys);
    if (from >= 0)
        recalculate(from);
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
    m_lineStartsStale = true;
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
    if (left >= 0 && left < m_lines.size() && m_lines.at(left).toMap().value("aiHint").toBool()) {
        from = left;
        m_aiNoKey.remove(m_lines.at(left).toMap().value("aiKey").toString());
    }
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
    m_cursorPosition = cursorPosition;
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
    if (line != left && leftHint) {
        from = qMin(from, left);
        m_aiNoKey.remove(m_lines.at(left).toMap().value("aiKey").toString());
    }
    m_lineTexts = lines;
    m_lineStartsStale = true;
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

QVariantList Notepad::linesFrom(int first, int count) const {
    first = qBound(0, first, int(m_lines.size()));
    const QVariantList out = m_lines.mid(first, qMax(0, count));
    m_linesFromMost = qMax(m_linesFromMost, int(out.size()));
    return out;
}

int Notepad::linesFromMost(bool reset) const {
    const int most = m_linesFromMost;
    if (reset)
        m_linesFromMost = 0;
    return most;
}

int Notepad::referenceSlot(int line) const {
    return line >= 0 && line < m_calculated.size() ? m_calculated.at(line).slot : -1;
}

int Notepad::linesCalculated(bool reset) {
    const int count = m_linesCalculated;
    if (reset)
        m_linesCalculated = 0;
    return count;
}

void Notepad::releaseSlots(QList<Calculated> &lines) {
    for (Calculated &c : lines) {
        if (c.slot < 0)
            continue;
        // Emptied, so nothing of the old value is remembered.
        Qalc::instance().clearReference(c.slot);
        m_slotVersions.remove(c.slot);
        freeSlots() << c.slot;
        c.slot = -1;
    }
}

int Notepad::lineStart(int line) const {
    if (m_lineStartsStale) {
        m_lineStarts.resize(m_lineTexts.size() + 1);
        int pos = 0;
        for (int i = 0; i < m_lineTexts.size(); ++i) {
            m_lineStarts[i] = pos;
            pos += int(m_lineTexts.at(i).size()) + 1;
        }
        m_lineStarts[m_lineTexts.size()] = pos;
        m_lineStartsStale = false;
    }
    return qMin(m_lineStarts.at(qBound(0, line, int(m_lineTexts.size()))), int(m_text.size()));
}

QMap<QString, QString> Notepad::choicesFor(const QString &line) const {
    QMap<QString, QString> choices = m_always;
    const QMap<QString, QString> once = m_lineChoices.value(line);
    for (auto it = once.cbegin(); it != once.cend(); ++it)
        choices.insert(it.key(), it.value());
    return choices;
}

void Notepad::Names::add(const Env &e) {
    const QString key = e.name.toLower();
    latest.insert(key, int(env.size()));
    maxWords = qMax(maxWords, int(e.name.count(QLatin1Char(' '))) + 1);
    env << e;
}

void Notepad::Names::addRefused(const QString &name) {
    if (!name.isEmpty())
        refused.insert(name);
}

std::optional<Notepad::Names> Notepad::withAbove(const QString &expr, const Names &names) {
    int wordEnd = int(expr.size());
    const AboveUse use = aboveUse(expr, &wordEnd);
    if (use == AboveUse::None)
        return std::nullopt;
    // A name of the line's own words wins: with "Summe = 5" above, "Summe"
    // is 5 ("Summe in h" is 5 in h), and with a name "prev" and one
    // "vorher", "prev × 2" uses it.
    const QString word = expr.left(wordEnd).trimmed().toLower();
    if ((use == AboveUse::Sum || use == AboveUse::Average)
        && (names.latest.contains(word) || names.latest.contains(expr.trimmed().toLower())))
        return std::nullopt;
    // Only the words the line has: a name "prev" is used without a name
    // "vorher" being defined too.
    if (use == AboveUse::Word) {
        bool undefined = false;
        for (const QString &w : {QStringLiteral("prev"), QStringLiteral("vorher")})
            if (!names.latest.contains(w)
                && QRegularExpression(QStringLiteral("(?<![\\p{L}\\p{Nd}_])\\p{Nd}*%1(?![\\p{L}\\p{Nd}_])").arg(w),
                                      QRegularExpression::CaseInsensitiveOption
                                          | QRegularExpression::UseUnicodePropertiesOption)
                       .match(expr)
                       .hasMatch())
                undefined = true;
        if (!undefined)
            return std::nullopt;
    }
    QList<Names::Above> targets;
    if (use == AboveUse::Sum || use == AboveUse::Average) {
        for (const Names::Above &a : names.block)
            if (!a.aggregate)
                targets << a;
    } else if (!names.block.isEmpty()) {
        targets << names.block.last();
    }
    // "+ 5" with nothing above stays what it was.
    if (targets.isEmpty() && use == AboveUse::Operator)
        return std::nullopt;
    Names with = names;
    with.aboveFor = expr;
    if (targets.isEmpty()) {
        with.aboveMissing = use == AboveUse::Sum       ? QStringLiteral("Nothing above to add up (since the last empty line)")
                            : use == AboveUse::Average ? QStringLiteral("Nothing above to average (since the last empty line)")
                                                       : QStringLiteral("Nothing above to carry on from");
        return with;
    }
    // Each line used gets a name nobody types; "read as" shows its result.
    // A named percentage ("Rabatt = 15 %") counts with the value its line
    // stored (0.15), not as a percentage of what stands beside it.
    QStringList parts;
    for (int k = 0; k < targets.size(); ++k) {
        Env e = targets.at(k).env;
        e.percent.clear();
        e.name = QStringLiteral("zzcalcabove%1").arg(k);
        parts << e.name;
        with.add(e);
    }
    if (use == AboveUse::Word) {
        for (const QString &w : {QStringLiteral("prev"), QStringLiteral("vorher")})
            if (!names.latest.contains(w)) {
                Env e = targets.last().env;
                e.percent.clear();
                e.name = w;
                with.add(e);
            }
    } else if (use == AboveUse::Operator) {
        with.aboveText = parts.first() + QLatin1Char(' ') + expr;
        with.abovePrefix = int(parts.first().size()) + 1;
    } else {
        with.aboveText = QLatin1Char('(') + parts.join(QStringLiteral(" + ")) + QLatin1Char(')');
        // The conversion as it was typed (" in h"); it converts the whole
        // average.
        with.aboveRest = expr.mid(wordEnd);
        if (use == AboveUse::Average)
            with.aboveText = with.aboveRest.isEmpty()
                                 ? with.aboveText + QStringLiteral(" / %1").arg(parts.size())
                                 : QLatin1Char('(') + with.aboveText + QStringLiteral(" / %1)").arg(parts.size());
        with.aboveText += with.aboveRest;
    }
    return with;
}

Notepad::Resolved Notepad::resolve(const QString &typed, const Names &names) const {
    Resolved r;
    // A line that uses the lines above is calculated as withAbove() wrote it.
    const bool rewritten = !names.aboveText.isEmpty() && typed == names.aboveFor;
    const QString expr = rewritten ? names.aboveText : typed;
    r.text = expr;
    // Of the words refused as names only those in the line, so a result
    // depends on nothing else (reuseKey).
    if (!names.refused.isEmpty())
        for (const QPair<int, int> &word : wordsOf(expr)) {
            const QString w = expr.mid(word.first, word.second - word.first).toLower();
            if (names.refused.contains(w))
                r.context.refusedNames.insert(w);
        }
    if (names.env.isEmpty())
        return r;
    // Where each name stands in the line, by its last definition.
    struct Use {
        int start;
        int end;
    };
    QHash<int, QList<Use>> uses; // index in names.env -> where, left to right
    phrasesOf(expr, names.maxWords, [&](int start, int end) {
        const auto found = names.latest.constFind(expr.mid(start, end - start).toLower());
        if (found != names.latest.cend())
            uses[*found] << Use{start, end};
    });
    if (uses.isEmpty())
        return r;
    // The longest names first, and of two as long the one defined later,
    // so "Miete Mai" is one name and not "Miete" followed by a word.
    QList<int> order = uses.keys();
    std::sort(order.begin(), order.end(), [&](int a, int b) {
        const qsizetype la = names.env.at(a).name.size(), lb = names.env.at(b).name.size();
        return la != lb ? la > lb : a > b;
    });
    QList<Use> taken;
    QHash<int, QString> insteadAt; // start of a replaced use -> what stands there instead
    auto overlapsTaken = [&taken](const Use &u) {
        return std::any_of(taken.cbegin(), taken.cend(), [&u](const Use &t) { return u.start < t.end && t.start < u.end; });
    };
    for (const int at : std::as_const(order)) {
        const Env &e = names.env.at(at);
        // Names are used in any case, but a spelling that is one of calc's
        // own words keeps its meaning: with "M = 5", "3 m" is three metres
        // and "M * 2" is 10. (The name itself is never spelled like one;
        // such a name is refused in evaluatePlain.)
        QList<Use> used;
        int after = 0;
        for (const Use &u : uses.value(at)) {
            // One use ends where the next may begin; what a longer name
            // took is no longer there.
            if (u.start < after || overlapsTaken(u))
                continue;
            after = u.end;
            if (FreeText::isReserved(expr.mid(u.start, u.end - u.start)))
                continue;
            // "50 km per day" with the name "per day": the line may mean
            // calc's words or the name; neither is guessed.
            if (FreeText::readsAsOwnWords(e.name) && FreeText::endsWithAmount(expr.left(u.start))) {
                r.afterAmount = e.name;
                return r;
            }
            used << u;
        }
        if (used.isEmpty())
            continue;
        if (!e.valid) {
            r.unusable = e.name;
            return r;
        }
        const int slot = e.slot;
        // A percentage stands where its name was, in parentheses so it
        // stays one value ("2 Rabatt", "Rabatt²"); anything else becomes
        // the reference to the value its line stored.
        const QString instead = e.percent.isEmpty()
                                    ? QLatin1Char(' ') + Qalc::referenceName(slot) + QLatin1Char(' ')
                                    : QStringLiteral(" (%1 %) ").arg(e.percent);
        for (const Use &u : std::as_const(used)) {
            taken << u;
            insteadAt.insert(u.start, instead);
        }
        if (e.percent.isEmpty())
            r.placeholders.insert(Qalc::referenceName(slot), e.shown.isEmpty() ? e.name : e.shown);
        if (e.money)
            r.context.moneyReferences.insert(Qalc::referenceName(slot));
        if (e.dollars)
            r.context.dollarReferences.insert(Qalc::referenceName(slot));
        if (e.date.isValid())
            r.dates.insert(Qalc::referenceName(slot), e.date);
        r.used << slot;
        r.names << at;
    }
    // From the right, so the places to the left stay where they are.
    std::sort(taken.begin(), taken.end(), [](const Use &a, const Use &b) { return a.start > b.start; });
    for (const Use &u : std::as_const(taken))
        r.text.replace(u.start, u.end - u.start, insteadAt.value(u.start));
    // Where each one stands now, from the left.
    int shift = 0;
    for (auto it = taken.crbegin(); it != taken.crend(); ++it) {
        const int length = int(insteadAt.value(it->start).size());
        r.spans << Resolved::Span{it->start, it->end, it->start + shift, it->start + shift + length};
        shift += length - (it->end - it->start);
    }
    if (rewritten) {
        if (names.abovePrefix > 0) {
            // "+ 20 %": the reference in front stands for nothing typed, so
            // it lies before the line's start (below 0). With the space
            // behind it left out, typedAt() would be one place too far on.
            for (Resolved::Span &span : r.spans) {
                span.typedStart -= names.abovePrefix;
                span.typedEnd -= names.abovePrefix;
            }
        } else {
            // "Summe": all of it stands for the one word typed; in "Summe in
            // h" the conversion behind it stands where it was typed.
            const QString &rest = names.aboveRest;
            if (!rest.isEmpty() && r.text.endsWith(rest) && typed.endsWith(rest))
                r.spans = {Resolved::Span{0, int(typed.size() - rest.size()), 0, int(r.text.size() - rest.size())}};
            else
                r.spans = {Resolved::Span{0, int(typed.size()), 0, int(r.text.size())}};
        }
    }
    return r;
}

int Notepad::Resolved::typedAt(int at) const {
    int shift = 0;
    for (const Span &s : spans) {
        if (at < s.start)
            break;
        if (at < s.end)
            return -1;
        shift = s.typedEnd - s.end;
    }
    return at + shift;
}

Notepad::Env Notepad::envOf(const QVariantMap &map, int slot) {
    Env e{map.value("name").toString(), slot, usable(map), map.value("namedPercent").toString(),
          map.value("money").toBool(), map.value("dollars").toBool()};
    e.date = QDate::fromString(map.value("date").toString(), Qt::ISODate);
    return e;
}

QString Notepad::reuseKey(const QString &line, const Names &names, bool stored) const {
    // The part evaluatePlain calculates, found the same way.
    const QString expr = infoOf(line).expr;
    // A line too long to be calculated depends on nothing but its text.
    const Resolved r = expr.size() > MaxExpressionLength ? Resolved() : resolve(expr, names);
    // The unit separator between the parts, a character nobody types.
    const QChar sep(0x1f);
    QString key;
    key.reserve(line.size() + r.text.size() + 64);
    // The day too: a currency result says whether its rates are outdated.
    key += line;
    key += sep;
    key += QLatin1Char(m_ai && m_aiEnabled ? '1' : '0');
    key += QLatin1Char(!m_fromFile.isEmpty() && m_fromFile.contains(line) ? '1' : '0');
    // A line that one below uses ("+ 20 %", "Summe") keeps its value.
    key += QLatin1Char(stored ? '1' : '0');
    key += sep + QString::number(Qalc::generation()) + sep + QString::number(FreeText::generation()) + sep
           + QString::number(m_calculatedDay.toJulianDay()) + sep;
    key += r.text + sep + r.unusable + sep + r.afterAmount + sep + names.aboveMissing + sep;
    for (const int slot : r.used)
        key += QString::number(slot) + QLatin1Char('=') + QString::number(m_slotVersions.value(slot)) + QLatin1Char(' ');
    key += sep;
    if (!r.context.refusedNames.isEmpty()) {
        QStringList refused(r.context.refusedNames.cbegin(), r.context.refusedNames.cend());
        refused.sort();
        key += refused.join(QLatin1Char(' '));
    }
    // Also whose answer it is: the line offers to take back its own, or
    // the one for every line.
    const QMap<QString, QString> choices = choicesFor(line);
    const QMap<QString, QString> once = m_lineChoices.value(line);
    for (auto it = choices.cbegin(); it != choices.cend(); ++it)
        key += sep + it.key() + QLatin1Char(once.contains(it.key()) ? ':' : '=') + it.value();
    return key;
}

QVariantMap Notepad::evaluateLine(int index, const QString &line, const Names &env, bool *viaAi) {
    QVariantMap map = evaluatePlain(index, line, env);
    if (viaAi)
        *viaAi = false;
    // A line that uses the lines above ("+ 20 %", "Summe") never goes out:
    // its words are calc's own.
    if (!m_ai || !m_aiEnabled || !aiCanHelp(map) || !env.aboveFor.isEmpty())
        return map;
    // A line as it came from an opened file is never sent by itself (E15):
    // only once it is changed is it a typed line.
    if (m_fromFile.contains(line)) {
        map["message"] = map.value("message").toString()
                         + QStringLiteral(" (from a file: not sent to the AI; change the line to ask)");
        map["aiNote"] = QStringLiteral("not sent to the AI");
        return map;
    }
    if (viaAi)
        *viaAi = true;

    const LineParts parts = split(line);
    const QString prefix = line.left(parts.exprStart);
    const QString expr = line.mid(parts.exprStart, parts.exprEnd - parts.exprStart);
    // Only the names of earlier lines that this line uses go out, never
    // their values, in the order of the lines: the names calc itself reads
    // in the line (resolve()), so a name inside a longer one ("Miete" in
    // "Miete Juni") or spelled as one of calc's words ("m" with the name
    // M) is not sent, and a named percentage ("Rabatt = 15 %") is sent
    // like any other name. sentSlots: the reference each one stands for.
    const Resolved own = resolve(expr, env);
    QList<int> defined = own.names;
    std::sort(defined.begin(), defined.end());
    QStringList names;
    QList<int> sentSlots;
    for (const int at : std::as_const(defined)) {
        names << env.env.at(at).name;
        sentSlots << env.env.at(at).slot;
    }
    const Ai::Masked masked = Ai::mask(expr.trimmed(), names);
    // A digit calc cannot replace by a placeholder ("A4711", "Q3", a name
    // like "Konto2") would leave the computer: such a line is not sent.
    if (!Ai::clean(masked, names)) {
        map["message"] = map.value("message").toString() + QStringLiteral(" (not sent to the AI: digits calc cannot hide)");
        map["aiNote"] = QStringLiteral("not sent to the AI");
        return map;
    }
    const QString key = names.isEmpty() ? masked.text : masked.text + QStringLiteral("\n") + names.join(QLatin1Char(','));
    const QString plainMessage = map.value("message").toString();
    const auto asking = [&] {
        map["state"] = QStringLiteral("asking");
        map["aiKey"] = key;
        map["message"] = QStringLiteral("asking the AI…");
        map["aiNote"] = QStringLiteral("asking the AI");
    };

    const bool answered = m_aiCache.contains(key);
    const AiCached cached = m_aiCache.value(key);
    if (answered && cached.understood) {
        QStringList known;
        for (const Env &e : env.env)
            known << e.name;
        QString aiLine = aiAnswerLine(cached.expression, masked, names, known);
        // As calc calculates it, the answer uses exactly the names sent, each
        // as that name: the same references the line's own names stand for.
        if (!aiLine.isEmpty()) {
            const Resolved answer = resolve(aiLine, env);
            QList<int> answerSlots = answer.used;
            QList<int> wanted = sentSlots;
            std::sort(answerSlots.begin(), answerSlots.end());
            std::sort(wanted.begin(), wanted.end());
            // A name that is a percentage must not be divided by 100 or
            // marked as a percent once more ("Preis * Rabatt / 100").
            const bool percentage = std::any_of(answer.names.cbegin(), answer.names.cend(),
                                                [&](int at) { return !env.env.at(at).percent.isEmpty(); });
            if (answerSlots != wanted || (percentage && Ai::percentageNameDividedAgain(answer.text)))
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
    }
    // A click on "ask again" sent the sentence once more (askAgain()).
    if (key == m_aiAgain) {
        asking();
        return map;
    }
    // What became of the question is remembered; only that click asks again,
    // and only with a key to ask with.
    if ((answered || m_aiFailed.contains(key)) && aiHasKey()) {
        map["aiAgain"] = true;
        map["aiKey"] = key;
        map["aiMasked"] = masked.text;
        map["aiNames"] = names;
    }
    // A request that failed after "ask again" is newer than the answer.
    if (answered && !m_aiFailed.contains(key)) {
        map["message"] = plainMessage
                         + (cached.understood ? QStringLiteral(" (the AI's reading did not work)")
                                              : QStringLiteral(" (AI found no calculation)"));
        map["aiNote"] = cached.understood ? QStringLiteral("AI reading failed") : QStringLiteral("AI: no calculation");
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
        map["aiKey"] = key;
        return map;
    }
    // Without a key: one may have been saved elsewhere since. Until the key
    // store has answered the line waits like one that is asked about.
    if (!m_aiHasKey && !m_aiNoKey.contains(key)) {
        if (!m_aiKeyFresh)
            lookUpAiKey();
        if (!m_aiHasKey && !m_aiKeyLookup)
            m_aiNoKey.insert(key);
    }
    if (!m_aiHasKey && m_aiNoKey.contains(key)) {
        map["message"] = plainMessage + QStringLiteral(" (no OpenRouter key for the AI)");
        map["aiNote"] = QStringLiteral("no AI key");
        return map;
    }
    if (m_aiAsking != key && std::none_of(m_aiQueue.cbegin(), m_aiQueue.cend(), [&](const AiJob &j) { return j.key == key; })) {
        m_aiQueue << AiJob{key, masked.text, names};
        QMetaObject::invokeMethod(this, [this] { aiSendNext(); }, Qt::QueuedConnection);
    }
    asking();
    return map;
}

QVariantMap Notepad::evaluatePlain(int index, const QString &line, const Names &env,
                                   const QString &choicesLine) const {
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
        // The lines below that use the word as if it were the name say so.
        map["refusedName"] = parts.name.toLower();
        return map;
    }
    // "5 + 3 =", "total = 5 + 3 =": the '=' asks for the result calc shows
    // anyway. Only the last one goes; "a = 2 = 3" stays an error.
    expr.remove(trailingEquals());
    if (expr.trimmed().isEmpty()) {
        if (parts.comment || parts.label)
            map["state"] = QStringLiteral("note");
        else if (!parts.name.isEmpty())
            map["state"] = QStringLiteral("partial");
        return map;
    }

    if (expr.size() > MaxExpressionLength) {
        if (expr.size() > MaxLineLength || !FreeText::hasNumber(expr)) {
            map["state"] = QStringLiteral("note");
            return map;
        }
        map["state"] = QStringLiteral("error");
        map["message"] = QStringLiteral("Too long: more than %1 characters").arg(QLocale(QLocale::English).toString(MaxExpressionLength));
        return map;
    }

    if (!env.aboveMissing.isEmpty() && expr == env.aboveFor) {
        map["state"] = QStringLiteral("error");
        map["message"] = env.aboveMissing;
        return map;
    }

    // Names of earlier lines become references.
    const Resolved resolved = resolve(expr, env);
    if (!resolved.unusable.isEmpty()) {
        map["state"] = QStringLiteral("error");
        map["message"] = QStringLiteral("“%1” has no result").arg(resolved.unusable);
        return map;
    }
    if (!resolved.afterAmount.isEmpty()) {
        map["state"] = QStringLiteral("error");
        map["message"] = QStringLiteral("“%1” is a name here: write × before it or rename the line")
                             .arg(resolved.afterAmount);
        return map;
    }
    const QString &withReferences = resolved.text;
    const QHash<QString, QString> &placeholders = resolved.placeholders;

    // Out of its time before calc knew what the line is or comes to: said so,
    // and calculated once more (recalculate()), never kept as something else.
    const auto outOfTime = [&map] {
        map["state"] = QStringLiteral("error");
        map["message"] = QStringLiteral("Too complex");
        map["outOfTime"] = true;
        return map;
    };

    const QMap<QString, QString> choices = choicesFor(choiceKey);
    Qalc::setReadingOutOfTime(false);
    const FreeText::Translation t = FreeText::translate(withReferences, choices, resolved.context);
    if (Qalc::readingOutOfTime())
        return outOfTime();
    // Words as typed: a name stands where its reference was put (with a
    // space on each side) for the calculation.
    auto asTyped = [&placeholders](QString words) {
        for (auto it = placeholders.cbegin(); it != placeholders.cend(); ++it) {
            words.replace(QLatin1Char(' ') + it.key() + QLatin1Char(' '), it.value());
            words.replace(it.key() + QLatin1Char(' '), it.value());
            words.replace(QLatin1Char(' ') + it.key(), it.value());
            words.replace(it.key(), it.value());
        }
        return words;
    };

    QVariantList remembered;
    const QMap<QString, QString> once = m_lineChoices.value(choiceKey);
    // The line's own answer decides before an "always" one, and shows as
    // what it is, so it can be taken back for this line alone.
    for (const QString &key : t.answered) {
        if (once.contains(key))
            remembered << QVariantMap{{"key", key}, {"once", true},
                                      {"label", QStringLiteral("this line: ") + rememberedLabel(key, once.value(key))}};
        else if (m_always.contains(key))
            remembered << QVariantMap{{"key", key}, {"once", false},
                                      {"label", rememberedLabel(key, m_always.value(key))}};
    }
    map["remembered"] = remembered;

    if (t.centsWithDollars && t.hasValue) {
        map["state"] = QStringLiteral("error");
        map["message"] = QStringLiteral("Cents next to a currency other than the euro: calc does not know "
                                        "which cents. Write them in that currency or in euros (0.50 $, 0.50 €)");
        return map;
    }
    if (!t.questions.isEmpty()) {
        map["state"] = QStringLiteral("question");
        map["questions"] = questionList(t.questions);
        return map;
    }
    // Dates (since 0.13.0): "today + 6 weeks", "2026-12-24 - today" (a
    // typed date only once it was answered "a date"), with the Date mode's
    // rules. A name of a date line is a date here, wherever it is used.
    const NotepadDates::Result dated = NotepadDates::evaluate(withReferences, resolved.dates, placeholders,
                                                              !t.date.isEmpty(), RateTable::today(), choices);
    if (dated.matched && !(dated.bareWord && parts.name.isEmpty())) {
        map["dateLine"] = true;
        if (dated.partial) {
            map["state"] = QStringLiteral("partial");
            return map;
        }
        if (!dated.error.isEmpty()) {
            map["state"] = QStringLiteral("error");
            map["message"] = dated.error;
            return map;
        }
        // A number of days, stored as that number for a name of the
        // line ("Dauer * 8 h"): the last calculation is what is stored.
        Qalc::Result days;
        if (!dated.isDate) {
            days = Qalc::instance().evaluate(QString::number(dated.days));
            if (Qalc::instance().lastOutOfTime())
                return outOfTime();
        }
        map["state"] = QStringLiteral("ok");
        map["result"] = dated.text;
        map["readAs"] = dated.readAs;
        if (dated.isDate) {
            // No number: the memory keys and the result menu leave it be.
            map["date"] = dated.date.toString(Qt::ISODate);
            map["hasUnit"] = true;
        } else {
            map["number"] = days.ok ? days.number : QString::number(dated.days);
        }
        return map;
    }
    // A typed date answered as a date, not used as one.
    if (!t.date.isEmpty()) {
        map["state"] = QStringLiteral("error");
        map["message"] = QStringLiteral("“%1” is a date: add or subtract days, weeks, months or years").arg(t.date);
        return map;
    }
    // Before "not understood", which the AI may be asked about: it would
    // read the word as the unit, too.
    if (t.hasValue && !t.refusedName.isEmpty()) {
        QString reading = t.refusedEnglish;
        if (!t.refusedConstant) {
            // The unit's long name, from "1 hour".
            const Qalc::Result unit = Qalc::instance().evaluate(QStringLiteral("1 ") + t.refusedEnglish);
            if (Qalc::instance().lastOutOfTime())
                return outOfTime();
            static const QRegularExpression one(QStringLiteral("^1(?:\\s*[×·])?\\s*"));
            if (unit.ok)
                reading = QString(unit.readAs).remove(one);
            if (reading.startsWith(QLatin1Char('(')) && wrapsWhole(reading, 0))
                reading = reading.mid(1, reading.size() - 2);
        }
        map["state"] = QStringLiteral("error");
        map["message"] = QStringLiteral("“%1” was not accepted as a name above; it is read as the %2 %3")
                             .arg(t.refusedName, t.refusedConstant ? QStringLiteral("constant") : QStringLiteral("unit"),
                                  reading);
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
        map["message"] = QStringLiteral("not understood: “%1”").arg(asTyped(t.unknownWord));
        return map;
    }
    if (!t.moneyUnit.isEmpty()) {
        // Not "not understood" either: the message says what to write.
        map["state"] = QStringLiteral("error");
        map["message"] = QStringLiteral("“%1”: write × or / between money and unit, or leave the unit out")
                             .arg(asTyped(t.moneyUnit));
        return map;
    }
    if (t.english.trimmed().isEmpty()) {
        map["state"] = QStringLiteral("partial");
        return map;
    }

    Qalc::Result r = Qalc::instance().evaluate(t.english);
    // Owner's decision: a line with a clock time in hours ("1:30 h * 3")
    // shows the time it comes to in hours (4.5 h), as "in h" typed after it
    // would; read as it was typed. A conversion typed wins.
    if (r.ok && r.time && t.clockHours && t.conversionAt < 0) {
        Qalc::Result hours = Qalc::instance().evaluate(t.english + QStringLiteral(" to h"));
        if (hours.ok && hours.time) {
            hours.readAs = r.readAs;
            r = hours;
        } else if (Qalc::instance().lastOutOfTime()) {
            return outOfTime();
        } else {
            // What a name of the line holds is the last calculation's.
            r = Qalc::instance().evaluate(t.english);
        }
    }
    Q_UNUSED(index)
    if (!r.ok) {
        map["state"] = QStringLiteral("error");
        map["message"] = r.error;
        if (Qalc::instance().lastOutOfTime())
            map["outOfTime"] = true;
        return map;
    }
    QString readAs = r.readAs;
    if (!placeholders.isEmpty()) {
        static const QRegularExpression reference(QStringLiteral("\\b") + Qalc::referenceName(0).chopped(1)
                                                  + QStringLiteral("\\d+\\b"));
        QString named;
        qsizetype done = 0;
        for (QRegularExpressionMatchIterator it = reference.globalMatch(readAs); it.hasNext();) {
            const QRegularExpressionMatch m = it.next();
            named += QStringView(readAs).mid(done, m.capturedStart() - done);
            named += placeholders.value(m.captured(), m.captured());
            done = m.capturedEnd();
        }
        readAs = named + QStringView(readAs).mid(done);
    }
    map["state"] = t.partial ? QStringLiteral("partial") : QStringLiteral("ok");
    map["result"] = r.text;
    map["number"] = r.number;
    map["readAs"] = readAs;
    map["hasUnit"] = r.hasUnit;
    map["money"] = r.money;
    if (r.dollars)
        map["dollars"] = true;
    // "Rabatt = 15 %": a name for a percentage, used as one below. Only a
    // line that is exactly a number and a percent sign or word, not a
    // share calculated ("15 % von 200"); any space between them (a no-break
    // space in German typography, a zero-width one from a web page), the
    // minus signs and the ",5" FreeText reads, and the "−(15 %)" the ± key
    // writes. A permille is the percentage it comes to ("15 ‰" = 1.5 %).
    // The number may be grouped with spaces, as FreeText reads it ("1 000 %").
    static const QRegularExpression percentage(
        QStringLiteral("^(?:[+\\-−–]?[\\s\\p{Cf}]*(?:[0-9][0-9.,]*|[.,][0-9]+|%1)[\\s\\p{Cf}]*(?:%|‰|prozent|percent|pct|promille|permille)"
                       "|[\\-−–]\\s*\\(\\s*(?:[0-9][0-9.,]*|[.,][0-9]+|%1)[\\s\\p{Cf}]*(?:%|‰|prozent|percent|pct|promille|permille)\\s*\\))$")
            .arg(QStringLiteral("[1-9][0-9]{0,2}(?:[ \\x{00A0}\\x{202F}][0-9]{3})+(?:[.,][0-9]+)?")),
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
    if (!parts.name.isEmpty() && !t.partial && !r.hasUnit && percentage.match(expr.trimmed()).hasMatch()) {
        const QString percent = percentText(r.number);
        if (!percent.isEmpty())
            map["namedPercent"] = percent;
    }
    // Every currency result says how old its rates are.
    if (r.ratesDate.isValid()) {
        const QLocale english(QLocale::English, QLocale::UnitedStates);
        // "ECB rates of Nov 13, 2026", "ECB and market rates of …".
        QString source = r.ratesSource;
        source.replace(QStringLiteral(", "), QStringLiteral(" and "));
        map["rates"] = QStringLiteral("%1 rates of %2")
                           .arg(source, english.toString(r.ratesDate, QStringLiteral("MMM d, yyyy")));
        // With the year when it is not this year's, so old rates stand out.
        map["ratesShort"] = english.toString(r.ratesDate, r.ratesDate.year() == RateTable::today().year()
                                                              ? QStringLiteral("MMM d")
                                                              : QStringLiteral("MMM d, yyyy"));
        // Whether the rates are as new as they can be: "offline" when their
        // source could not be reached (the reason, so it comes first),
        // "outdated" when working days went by without new ones.
        map["ratesState"] = r.ratesOffline                     ? QStringLiteral("offline")
                            : RateTable::outdated(r.ratesDate) ? QStringLiteral("outdated")
                                                               : QString();
    } else if (r.fixedRate) {
        map["rates"] = QStringLiteral("fixed euro rate");
        map["ratesShort"] = QStringLiteral("fixed");
    }
    return map;
}

// One pass from the bottom.
QList<bool> Notepad::linesUsedBelow() const {
    QList<bool> used(m_lineTexts.size(), false);
    bool usedBelow = false;
    for (int i = int(m_lineTexts.size()) - 1; i >= 0; --i) {
        const LineInfo info = infoOf(m_lineTexts.at(i));
        if (info.blank) {
            usedBelow = false;
            continue;
        }
        used[i] = usedBelow;
        if (info.use != AboveUse::None)
            usedBelow = true;
    }
    return used;
}

void Notepad::addLineTo(Names &names, int i, bool keeps) const {
    const Calculated &c = m_calculated.at(i);
    if (!c.env.name.isEmpty())
        names.add(c.env);
    names.addRefused(c.refused);
    // The block of lines a line below may use.
    if (infoOf(m_lineTexts.at(i)).blank) {
        names.block.clear();
    } else if (keeps && c.stored && c.usable) {
        Env e = c.env;
        e.shown = c.shown;
        names.block << Names::Above{e, c.aggregate};
    }
}

void Notepad::recalculate(int from) {
    const QDate day = RateTable::today();
    if (day != m_calculatedDay) {
        // Every key holds the day, so none of the results is taken over.
        m_calculatedDay = day;
        from = 0;
    }
    if (m_lineTexts.isEmpty()) {
        m_lineTexts << QString();
        m_lineStartsStale = true;
    }
    // A line whose text was given an answer meanwhile (giveAnswers()).
    from = qMin(from, m_answeredFrom);
    m_answeredFrom = std::numeric_limits<int>::max();
    from = qBound(0, from, int(qMin(m_lines.size(), m_lineTexts.size())));
    // The lines that a line below uses without a name ("+ 20 %", "prev",
    // "Summe") keep their result in a slot, like a named line.
    const QList<bool> store = linesUsedBelow();
    // A line above that has to keep its result now and did not is
    // calculated again.
    for (int i = 0; i < from; ++i)
        if (store.at(i) && !m_calculated.at(i).stored) {
            from = i;
            break;
        }

    // The results below from, by what they were calculated from: a line
    // whose key comes up again keeps its result instead of being
    // calculated again (typing in line 1 of a long notepad, or putting a
    // line in there, calculates that line and the lines that use its name,
    // not every line below it). Of several with one key the first is taken
    // first; next leads from each to the one after it.
    const QVariantList oldLines = m_lines.mid(from);
    QList<Calculated> old = m_calculated.mid(from);
    m_lines.resize(from);
    m_calculated.resize(from);
    QHash<QString, int> first;
    QList<int> next(old.size(), -1);
    for (int i = int(old.size()) - 1; i >= 0; --i) {
        if (old.at(i).key.isEmpty())
            continue;
        const auto at = first.find(old.at(i).key);
        if (at == first.end()) {
            first.insert(old.at(i).key, i);
        } else {
            next[i] = *at;
            *at = i;
        }
    }

    Names names;
    for (int i = 0; i < from; ++i)
        addLineTo(names, i, store.at(i));
    for (int i = from; i < m_lineTexts.size(); ++i) {
        const QString &text = m_lineTexts.at(i);
        const bool stored = store.at(i);
        Calculated now;
        QVariant line;
        bool reused = false;
        {
            // Only while this line is calculated: a copy of names still
            // alive would make every names.add() below copy it all.
            const LineInfo info = infoOf(text);
            const std::optional<Names> above = info.use == AboveUse::None ? std::nullopt : withAbove(info.expr, names);
            const Names &lineNames = above ? *above : names;
            const QString key = reuseKey(text, lineNames, stored);
            const auto found = first.find(key);
            if (found != first.end() && *found >= 0) {
                const int at = *found;
                // A line that keeps its value takes it over with its slot,
                // which one line alone can have.
                if (old.at(at).slot < 0 || m_slotVersions.value(old.at(at).slot) == old.at(at).version) {
                    reused = true;
                    line = oldLines.at(at);
                    now = old.at(at);
                    if (now.slot >= 0) {
                        old[at].slot = -1;
                        *found = next.at(at);
                    }
                }
            }
            if (!reused) {
                bool viaAi = false;
                QVariantMap map = evaluateLine(i, text, lineNames, &viaAi);
                ++m_linesCalculated;
                // "Summe" or "Mittel" calculated as one: left out of the
                // next sum (not a line that used a name "Summe").
                if (!lineNames.aboveText.isEmpty() && lineNames.abovePrefix == 0)
                    map["aggregate"] = true;
                // An AI answer can come or change at any time.
                now.key = viaAi ? QString() : key;
                now.stored = stored;
                now.usable = usable(map);
                now.aggregate = map.value("aggregate").toBool();
                now.refused = map.value("refusedName").toString();
                now.shown = map.value("result").toString();
                if (!map.value("name").toString().isEmpty() || stored) {
                    now.slot = takeSlot();
                    // A date has no value to store: its name is read as a date.
                    if (now.usable && !map.contains("date"))
                        Qalc::instance().storeLastAs(now.slot);
                    else
                        Qalc::instance().clearReference(now.slot);
                    now.version = ++m_nextVersion;
                    m_slotVersions.insert(now.slot, now.version);
                    now.env = envOf(map, now.slot);
                }
                line = map;
            }
        }
        m_lines << line;
        m_calculated << now;
        addLineTo(names, i, stored);
    }
    // What no line took over is gone.
    releaseSlots(old);
    if (m_cursorLine >= m_lines.size()) {
        m_cursorLine = qMax(0, int(m_lines.size()) - 1);
        emit cursorLineChanged();
    }
    dropAskAgain();
    // A line that ran out of its time (a busy machine) is calculated once
    // more when it is quieter: a moment after the last change, which every
    // change puts off. Once tried again it stays as it is until its key
    // changes (it is typed in, or a value it uses changes).
    bool retry = false;
    for (int i = 0; i < m_lines.size() && i < m_calculated.size() && !retry; ++i)
        retry = retryWanted(i);
    if (retry)
        m_retry->start(retryDelayMs() >= 0 ? retryDelayMs() : RetryDelayMs);
    else
        m_retry->stop();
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
        emit insertRequested(insertable(text));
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
    const QString result = insertable(history.at(index).toMap().value(QStringLiteral("result")).toString());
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
        saveSettings([&key, &option](QJsonObject &root) {
            QJsonObject freetext = root.value("freetext").toObject();
            QJsonObject always = freetext.value("always").toObject();
            always.insert(key, option);
            freetext.insert("always", always);
            root.insert("freetext", freetext);
        });
        recalculate(0);
    } else {
        // It holds for every line of that text, also one further up.
        const QString text = m_lineTexts.at(line);
        m_lineChoices[text].insert(key, option);
        recalculate(int(m_lineTexts.indexOf(text)));
    }
    emit stateChanged();
}

void Notepad::forget(const QString &key) {
    if (!m_always.remove(key))
        return;
    saveSettings([&key](QJsonObject &root) {
        QJsonObject freetext = root.value("freetext").toObject();
        QJsonObject always = freetext.value("always").toObject();
        always.remove(key);
        freetext.insert("always", always);
        root.insert("freetext", freetext);
    });
    recalculate(0);
}

void Notepad::unanswer(int line, const QString &key) {
    if (line < 0 || line >= m_lineTexts.size())
        return;
    const QString text = m_lineTexts.at(line);
    const auto own = m_lineChoices.find(text);
    if (own == m_lineChoices.end() || !own->remove(key))
        return;
    if (own->isEmpty())
        m_lineChoices.erase(own);
    recalculate(int(m_lineTexts.indexOf(text)));
    emit stateChanged();
}

// The "this time" answers of a line for the text that is about to take its
// place. They are kept by text, so a line further up that reads like it has
// them too: the change that writes the text calculates that one as well.
void Notepad::giveAnswers(const QString &from, const QString &to) {
    const QMap<QString, QString> once = m_lineChoices.value(from);
    if (once.isEmpty())
        return;
    for (auto it = once.cbegin(); it != once.cend(); ++it)
        m_lineChoices[to].insert(it.key(), it.value());
    if (const int same = int(m_lineTexts.indexOf(to)); same >= 0)
        m_answeredFrom = qMin(m_answeredFrom, same);
}

// Reads the settings file. A file that is there but cannot be read as a
// JSON object (a typo made by hand, a damaged disk) leaves the AI fallback
// off for this run: the file might have said "off", and what leaves the
// computer must never depend on a guess. The file stays as it is until calc
// saves settings; then it is moved aside (moveSettingsAside()).
void Notepad::loadSettings() {
    bool ok = false;
    const QJsonObject root = readSettings(&ok);
    if (!ok) {
        m_aiEnabled = false;
        qWarning("calc: cannot read %s, the AI fallback is off this time", qPrintable(m_settingsPath));
        return;
    }
    const QJsonObject ai = root.value("ai").toObject();
    // The same holds for a switch that is there but is no true or false
    // ("false" in quotes, 0, "ai": false): the file might mean "off". Only a
    // missing switch means the default. saveSettings() then writes it as
    // off, so a file is never turned into "on" without the owner's say.
    if ((root.contains("ai") && !root.value("ai").isObject())
        || (ai.contains("enabled") && !ai.value("enabled").isBool())) {
        m_aiEnabled = false;
        qWarning("calc: cannot read the AI switch in %s, the AI fallback is off this time",
                 qPrintable(m_settingsPath));
    } else if (ai.contains("enabled")) {
        m_aiEnabled = ai.value("enabled").toBool();
    }
    if (!ai.value("model").toString().trimmed().isEmpty())
        m_aiModel = ai.value("model").toString().trimmed();
    const QJsonObject always = root.value("freetext").toObject().value("always").toObject();
    for (auto it = always.begin(); it != always.end(); ++it)
        if (!it.value().toString().isEmpty())
            m_always.insert(it.key(), it.value().toString());
}

// The settings file as an object; a missing file is an empty one. ok is
// false when a file is there but is not a readable JSON object.
QJsonObject Notepad::readSettings(bool *ok) const {
    *ok = true;
    QFile file(m_settingsPath);
    if (!file.exists()) {
        // A link whose target is not there (a volume not mounted) is a
        // file that cannot be read, not a missing one: it might say "off".
        *ok = !QFileInfo(m_settingsPath).isSymLink();
        return {};
    }
    QJsonParseError error;
    const QJsonDocument document =
        file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll(), &error) : QJsonDocument();
    if (!file.isOpen() || error.error != QJsonParseError::NoError || !document.isObject()) {
        *ok = false;
        return {};
    }
    return document.object();
}

// Keeps an unreadable settings file for a look later, under a name that
// does not replace an earlier one, like session.json.broken. The file
// itself stays where it is until the new one replaces it in one step
// (QSaveFile): if that write fails, the unreadable file is still there at
// the next start and keeps the AI off, instead of a missing file that
// would mean the default. So it gets a second name (a hard link, which
// needs no permission to read it), or a copy where links are not possible.
//
// A settings file that is a link (dotfiles kept elsewhere): QSaveFile
// replaces the file the link points to, so that file gets the second name;
// a second name of the link itself would show the new file (audit R10). A
// link to nothing (a volume not mounted) has nothing to keep. And a save
// that keeps failing keeps the same unreadable file once, not again at
// every try (audit R15).
bool Notepad::moveSettingsAside() {
    const QFileInfo settings(m_settingsPath);
    const QString source = settings.isSymLink() ? settings.canonicalFilePath() : m_settingsPath;
    if (source.isEmpty())
        return true;
    struct stat original {};
    const bool known = ::stat(QFile::encodeName(source).constData(), &original) == 0;
    QFile sourceFile(source);
    const QByteArray content = sourceFile.open(QIODevice::ReadOnly) ? sourceFile.readAll() : QByteArray();
    // Only a file read to its end can be compared with a kept copy.
    const bool read = sourceFile.isOpen() && sourceFile.error() == QFileDevice::NoError;
    const QFileInfoList earlier = settings.absoluteDir().entryInfoList(
        {settings.fileName() + QStringLiteral(".broken*")}, QDir::Files | QDir::System | QDir::Hidden);
    for (const QFileInfo &kept : earlier) {
        // A kept name that is a link (left by a version before 0.16.0,
        // which moved the link itself aside) shows the file it points to,
        // not a copy: it keeps nothing.
        if (kept.isSymLink())
            continue;
        struct stat other {};
        if (known && ::stat(QFile::encodeName(kept.absoluteFilePath()).constData(), &other) == 0
            && other.st_dev == original.st_dev && other.st_ino == original.st_ino)
            return true;
        QFile keptFile(kept.absoluteFilePath());
        if (read && keptFile.open(QIODevice::ReadOnly) && keptFile.readAll() == content
            && keptFile.error() == QFileDevice::NoError)
            return true;
    }
    QString target = m_settingsPath + QStringLiteral(".broken");
    if (QFileInfo::exists(target) || QFileInfo(target).isSymLink())
        target += QDateTime::currentDateTime().toString(QStringLiteral("-yyyyMMdd-HHmmss-zzz"));
    if (::link(QFile::encodeName(source).constData(), QFile::encodeName(target).constData()) != 0
        && !QFile::copy(source, target)) {
        qWarning("calc: %s is unreadable and cannot be moved aside, settings are not saved",
                 qPrintable(m_settingsPath));
        return false;
    }
    qWarning("calc: %s was unreadable, kept as %s", qPrintable(m_settingsPath), qPrintable(target));
    return true;
}

// Saves the settings and keeps whether that worked: a switch that could
// not be saved is as it was after the next start, and the settings dialog
// says so.
bool Notepad::saveSettings(const std::function<void(QJsonObject &root)> &change) {
    const bool saved = writeSettings(change);
    if (saved != m_settingsSaved) {
        m_settingsSaved = saved;
        emit aiChanged();
    }
    return saved;
}

// 0.12.1 (F-019): calc and its further windows share the file. Each save
// reads it again and changes only the one setting the user changed here, so
// a window never writes its old state of the switch (or of an "always"
// answer) over what another window saved; then it takes that state over.
bool Notepad::writeSettings(const std::function<void(QJsonObject &root)> &change) {
    // Reading, changing and writing is one step: two windows saving at the
    // same moment would both read the old file, and the later one would
    // write its old state over what the other just saved (pull request 5).
    // The lock is held for a few milliseconds; a window that does not get
    // it saves nothing and says so, like any save that failed. Where no
    // lock file can be made (a folder that cannot be written, a full disk)
    // the save goes on without one and fails or works as it would.
    QDir().mkpath(QFileInfo(m_settingsPath).absolutePath());
    QLockFile lock(m_settingsPath + QStringLiteral(".lock"));
    if (!lock.tryLock(s_settingsLockWait) && lock.error() == QLockFile::LockFailedError) {
        qWarning("calc: cannot lock %s, settings are not saved", qPrintable(m_settingsPath));
        return false;
    }
    // Read again, so keys this calc does not know (written by hand or by a
    // newer calc) are kept; a file that cannot be read is never written
    // over, only moved aside first.
    bool ok = false;
    QJsonObject root = readSettings(&ok);
    if (!ok && !moveSettingsAside())
        return false;
    // A switch that is there but is no true or false, or a file that cannot
    // be read, might mean "off" (loadSettings()): it is written as off, also
    // when this window was on before the file became so (pull request 5).
    // Only switching on in the settings (the change below) turns it on.
    const bool switchBroken = !ok || (root.contains("ai") && !root.value("ai").isObject())
                              || (root.value("ai").toObject().contains("enabled")
                                  && !root.value("ai").toObject().value("enabled").isBool());
    QJsonObject ai = root.value("ai").toObject();
    // A switch the file does not have is written as this window has it.
    // This window's switch that a failed save did not write yet is written
    // now; an "on" never over an "off" another window saved meanwhile.
    if (switchBroken)
        ai.insert("enabled", false);
    else if (!ai.contains("enabled") || (m_aiSwitchUnsaved && (!m_aiEnabled || ai.value("enabled").toBool())))
        ai.insert("enabled", m_aiEnabled);
    root.insert("ai", ai);
    QJsonObject freetext = root.value("freetext").toObject();
    if (!ok) {
        // Nothing of the unreadable file is known: this window's answers.
        QJsonObject always;
        for (auto it = m_always.cbegin(); it != m_always.cend(); ++it)
            always.insert(it.key(), it.value());
        freetext.insert("always", always);
    } else if (!freetext.value("always").isObject()) {
        freetext.insert("always", QJsonObject());
    }
    root.insert("version", 1);
    root.insert("freetext", freetext);
    if (change)
        change(root);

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
    m_aiSwitchUnsaved = false;
    takeOverSettings(root);
    return true;
}

// What the file says now becomes this window's: the switch and the
// "always" answers (another window may have changed them).
void Notepad::takeOverSettings(const QJsonObject &root) {
    const QJsonObject always = root.value("freetext").toObject().value("always").toObject();
    QMap<QString, QString> remembered;
    for (auto it = always.begin(); it != always.end(); ++it)
        if (!it.value().toString().isEmpty())
            remembered.insert(it.key(), it.value().toString());
    if (remembered != m_always) {
        m_always = remembered;
        recalculate(0);
    }
    const QJsonValue enabled = root.value("ai").toObject().value("enabled");
    if (enabled.isBool())
        applyAiEnabled(switchFromFile(enabled.toBool()));
}

// An "off" of this window that could not be saved yet is never turned on
// by what the file still says; an "off" in the file always holds.
bool Notepad::switchFromFile(bool enabled) const {
    return enabled && !(m_aiSwitchUnsaved && !m_aiEnabled);
}

// Before a line goes out, and when the AI settings open: the switch as the
// file says now. Another window may have switched it off (F-019). A file
// that cannot be read, or a switch that is no true or false, means off, as
// at the start (loadSettings()); a missing file or switch changes nothing.
void Notepad::syncAiSwitch() {
    bool ok = false;
    const QJsonObject root = readSettings(&ok);
    const QJsonValue ai = root.value("ai");
    const QJsonValue enabled = ai.toObject().value("enabled");
    if (!ok || (root.contains("ai") && !ai.isObject()) || (ai.toObject().contains("enabled") && !enabled.isBool()))
        applyAiEnabled(false);
    else if (enabled.isBool())
        applyAiEnabled(switchFromFile(enabled.toBool()));
}

void Notepad::setAi(AiClient *client) {
    if (m_ai) {
        m_ai->disconnect(this);
        // What it still waits to send is not sent; the line asks the next.
        if (!m_aiAsking.isEmpty())
            m_ai->cancel();
        m_ai->setWanted({});
        if (m_aiAgain == m_aiAsking)
            m_aiAgain.clear();
        m_aiAsking.clear();
    }
    m_ai = client;
    // The new client needs the key too.
    m_aiKeyChecked = m_aiHasKey = false;
    m_aiNoKey.clear();
    if (m_ai) {
        m_ai->setOptions(Ai::optionsFor(m_aiModel));
        connect(m_ai, &AiClient::answered, this, &Notepad::aiAnswered);
        connect(m_ai, &AiClient::dropped, this, &Notepad::aiDropped);
        m_ai->setWanted([pad = QPointer<Notepad>(this)] { return pad && pad->aiJobStillWanted(pad->m_aiAsking); });
    }
    recalculate(0);
}

void Notepad::setAiEnabled(bool enabled) {
    if (enabled == m_aiEnabled)
        return;
    applyAiEnabled(enabled);
    // A switch that could not be saved holds for this run and is written by
    // the next save that works (m_aiSwitchUnsaved).
    m_aiSwitchUnsaved = true;
    saveSettings([enabled](QJsonObject &root) {
        QJsonObject ai = root.value("ai").toObject();
        ai.insert("enabled", enabled);
        root.insert("ai", ai);
    });
}

void Notepad::applyAiEnabled(bool enabled) {
    if (enabled == m_aiEnabled)
        return;
    m_aiEnabled = enabled;
    if (!enabled) {
        m_aiQueue.clear();
        if (m_ai)
            m_ai->cancel();
        m_aiAsking.clear();
        m_aiAgain.clear();
    }
    emit aiChanged();
    recalculate(0);
}

bool Notepad::aiHasKey() {
    if (!m_aiKeyChecked)
        lookUpAiKey();
    return m_aiHasKey;
}

void Notepad::lookUpAiKey() {
    if (m_aiKeyLookup)
        return;
    if (!m_keyLoad || m_keyStoreKind == KeyStore::AnswersAtOnce) {
        const bool known = m_aiKeyChecked;
        // Asked for one line that is being calculated, maybe: the others
        // follow once the event is over.
        if (takeAiKey(m_keyLoad ? m_keyLoad() : QString()))
            QMetaObject::invokeMethod(this, [this, known] {
                emit aiChanged();
                if (known)
                    recalculate(0);
            }, Qt::QueuedConnection);
        return;
    }
    if (!m_keyReceiver) {
        m_keyReceiver = std::make_shared<KeyReceiver>();
        m_keyReceiver->pad = this;
    }
    m_aiKeyLookup = ++m_aiKeyLookups;
    // A thread of its own that nobody waits for, not one of the thread pool:
    // calc must be able to end while the keyring waits for the user.
    QThread *thread = QThread::create([load = m_keyLoad, receiver = m_keyReceiver, lookup = m_aiKeyLookup] {
        const QString key = load();
        const QMutexLocker lock(&receiver->mutex);
        if (Notepad *pad = receiver->pad)
            QMetaObject::invokeMethod(pad, [pad, lookup, key] { pad->aiKeyFound(lookup, key); }, Qt::QueuedConnection);
    });
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}

bool Notepad::takeAiKey(const QString &key) {
    const bool known = m_aiKeyChecked, had = m_aiHasKey;
    m_aiKeyChecked = true;
    m_aiHasKey = !key.isEmpty();
    const bool another = m_ai && m_ai->setKey(key);
    if (m_aiHasKey) {
        m_aiNoKey.clear();
        // A new key may succeed where the old one failed.
        if (known && another)
            m_aiFailed.clear();
    }
    return !known || another || had != m_aiHasKey;
}

void Notepad::aiKeyFound(quint64 lookup, const QString &key) {
    // The user has saved or removed the key since it was asked for.
    if (lookup != m_aiKeyLookup)
        return;
    m_aiKeyLookup = 0;
    const bool changed = takeAiKey(key);
    if (changed)
        emit aiChanged();
    if (!m_aiHasKey) {
        if (changed || !m_aiQueue.isEmpty())
            aiGoesWithout();
        return;
    }
    // Lines that went without a key, and "ask again".
    if (changed)
        recalculate(0);
    aiSendNext(true);
}

void Notepad::aiGoesWithout() {
    m_aiQueue.clear();
    // A click on "ask again" sent nothing: the earlier outcome stays.
    if (m_aiAgain != m_aiAsking)
        m_aiAgain.clear();
    m_aiKeyFresh = true;
    recalculate(0);
    m_aiKeyFresh = false;
    historyFromAi();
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
    // A lookup under way may bring what was there before.
    m_aiKeyLookup = 0;
    takeAiKey(key);
    // A new key may succeed where the old one failed.
    m_aiFailed.clear();
    emit aiChanged();
    if (m_aiHasKey) {
        recalculate(0);
        // What waited for that lookup.
        aiSendNext(true);
    } else {
        aiGoesWithout();
    }
    return true;
}

QString Notepad::aiAnswerLine(const QString &expression, const Ai::Masked &masked, const QStringList &sent,
                              const QStringList &known, QString *why) {
    const auto fail = [why](const QString &reason) {
        if (why)
            *why = reason;
        return QString();
    };
    QString error;
    const QString line = Ai::unmask(expression, masked.numbers, &error);
    if (line.isEmpty())
        return fail(error);
    // The answer's names: only those sent, each one sent; a typed minus
    // kept.
    if (!Ai::namesKept(expression, sent, known, &error) || !Ai::signsKept(masked.text, expression, sent, &error))
        return fail(error);
    // Only an expression: calc's own label, name or comment in it would
    // leave part of the answer uncalculated or name the line.
    const LineParts own = split(line);
    if (own.label || own.comment || !own.name.isEmpty() || own.exprStart != 0 || own.exprEnd != line.size())
        return fail(QStringLiteral("label, name or comment in the answer"));
    if (why)
        why->clear();
    return line;
}

bool Notepad::askAgain(int line) {
    if (!m_ai || !m_aiEnabled || line < 0 || line >= m_lines.size())
        return false;
    const QVariantMap map = m_lines.at(line).toMap();
    const QString key = map.value("aiKey").toString();
    // One at a time: a click waits for the answer to the one before.
    if (!map.value("aiAgain").toBool() || key.isEmpty() || !m_aiAgain.isEmpty() || m_aiAsking == key)
        return false;
    // Without a key nothing could be asked: the click changes nothing (the
    // client has the key from here on otherwise).
    if (!aiHasKey())
        return false;
    m_aiAgain = key;
    m_aiQueue.prepend(AiJob{key, map.value("aiMasked").toString(), map.value("aiNames").toStringList()});
    recalculate(0);
    aiSendNext();
    return true;
}

void Notepad::dropAskAgain() {
    // Sent already, its answer comes; else the click holds as long as a
    // line of that wording is there.
    if (m_aiAgain.isEmpty() || m_aiAsking == m_aiAgain)
        return;
    for (const QVariant &line : std::as_const(m_lines)) {
        const QVariantMap map = line.toMap();
        if (map.value("state").toString() == QLatin1String("asking") && map.value("aiKey").toString() == m_aiAgain)
            return;
    }
    m_aiQueue.removeIf([this](const AiJob &job) { return job.key == m_aiAgain; });
    m_aiAgain.clear();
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
    giveAnswers(text, replaced);
    const int start = lineStart(line) + parts.exprStart;
    const int end = lineStart(line) + parts.exprEnd;
    return QVariantMap{{"start", start}, {"end", end}, {"text", aiLine}, {"cursor", start + int(aiLine.size())}};
}

void Notepad::setKeyStore(std::function<QString()> load, std::function<bool(const QString &)> store, KeyStore kind) {
    m_keyLoad = std::move(load);
    m_keyStore = std::move(store);
    m_keyStoreKind = kind;
    m_aiKeyLookup = 0;
    m_aiKeyChecked = m_aiHasKey = false;
    m_aiNoKey.clear();
    emit aiChanged();
}

bool Notepad::aiJobStillWanted(const QString &key) const {
    // A line with that wording still waits for the AI and is not the one
    // being typed (unless a click asked again).
    for (int i = 0; i < m_lines.size(); ++i) {
        const QVariantMap map = m_lines.at(i).toMap();
        if ((i != m_cursorLine || key == m_aiAgain) && map.value("state").toString() == QLatin1String("asking")
            && map.value("aiKey").toString() == key)
            return true;
    }
    return false;
}

void Notepad::aiSendNext(bool keyFresh) {
    if (!m_ai || !m_aiAsking.isEmpty() || m_aiQueue.isEmpty())
        return;
    // Another window may have switched the AI off since (F-019).
    syncAiSwitch();
    if (!m_aiEnabled || !m_aiAsking.isEmpty())
        return;
    // Checked again now: since it was queued the line may have changed,
    // gone, or the cursor may have come back to it.
    while (!m_aiQueue.isEmpty() && !aiJobStillWanted(m_aiQueue.first().key))
        m_aiQueue.removeFirst();
    if (m_aiQueue.isEmpty())
        return;
    // The key too: a removed one is never used again, one saved in another
    // window is. What the key store says goes on here (aiKeyFound).
    if (!keyFresh)
        lookUpAiKey();
    if (m_aiKeyLookup)
        return;
    if (!m_aiHasKey) {
        aiGoesWithout();
        return;
    }
    const AiJob job = m_aiQueue.takeFirst();
    m_aiAsking = job.key;
    m_ai->ask(job.masked, job.names);
}

void Notepad::aiDropped() {
    // Not sent, the line had gone or is being typed again: nothing is known
    // about it, and the next one has its turn.
    if (m_aiAgain == m_aiAsking)
        m_aiAgain.clear();
    m_aiAsking.clear();
    recalculate(0);
    aiSendNext();
}

void Notepad::aiAnswered(const QString &, const AiClient::Answer &answer) {
    const QString key = m_aiAsking;
    m_aiAsking.clear();
    if (key.isEmpty())
        return;
    if (key == m_aiAgain)
        m_aiAgain.clear();
    if (answer.status == AiClient::Ok || answer.status == AiClient::NotUnderstood)
        m_aiFailed.remove(key);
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
    // Another sheet may be shown before the event is over (Enter, then at
    // once Ctrl+T): the line is then decided as it was when it was left.
    const quint64 sheetSwitches = m_sheetSwitches;
    const int leftAt = m_lineTexts.value(index) == text ? index : int(m_lineTexts.indexOf(text));
    const QVariantMap leftMap = m_lines.value(leftAt).toMap();
    // Decided once the event is over: a typed key moves the editor's
    // cursor before its text changes, so for a moment the cursor seems to
    // be in the next line, and the page coming back from another mode puts
    // the cursor at the start before it goes to the end again.
    QTimer::singleShot(0, this, [this, index, text, sheetSwitches, leftAt, leftMap] {
        if (sheetSwitches != m_sheetSwitches) {
            if (leftAt >= 0 && leftMap.value("state").toString() == QLatin1String("ok"))
                m_calc->addNotepadEntry(text, leftMap.value("result").toString(), leftMap.value("number").toString());
            return;
        }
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
    // A further window keeps its answers in memory only (F-020).
    if (!m_aiCacheKept)
        return;
    QDir().mkpath(QFileInfo(m_aiCachePath).absolutePath());
    QSaveFile file(m_aiCachePath);
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    file.write(QJsonDocument(QJsonObject{{"version", 1}, {"model", m_aiModel}, {"entries", entries}}).toJson(QJsonDocument::Indented));
    file.commit();
}

QString Notepad::exportText(const QString &format) const {
    return NotepadExport::render(NotepadExport::rows(m_lineTexts, m_lines), NotepadExport::formatOf(format));
}

bool Notepad::fileExists(const QUrl &file) const {
    return file.isLocalFile() && QFileInfo::exists(file.toLocalFile());
}

QString Notepad::saveExport(const QUrl &file) const {
    if (!file.isLocalFile() || file.toLocalFile().isEmpty())
        return QStringLiteral("Could not save: choose a file on this computer");
    const QString path = file.toLocalFile();
    const QString name = QFileInfo(path).fileName();
    const QString text = NotepadExport::render(NotepadExport::rows(m_lineTexts, m_lines), NotepadExport::formatForFile(name));
    // Whole or not at all: a file that was there stays until the new one
    // is written.
    QSaveFile out(path);
    const QByteArray data = text.toUtf8();
    if (!out.open(QIODevice::WriteOnly) || out.write(data) != data.size() || !out.commit())
        return QStringLiteral("Could not save “%1”: %2").arg(name, out.errorString());
    return {};
}

namespace {

// The words the suggestions offer besides the notepad's names (G157), in
// the order they are offered: picked by hand from what FreeText reads, the
// usual German and English forms, no abbreviations ("km" is too short to be
// worth a list). CompletionTests checks that calc reads every one of them.
enum class Offer { Unit, Function, Sum, Previous, Form };

struct Suggestion {
    const char *text;
    Offer offer;
};

const QList<Suggestion> &suggestionList() {
    static const QList<Suggestion> list = [] {
        QList<Suggestion> l;
        // Currencies, time, length, mass, volume and area, energy,
        // temperature, data, amounts in words; German before English.
        for (const char *unit :
             {"Euro", "Cent", "Dollar", "Franken", "Pfund Sterling", "Yen", "Yuan", "Bitcoin", "Rubel", "Zloty",
              "Stunden", "Stunde", "Minuten", "Minute", "Sekunden", "Sekunde", "Tage", "Tag", "Wochen", "Woche",
              "Monate", "Monat", "Jahre", "Jahr", "Kilometer", "Meter", "Zentimeter", "Millimeter", "Meilen",
              "Meile", "Seemeilen", "Zoll", "Fuß", "Kilogramm", "Kilo", "Gramm", "Milligramm", "Tonnen", "Tonne",
              "Unzen", "Liter", "Milliliter", "Kubikmeter", "Quadratmeter", "Quadratkilometer", "Hektar",
              "Kilowattstunden", "Kilowattstunde", "Kilowatt", "Watt", "Kilokalorien", "Kalorien", "Joule", "Volt",
              "Ampere", "Celsius", "Fahrenheit", "Kelvin", "Grad", "Gigabyte", "Megabyte", "Kilobyte", "Terabyte",
              "Byte", "Prozent", "Promille", "Tausend", "Millionen", "Million", "Milliarden", "Milliarde",
              "euros", "dollars", "cents", "hours", "minutes", "seconds", "days", "weeks", "months", "years",
              "kilometers", "meters", "miles", "feet", "inches", "yards", "kilograms", "grams", "pounds",
              "ounces", "liters", "gallons", "acres", "hectares", "calories", "degrees", "bytes", "percent",
              "thousand"})
            l.append({unit, Offer::Unit});
        // Functions; one written in lower case is offered only for a
        // prefix typed in lower case.
        for (const char *function : {"sqrt", "Wurzel aus", "Kubikwurzel aus", "cbrt", "sin", "cos", "tan", "asin",
                                     "acos", "atan", "arcsin", "arccos", "arctan", "sinh", "cosh", "tanh", "log",
                                     "log2", "abs", "Betrag", "exp", "round", "runden", "floor", "ceil"})
            l.append({function, Offer::Function});
        // Calc's own words for the lines above (aboveUse).
        for (const char *word : {"Summe", "Mittel", "Mittelwert", "Durchschnitt", "Gesamt", "Insgesamt", "total",
                                 "average", "mean"})
            l.append({word, Offer::Sum});
        for (const char *word : {"prev", "vorher"})
            l.append({word, Offer::Previous});
        // The ways to show a result (FreeText's shownForms): only as the
        // target of a conversion ("0,75 als Bruch").
        for (const char *form : {"Bruch", "Dauer", "hexadezimal", "binär", "fraction", "duration", "hexadecimal",
                                 "binary"})
            l.append({form, Offer::Form});
        return l;
    }();
    return list;
}

QString offerKind(Offer offer) {
    switch (offer) {
    case Offer::Unit:
        return QStringLiteral("unit");
    case Offer::Function:
        return QStringLiteral("function");
    case Offer::Form:
        return QStringLiteral("form");
    default:
        return QStringLiteral("word");
    }
}

// What the place before the word asks for.
enum class Expect { Start, Operand, Unit, Target, Shown, Other };

// From the calculated part in front of the word (before, with the spaces
// at its end).
Expect expectAfter(const QString &before) {
    int end = int(before.size());
    while (end > 0 && before.at(end - 1).isSpace())
        --end;
    if (end == 0)
        return Expect::Start;
    const QChar c = before.at(end - 1);
    if (c.isDigit() || QStringLiteral(")%‰²³€$£¥").contains(c))
        return Expect::Unit;
    // "20 €/St": a rate per unit; "100 / St" divides.
    if (c == QLatin1Char('/'))
        return end >= 2 && !before.at(end - 2).isSpace() ? Expect::Unit : Expect::Operand;
    if (QStringLiteral("+-−–×*÷^(=√,;").contains(c))
        return Expect::Operand;
    if (!c.isLetter())
        return Expect::Other;
    int start = end;
    while (start > 0 && before.at(start - 1).isLetter())
        --start;
    const QString word = before.mid(start, end - start).toLower();
    static const QSet<QString> targets{"in", "to", "nach", "als", "zu", "into", "as"};
    static const QSet<QString> units{"pro", "per"};
    static const QSet<QString> operands{"plus", "und", "minus", "weniger", "mal", "times", "durch", "geteilt",
                                        "dividiert", "divided", "multipliziert", "multiplied", "hoch", "von", "of",
                                        "aus", "mod", "modulo"};
    // Behind a conversion word, unless that "in" is the inch of a number
    // ("5 in" + a unit).
    // "as" and "als" ask for a way to show the result first, "in" and "to"
    // for a unit.
    if (word == QLatin1String("as") || word == QLatin1String("als"))
        return Expect::Shown;
    if (targets.contains(word))
        return Expect::Target;
    if (units.contains(word))
        return Expect::Unit;
    if (operands.contains(word))
        return Expect::Operand;
    return FreeText::endsWithAmount(before.left(end)) ? Expect::Unit : Expect::Other;
}

bool nameChar(QChar c) {
    return c.isLetterOrNumber() || c == QLatin1Char('_');
}

// At most this many suggestions are offered.
constexpr int MaxSuggestions = 6;

} // namespace

QVariantList Notepad::completionWords() {
    QVariantList out;
    for (const Suggestion &s : suggestionList())
        out << QVariantMap{{"text", QString::fromUtf8(s.text)}, {"kind", offerKind(s.offer)}};
    return out;
}

QVariantMap Notepad::completions(int position) const {
    if (position < 0 || position > m_text.size())
        return {};
    const int line = lineAt(position);
    const QString text = m_lineTexts.value(line);
    const int column = position - lineStart(line);
    if (column < 0 || column > text.size() || text.size() > MaxExpressionLength)
        return {};
    // The cursor at the end of a word; digits in front of it ("5km") are
    // the number, not the word.
    if (column < text.size() && nameChar(text.at(column)))
        return {};
    int start = column;
    while (start > 0 && nameChar(text.at(start - 1)))
        --start;
    while (start < column && text.at(start).isDigit())
        ++start;
    const QString word = text.mid(start, column - start);
    if (word.isEmpty() || !word.at(0).isLetter()
        || std::count_if(word.cbegin(), word.cend(), [](QChar c) { return c.isLetter(); }) < 2)
        return {};
    // Not in a comment, not in the name or label in front of the calculation.
    int comment = int(text.size());
    const int hash = text.indexOf(QLatin1Char('#'));
    const int slashes = text.indexOf(QStringLiteral("//"));
    if (hash >= 0)
        comment = hash;
    if (slashes >= 0 && slashes < comment)
        comment = slashes;
    if (start >= comment)
        return {};
    const LineParts parts = split(text);
    if (start < parts.exprStart)
        return {};
    // A note gets no list: only a line with a digit outside a word, an
    // operator or a name of its own is a calculation. In any other line
    // the first word, while it is the whole line, gets the sheet's names.
    const QString expr = text.mid(parts.exprStart, parts.exprEnd - parts.exprStart);
    static const QRegularExpression operatorSign(QStringLiteral("[-+−–×*/÷^()%‰√=]"));
    const bool calculation = !parts.name.isEmpty() || FreeText::hasNumber(expr) || expr.contains(operatorSign);
    const bool alone = start == parts.exprStart && column >= parts.exprEnd;
    if (!calculation && !alone)
        return {};

    const QString lowerWord = word.toLower();
    const bool lowerCase = word == lowerWord;
    QVariantList items;
    QSet<QString> taken;
    auto offer = [&](const QString &candidate, const QString &kind) {
        if (items.size() >= MaxSuggestions || !candidate.startsWith(word, Qt::CaseInsensitive))
            return;
        const QString key = candidate.toLower();
        if (taken.contains(key))
            return;
        taken.insert(key);
        items << QVariantMap{{"text", candidate}, {"kind", kind}};
    };
    auto names = [&] {
        for (int i = 0; i < m_lineTexts.size(); ++i) {
            const QString &other = m_lineTexts.at(i);
            if (i == line || other.size() > MaxExpressionLength || !other.contains(QLatin1Char('=')))
                continue;
            const QString name = infoOf(other).parts.name;
            if (!name.isEmpty())
                offer(name, QStringLiteral("name"));
        }
    };
    auto words = [&](Offer kind) {
        for (const Suggestion &s : suggestionList()) {
            if (s.offer != kind && !(kind == Offer::Sum && s.offer == Offer::Previous))
                continue;
            const QString candidate = QString::fromUtf8(s.text);
            // "sin" not for "Si…", a German noun.
            if (s.offer == Offer::Function && !lowerCase && candidate == candidate.toLower())
                continue;
            // "Summe" and "Mittel" only as the whole calculation.
            if (s.offer == Offer::Sum && !alone)
                continue;
            offer(candidate, offerKind(s.offer));
        }
    };
    if (!calculation) {
        names();
    } else {
        switch (expectAfter(text.mid(parts.exprStart, start - parts.exprStart))) {
        case Expect::Shown:
            words(Offer::Form);
            words(Offer::Unit);
            names();
            words(Offer::Function);
            words(Offer::Sum);
            break;
        case Expect::Target:
            words(Offer::Unit);
            words(Offer::Form);
            names();
            words(Offer::Function);
            words(Offer::Sum);
            break;
        case Expect::Unit:
            words(Offer::Unit);
            names();
            words(Offer::Function);
            words(Offer::Sum);
            break;
        case Expect::Start:
        case Expect::Operand:
            names();
            words(Offer::Function);
            words(Offer::Sum);
            words(Offer::Unit);
            break;
        case Expect::Other:
            names();
            words(Offer::Unit);
            words(Offer::Function);
            words(Offer::Sum);
            break;
        }
    }
    if (items.isEmpty())
        return {};
    // Nothing to offer when the only suggestion is what stands there.
    if (items.size() == 1 && items.constFirst().toMap().value("text").toString().compare(word, Qt::CaseInsensitive) == 0)
        return {};
    return {{"start", lineStart(line) + start}, {"prefix", word}, {"items", items}};
}

QJsonObject Notepad::choicesToJson(const QHash<QString, QMap<QString, QString>> &choices, const QStringList &lines) {
    QJsonObject out;
    for (auto it = choices.cbegin(); it != choices.cend(); ++it) {
        if (it.value().isEmpty() || !lines.contains(it.key()))
            continue;
        QJsonObject answers;
        for (auto a = it.value().cbegin(); a != it.value().cend(); ++a)
            answers.insert(a.key(), a.value());
        out.insert(it.key(), answers);
    }
    return out;
}

QHash<QString, QMap<QString, QString>> Notepad::choicesFromJson(const QJsonObject &choices) {
    QHash<QString, QMap<QString, QString>> out;
    for (auto it = choices.begin(); it != choices.end(); ++it) {
        const QJsonObject answers = it.value().toObject();
        for (auto a = answers.begin(); a != answers.end(); ++a)
            if (!a.value().toString().isEmpty())
                out[it.key()].insert(a.key(), a.value().toString());
    }
    return out;
}

// {sheets: [{title, text, choices, cursor}], current} (since session
// version 2). "choices" are the "this time" answers by line text.
QJsonObject Notepad::saveState() const {
    QJsonArray sheets;
    for (int i = 0; i < m_sheets.size(); ++i) {
        const Sheet &sheet = m_sheets.at(i);
        const bool shown = i == m_currentSheet;
        const QString text = shown ? m_text : sheet.text;
        const QStringList lines = text.split(QLatin1Char('\n'));
        QJsonObject o{
            {"title", sheet.title},
            {"text", text},
            {"choices", choicesToJson(shown ? m_lineChoices : sheet.choices, lines)},
            {"cursor", shown ? m_cursorPosition : sheet.cursor},
        };
        // The lines still as they came from an opened file (E15).
        QStringList fromFile;
        const QSet<QString> present(lines.cbegin(), lines.cend()); // not a scan per line (I-05)
        for (const QString &line : (shown ? m_fromFile : sheet.fromFile))
            if (present.contains(line))
                fromFile << line;
        if (!fromFile.isEmpty()) {
            fromFile.sort();
            o.insert("fromFile", QJsonArray::fromStringList(fromFile));
        }
        sheets.append(o);
    }
    return QJsonObject{{"sheets", sheets}, {"current", m_currentSheet}};
}

// A state without sheets ({text, choices}, from 0.9.0 and before) is one
// sheet "Sheet 1" with the cursor at the end. A sheet that is not an object
// is left out; a sheet without a usable title gets a free one.
void Notepad::restoreState(const QJsonObject &state) {
    QList<Sheet> sheets;
    const QJsonArray saved = state.value("sheets").toArray();
    for (const QJsonValue &value : saved) {
        if (!value.isObject())
            continue;
        const QJsonObject o = value.toObject();
        Sheet sheet;
        sheet.title = cleanTitle(o.value("title").toString());
        sheet.text = o.value("text").toString();
        sheet.choices = choicesFromJson(o.value("choices").toObject());
        sheet.cursor = qBound(0, o.value("cursor").toInt(), int(sheet.text.size()));
        for (const QJsonValue &line : o.value("fromFile").toArray())
            if (line.isString())
                sheet.fromFile.insert(line.toString());
        sheets << sheet;
    }
    int current = qBound(0, state.value("current").toInt(), qMax(0, int(sheets.size()) - 1));
    if (sheets.isEmpty()) {
        Sheet sheet;
        sheet.text = state.value("text").toString();
        sheet.choices = choicesFromJson(state.value("choices").toObject());
        sheet.cursor = int(sheet.text.size());
        sheets << sheet;
        current = 0;
    }
    for (Sheet &sheet : m_sheets)
        releaseSlots(sheet.calculated);
    m_sheets = sheets;
    for (Sheet &sheet : m_sheets)
        if (sheet.title.isEmpty())
            sheet.title = freeSheetTitle();
    // Closed sheets belong to the state they were closed in (I-003).
    m_closedSheets.clear();
    showSheet(current);
}

QStringList Notepad::sheets() const {
    QStringList titles;
    for (const Sheet &sheet : m_sheets)
        titles << sheet.title;
    return titles;
}

QString Notepad::freeSheetTitle() const {
    const QStringList titles = sheets();
    for (int n = 1;; ++n) {
        const QString title = QStringLiteral("Sheet %1").arg(n);
        if (!titles.contains(title))
            return title;
    }
}

QString Notepad::cleanTitle(const QString &title) {
    QString clean = title.simplified();
    clean.truncate(MaxTitleLength);
    // Never half of a character outside the BMP: the field a title is typed
    // into cuts one in two at its 40th place as well.
    if (!clean.isEmpty() && clean.back().isHighSurrogate())
        clean.chop(1);
    return clean.trimmed();
}

// The sheet shown goes back into its entry.
void Notepad::storeSheet(int cursorPosition) {
    Sheet &sheet = m_sheets[m_currentSheet];
    sheet.text = m_text;
    sheet.choices = m_lineChoices;
    sheet.cursor = qBound(0, cursorPosition >= 0 ? cursorPosition : m_cursorPosition, int(m_text.size()));
    sheet.edited = m_edited;
    sheet.editedText = m_editedText;
    sheet.fromFile = m_fromFile;
    // Its results wait for it; showSheet() is called next.
    sheet.lines = std::exchange(m_lines, {});
    sheet.calculated = std::exchange(m_calculated, {});
}

// Shows a sheet: its text, answers and cursor line; its lines are
// calculated again where anything they depend on changed since it was last
// shown (the cursor line first, so the line being typed there is not sent to
// the AI). No line is left by it.
void Notepad::showSheet(int index) {
    m_currentSheet = index;
    Sheet &sheet = m_sheets[index];
    m_text = sheet.text;
    m_lineTexts = m_text.split(QLatin1Char('\n'));
    m_lineStartsStale = true;
    m_lineChoices = sheet.choices;
    m_fromFile = sheet.fromFile;
    m_cursorPosition = qBound(0, sheet.cursor, int(m_text.size()));
    m_cursorLine = lineAt(m_cursorPosition);
    m_edited = sheet.edited && m_lineTexts.value(m_cursorLine) == sheet.editedText;
    m_editedText = m_edited ? sheet.editedText : QString();
    // Lines of the sheet left that wait for the AI belong to that sheet.
    m_historyWaiting.clear();
    // Each sheet shown gets its one more try for a line out of time.
    m_retried.clear();
    ++m_sheetSwitches;
    // Results not kept with a sheet (restoreState, the export) are gone.
    releaseSlots(m_calculated);
    m_lines = std::exchange(sheet.lines, {});
    m_calculated = std::exchange(sheet.calculated, {});
    emit textChanged();
    emit cursorLineChanged();
    recalculate(0);
    emit sheetsChanged();
    emit sheetSwitched(m_cursorPosition);
}

bool Notepad::switchSheet(int index, int cursorPosition) {
    if (index < 0 || index >= m_sheets.size() || index == m_currentSheet)
        return false;
    storeSheet(cursorPosition);
    showSheet(index);
    emit stateChanged();
    return true;
}

int Notepad::addSheet(int cursorPosition) {
    if (m_sheets.size() >= MaxSheets)
        return -1;
    storeSheet(cursorPosition);
    Sheet sheet;
    sheet.title = freeSheetTitle();
    m_sheets.append(sheet);
    showSheet(int(m_sheets.size()) - 1);
    emit stateChanged();
    return m_currentSheet;
}

bool Notepad::renameSheet(int index, const QString &title) {
    const QString clean = cleanTitle(title);
    if (index < 0 || index >= m_sheets.size() || clean.isEmpty())
        return false;
    if (clean != m_sheets.at(index).title) {
        m_sheets[index].title = clean;
        emit sheetsChanged();
        emit stateChanged();
    }
    return true;
}

bool Notepad::closeSheet(int index, int cursorPosition) {
    if (index < 0 || index >= m_sheets.size() || m_sheets.size() <= 1)
        return false;
    // Kept for reopenSheet, with what was typed on it up to now.
    if (index == m_currentSheet)
        storeSheet(cursorPosition);
    releaseSlots(m_sheets[index].calculated);
    if (!m_sheets.at(index).text.trimmed().isEmpty()) {
        m_closedSheets.append({index, m_sheets.at(index).withoutResults()});
        while (m_closedSheets.size() > MaxSheets)
            m_closedSheets.removeFirst();
    }
    m_sheets.removeAt(index);
    if (index == m_currentSheet) {
        // The line being typed on it goes with it.
        showSheet(qMin(index, int(m_sheets.size()) - 1));
    } else {
        if (index < m_currentSheet)
            --m_currentSheet;
        emit sheetsChanged();
    }
    emit stateChanged();
    return true;
}

int Notepad::reopenSheet(int cursorPosition) {
    if (m_closedSheets.isEmpty() || m_sheets.size() >= MaxSheets)
        return -1;
    storeSheet(cursorPosition);
    const QPair<int, Sheet> closed = m_closedSheets.takeLast();
    const int at = qBound(0, closed.first, int(m_sheets.size()));
    m_sheets.insert(at, closed.second);
    showSheet(at);
    emit stateChanged();
    return at;
}

QString Notepad::exportAllText() const {
    // The sheets not shown are calculated in a notepad of their own: its
    // own slots in calc, its own retry, no AI. The notepad shown is not
    // touched at all, so nothing in it changes behind the page's back
    // (F-001: a line it asks the AI about again, a line out of its time).
    if (!m_exporter)
        m_exporter = std::make_unique<Notepad>(m_settingsPath);
    Notepad &other = *m_exporter;
    other.m_always = m_always;
    QString out;
    for (int i = 0; i < m_sheets.size(); ++i) {
        const bool shown = i == m_currentSheet;
        const Sheet &sheet = m_sheets.at(i);
        if ((shown ? m_text : sheet.text).trimmed().isEmpty())
            continue;
        QString table;
        if (shown) {
            table = NotepadExport::render(NotepadExport::rows(m_lineTexts, m_lines), NotepadExport::Format::Markdown);
        } else {
            // As the sheet would show, with its line being typed.
            other.m_sheets = {sheet.withoutResults()};
            other.showSheet(0);
            other.m_retry->stop();
            table = NotepadExport::render(NotepadExport::rows(other.m_lineTexts, other.m_lines),
                                          NotepadExport::Format::Markdown);
        }
        if (!out.isEmpty())
            out += QLatin1Char('\n');
        out += NotepadExport::markdownHeading(sheet.title) + table;
    }
    return out;
}

QString Notepad::saveAllExport(const QUrl &file) const {
    if (!file.isLocalFile() || file.toLocalFile().isEmpty())
        return QStringLiteral("Could not save: choose a file on this computer");
    const QString path = file.toLocalFile();
    const QString name = QFileInfo(path).fileName();
    const QByteArray data = exportAllText().toUtf8();
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly) || out.write(data) != data.size() || !out.commit())
        return QStringLiteral("Could not save “%1”: %2").arg(name, out.errorString());
    return {};
}

bool Notepad::sheetIsEmpty(int index) const {
    if (index < 0 || index >= m_sheets.size())
        return false;
    return (index == m_currentSheet ? m_text : m_sheets.at(index).text).trimmed().isEmpty();
}

Notepad::Names Notepad::namesAbove(int line) const {
    // Which lines keep their result for a line below: as in recalculate().
    const QList<bool> store = linesUsedBelow();
    Names names;
    for (int i = 0; i < line && i < m_calculated.size() && i < m_lineTexts.size(); ++i)
        addLineTo(names, i, store.at(i));
    return names;
}

QVariantList Notepad::showAs(int line) const {
    if (line < 0 || line >= m_lines.size() || line >= m_lineTexts.size())
        return {};
    const QVariantMap now = m_lines.at(line).toMap();
    // A line the AI read is not one calc reads with a conversion behind it.
    if (now.value("state").toString() != QLatin1String("ok") || now.value("ai").toBool()
        || now.value("dateLine").toBool())
        return {};
    const QString shown = now.value("result").toString();
    const QString lineText = m_lineTexts.at(line);
    if (shown.isEmpty() || lineText.size() > MaxExpressionLength)
        return {};

    // Where the conversion is written: after what the line calculates, in
    // place of a trailing "=" and of a conversion that is already there
    // (found as applyKey() finds it), in front of a comment.
    const LineParts parts = split(lineText);
    int calculated = parts.exprEnd;
    const QRegularExpressionMatch equals =
        trailingEquals().match(lineText.mid(parts.exprStart, calculated - parts.exprStart));
    if (equals.hasMatch())
        calculated = parts.exprStart + int(equals.capturedStart());
    const Names names = namesAbove(line);
    auto namesFor = [&names](const QString &text) {
        std::optional<Names> above = withAbove(calculatedPart(text), names);
        return above ? *above : names;
    };
    // resolve() knows where the typed words stand, also in a line that
    // carries on from the line above ("+ 30 min in h").
    bool converted = false;
    {
        const Resolved resolved = resolve(lineText.mid(parts.exprStart, calculated - parts.exprStart), namesFor(lineText));
        Qalc::setReadingOutOfTime(false);
        const FreeText::Translation read = FreeText::translate(resolved.text, choicesFor(lineText), resolved.context);
        if (Qalc::readingOutOfTime())
            return {};
        // "5 in cm" answered as inches: the target follows "5 in".
        const int at = read.conversionBaseEnd > 0 ? read.conversionBaseEnd : read.conversionAt;
        const int typedAt = at > 0 ? resolved.typedAt(at) : -1;
        if (typedAt > 0) {
            calculated = parts.exprStart + typedAt;
            converted = true;
        }
    }
    while (calculated > parts.exprStart && lineText.at(calculated - 1).isSpace())
        --calculated;
    if (calculated <= parts.exprStart)
        return {};
    const int base = lineStart(line);

    QVariantList entries;
    QSet<QString> results{shown};
    // The line with one conversion in place of what stands behind the
    // calculation; offered when calc calculates it and it shows something new.
    auto probe = [&](const QString &conversion) {
        QString changed = lineText;
        changed.replace(calculated, parts.exprEnd - calculated, conversion);
        return evaluatePlain(line, changed, namesFor(changed), lineText);
    };
    auto offer = [&](const QString &label, const QString &conversion, const QVariantMap &map) {
        const QString result = map.value("result").toString();
        if (entries.size() >= 12 || map.value("state").toString() != QLatin1String("ok") || result.isEmpty()
            || results.contains(result))
            return;
        results << result;
        entries << QVariantMap{{"label", label}, {"result", result}, {"start", base + calculated},
                               {"end", base + parts.exprEnd}, {"text", conversion},
                               {"cursor", base + calculated + int(conversion.size())}};
    };

    // Back to the plain number from "in %", "as fraction", "in hex".
    bool hasUnit = now.value("hasUnit").toBool();
    if (converted) {
        const QVariantMap plain = probe(QString());
        hasUnit = plain.value("hasUnit").toBool();
        if (!hasUnit)
            offer(QStringLiteral("Decimal"), QString(), plain);
    }
    static const struct {
        const char *label;
        const char *conversion;
    } forms[] = {{"Fraction", " as fraction"}, {"Hexadecimal", " in hex"}, {"Binary", " in binary"},
                 {"Duration", " as duration"}};
    for (const auto &form : forms)
        offer(QString::fromLatin1(form.label), QString::fromLatin1(form.conversion),
              probe(QString::fromLatin1(form.conversion)));

    // The other units of the result's kind, as calc reads them typed. A
    // kind is the result's when its first unit converts to exactly that
    // unit ("100 km/h in mm" is mm/h: a speed, no length).
    static const QList<QStringList> kinds = {
        {"mm", "cm", "m", "km", "in", "ft", "yd", "mi"},
        {"mg", "g", "kg", "t", "oz", "lb"},
        {"s", "min", "h", "d"},
        {"mL", "L", "gal"},
        {"cm²", "m²", "ha", "km²", "ft²"},
        {"m/s", "km/h", "mph"},
        {"°C", "°F", "K"},
        {"J", "kJ", "kWh", "kcal"},
        {"W", "kW", "PS"},
        {"Pa", "hPa", "bar", "psi"},
        {"kB", "MB", "GB", "TB", "MiB", "GiB"},
        {"€", "$", "£", "CHF", "¥"},
    };
    // A plain number has no kind. (With "a number before 'in' is in inches"
    // answered for always, "0,75 in mm" would calculate and offer lengths.)
    if (!hasUnit)
        return entries;
    for (const QStringList &kind : kinds) {
        bool first = true;
        for (const QString &unit : kind) {
            const QString conversion = QStringLiteral(" in ") + unit;
            const QVariantMap map = probe(conversion);
            const bool lands = map.value("state").toString() == QLatin1String("ok")
                               && map.value("result").toString().endsWith(QLatin1Char(' ') + unit);
            if (first && !lands)
                break;
            first = false;
            if (lands)
                offer(unit, conversion, map);
        }
        if (entries.size() >= 12)
            break;
    }
    return entries;
}

void Notepad::writeAsOneStep(QObject *document, int start, int end, const QString &text, int cursorBefore) const {
    auto *quickDocument = qobject_cast<QQuickTextDocument *>(document);
    QTextDocument *target = quickDocument ? quickDocument->textDocument() : nullptr;
    if (!target)
        return;
    const int last = target->characterCount() - 1;
    start = qBound(0, start, last);
    end = qBound(start, end, last);
    if (start == end && text.isEmpty())
        return;
    // Inside an edit block the document keeps the change apart from the
    // single insertions of typing, which it joins to one step.
    // The block remembers where its cursor stood when it began, and
    // undoing it puts the editor's cursor there.
    QTextCursor cursor(target);
    cursor.setPosition(qBound(0, cursorBefore, last));
    cursor.beginEditBlock();
    cursor.setPosition(start);
    cursor.setPosition(end, QTextCursor::KeepAnchor);
    // The document joins what is typed next to an insertion right before it,
    // also to one inside a block. So the block ends with a removal: Ctrl+Z
    // after more was typed takes back only that (0.17.0).
    if (!text.isEmpty()) {
        cursor.insertText(text + QLatin1Char(' '));
        cursor.deletePreviousChar();
    } else {
        cursor.removeSelectedText();
    }
    cursor.endEditBlock();
}

QVariantMap Notepad::useShowAs(int line, const QVariantMap &entry) {
    if (line < 0 || line >= m_lineTexts.size())
        return {};
    const QString text = m_lineTexts.at(line);
    const int base = lineStart(line);
    const int start = entry.value("start").toInt() - base;
    const int end = entry.value("end").toInt() - base;
    if (!entry.contains("start") || !entry.contains("end") || start < 0 || end < start || end > text.size())
        return {};
    // As aiReplacement() does: the answers are kept by line text.
    const QString changed = QString(text).replace(start, end - start, entry.value("text").toString());
    if (changed != text)
        giveAnswers(text, changed);
    return entry;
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
        // A character outside the BMP ("🍕") takes two places.
        const bool pair = cursor > 1 && m_text.at(cursor - 1).isLowSurrogate() && m_text.at(cursor - 2).isHighSurrogate();
        const int from = cursor - (pair ? 2 : 1);
        return replace(from, cursor, QString(), from);
    }
    if (command == QLatin1String("CE"))
        return lineText.isEmpty() ? QVariantMap() : replace(start, end, QString(), start);
    if (command == QLatin1String("C"))
        return m_text.isEmpty() ? QVariantMap() : replace(0, int(m_text.size()), QString(), 0);
    if (command == QLatin1String("="))
        return replace(end, end, QStringLiteral("\n"), end + 1);

    const LineParts parts = split(lineText);
    int calculated = parts.exprEnd;
    // "5 + 3 =": the keys work on the calculation before the '='.
    const QRegularExpressionMatch equals =
        trailingEquals().match(lineText.mid(parts.exprStart, calculated - parts.exprStart));
    if (equals.hasMatch())
        calculated = parts.exprStart + int(equals.capturedStart());
    // The names of the lines above, as the line is calculated with them.
    const Names names = namesAbove(line);
    const auto namesFor = [&names](const QString &text) {
        std::optional<Names> above = withAbove(calculatedPart(text), names);
        return above ? *above : names;
    };
    // "5 kg in lb": on the amount before the conversion word, which FreeText
    // finds as it does when it reads the line: with the names taken out, so
    // the "in" of a name "Gewicht in kg" is no conversion ("Gewicht in kg /
    // Tag" is divided by a day). A conversion word found inside what took a
    // name's place leaves the keys on the whole expression.
    // (Not in a line too long to be calculated at all.)
    int conversionAt = -1;
    if (calculated - parts.exprStart <= MaxExpressionLength) {
        const Resolved resolved = resolve(lineText.mid(parts.exprStart, calculated - parts.exprStart), namesFor(lineText));
        Qalc::setReadingOutOfTime(false);
        const int at = FreeText::translate(resolved.text, choicesFor(lineText), resolved.context).conversionAt;
        if (Qalc::readingOutOfTime())
            return {};
        if (at > 0)
            conversionAt = resolved.typedAt(at);
    }
    if (conversionAt > 0) {
        calculated = parts.exprStart + conversionAt;
        while (calculated > parts.exprStart && lineText.at(calculated - 1).isSpace())
            --calculated;
    }
    const int exprStart = start + parts.exprStart;
    const int exprEnd = start + calculated;
    QString expr = m_text.mid(exprStart, exprEnd - exprStart);
    // Whether a calculated part goes on from the lines above without saying
    // so by name: "+ 20 %" and "Summe", not "prev × 2".
    const auto carriesOn = [&names](const QString &part) {
        return aboveUse(part) != AboveUse::Word && withAbove(part, names).has_value();
    };
    if (const QString part = calculatedPart(lineText); carriesOn(part)) {
        // In parentheses the operator is no longer at the start, so the
        // result above has to be named: "−(prev + 20 %)". A sum or an
        // average cannot be part of a calculation.
        const QString word = !names.latest.contains(QStringLiteral("prev"))     ? QStringLiteral("prev ")
                             : !names.latest.contains(QStringLiteral("vorher")) ? QStringLiteral("vorher ")
                                                                                : QString();
        if (aboveUse(part) != AboveUse::Operator || word.isEmpty())
            return {};
        expr.prepend(word);
    }
    auto wrap = [&](const QString &text) {
        const QVariantMap r = replace(exprStart, exprEnd, text, exprStart + int(text.size()));
        // The key begins a calculation: nothing to read yet.
        if (expr.isEmpty())
            return r;
        // The line stays one calc can read: "(3 kg)² in %", "√(5 €)" or
        // "−(5 +)" is none, and then the key does nothing. (libqalculate
        // converts into the target's powers itself, "(5 kg)² in lb" is lb².)
        QString changed = lineText;
        changed.replace(parts.exprStart, calculated - parts.exprStart, text);
        const QString after = evaluatePlain(line, changed, namesFor(changed), lineText).value("state").toString();
        return after == QLatin1String("error") || after == QLatin1String("note") ? QVariantMap() : r;
    };

    if (command == QLatin1String("negate")) {
        if (expr.isEmpty())
            return wrap(QStringLiteral("−"));
        if (expr.startsWith(QStringLiteral("−(")) && wrapsWhole(expr, 1)) {
            // Not "−(- 5)" below a result: "- 5" would carry on from it.
            const QString inner = expr.mid(2, expr.size() - 3);
            bool below = false;
            if (aboveUse(inner) == AboveUse::Operator)
                for (int i = line - 1; i >= 0 && !below && !infoOf(m_lineTexts.at(i)).blank; --i)
                    below = m_calculated.at(i).usable;
            if (!below && !carriesOn(inner))
                return wrap(inner);
        }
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

QStringList Notepad::importedLines(const QString &text) const {
    if (const std::optional<QStringList> table = NotepadImport::markdownLines(text))
        return *table;
    QStringList rows = text.split(QLatin1Char('\n'));
    // The line break that ends the last line starts no line of its own.
    if (rows.size() > 1 && rows.constLast().isEmpty())
        rows.removeLast();
    // Calc's text export: "line   result  (note)". Which part is the result
    // is decided by calculating: a row loses its result only where calc
    // gets that result for the rest again, so a number the user wrote
    // into a text file ("Rent  850") stays.
    QList<std::optional<NotepadImport::Split>> splits;
    bool any = false;
    for (const QString &row : std::as_const(rows)) {
        splits << NotepadImport::split(row);
        any = any || splits.constLast().has_value();
    }
    if (!any)
        return rows;
    QStringList lines = rows;
    for (int i = 0; i < rows.size(); ++i)
        if (splits.at(i))
            lines[i] = splits.at(i)->line;
    // Calculated in the exporter's notepad: no AI, its own slots, nothing
    // of the notepad shown changes.
    if (!m_exporter)
        m_exporter = std::make_unique<Notepad>(m_settingsPath);
    Notepad &other = *m_exporter;
    other.m_always = m_always;
    Sheet sheet;
    sheet.text = lines.join(QLatin1Char('\n'));
    other.m_sheets = {sheet};
    other.showSheet(0);
    other.m_retry->stop();
    // A date line saved on another day: "today" has moved on, so the date
    // or the number of days beside it is calc's all the same (F-002), when
    // it is of the kind the line gives: a date for a date, days for days.
    // A duration the user wrote beside a date stays (reaudit F-019). Only
    // a line that counts from today can have moved on: a word for a day in
    // it, or the name of such a line above. Fixed dates give the same on
    // every day, so there the result itself decides (pull request 5).
    QList<bool> fromToday;
    {
        // Only what is calculated (no comment), a line going on from the
        // lines above it in its block, and a name as a whole word, as
        // long as it still names a line counting from today (CodeRabbit).
        QStringList names;
        QSet<QString> defined; // every name defined so far, in lower case (review F-005)
        bool blockCounts = false;
        for (int i = 0; i < lines.size(); ++i) {
            if (lines.at(i).trimmed().isEmpty())
                blockCounts = false;
            const QString part = calculatedPart(lines.at(i));
            bool counts = NotepadDates::countsFromToday(part, defined) || (blockCounts && aboveUse(part) != AboveUse::None);
            for (int n = 0; n < names.size() && !counts; ++n)
                counts = QRegularExpression(QStringLiteral("(?<![\\p{L}\\p{N}_])%1(?![\\p{L}\\p{N}_])")
                                                .arg(QRegularExpression::escape(names.at(n))),
                                            QRegularExpression::CaseInsensitiveOption
                                                | QRegularExpression::UseUnicodePropertiesOption)
                             .match(part)
                             .hasMatch();
            fromToday << counts;
            blockCounts = blockCounts || counts;
            const QString name = other.m_lines.value(i).toMap().value("name").toString().toLower();
            if (name.isEmpty())
                continue;
            defined.insert(name);
            names.removeAll(name);
            if (counts)
                names << name;
        }
    }
    const auto dateResult = [&fromToday](int line, const QVariantMap &map, const QString &result) {
        static const QRegularExpression days(QStringLiteral("^-?\\d+ days?$"));
        if (!map.value("dateLine").toBool() || !fromToday.value(line))
            return false;
        if (map.contains("date"))
            return QLocale(QLocale::English, QLocale::UnitedStates)
                .toDate(result, QStringLiteral("dddd, MMMM d, yyyy"))
                .isValid();
        return days.match(result).hasMatch();
    };
    // What the tries of the answers may still go through (reaudit F-020).
    qint64 tryBudget = NotepadImport::MaxAnswerTryLines;
    // A line calc asks about: the column beside it is calc's result only
    // when one answer gives exactly that (review F-006: "1,000  7" keeps
    // its 7). The answer that does is kept in the exporter's notepad, so a
    // name of the line has its value below (F-002); the sheet asks again.
    const auto answerGives = [&other, &dateResult, &tryBudget](int line, const QString &result) {
        // A row begun is tried to its end; the next one is not begun.
        if (tryBudget <= 0)
            return false;
        const QString text = other.m_lineTexts.value(line);
        const auto recalculate = [&] {
            tryBudget -= other.m_lineTexts.size();
            other.recalculate(line);
        };
        const std::function<bool(int)> tryAnswers = [&](int depth) {
            const QVariantList questions = other.m_lines.value(line).toMap().value("questions").toList();
            if (questions.isEmpty() || depth > 2)
                return false;
            const QVariantMap question = questions.constFirst().toMap();
            const QString key = question.value("key").toString();
            for (const QVariant &option : question.value("options").toList()) {
                other.m_lineChoices[text].insert(key, option.toString());
                recalculate();
                const QVariantMap map = other.m_lines.value(line).toMap();
                const QString state = map.value("state").toString();
                // A date line answered "a date" may have been saved on
                // another day (CodeRabbit: "2026-12-24 - today").
                if (state == QLatin1String("ok") && (map.value("result").toString() == result || dateResult(line, map, result)))
                    return true;
                if (state == QLatin1String("question") && tryAnswers(depth + 1))
                    return true;
                other.m_lineChoices[text].remove(key);
            }
            recalculate();
            return false;
        };
        return tryAnswers(0);
    };
    // Such a line hands its other value on to the lines that use it, by
    // name or as the line above ("Preis × 2", "+ 19 %", "Summe"): their
    // results differ from the saved ones too, without a note or a date.
    // Moved: calc has a new value for the line; the column beside it is
    // calc's when it is of the same kind ("185.02 €" beside a line in €).
    // Unread: the AI read it, or one it uses, so there is none to compare;
    // its note says that calc wrote the file.
    enum Change { None, Moved, Unread };
    const bool canChange = fromToday.contains(true) || std::any_of(splits.cbegin(), splits.cend(), [](const auto &split) {
        return split && (split->note.contains(QLatin1String("rates")) || split->note.startsWith(QLatin1String("AI read as: ")));
    });
    const auto kindOf = [](QString result) {
        static const QRegularExpression number(
            QStringLiteral("(?<![\\p{L}^−-])[−-]?\\d[\\d,]*(?:\\.\\d+)?(?:e[+−-]?\\d+)?"),
            QRegularExpression::UseUnicodePropertiesOption);
        return result.replace(number, QStringLiteral("#"));
    };
    static const QRegularExpression beginsWithNumber(QStringLiteral("^[−-]?\\(?\\d"));
    // A row given back its result can change the rows below it (a name
    // that has no value then); decided again until nothing changes.
    for (int round = 0; round < 20; ++round) {
        bool changed = false;
        // What the rows so far hand on: by the slot of their value, by name
        // (a name without a value has nothing in its slot), and to a line
        // that uses the block above it.
        const QList<bool> store = canChange ? other.linesUsedBelow() : QList<bool>();
        Names names;
        QHash<int, Change> bySlot;
        QSet<QString> unreadNames;
        bool unreadAbove = false, unreadInBlock = false;
        const auto changeAbove = [&](const LineInfo &info) {
            if (info.expr.size() > MaxExpressionLength || (bySlot.isEmpty() && unreadNames.isEmpty() && !unreadInBlock))
                return None;
            const std::optional<Names> above = info.use == AboveUse::None ? std::nullopt : withAbove(info.expr, names);
            const Resolved uses = other.resolve(info.expr, above ? *above : names);
            Change change = None;
            for (const int slot : uses.used)
                change = qMax(change, bySlot.value(slot, None));
            const bool sum = info.use == AboveUse::Sum || info.use == AboveUse::Average;
            if (unreadNames.contains(uses.unusable.toLower()) || (above && sum && unreadInBlock)
                || (above && info.use == AboveUse::Word && unreadAbove) || (info.use == AboveUse::Operator && unreadAbove))
                change = Unread;
            return change;
        };
        const auto handOn = [&](int i, const LineInfo &info, Change change) {
            if (info.blank)
                unreadAbove = unreadInBlock = false;
            other.addLineTo(names, i, store.at(i));
            const Calculated &c = other.m_calculated.at(i);
            if (c.slot >= 0 && change != None)
                bySlot.insert(c.slot, change);
            const QString name = c.env.name.toLower();
            if (change == Unread) {
                unreadAbove = unreadInBlock = true;
                if (!name.isEmpty())
                    unreadNames.insert(name);
            } else {
                unreadAbove = unreadAbove && !c.usable;
                unreadNames.remove(name);
            }
        };
        for (int i = 0; i < rows.size(); ++i) {
            const LineInfo info = canChange ? infoOf(other.m_lineTexts.at(i)) : LineInfo();
            Change change = canChange ? changeAbove(info) : None;
            const auto next = qScopeGuard([&] {
                if (canChange)
                    handOn(i, info, change);
            });
            if (!splits.at(i) || lines.at(i) == rows.at(i))
                continue;
            const NotepadImport::Split &split = *splits.at(i);
            const QVariantMap map = other.m_lines.value(i).toMap();
            const QString state = map.value("state").toString();
            const bool same = state == QLatin1String("ok") && map.value("result").toString() == split.result;
            // Rates change from day to day, and a line the AI read is not
            // understood without it; calc's own note says the row was its.
            // A rate note only counts beside a line that calculates with
            // rates ("2 + 2  10  (rates are stale)" keeps its 10).
            const bool rates = state == QLatin1String("ok") && split.note.contains(QLatin1String("rates"))
                               && !map.value("rates").toString().isEmpty();
            const bool ai = split.note.startsWith(QLatin1String("AI read as: "));
            const bool dated = state == QLatin1String("ok") && dateResult(i, map, split.result);
            // A question: calc calculates the line once it is answered.
            const bool asks = !same && state == QLatin1String("question") && answerGives(i, split.result);
            const bool uses = (change == Moved && state == QLatin1String("ok")
                               && kindOf(map.value("result").toString()) == kindOf(split.result))
                              || (change == Unread && (state == QLatin1String("ok") || state == QLatin1String("error"))
                                  && beginsWithNumber.match(split.result).hasMatch());
            if (!same && !rates && !ai && !dated && !asks && !uses) {
                lines[i] = rows.at(i);
                changed = true;
            } else if (ai && state != QLatin1String("ok")) {
                change = Unread;
            } else if (rates || ai || (dated && !same)
                       || (asks && other.m_lines.value(i).toMap().value("result").toString() != split.result)) {
                // Rounded to cents the converted amount may look the same.
                change = qMax(change, Moved);
            }
        }
        if (!changed)
            break;
        other.setText(lines.join(QLatin1Char('\n')));
        other.m_retry->stop();
    }
    return lines;
}

QString Notepad::openFile(const QUrl &file, int cursorPosition) {
    if (!file.isLocalFile() || file.toLocalFile().isEmpty())
        return QStringLiteral("Could not open: choose a file on this computer");
    const QString path = file.toLocalFile();
    const QFileInfo info(path);
    const QString name = info.fileName();
    const auto refused = [&](const QString &why) { return QStringLiteral("Could not open “%1”: %2").arg(name, why); };
    if (m_sheets.size() >= MaxSheets)
        return refused(QStringLiteral("%1 sheets are open; close one first").arg(MaxSheets));
    if (!info.exists())
        return refused(QStringLiteral("no such file"));
    if (info.isDir())
        return refused(QStringLiteral("it is a folder"));
    // A named pipe, socket or device would block the window on open
    // (internal review I-04); a link to a regular file is fine.
    if (!info.isFile())
        return refused(QStringLiteral("not a regular file"));
    if (info.size() > NotepadImport::MaxBytes)
        return refused(QStringLiteral("larger than 1 MiB"));
    QFile in(path);
    if (!in.open(QIODevice::ReadOnly))
        return refused(in.errorString());
    // At most one byte more than allowed, also from a file that grows.
    const QByteArray data = in.read(NotepadImport::MaxBytes + 1);
    if (in.error() != QFileDevice::NoError)
        return refused(in.errorString());
    if (data.size() > NotepadImport::MaxBytes)
        return refused(QStringLiteral("larger than 1 MiB"));
    QString why;
    const std::optional<QString> text = NotepadImport::decode(data, &why);
    if (!text)
        return refused(why);
    // Counted as the sheet gets them: only the one line break at the end is
    // no line of its own (CodeRabbit: "1" and 100,000 line breaks).
    qsizetype count = text->count(QLatin1Char('\n')) + 1;
    if (count > 1 && text->endsWith(QLatin1Char('\n')))
        --count;
    if (count > NotepadImport::MaxLines)
        return refused(QStringLiteral("more than %1 lines").arg(QLocale(QLocale::English).toString(NotepadImport::MaxLines)));
    const QStringList lines = importedLines(*text);

    storeSheet(cursorPosition);
    Sheet sheet;
    sheet.title = cleanTitle(info.completeBaseName());
    if (sheet.title.isEmpty())
        sheet.title = freeSheetTitle();
    sheet.text = lines.join(QLatin1Char('\n'));
    sheet.cursor = int(sheet.text.size());
    for (const QString &line : lines)
        if (!line.trimmed().isEmpty())
            sheet.fromFile.insert(line);
    m_sheets.append(sheet);
    showSheet(int(m_sheets.size()) - 1);
    emit stateChanged();
    return {};
}

QVariantList Notepad::templates() const {
    QVariantList out;
    for (const NotepadTemplates::Template &t : NotepadTemplates::all())
        out << QVariantMap{{"title", t.title}, {"keywords", t.keywords}, {"text", t.lines.join(QLatin1Char('\n'))}};
    return out;
}

QVariantMap Notepad::templateInsertion(int index, int position) const {
    const QList<NotepadTemplates::Template> &all = NotepadTemplates::all();
    if (index < 0 || index >= all.size())
        return {};
    QString lines = all.at(index).lines.join(QLatin1Char('\n'));
    // A name the sheet has already (defined or used, in any case) gets a
    // number in the template ("price2"), so that no line of the sheet
    // reads the template's value (review F-011).
    const auto wholeWord = [](const QString &word) {
        return QRegularExpression(QStringLiteral("(?<![\\p{L}\\p{N}_])%1(?![\\p{L}\\p{N}_])")
                                           .arg(QRegularExpression::escape(word)),
                                       QRegularExpression::CaseInsensitiveOption
                                           | QRegularExpression::UseUnicodePropertiesOption);
    };
    for (const QString &line : all.at(index).lines) {
        const int equals = int(line.indexOf(QStringLiteral(" = ")));
        if (equals <= 0)
            continue;
        const QString name = line.left(equals).trimmed();
        if (!wholeWord(name).match(m_text).hasMatch())
            continue;
        QString other;
        for (int n = 2;; ++n) {
            other = name + QString::number(n);
            if (!wholeWord(other).match(m_text).hasMatch() && !wholeWord(other).match(lines).hasMatch())
                break;
        }
        lines.replace(wholeWord(name), other);
    }
    // A block of its own (review F-011 of 03.12.2026): no line of the
    // sheet carries on from it, adds it up or is added up with it. In
    // place of an empty line, with an empty line to text above and below;
    // else after the block with the cursor (up to its next empty line).
    position = qBound(0, position, int(m_text.size()));
    int line = lineAt(position);
    const auto blank = [this](int i) { return i < 0 || i >= m_lineTexts.size() || m_lineTexts.at(i).trimmed().isEmpty(); };
    if (blank(line)) {
        const int start = lineStart(line);
        const QString before = blank(line - 1) ? QString() : QStringLiteral("\n");
        const QString after = blank(line + 1) ? QString() : QStringLiteral("\n");
        return {{"start", start},
                {"end", start + int(m_lineTexts.value(line).size())},
                {"text", before + lines + after},
                {"cursor", start + int(before.size() + lines.size())}};
    }
    while (!blank(line + 1))
        ++line;
    const int at = lineStart(line) + int(m_lineTexts.at(line).size());
    const QString text = QStringLiteral("\n\n") + lines;
    return {{"start", at}, {"end", at}, {"text", text}, {"cursor", at + int(text.size())}};
}
